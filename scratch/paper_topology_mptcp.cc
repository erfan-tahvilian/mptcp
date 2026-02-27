#include "ns3/core-module.h"
#include "ns3/config.h"
#include "ns3/string.h"
#include "ns3/double.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/ipv4-global-routing-helper.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/traffic-control-module.h"

#include "ns3/mptcp-helper.h"
#include "ns3/mptcp-socket-factory.h"
#include "ns3/mptcp-socket-base.h"
#include "ns3/tcp-socket-base.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

// ---------------- helpers ----------------
static std::string
ToStr (Ipv4Address a)
{
  std::ostringstream oss;
  oss << a;
  return oss.str ();
}

[[maybe_unused]] static std::string
IpPort (Ipv4Address ip, uint16_t port)
{
  std::ostringstream oss;
  oss << ip << ":" << port;
  return oss.str ();
}

[[maybe_unused]] static std::string
AddrToIpPortString (const Address &addr)
{
  if (InetSocketAddress::IsMatchingType (addr))
    {
      InetSocketAddress isa = InetSocketAddress::ConvertFrom (addr);
      std::ostringstream oss;
      oss << isa.GetIpv4 () << ":" << isa.GetPort ();
      return oss.str ();
    }
  return std::string ("-");
}


static std::string
Trim (std::string s)
{
  auto notSpace = [] (unsigned char ch) { return !std::isspace (ch); };
  s.erase (s.begin (), std::find_if (s.begin (), s.end (), notSpace));
  s.erase (std::find_if (s.rbegin (), s.rend (), notSpace).base (), s.end ());
  return s;
}

static std::vector<uint32_t>
ParsePathList (const std::string &spec)
{
  std::string s = Trim (spec);
  if (s.empty ())
    {
      return {1};
    }
  std::string up = s;
  std::transform (up.begin (), up.end (), up.begin (),
                  [] (unsigned char c) { return std::toupper (c); });
  if (up == "ALL")
    {
      return {1, 2, 3, 4};
    }

  std::vector<uint32_t> paths;
  std::stringstream ss (s);
  std::string token;
  while (std::getline (ss, token, ','))
    {
      token = Trim (token);
      if (token.empty ()) continue;
      char *endp = nullptr;
      long v = std::strtol (token.c_str (), &endp, 10);
      if (endp == token.c_str () || *endp != '\0') continue;
      if (v < 1 || v > 4) continue;
      paths.push_back (static_cast<uint32_t> (v));
    }
  std::sort (paths.begin (), paths.end ());
  paths.erase (std::unique (paths.begin (), paths.end ()), paths.end ());
  if (paths.empty ())
    {
      paths = {1};
    }
  return paths;
}

static std::string
JoinPaths (const std::vector<uint32_t> &paths)
{
  std::ostringstream oss;
  for (size_t i = 0; i < paths.size (); ++i)
    {
      if (i) oss << ",";
      oss << paths[i];
    }
  return oss.str ();
}

// ---- Drop counters (per bottleneck path) ----
static std::vector<uint64_t> g_devQueueDrops;
static std::vector<uint64_t> g_qdiscDrops;

static void
DevQueueDropCounter (uint32_t pathIdx, Ptr<const Packet> p)
{
  (void)p;
  if (pathIdx < g_devQueueDrops.size ())
    {
      g_devQueueDrops[pathIdx]++;
    }
}

// Safely remove root QueueDisc from a device (so only NetDevice Tx queue applies).
static void
DisableRootQueueDisc (Ptr<NetDevice> dev)
{
  if (!dev)
    {
      return;
    }
  Ptr<Node> node = dev->GetNode ();
  if (!node)
    {
      return;
    }
  Ptr<TrafficControlLayer> tcl = node->GetObject<TrafficControlLayer> ();
  if (!tcl)
    {
      return;
    }
  Ptr<QueueDisc> root = tcl->GetRootQueueDiscOnDevice (dev);
  if (root)
    {
      tcl->DeleteRootQueueDiscOnDevice (dev);
    }
}


static void
QdiscDropCounter (uint32_t pathIdx, Ptr<const QueueDiscItem> item)
{
  (void)item;
  if (pathIdx < g_qdiscDrops.size ())
    {
      g_qdiscDrops[pathIdx]++;
    }
}

static Ptr<MpTcpSocketBase> g_mpSock;

// ---- cwnd/ssthresh tracing (per subflow) ----
static bool g_enableCwndTrace = false;
static std::string g_cwndTraceFile = "cwnd.csv";
static std::ofstream g_cwndOut;
static std::vector<uint32_t> g_lastSsThreshBytes;
static uint32_t g_mssBytes = 1024;

