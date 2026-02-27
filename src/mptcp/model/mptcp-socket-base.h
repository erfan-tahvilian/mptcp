#pragma once

#include "ns3/socket.h"
#include "ns3/ptr.h"
#include "ns3/type-id.h"

#include <vector>
#include <string>

namespace ns3 {

class Node;
class MpTcpCoupledManager;
class TcpSocketBase;

class MpTcpSocketBase : public Socket
{
public:
  static TypeId GetTypeId ();

  MpTcpSocketBase ();
  ~MpTcpSocketBase () override;

  void SetNodePtr (Ptr<Node> node);
  void SetAlgo (std::string algo);

  // expose snapshots (for reporting)
  std::vector<double> GetCwndSegSnapshot () const;
  std::vector<double> GetRttSecSnapshot () const;

  SocketErrno GetErrno () const override;
  SocketType GetSocketType () const override;
  Ptr<Node> GetNode () const override;

  int Bind6 () override;

  bool SetAllowBroadcast (bool allowBroadcast) override;
  bool GetAllowBroadcast () const override;

  int Bind () override;
  int Bind (const Address &address) override;
  int Connect (const Address &address) override;
  int Listen () override;
  int Close () override;
  int ShutdownSend () override;
  int ShutdownRecv () override;

  int Send (Ptr<Packet> p, uint32_t flags) override;
  int SendTo (Ptr<Packet> p, uint32_t flags, const Address &toAddress) override;

  Ptr<Packet> Recv (uint32_t maxSize, uint32_t flags) override;
  Ptr<Packet> RecvFrom (uint32_t maxSize, uint32_t flags, Address &fromAddress) override;

  uint32_t GetTxAvailable () const override;
  uint32_t GetRxAvailable () const override;
  int GetSockName (Address &address) const override;
  int GetPeerName (Address &address) const override;

  void SetSubflowEndpoints (const std::vector<Address> &locals,
                            const std::vector<Address> &remotes);

  // accessors for tracing / inspection
  uint32_t GetNumSubflows () const { return static_cast<uint32_t> (m_subflows.size ()); }
  Ptr<TcpSocketBase> GetSubflowTcpSocket (uint32_t id) const;

private:
  void EnsureSubflows ();
  bool HasSubflowsConfigured () const;

  Ptr<Node> m_node;

  std::vector<Ptr<Socket>> m_subflows;
  std::vector<Address> m_locals;
  std::vector<Address> m_remotes;

  uint32_t m_rr{0};
  bool m_allowBroadcast{false};

  std::string m_algo{"LIA"};
  Ptr<MpTcpCoupledManager> m_mgr;

  bool m_metaConnectCalled{false};
  Address m_metaConnectAddress;
};

} // namespace ns3