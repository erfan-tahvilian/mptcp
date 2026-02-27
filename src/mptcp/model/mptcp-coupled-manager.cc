#include "mptcp-coupled-manager.h"

#include "ns3/log.h"
#include "ns3/string.h"
#include "ns3/double.h"
#include "ns3/tcp-socket-state.h"
#include "ns3/simulator.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <limits>

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("MpTcpCoupledManager");
NS_OBJECT_ENSURE_REGISTERED (MpTcpCoupledManager);

TypeId
MpTcpCoupledManager::GetTypeId ()
{
  static TypeId tid =
    TypeId ("ns3::MpTcpCoupledManager")
      .SetParent<Object> ()
      .SetGroupName ("Internet")
      .AddConstructor<MpTcpCoupledManager> ()
      .AddAttribute ("RttMode",
                     "RTT policy used by coupled CC calculations: raw|fixed|min.",
                     StringValue ("raw"),
                     MakeStringAccessor (&MpTcpCoupledManager::m_rttMode),
                     MakeStringChecker ())
      .AddAttribute ("BaseRtt",
                     "Base RTT in seconds for fixed|min policies.",
                     DoubleValue (0.012),
                     MakeDoubleAccessor (&MpTcpCoupledManager::m_baseRtt),
                     MakeDoubleChecker<double> (1e-6))
      .AddAttribute ("RttUpdatePeriod",
                     "Update/reset period (s) for min RTT policy.",
                     DoubleValue (0.2),
                     MakeDoubleAccessor (&MpTcpCoupledManager::m_rttUpdatePeriod),
                     MakeDoubleChecker<double> (1e-6))
      .AddAttribute ("RttClampFactor",
                     "Clamp factor for min RTT policy. Effective RTT = max(BaseRtt, minRtt * ClampFactor).",
                     DoubleValue (1.0),
                     MakeDoubleAccessor (&MpTcpCoupledManager::m_rttClampFactor),
                     MakeDoubleChecker<double> (0.1));
  return tid;
}

MpTcpCoupledManager::MpTcpCoupledManager () = default;
MpTcpCoupledManager::~MpTcpCoupledManager () = default;

void
MpTcpCoupledManager::Configure (uint32_t numSubflows, std::string algo)
{
  m_n = numSubflows;

  std::transform (algo.begin (), algo.end (), algo.begin (),
                  [] (unsigned char c) { return std::toupper (c); });
  m_algo = algo;

  m_cwndSeg.assign (m_n, 10.0);
  m_rttSec.assign (m_n, 0.012);

  m_extRttSec.assign (m_n, 0.0);
  m_extRttValid.assign (m_n, 0);

  // min-RTT policy state
  m_minRttSec.assign (m_n, std::numeric_limits<double>::infinity ());
  m_lastMinReset.assign (m_n, Simulator::Now ().GetSeconds ());

  NS_LOG_INFO ("Configured MpTcpCoupledManager n=" << m_n << " algo=" << m_algo);
}

void
MpTcpCoupledManager::SetExternalRttSec (uint32_t i, double rttSec)
{
  if (m_n == 0 || i >= m_n) { return; }
  if (i >= m_extRttSec.size ()) { return; }

  if (rttSec > 0.0 && std::isfinite (rttSec))
    {
      m_extRttSec[i] = rttSec;
      m_extRttValid[i] = 1;
      if (i < m_rttSec.size ())
        {
          m_rttSec[i] = std::max (1e-6, rttSec);
        }
    }
  else
    {
      m_extRttValid[i] = 0;
    }
}

void
MpTcpCoupledManager::ClearExternalRttSec ()
{
  std::fill (m_extRttValid.begin (), m_extRttValid.end (), 0);
}

void
MpTcpCoupledManager::UpdateSnapshot (uint32_t i, const TcpSocketState &tcb)
{
  if (m_n == 0 || i >= m_n) { return; }

  // cwnd bytes -> segments
  const double cwndBytes = static_cast<double> (tcb.m_cWnd.Get ());
  const double segSize = std::max (1.0, static_cast<double> (tcb.m_segmentSize));
  const double cwndSeg = cwndBytes / segSize;

  if (i < m_cwndSeg.size ())
    {
      m_cwndSeg[i] = std::max (1.0, cwndSeg);
    }

  // External RTT (if provided) always overrides policy
  const bool extValid = (i < m_extRttValid.size () && m_extRttValid[i] != 0);
  if (extValid)
    {
      if (i < m_extRttSec.size () && i < m_rttSec.size ())
        {
          m_rttSec[i] = std::max (1e-6, m_extRttSec[i]);
        }
      return;
    }

  // Raw measured RTT from TCP
  double measuredRtt = 0.0;
  Time last = tcb.m_lastRtt.Get ();
  if (last != Time (0))
    {
      measuredRtt = std::max (1e-6, last.GetSeconds ());
    }

  // Normalize rtt mode to lower-case for comparisons
  std::string mode = m_rttMode;
  std::transform (mode.begin (), mode.end (), mode.begin (),
                  [] (unsigned char c) { return std::tolower (c); });

  if (mode == "fixed")
    {
      if (i < m_rttSec.size ())
        {
          m_rttSec[i] = std::max (1e-6, m_baseRtt);
        }
      return;
    }

  if (mode == "min")
    {
      const double now = Simulator::Now ().GetSeconds ();
      if (i >= m_minRttSec.size () || i >= m_lastMinReset.size () || i >= m_rttSec.size ())
        {
          return;
        }

      // Reset min-RTT window periodically
      if (now - m_lastMinReset[i] >= std::max (1e-6, m_rttUpdatePeriod))
        {
          m_minRttSec[i] = std::numeric_limits<double>::infinity ();
          m_lastMinReset[i] = now;
        }

      if (measuredRtt > 0.0)
        {
          m_minRttSec[i] = std::min (m_minRttSec[i], measuredRtt);
        }

      // If we still don't have any sample, keep previous value
      if (!std::isfinite (m_minRttSec[i]))
        {
          return;
        }

      const double eff = std::max (std::max (1e-6, m_baseRtt),
                                   m_minRttSec[i] * std::max (0.1, m_rttClampFactor));
      m_rttSec[i] = eff;
      return;
    }

  // Default: raw
  if (measuredRtt > 0.0 && i < m_rttSec.size ())
    {
      m_rttSec[i] = measuredRtt;
    }
}