static void
SsThreshTracer (uint32_t sid, uint32_t oldThr, uint32_t newThr)
{
  (void)oldThr;
  // Filter out ns-3 initial sentinel values (0 or UINT32_MAX-like)
  if (newThr == 0 || newThr > 1000000000u)
    {
      return;
    }
  if (sid >= g_lastSsThreshBytes.size ())
    {
      g_lastSsThreshBytes.resize (sid + 1, 0);
    }
  g_lastSsThreshBytes[sid] = newThr;
}

static void
CwndTracer (uint32_t sid, uint32_t oldCwnd, uint32_t newCwnd)
{
  (void)oldCwnd;
  if (!g_cwndOut.is_open ())
    {
      return;
    }

  uint32_t ssthresh = 0;
  if (sid < g_lastSsThreshBytes.size ())
    {
      ssthresh = g_lastSsThreshBytes[sid];
    }

  // Filter uninitialized / sentinel ssthresh values (0 or uint32 max etc.)
  if (ssthresh == 0 || ssthresh > 1000000000u)
    {
      return;
    }

  const double cwndSeg = static_cast<double> (newCwnd) / std::max (1u, g_mssBytes);
  const double ssthreshSeg = static_cast<double> (ssthresh) / std::max (1u, g_mssBytes);

  g_cwndOut << Simulator::Now ().GetSeconds ()
            << "," << (sid + 1)
            << "," << newCwnd
            << "," << cwndSeg
            << "," << ssthresh
            << "," << ssthreshSeg
            << "\n";
}

static void
ConnectCwndTraces (Ptr<MpTcpSocketBase> mp)
{
  if (!g_enableCwndTrace || !mp)
    {
      return;
    }

  if (!g_cwndOut.is_open ())
    {
      g_cwndOut.open (g_cwndTraceFile.c_str (), std::ios::out | std::ios::trunc);
      g_cwndOut << "time_s,subflow,cwnd_bytes,cwnd_seg,ssthresh_bytes,ssthresh_seg\n";
    }

  uint32_t n = mp->GetNumSubflows ();
  g_lastSsThreshBytes.assign (n, 0);

  for (uint32_t i = 0; i < n; ++i)
    {
      Ptr<TcpSocketBase> tsb = mp->GetSubflowTcpSocket (i);
      if (!tsb)
        {
          continue;
        }

      tsb->TraceConnectWithoutContext ("SlowStartThreshold",
                                      MakeBoundCallback (&SsThreshTracer, i));
      tsb->TraceConnectWithoutContext ("CongestionWindow",
                                      MakeBoundCallback (&CwndTracer, i));
    }
}


// ---------- Install P2P + optional error model ----------
static NetDeviceContainer
InstallP2p (Ptr<Node> a, Ptr<Node> b,
            const std::string& rate,
            const std::string& delay,
            const std::string& devQueueSize,
            bool randomLoss,
            double per)
{
  PointToPointHelper p2p;
  p2p.SetDeviceAttribute ("DataRate", StringValue (rate));
  p2p.SetChannelAttribute ("Delay", StringValue (delay));
  p2p.SetQueue ("ns3::DropTailQueue", "MaxSize", StringValue (devQueueSize));

  NetDeviceContainer devs = p2p.Install (a, b);

  if (randomLoss && per > 0.0)
    {
      // keep as optional, but this is NOT the recommended "paper-like" loss
      Ptr<RateErrorModel> em = CreateObject<RateErrorModel> ();
      em->SetUnit (RateErrorModel::ERROR_UNIT_PACKET);
      em->SetRate (per);
      devs.Get (1)->SetAttribute ("ReceiveErrorModel", PointerValue (em));
    }
  return devs;
}

// ---------- MpTcp Bulk sender ----------
class MpTcpBulkSender : public Application
{
public:
  void Setup (Ptr<Node> node,
              const std::vector<Address> &locals,
              const std::vector<Address> &remotes,
              std::string algo,
              uint32_t packetSize,
              uint64_t maxBytes = 0)
  {
    m_node = node;
    m_locals = locals;
    m_remotes = remotes;
    m_algo = algo;
    m_packetSize = packetSize;
    m_maxBytes = maxBytes;
  }

private:
  void StartApplication () override
  {
    MpTcpHelper::Install (m_node);

    m_socket = Socket::CreateSocket (m_node, MpTcpSocketFactory::GetTypeId ());
    Ptr<MpTcpSocketBase> mp = DynamicCast<MpTcpSocketBase> (m_socket);
    if (!mp)
      {
        NS_FATAL_ERROR ("Could not cast to MpTcpSocketBase");
      }

    // very important: this ensures Source IP differs per path
    mp->SetAlgo (m_algo);
    mp->SetSubflowEndpoints (m_locals, m_remotes);

    g_mpSock = mp;

    // Optional: trace cwnd/ssthresh to CSV
    ConnectCwndTraces (mp);

    m_running = true;
    m_sendEvent = Simulator::ScheduleNow (&MpTcpBulkSender::SendLoop, this);
  }

