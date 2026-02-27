#pragma once

#include "ns3/tcp-congestion-ops.h"
#include "ns3/ptr.h"
#include "ns3/object.h"

namespace ns3 {

class MpTcpCoupledManager;

class MpTcpCoupledCcOps : public TcpCongestionOps
{
public:
  static TypeId GetTypeId ();

  MpTcpCoupledCcOps ();
  MpTcpCoupledCcOps (const MpTcpCoupledCcOps &other);
  ~MpTcpCoupledCcOps () override;

  void Setup (Ptr<MpTcpCoupledManager> mgr, uint32_t subflowId);

  std::string GetName () const override;
  Ptr<TcpCongestionOps> Fork () override;

  void PktsAcked (Ptr<TcpSocketState> tcb, uint32_t segmentsAcked,
                  const Time &rtt) override;

  void IncreaseWindow (Ptr<TcpSocketState> tcb, uint32_t segmentsAcked) override;

  uint32_t GetSsThresh (Ptr<const TcpSocketState> tcb,
                        uint32_t bytesInFlight) override;

private:
  Ptr<MpTcpCoupledManager> m_mgr;
  uint32_t m_id{0};

  // accumulate fractional cwnd increments (bytes) to avoid rounding bias
  double m_cwndFracBytes{0.0};

  // BALIA paper setting: ssthresh = 1 MSS (disable slow start)
  bool m_baliaInitDone{false};
};

} // namespace ns3