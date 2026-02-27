#include "mptcp-coupled-cc-ops.h"
#include "mptcp-coupled-manager.h"

#include "ns3/log.h"
#include "ns3/tcp-socket-state.h"

#include <algorithm>
#include <cmath>

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("MpTcpCoupledCcOps");
NS_OBJECT_ENSURE_REGISTERED (MpTcpCoupledCcOps);

TypeId
MpTcpCoupledCcOps::GetTypeId ()
{
  static TypeId tid =
    TypeId ("ns3::MpTcpCoupledCcOps")
      .SetParent<TcpCongestionOps> ()
      .SetGroupName ("Internet")
      .AddConstructor<MpTcpCoupledCcOps> ();
  return tid;
}

MpTcpCoupledCcOps::MpTcpCoupledCcOps () = default;

MpTcpCoupledCcOps::MpTcpCoupledCcOps (const MpTcpCoupledCcOps &other)
  : TcpCongestionOps (other),
    m_mgr (other.m_mgr),
    m_id (other.m_id),
    m_cwndFracBytes (other.m_cwndFracBytes),
    m_baliaInitDone (other.m_baliaInitDone)
{
}

MpTcpCoupledCcOps::~MpTcpCoupledCcOps () = default;

void
MpTcpCoupledCcOps::Setup (Ptr<MpTcpCoupledManager> mgr, uint32_t subflowId)
{
  m_mgr = mgr;
  m_id = subflowId;
  m_cwndFracBytes = 0.0;
  m_baliaInitDone = false;
}

std::string
MpTcpCoupledCcOps::GetName () const
{
  return "MpTcpCoupledCcOps";
}

Ptr<TcpCongestionOps>
MpTcpCoupledCcOps::Fork ()
{
  return CreateObject<MpTcpCoupledCcOps> (*this);
}

void
MpTcpCoupledCcOps::PktsAcked (Ptr<TcpSocketState> tcb, uint32_t segmentsAcked, const Time &rtt)
{
  (void)rtt;
  if (!m_mgr || !tcb) { return; }
  m_mgr->OnAck (m_id, *tcb, segmentsAcked);
}

void
MpTcpCoupledCcOps::IncreaseWindow (Ptr<TcpSocketState> tcb, uint32_t segmentsAcked)
{
  if (!tcb || segmentsAcked == 0) { return; }

  // Paper note for BALIA: set ssthresh to 1 MSS (effectively disable slow start)
  if (m_mgr && !m_baliaInitDone && m_mgr->GetAlgo () == "BALIA")
    {
      tcb->m_ssThresh = tcb->m_segmentSize;
      m_baliaInitDone = true;
    }

  // Slow start (paper assumes Reno-like SS)
  if (tcb->m_cWnd < tcb->m_ssThresh)
    {
      tcb->m_cWnd += tcb->m_segmentSize * segmentsAcked;
      return;
    }

  if (!m_mgr)
    {
      // Reno fallback
      for (uint32_t k = 0; k < segmentsAcked; ++k)
        {
          uint32_t adder =
            (tcb->m_segmentSize * tcb->m_segmentSize) / std::max (1u, tcb->m_cWnd.Get ());
          tcb->m_cWnd += adder;
        }
      return;
    }

  m_mgr->UpdateSnapshot (m_id, *tcb);

  double deltaSeg = m_mgr->ComputeDeltaPerAck (m_id, *tcb);
  if (!std::isfinite (deltaSeg)) { return; }

  const std::string algo = m_mgr->GetAlgo ();

  // Paper: OLIA may yield negative delta; LIA/BALIA should not.
  if (algo != "OLIA" && deltaSeg < 0.0)
    {
      deltaSeg = 0.0;
    }

  // bytes increment (can be fractional)
  double incBytesD =
    (deltaSeg * static_cast<double> (segmentsAcked) * static_cast<double> (tcb->m_segmentSize))
    + m_cwndFracBytes;

  // apply integer part, keep fractional residue
  int64_t incBytesI = static_cast<int64_t> (std::floor (incBytesD));
  m_cwndFracBytes = incBytesD - static_cast<double> (incBytesI);

  if (incBytesI != 0)
    {
      int64_t newCwnd = static_cast<int64_t> (tcb->m_cWnd.Get ()) + incBytesI;

      // keep cwnd >= 1 MSS always
      int64_t minCwnd = static_cast<int64_t> (tcb->m_segmentSize);
      if (newCwnd < minCwnd) { newCwnd = minCwnd; }

      tcb->m_cWnd = static_cast<uint32_t> (newCwnd);
    }
}

uint32_t
MpTcpCoupledCcOps::GetSsThresh (Ptr<const TcpSocketState> tcb, uint32_t bytesInFlight)
{
  (void)bytesInFlight;
  if (!tcb) { return 2 * 1024; }

  if (m_mgr)
    {
      m_mgr->OnLoss (m_id, *tcb);
    }

  uint32_t mss = tcb->m_segmentSize;
  uint32_t cwndBytes = tcb->m_cWnd.Get ();

  // Reno loss (paper for LIA/OLIA): cwnd/2, floor 2 MSS
  uint32_t thrReno = std::max (2u * mss, cwndBytes / 2u);

  if (!m_mgr)
    {
      return thrReno;
    }

  const std::string algo = m_mgr->GetAlgo ();

  if (algo == "BALIA")
    {
      // Eq(7): cw_i = (cw_i/2) * min(alpha_i, 1.5)
      double alpha_i = m_mgr->AlphaBalia (m_id);
      if (!std::isfinite (alpha_i)) { alpha_i = 1.0; }
      double factor = std::min (alpha_i, 1.5);
      double newCwnd = (static_cast<double> (cwndBytes) / 2.0) * factor;

      // paper text mentions ssthresh ~ 1 MSS; return at least 1 MSS
      uint32_t thr = static_cast<uint32_t> (std::max (newCwnd, static_cast<double> (mss)));
      return thr;
    }

  return thrReno;
}

} // namespace ns3