void
MpTcpCoupledManager::OnAck (uint32_t i, const TcpSocketState &tcb, uint32_t segmentsAcked)
{
  (void)segmentsAcked;
  UpdateSnapshot (i, tcb);
}

void
MpTcpCoupledManager::OnLoss (uint32_t i, const TcpSocketState &tcb)
{
  UpdateSnapshot (i, tcb);
}

// BALIA Eq(6)
double
MpTcpCoupledManager::AlphaBalia (uint32_t i) const
{
  if (m_n == 0 || i >= m_n) { return 1.0; }

  double maxX = 0.0;
  for (uint32_t k = 0; k < m_n; ++k)
    {
      double r = std::max (1e-9, m_rttSec[k]);
      maxX = std::max (maxX, m_cwndSeg[k] / r);
    }
  maxX = std::max (1e-12, maxX);

  double r_i = std::max (1e-9, m_rttSec[i]);
  double x_i = std::max (1e-12, m_cwndSeg[i] / r_i);

  return maxX / x_i;
}

double
MpTcpCoupledManager::ComputeDeltaPerAck (uint32_t i, const TcpSocketState &tcb) const
{
  (void)tcb;
  if (m_n == 0 || i >= m_n) { return 0.0; }

  // cw_total
  double cwTot = 0.0;
  for (double c : m_cwndSeg) { cwTot += c; }
  cwTot = std::max (1e-9, cwTot);

  // S = sum(cw/rtt)
  double S = 0.0;
  for (uint32_t k = 0; k < m_n; ++k)
    {
      double r = std::max (1e-9, m_rttSec[k]);
      S += (m_cwndSeg[k] / r);
    }
  S = std::max (1e-9, S);

  // KV term: (cw_i/rtt_i^2) / S^2
  auto kv = [&](uint32_t idx) -> double {
    double r = std::max (1e-9, m_rttSec[idx]);
    double num = m_cwndSeg[idx] / (r * r);
    double den = S * S;
    return num / std::max (1e-18, den);
  };

  // LIA alpha Eq(2): alpha = cwTot * max(cw/rtt^2) / S^2
  auto alphaLia = [&]() -> double {
    double mx = 0.0;
    for (uint32_t k = 0; k < m_n; ++k)
      {
        double r = std::max (1e-9, m_rttSec[k]);
        mx = std::max (mx, m_cwndSeg[k] / (r * r));
      }
    return (cwTot * mx) / (S * S);
  };

  if (m_algo == "LIA")
    {
      // Eq(1)
      double a = alphaLia () / cwTot;
      double b = 1.0 / std::max (1e-9, m_cwndSeg[i]);
      return std::min (a, b);
    }
  else if (m_algo == "OLIA")
    {
      // Eq(3)-(4)
      // alpha_i depends on B and M sets:
      // B: most "optimal" paths (max cw/rtt)
      // M: paths with highest cwnd

      std::vector<double> x (m_n, 0.0);
      for (uint32_t k = 0; k < m_n; ++k)
        {
          double r = std::max (1e-9, m_rttSec[k]);
          x[k] = m_cwndSeg[k] / r;
        }

      double maxX = *std::max_element (x.begin (), x.end ());
      double maxCw = *std::max_element (m_cwndSeg.begin (), m_cwndSeg.end ());
      const double eps = 1e-12;

      std::vector<uint8_t> inB (m_n, 0), inM (m_n, 0);
      for (uint32_t k = 0; k < m_n; ++k)
        {
          if (x[k] + eps >= maxX) { inB[k] = 1; }
          if (m_cwndSeg[k] + eps >= maxCw) { inM[k] = 1; }
        }

      uint32_t sizeM = 0, sizeBminusM = 0;
      for (uint32_t k = 0; k < m_n; ++k)
        {
          if (inM[k]) { ++sizeM; }
          if (inB[k] && !inM[k]) { ++sizeBminusM; }
        }
      sizeM = std::max (1u, sizeM);

      double alpha_i = 0.0;
      if (sizeBminusM > 0)
        {
          double oneOverK = 1.0 / static_cast<double> (std::max (1u, m_n));
          if (inB[i] && !inM[i])
            {
              alpha_i = oneOverK / static_cast<double> (sizeBminusM);
            }
          else if (inM[i])
            {
              alpha_i = -oneOverK / static_cast<double> (sizeM);
            }
        }

      // Eq(3)
      return kv (i) + alpha_i / std::max (1e-9, m_cwndSeg[i]); // allow negative
    }
  else // BALIA
    {
      // Eq(5) + Eq(6)
      double alpha_i = AlphaBalia (i);
      double f1 = (1.0 + alpha_i) / 2.0;
      double f2 = (4.0 + alpha_i) / 5.0;
      return kv (i) * f1 * f2;
    }
}

} // namespace ns3