#include "mptcp-socket-base.h"

#include "ns3/log.h"
#include "ns3/node.h"
#include "ns3/tcp-socket-factory.h"
#include "ns3/socket.h"

#include "ns3/tcp-socket-base.h"
#include "mptcp-coupled-manager.h"
#include "mptcp-coupled-cc-ops.h"

#include <algorithm>
#include <numeric>
#include <cctype>

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("MpTcpSocketBase");
NS_OBJECT_ENSURE_REGISTERED (MpTcpSocketBase);

TypeId
MpTcpSocketBase::GetTypeId ()
{
  static TypeId tid =
    TypeId ("ns3::MpTcpSocketBase")
      .SetParent<Socket> ()
      .SetGroupName ("Internet")
      .AddConstructor<MpTcpSocketBase> ();
  return tid;
}

MpTcpSocketBase::MpTcpSocketBase ()
{
  m_mgr = CreateObject<MpTcpCoupledManager> ();
}

MpTcpSocketBase::~MpTcpSocketBase () = default;

void
MpTcpSocketBase::SetNodePtr (Ptr<Node> node)
{
  m_node = node;
}

void
MpTcpSocketBase::SetAlgo (std::string algo)
{
  m_algo = algo;
  std::transform (m_algo.begin (), m_algo.end (), m_algo.begin (),
                  [] (unsigned char c) { return std::toupper (c); });

  if (m_mgr && !m_locals.empty ())
    {
      m_mgr->Configure (static_cast<uint32_t> (m_locals.size ()), m_algo);
    }
}

std::vector<double>
MpTcpSocketBase::GetCwndSegSnapshot () const
{
  return m_mgr ? m_mgr->GetCwndSegSnapshot () : std::vector<double>{};
}

std::vector<double>
MpTcpSocketBase::GetRttSecSnapshot () const
{
  return m_mgr ? m_mgr->GetRttSecSnapshot () : std::vector<double>{};
}


Ptr<TcpSocketBase>
MpTcpSocketBase::GetSubflowTcpSocket (uint32_t id) const
{
  if (id >= m_subflows.size () || !m_subflows[id])
    {
      return nullptr;
    }
  return DynamicCast<TcpSocketBase> (m_subflows[id]);
}

void
MpTcpSocketBase::SetSubflowEndpoints (const std::vector<Address> &locals,
                                      const std::vector<Address> &remotes)
{
  m_locals = locals;
  m_remotes = remotes;

  if (m_mgr)
    {
      m_mgr->Configure (static_cast<uint32_t> (m_locals.size ()), m_algo);
    }

  EnsureSubflows ();
}

bool
MpTcpSocketBase::HasSubflowsConfigured () const
{
  return (!m_locals.empty () && m_locals.size () == m_remotes.size ());
}

void
MpTcpSocketBase::EnsureSubflows ()
{
  if (!m_node)
    {
      NS_LOG_WARN ("MpTcpSocketBase has no node yet; cannot create subflows");
      return;
    }

  if (!HasSubflowsConfigured ())
    {
      return;
    }

  if (!m_subflows.empty ())
    {
      return;
    }

  const uint32_t n = static_cast<uint32_t> (m_locals.size ());
  m_subflows.resize (n);

  for (uint32_t i = 0; i < n; ++i)
    {
      Ptr<Socket> s = Socket::CreateSocket (m_node, TcpSocketFactory::GetTypeId ());
      s->SetAllowBroadcast (m_allowBroadcast);

      // Bind to the right interface (this makes Source IP per path correct)
      s->Bind (m_locals[i]);
      s->Connect (m_remotes[i]);

      Ptr<TcpSocketBase> tsb = DynamicCast<TcpSocketBase> (s);
      if (tsb && m_mgr)
        {
          Ptr<MpTcpCoupledCcOps> cc = CreateObject<MpTcpCoupledCcOps> ();
          cc->Setup (m_mgr, i);
          tsb->SetCongestionControlAlgorithm (cc);
        }
      else
        {
          NS_LOG_WARN ("Could not DynamicCast subflow to TcpSocketBase; coupled CC not attached");
        }

      m_subflows[i] = s;
    }

  m_rr = 0;
  NS_LOG_INFO ("Created " << n << " subflows on node " << m_node->GetId ()
                          << " with algo " << m_algo);
}

// ---- PURE virtuals ----
Socket::SocketErrno
MpTcpSocketBase::GetErrno () const
{
  if (!m_subflows.empty () && m_subflows[0])
    {
      return m_subflows[0]->GetErrno ();
    }
  return Socket::ERROR_NOTERROR;
}

Socket::SocketType
MpTcpSocketBase::GetSocketType () const
{
  if (!m_subflows.empty () && m_subflows[0])
    {
      return m_subflows[0]->GetSocketType ();
    }
  return Socket::NS3_SOCK_STREAM;
}