  void StopApplication () override
  {
    m_running = false;
    if (m_sendEvent.IsPending ())
      {
        Simulator::Cancel (m_sendEvent);
      }
    if (m_socket)
      {
        m_socket->Close ();
        m_socket = nullptr;
      }
  }

  void SendLoop ()
  {
    if (!m_running || !m_socket)
      {
        return;
      }

    if (m_maxBytes > 0 && m_sentBytes >= m_maxBytes)
      {
        return;
      }

    Ptr<Packet> p = Create<Packet> (m_packetSize);
    int ret = m_socket->Send (p);

    if (ret > 0)
      {
        m_sentBytes += static_cast<uint64_t> (ret);
        m_sendEvent = Simulator::ScheduleNow (&MpTcpBulkSender::SendLoop, this);
      }
    else
      {
        m_sendEvent = Simulator::Schedule (MilliSeconds (1), &MpTcpBulkSender::SendLoop, this);
      }
  }

private:
  Ptr<Node> m_node;
  Ptr<Socket> m_socket;

  std::vector<Address> m_locals;
  std::vector<Address> m_remotes;
  std::string m_algo{"LIA"};

  uint32_t m_packetSize{1024};
  uint64_t m_maxBytes{0};
  uint64_t m_sentBytes{0};

  bool m_running{false};
  EventId m_sendEvent;
};

// ---------- Background UDP on bottleneck A->B (natural congestion loss) ----------
static void
InstallBgUdpOnPath (Ptr<Node> A, Ptr<Node> B,
                    Ipv4Address aIp, Ipv4Address bIp,
                    const std::string& rateStr,
                    uint16_t port,
                    double start, double stop,
                    uint32_t pktSize)
{
  // Sink on B
  UdpServerHelper server (port);
  auto srvApp = server.Install (B);
  srvApp.Start (Seconds (0.0));
  srvApp.Stop (Seconds (stop));

  // Source on A (OnOff UDP)
  OnOffHelper onoff ("ns3::UdpSocketFactory", InetSocketAddress (bIp, port));
  onoff.SetAttribute ("DataRate", DataRateValue (DataRate (rateStr)));
  onoff.SetAttribute ("PacketSize", UintegerValue (pktSize));
  onoff.SetAttribute ("OnTime", StringValue ("ns3::ConstantRandomVariable[Constant=1]"));
  onoff.SetAttribute ("OffTime", StringValue ("ns3::ConstantRandomVariable[Constant=0]"));
  onoff.SetAttribute ("MaxBytes", UintegerValue (0));
  onoff.SetAttribute ("Local", AddressValue (InetSocketAddress (aIp, 0)));

  auto srcApp = onoff.Install (A);
  srcApp.Start (Seconds (start));
  srcApp.Stop (Seconds (stop));
}

// -------------- table printing (aligned) --------------
struct Col
{
  std::string name;
  int w;
  bool right;
};

static void
PrintLine (int totalW)
{
  for (int i = 0; i < totalW; ++i) std::cout << "-";
  std::cout << "\n";
}

static void
PrintRow (const std::vector<Col>& cols, const std::vector<std::string>& vals)
{
  for (size_t i = 0; i < cols.size (); ++i)
    {
      const auto &c = cols[i];
      if (c.right) std::cout << std::right;
      else std::cout << std::left;

      std::cout << std::setw (c.w) << vals[i];
      if (i + 1 != cols.size ()) std::cout << " | ";
    }
  std::cout << "\n";
}

