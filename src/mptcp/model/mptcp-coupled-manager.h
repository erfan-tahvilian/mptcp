#pragma once

#include "ns3/object.h"
#include "ns3/tcp-socket-state.h"

#include <string>
#include <vector>

namespace ns3 {

/**
 * Coupled congestion-control manager for MPTCP subflows.
 *
 * Keeps per-subflow snapshots (cwnd, RTT) and provides per-ACK delta computations
 * for coupled algorithms (LIA / OLIA / BALIA).
 *
 * RTT policy:
 *  - raw:   uses TCP measured m_lastRtt
 *  - fixed: uses BaseRtt for all subflows
 *  - min:   tracks minimum measured RTT over windows of length RttUpdatePeriod,
 *           then clamps: max(BaseRtt, minRtt * RttClampFactor)
 *
 * The policy is configured via ns-3 Attributes:
 *  - RttMode, BaseRtt, RttUpdatePeriod, RttClampFactor
 */
class MpTcpCoupledManager : public Object
{
public:
  static TypeId GetTypeId ();

  MpTcpCoupledManager ();
  ~MpTcpCoupledManager () override;

  void Configure (uint32_t numSubflows, std::string algo);

  // Optional external RTT override per subflow (seconds)
  void SetExternalRttSec (uint32_t i, double rttSec);
  void ClearExternalRttSec ();

  void UpdateSnapshot (uint32_t i, const TcpSocketState &tcb);
  void OnAck (uint32_t i, const TcpSocketState &tcb, uint32_t segmentsAcked);
  void OnLoss (uint32_t i, const TcpSocketState &tcb);

  double ComputeDeltaPerAck (uint32_t i, const TcpSocketState &tcb) const;
  double AlphaBalia (uint32_t i) const;

  std::string GetAlgo () const { return m_algo; }

  const std::vector<double>& GetCwndSegSnapshot () const { return m_cwndSeg; }
  const std::vector<double>& GetRttSecSnapshot () const { return m_rttSec; }

private:
  uint32_t m_n{0};
  std::string m_algo{"LIA"};

  std::vector<double> m_cwndSeg;   // per-subflow cwnd in segments
  std::vector<double> m_rttSec;    // per-subflow RTT in seconds (policy-applied)

  // External RTT override
  std::vector<double> m_extRttSec;
  std::vector<uint8_t> m_extRttValid;

  // ---- RTT policy attributes ----
  std::string m_rttMode{"raw"};
  double m_baseRtt{0.012};
  double m_rttUpdatePeriod{0.2};
  double m_rttClampFactor{1.0};

  // min-RTT policy state
  std::vector<double> m_minRttSec;
  std::vector<double> m_lastMinReset;
};

} // namespace ns3