Ptr<Node>
MpTcpSocketBase::GetNode () const
{
  return m_node;
}

int MpTcpSocketBase::Bind6 () { return -1; }

bool
MpTcpSocketBase::SetAllowBroadcast (bool allowBroadcast)
{
  m_allowBroadcast = allowBroadcast;
  for (auto &s : m_subflows)
    {
      if (s)
        {
          s->SetAllowBroadcast (allowBroadcast);
        }
    }
  return true;
}

bool
MpTcpSocketBase::GetAllowBroadcast () const
{
  return m_allowBroadcast;
}

int MpTcpSocketBase::Bind () { return 0; }
int MpTcpSocketBase::Bind (const Address &) { return 0; }

int
MpTcpSocketBase::Connect (const Address &address)
{
  m_metaConnectCalled = true;
  m_metaConnectAddress = address;

  EnsureSubflows ();
  return 0;
}

int MpTcpSocketBase::Listen () { return -1; }

int
MpTcpSocketBase::Close ()
{
  for (auto &s : m_subflows)
    {
      if (s)
        {
          s->Close ();
        }
    }
  m_subflows.clear ();
  return 0;
}

int
MpTcpSocketBase::ShutdownSend ()
{
  for (auto &s : m_subflows)
    {
      if (s)
        {
          s->ShutdownSend ();
        }
    }
  return 0;
}

int
MpTcpSocketBase::ShutdownRecv ()
{
  for (auto &s : m_subflows)
    {
      if (s)
        {
          s->ShutdownRecv ();
        }
    }
  return 0;
}

// ---- Scheduler: weighted by (cwnd/rtt), fallback RR ----
int
MpTcpSocketBase::Send (Ptr<Packet> p, uint32_t flags)
{
  EnsureSubflows ();
  if (m_subflows.empty () || !m_mgr)
    {
      return -1;
    }

  const uint32_t n = m_subflows.size ();

  auto cw = m_mgr->GetCwndSegSnapshot ();
  auto rt = m_mgr->GetRttSecSnapshot ();

  // If snapshot not ready -> RR
  if (cw.size () != n || rt.size () != n)
    {
      for (uint32_t k = 0; k < n; ++k)
        {
          uint32_t i = (m_rr + k) % n;
          if (!m_subflows[i]) continue;
          if (m_subflows[i]->GetTxAvailable () >= p->GetSize ())
            {
              m_rr = (i + 1) % n;
              return m_subflows[i]->Send (p, flags);
            }
        }
      return -1;
    }

  std::vector<double> w (n, 0.0);
  for (uint32_t i = 0; i < n; ++i)
    {
      double r = std::max (1e-6, rt[i]);
      w[i] = std::max (1e-3, cw[i]) / r; // cwnd/rtt proxy
    }

  uint32_t best = n;
  double bestScore = -1.0;

  for (uint32_t k = 0; k < n; ++k)
    {
      uint32_t i = (m_rr + k) % n;
      if (!m_subflows[i]) continue;
      if (m_subflows[i]->GetTxAvailable () < p->GetSize ()) continue;

      if (w[i] > bestScore)
        {
          bestScore = w[i];
          best = i;
        }
    }

  if (best == n)
    {
      return -1;
    }

  m_rr = (best + 1) % n;
  return m_subflows[best]->Send (p, flags);
}

int
MpTcpSocketBase::SendTo (Ptr<Packet> p, uint32_t flags, const Address &)
{
  return Send (p, flags);
}

Ptr<Packet> MpTcpSocketBase::Recv (uint32_t, uint32_t) { return nullptr; }
Ptr<Packet> MpTcpSocketBase::RecvFrom (uint32_t, uint32_t, Address &) { return nullptr; }

uint32_t
MpTcpSocketBase::GetTxAvailable () const
{
  uint32_t tot = 0;
  for (auto const &s : m_subflows)
    {
      if (s) tot += s->GetTxAvailable ();
    }
  return tot;
}

uint32_t
MpTcpSocketBase::GetRxAvailable () const
{
  uint32_t tot = 0;
  for (auto const &s : m_subflows)
    {
      if (s) tot += s->GetRxAvailable ();
    }
  return tot;
}

int
MpTcpSocketBase::GetSockName (Address &address) const
{
  if (!m_subflows.empty () && m_subflows[0])
    {
      return m_subflows[0]->GetSockName (address);
    }
  return -1;
}

int
MpTcpSocketBase::GetPeerName (Address &address) const
{
  if (!m_subflows.empty () && m_subflows[0])
    {
      return m_subflows[0]->GetPeerName (address);
    }
  return -1;
}

} // namespace ns3