int
main (int argc, char *argv[])
{
  // ---------------- arguments ----------------
  double simTime = 100.0;

  // "randomLoss" remains optional, but paper-like loss should come from queue drops
  bool randomLoss = false;
  double per = 0.0002;

  std::string algo = "LIA";

  bool withCompete = false;
  std::string competeRate = "30Mbps";
  double competeStart = 1.0;
  uint16_t competePort = 6000;
  std::string competePaths = "1"; // e.g., "1" or "1,2" or "1,2,3,4" or "all"


  // Queue controls
  bool enableQdisc = false;
  std::string coreQ = "100p";      // QueueDisc size on A->B (A-side)
  std::string coreDevQ = "100p";   // Device queue on A->B
  std::string aqm = "CoDel";       // CoDel/PIE/RED/PfifoFast

  // Paper mode
  // RTT reporting mode (your existing logic stays; keep parameters for presentation)
  std::string rttMode = "raw";
  double baseRtt = 0.012;
  double rttUpdatePeriod = 0.2;
  double rttClampFactor = 1.0;

  // Natural loss: background UDP load on bottleneck
  double bgUdpLoadPct = 0.0;      // fraction of bottleneck capacity (0.0..0.95)
  bool withBgUdp = false;
  std::string bgUdpPaths = "all"; // e.g., "1" or "1,2" or "1,2,3,4" or "all"
  double bgUdpStart = 1.2;
  uint16_t bgBasePort = 7000;

  CommandLine cmd;
  cmd.AddValue ("time", "Simulation time (s) [100]", simTime);
  cmd.AddValue ("algo", "Coupled CC: LIA | OLIA | BALIA [LIA]", algo);
  cmd.AddValue ("enableCwndTrace", "Enable cwnd/ssthresh CSV trace (0/1) [0]", g_enableCwndTrace);
  cmd.AddValue ("cwndTraceFile", "CSV file for cwnd trace [cwnd.csv]", g_cwndTraceFile);

  cmd.AddValue ("randomLoss", "Enable RateErrorModel on bottlenecks (0/1) [false]", randomLoss);
  cmd.AddValue ("per", "Packet error rate for RateErrorModel [0.0002]", per);

  cmd.AddValue ("withCompete", "Add competing TCP flow(s) (0/1) [0]", withCompete);
  cmd.AddValue ("competePaths", "Competing TCP paths: e.g., 1 or 1,2 or 1,2,3,4 or all [1]", competePaths);
  cmd.AddValue ("competeRate", "Competing TCP offered rate (e.g., 10Mbps, 30Mbps) [30Mbps]", competeRate);
  cmd.AddValue ("competeStart", "Competing flow start time [1.0]", competeStart);

  cmd.AddValue ("enableQdisc", "Install QueueDisc on A->B (A side) (0/1) [0]", enableQdisc);
  cmd.AddValue ("coreQ", "QueueDisc MaxSize (e.g., 100p, 20p, 10p) [100p]", coreQ);
  cmd.AddValue ("coreDevQ", "DeviceQueue MaxSize on A->B (e.g., 100p, 20p, 10p) [100p]", coreDevQ);
  cmd.AddValue ("aqm", "QueueDisc type: CoDel | PIE | RED | PfifoFast [CoDel]", aqm);
  cmd.AddValue ("rttMode", "RTT reporting mode: fixed|min|raw [fixed]", rttMode);
  cmd.AddValue ("baseRtt", "Base RTT seconds for fixed/min [0.012]", baseRtt);
  cmd.AddValue ("rttUpdatePeriod", "RTT update period for min mode [0.2]", rttUpdatePeriod);
  cmd.AddValue ("rttClampFactor", "Clamp factor for min mode [1.0]", rttClampFactor);

  cmd.AddValue ("bgUdpLoadPct", "Background UDP load fraction on A->B bottleneck (0..0.95) [0]", bgUdpLoadPct);

  cmd.AddValue ("withBgUdp", "Enable background UDP load (0/1) [0]", withBgUdp);
  cmd.AddValue ("bgUdpPaths", "Background UDP paths: e.g., 1 or 1,2 or 1,2,3,4 or all [all]", bgUdpPaths);
  cmd.AddValue ("bgUdpStart", "Background UDP start time [1.2]", bgUdpStart);

  cmd.Parse (argc, argv);

  // Apply RTT mode parameters to MPTCP coupled manager (used inside LIA/OLIA/BALIA formulas)
  Config::SetDefault ("ns3::MpTcpCoupledManager::RttMode", StringValue (rttMode));
  Config::SetDefault ("ns3::MpTcpCoupledManager::BaseRtt", DoubleValue (baseRtt));
  Config::SetDefault ("ns3::MpTcpCoupledManager::RttUpdatePeriod", DoubleValue (rttUpdatePeriod));
  Config::SetDefault ("ns3::MpTcpCoupledManager::RttClampFactor", DoubleValue (rttClampFactor));

  // normalize algo
  std::transform (algo.begin (), algo.end (), algo.begin (),
                  [] (unsigned char c) { return std::toupper (c); });

  // ---------------- paper defaults ----------------
  const uint32_t mss = 1024;
  g_mssBytes = mss;
  const uint16_t mptcpPort = 5001;

  // TCP buffer sizing
  Config::SetDefault ("ns3::TcpSocket::SegmentSize", UintegerValue (mss));
  Config::SetDefault ("ns3::TcpSocket::SndBufSize", UintegerValue (4 * 1024 * 1024));
  Config::SetDefault ("ns3::TcpSocket::RcvBufSize", UintegerValue (4 * 1024 * 1024));

  // ---------------- topology ----------------
  NodeContainer nodes;
  nodes.Create (10);

  Ptr<Node> S = nodes.Get (0);
  Ptr<Node> D = nodes.Get (1);

  std::vector<Ptr<Node>> A (4), B (4);
  for (uint32_t i = 0; i < 4; ++i)
    {
      A[i] = nodes.Get (2 + 2 * i);
      B[i] = nodes.Get (2 + 2 * i + 1);
    }

  InternetStackHelper stack;
  stack.Install (nodes);

  // Paper-like capacities (Mbps): (you had this already)
  std::vector<double> caps = {70, 60, 40, 45};

  std::string edgeDelay = "2ms";
  std::string coreDelay = "2ms";

  std::string edgeDevQ = "1000p";

  Ipv4AddressHelper ipv4;
  std::vector<Ipv4InterfaceContainer> ifSA (4), ifAB (4), ifBD (4);
  std::vector<NetDeviceContainer> devAB (4);

  for (uint32_t i = 0; i < 4; ++i)
    {
      // S-A
      auto devSA = InstallP2p (S, A[i], "200Mbps", edgeDelay, edgeDevQ, false, 0.0);
      ipv4.SetBase (Ipv4Address (("10." + std::to_string (i + 1) + ".1.0").c_str ()), "255.255.255.0");
      ifSA[i] = ipv4.Assign (devSA);

      // A-B (bottleneck)
      std::ostringstream rate;
      rate << caps[i] << "Mbps";
      devAB[i] = InstallP2p (A[i], B[i], rate.str (), coreDelay, coreDevQ, randomLoss, per);
      ipv4.SetBase (Ipv4Address (("10." + std::to_string (i + 1) + ".2.0").c_str ()), "255.255.255.0");
      ifAB[i] = ipv4.Assign (devAB[i]);

      // B-D
      auto devBD = InstallP2p (B[i], D, "200Mbps", edgeDelay, edgeDevQ, false, 0.0);
      ipv4.SetBase (Ipv4Address (("10." + std::to_string (i + 1) + ".3.0").c_str ()), "255.255.255.0");
      ifBD[i] = ipv4.Assign (devBD);
    }

  Ipv4GlobalRoutingHelper::PopulateRoutingTables ();


// ---------------- Static routing on S (force per-path egress) ----------------
// Route 10.<i>.3.0/24 (destination-side subnet for path i) via RouterA(i) on S-A link, out of interface i+1.
// This avoids ambiguous egress selection on the multi-homed sender.
Ipv4StaticRoutingHelper staticRoutingHelper;
Ptr<Ipv4> ipv4S = S->GetObject<Ipv4> ();
Ptr<Ipv4StaticRouting> staticRoutingS = staticRoutingHelper.GetStaticRouting (ipv4S);

for (uint32_t i = 0; i < 4; ++i)
  {
    std::string subnetStr = "10." + std::to_string (i + 1) + ".3.0";
    Ipv4Address networkAddr (subnetStr.c_str ());
    Ipv4Mask networkMask ("255.255.255.0");

    // Next hop is Router A[i] address on the S-A link
    Ipv4Address nextHop = ifSA[i].GetAddress (1);

    // Interface index on node S (0 is loopback, 1..4 are path interfaces in this topology)
    uint32_t interfaceIndex = i + 1;

    staticRoutingS->AddNetworkRouteTo (networkAddr, networkMask, nextHop, interfaceIndex);
  }


// ---------------- QueueDisc and Drop Tracing ----------------
// IMPORTANT: connect trace sources only *after* TrafficControl plumbing is finalized.
// Otherwise pointers may refer to objects that get replaced/uninstalled.
  g_devQueueDrops.assign (4, 0);
  g_qdiscDrops.assign (4, 0);

  TrafficControlHelper tch;
  if (enableQdisc)
    {
      std::string aqmUpper = aqm;
      std::transform (aqmUpper.begin (), aqmUpper.end (), aqmUpper.begin (), ::toupper);
      if (aqmUpper == "CODEL") tch.SetRootQueueDisc ("ns3::CoDelQueueDisc", "MaxSize", StringValue (coreQ));
      else if (aqmUpper == "PIE") tch.SetRootQueueDisc ("ns3::PieQueueDisc", "MaxSize", StringValue (coreQ));
      else if (aqmUpper == "RED") tch.SetRootQueueDisc ("ns3::RedQueueDisc", "MaxSize", StringValue (coreQ));
      else tch.SetRootQueueDisc ("ns3::PfifoFastQueueDisc", "MaxSize", StringValue (coreQ));
    }

  for (uint32_t i = 0; i < 4; ++i)
    {
      Ptr<NetDevice> devA = devAB[i].Get (0);

      // 1) Ensure we don't have an old RootQueueDisc left over.
      tch.Uninstall (devA);
      DisableRootQueueDisc (devA);

      // 2) Install RootQueueDisc (AQM) if requested.
      if (enableQdisc)
        {
          QueueDiscContainer qdc = tch.Install (devA);
          if (qdc.GetN () > 0)
            {
              qdc.Get (0)->TraceConnectWithoutContext ("Drop",
                                                     MakeBoundCallback (&QdiscDropCounter, i));
            }
        }

      // 3) Finally connect NetDevice queue + low-level drops.
      Ptr<PointToPointNetDevice> p2pDev = DynamicCast<PointToPointNetDevice> (devA);
      if (p2pDev)
        {
          if (p2pDev->GetQueue ())
            {
              p2pDev->GetQueue ()->TraceConnectWithoutContext ("Drop",
                                                              MakeBoundCallback (&DevQueueDropCounter, i));
            }
          p2pDev->TraceConnectWithoutContext ("PhyTxDrop",
                                              MakeBoundCallback (&DevQueueDropCounter, i));
          p2pDev->TraceConnectWithoutContext ("MacTxDrop",
                                              MakeBoundCallback (&DevQueueDropCounter, i));
        }
    }


// ---------------- MPTCP sink ----------------
  PacketSinkHelper sinkHelper ("ns3::TcpSocketFactory",
                               InetSocketAddress (Ipv4Address::GetAny (), mptcpPort));
  ApplicationContainer sinkApp = sinkHelper.Install (D);
  sinkApp.Start (Seconds (0.0));
  sinkApp.Stop (Seconds (simTime));

  // ---------------- Competing TCP (optional, selectable paths) ----------------
ApplicationContainer competeSinkApp;
ApplicationContainer competeSrcApps;

std::vector<uint32_t> competePathList = ParsePathList (competePaths);
  std::vector<uint32_t> bgUdpPathList = ParsePathList (bgUdpPaths);

if (withCompete)
  {
    // One sink listening on competePort (accepts on any local address)
    PacketSinkHelper cSink ("ns3::TcpSocketFactory",
                            InetSocketAddress (Ipv4Address::GetAny (), competePort));
    competeSinkApp = cSink.Install (D);
    competeSinkApp.Start (Seconds (0.0));
    competeSinkApp.Stop (Seconds (simTime));

    for (uint32_t p : competePathList)
      {
        uint32_t i = p - 1; // 0-based
        Address cRemote (InetSocketAddress (ifBD[i].GetAddress (1), competePort));

        OnOffHelper onoff ("ns3::TcpSocketFactory", cRemote);
        onoff.SetAttribute ("DataRate", DataRateValue (DataRate (competeRate)));
        onoff.SetAttribute ("PacketSize", UintegerValue (mss));
        onoff.SetAttribute ("OnTime", StringValue ("ns3::ConstantRandomVariable[Constant=1]"));
        onoff.SetAttribute ("OffTime", StringValue ("ns3::ConstantRandomVariable[Constant=0]"));
        onoff.SetAttribute ("MaxBytes", UintegerValue (0));

        // bind source to selected path interface on S
        onoff.SetAttribute ("Local", AddressValue (InetSocketAddress (ifSA[i].GetAddress (0), 0)));

        ApplicationContainer a = onoff.Install (S);
        a.Start (Seconds (competeStart));
        a.Stop (Seconds (simTime));
        competeSrcApps.Add (a);
      }
  }

  

// ---------------- Background UDP load on bottleneck (natural queue drops) ----------------
  // Recommended to increase loss naturally without randomLoss:
  //   --enableQdisc=1 --aqm=CoDel --coreQ=20p --bgUdpLoadPct=0.05..0.20
  if (withBgUdp && bgUdpLoadPct > 0.0)
    {
      double pct = std::min (0.95, std::max (0.0, bgUdpLoadPct));
      for (uint32_t i = 0; i < 4; ++i)
        {
          // If a subset of paths is selected, skip others.
          if (!bgUdpPathList.empty () &&
              std::find (bgUdpPathList.begin (), bgUdpPathList.end (), i) == bgUdpPathList.end ())
            {
              continue;
            }

          // rate = pct * bottleneck capacity
          double bps = (caps[i] * 1e6) * pct;
          std::ostringstream rs;
          rs << static_cast<uint64_t> (bps) << "bps";

          // UDP between A[i] and B[i] on A-B subnet
          Ipv4Address aIp = ifAB[i].GetAddress (0);
          Ipv4Address bIp = ifAB[i].GetAddress (1);

          InstallBgUdpOnPath (A[i], B[i], aIp, bIp,
                              rs.str (),
                              static_cast<uint16_t> (bgBasePort + i),
                              bgUdpStart, simTime, mss);
        }
    }


  // ---------------- MPTCP endpoints (4 subflows, same sink port) ----------------
  std::vector<Address> locals, remotes;
  for (uint32_t i = 0; i < 4; ++i)
    {
      // Important: bind to each path interface address on S (different source IP)
      locals.push_back (InetSocketAddress (ifSA[i].GetAddress (0), 0));
      remotes.push_back (InetSocketAddress (ifBD[i].GetAddress (1), mptcpPort));
    }

  Ptr<MpTcpBulkSender> mp = CreateObject<MpTcpBulkSender> ();
  mp->Setup (S, locals, remotes, algo, mss, 0);
  S->AddApplication (mp);
  mp->SetStartTime (Seconds (1.0));
  // Stop the application at simTime, but keep the simulator running a bit longer
  // to allow queues/channels to drain. This prevents FlowMonitor from counting
  // in-flight packets at the stop time as "lost".
  mp->SetStopTime (Seconds (simTime));

  // ---------------- FlowMonitor ----------------
  FlowMonitorHelper fmHelper;
  Ptr<FlowMonitor> monitor = fmHelper.InstallAll ();
  Ptr<Ipv4FlowClassifier> classifier = DynamicCast<Ipv4FlowClassifier> (fmHelper.GetClassifier ());
// ---------------- Run banner ----------------

  std::cout << "\n[RUNNING] MpTcp coupled CC: " << algo
            << " | SimTime: " << simTime << "s"
            << " | enableCwndTrace=" << (g_enableCwndTrace ? 1 : 0)
            << " | cwndTraceFile=" << g_cwndTraceFile
            << " | randomLoss=" << (randomLoss ? 1 : 0)
            << " | per=" << per
            << " | withCompete=" << (withCompete ? 1 : 0)
            << " | competePaths=" << competePaths
            << " | competeRate=" << competeRate
            << " | competeStart=" << competeStart
            << " | enableQdisc=" << (enableQdisc ? 1 : 0)
            << " | aqm=" << aqm
            << " | coreQ=" << coreQ
            << " | coreDevQ=" << coreDevQ
            << " | rttMode=" << rttMode
            << " | baseRtt=" << baseRtt
            << " | rttUpdatePeriod=" << rttUpdatePeriod
            << " | rttClampFactor=" << rttClampFactor
            << " | bgUdpLoadPct=" << bgUdpLoadPct
            << " | withBgUdp=" << (withBgUdp ? 1 : 0)
            << " | bgUdpPaths=" << bgUdpPaths
            << " | bgUdpStart=" << bgUdpStart
            << "\n\n";

  const double drainTime = 2.0; // seconds
  Simulator::Stop (Seconds (simTime + drainTime));
  Simulator::Run ();

  monitor->CheckForLostPackets ();
  auto stats = monitor->GetFlowStats ();

  // map destination IP (D-side) -> path index
  std::map<std::string, uint32_t> dstIpToPath;
  for (uint32_t i = 0; i < 4; ++i)
    {
      dstIpToPath[ToStr (ifBD[i].GetAddress (1))] = i;
    }

  struct Row
  {
    uint32_t id;
    std::string src;
    std::string ra;
    std::string rb;
    std::string dst;
    double txMB, rxMB;
    uint32_t txP, rxP;
    double thrMbps;
    double lossPct;
    double delayMs;
    double utilPct;
  };

  std::vector<Row> rows;

  double competeThrMbps = 0.0;
  uint64_t competeRxPkts = 0;
  uint64_t competeLostPkts = 0;
  Time competeDelaySum = Seconds (0);

  for (auto const &kv : stats)
    {
      FlowId fid = kv.first;
      const FlowMonitor::FlowStats &st = kv.second;
      auto t = classifier->FindFlow (fid);

      // Competing TCP flow (to competePort)
      if (withCompete && t.destinationPort == competePort)
  {
    double dur = (st.timeLastRxPacket - st.timeFirstTxPacket).GetSeconds ();
    double thr = (dur > 0) ? (st.rxBytes * 8.0) / (dur * 1e6) : 0.0;
    competeThrMbps += thr;
    competeRxPkts += st.rxPackets;
    competeLostPkts += st.lostPackets;
    competeDelaySum += st.delaySum;
    continue;
  }

      // Only MPTCP subflows (single sink port)
      if (t.destinationPort != mptcpPort)
        {
          continue;
        }

      std::string dstIpStr = ToStr (t.destinationAddress);
      auto itp = dstIpToPath.find (dstIpStr);
      if (itp == dstIpToPath.end ())
        {
          continue;
        }
      uint32_t i = itp->second;

      double dur = (st.timeLastRxPacket - st.timeFirstTxPacket).GetSeconds ();
      double thr = (dur > 0) ? (st.rxBytes * 8.0) / (dur * 1e6) : 0.0;

      double loss = 0.0;
      if (st.rxPackets + st.lostPackets > 0)
        {
          loss = 100.0 * double (st.lostPackets) /
                 double (st.rxPackets + st.lostPackets);
        }

      double delayMs = 0.0;
      if (st.rxPackets > 0)
        {
          delayMs = (st.delaySum.GetSeconds () / st.rxPackets) * 1000.0;
        }

      double util = (caps[i] > 0) ? (thr / caps[i]) * 100.0 : 0.0;

      // Source IP SHOULD be per-path interface on S:
      // print from topology, not from classifier (to avoid accidental same-IP bug)
      std::string srcIp = ToStr (ifSA[i].GetAddress (0));
      // ports: flow sourcePort/destinationPort from classifier
      std::string srcStr = srcIp + ":" + std::to_string (t.sourcePort);
      std::string dstStr = dstIpStr + ":" + std::to_string (t.destinationPort);

      // Router A/B addresses are ifAB side addresses (no ":-")
      std::string raStr = ToStr (ifAB[i].GetAddress (0));
      std::string rbStr = ToStr (ifAB[i].GetAddress (1));

      rows.push_back (Row{
        i + 1,
        srcStr,
        raStr,
        rbStr,
        dstStr,
        st.txBytes / (1024.0 * 1024.0),
        st.rxBytes / (1024.0 * 1024.0),
        st.txPackets,
        st.rxPackets,
        thr,
        loss,
        delayMs,
        util
      });
    }

  std::sort (rows.begin (), rows.end (),
             [] (const Row &a, const Row &b) { return a.id < b.id; });

  // ---------------- print table (aligned) ----------------
  std::vector<Col> cols = {
    {"Path", 4, false},
    {"Source IP:Port", 18, false},
    {"Router A", 13, false},
    {"Router B", 13, false},
    {"Dest IP:Port", 18, false},
    {"Sent(MB)", 9, true},
    {"Recv(MB)", 9, true},
    {"SentPkts", 8, true},
    {"RecvPkts", 8, true},
    {"Thr(Mbps)", 9, true},
    {"Loss%", 7, true},
    {"Delay(ms)", 9, true},
    {"Util%", 6, true}
  };

  // compute total width
  int totalW = 0;
  for (auto &c : cols) totalW += c.w;
  totalW += (int)(cols.size () - 1) * 3; // " | "

  // header
  PrintLine (totalW);
  {
    std::vector<std::string> hdr;
    for (auto &c : cols) hdr.push_back (c.name);
    PrintRow (cols, hdr);
  }
  PrintLine (totalW);

  double totalThr = 0.0;
  for (auto const &r : rows)
    {
      auto f2 = [] (double x, int prec)
      {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision (prec) << x;
        return oss.str ();
      };

      PrintRow (cols, {
        std::to_string (r.id),
        r.src,
        r.ra,
        r.rb,
        r.dst,
        f2 (r.txMB, 2),
        f2 (r.rxMB, 2),
        std::to_string (r.txP),
        std::to_string (r.rxP),
        f2 (r.thrMbps, 2),
        f2 (r.lossPct, 2),
        f2 (r.delayMs, 3),
        f2 (r.utilPct, 1)
      });
      totalThr += r.thrMbps;
    }

  PrintLine (totalW);
  std::cout << "TOTAL AGGREGATED THROUGHPUT (all subflows): "
            << std::fixed << std::setprecision (2) << totalThr << " Mbps\n";
  PrintLine (totalW);
  std::cout << "\n";

  // drops
  std::cout << "Bottleneck drops per path:\n";
  for (uint32_t i = 0; i < 4; ++i)
    {
      std::cout << "  Path " << (i + 1)
                << " | QueueDisc drops: " << g_qdiscDrops[i]
                << " | DeviceQueue drops: " << g_devQueueDrops[i]
                << "\n";
    }
  std::cout << "\n";

  if (withCompete)
  {
    double lossPct = 0.0;
    if (competeRxPkts + competeLostPkts > 0)
      {
        lossPct = 100.0 * double (competeLostPkts) / double (competeRxPkts + competeLostPkts);
      }
    double delayMs = 0.0;
    if (competeRxPkts > 0)
      {
        delayMs = (competeDelaySum.GetSeconds () / double (competeRxPkts)) * 1000.0;
      }
    std::cout << "Competing TCP flow(s) (paths=" << JoinPaths (competePathList)
              << " -> port " << competePort << "): "
              << std::fixed << std::setprecision (2) << competeThrMbps
              << " Mbps | Loss%: " << std::fixed << std::setprecision (2) << lossPct
              << " | Delay(ms): " << std::fixed << std::setprecision (3) << delayMs
              << "\n\n";
  }

  // MPTCP snapshot
  if (g_mpSock)
    {
      auto cw = g_mpSock->GetCwndSegSnapshot ();
      auto rt = g_mpSock->GetRttSecSnapshot ();
      if (!cw.empty () && cw.size () == rt.size ())
        {
          std::cout << "MPTCP snapshot (end of sim):\n";
          for (uint32_t i = 0; i < cw.size (); ++i)
            {
              std::cout << "  Subflow " << (i + 1)
                        << " | cwnd=" << std::fixed << std::setprecision (2) << cw[i] << " seg"
                        << " | rtt=" << std::fixed << std::setprecision (3) << (rt[i] * 1000.0) << " ms\n";
            }
          std::cout << "\n";
        }
    }

  if (g_cwndOut.is_open ())
    {
      g_cwndOut.close ();
    }

  Simulator::Destroy ();
  return 0;
}
