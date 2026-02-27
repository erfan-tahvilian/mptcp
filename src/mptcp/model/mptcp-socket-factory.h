#pragma once

#include "ns3/socket-factory.h"
#include "ns3/type-id.h"
#include "ns3/ptr.h"

namespace ns3 {

class Node;
class Socket;

class MpTcpSocketFactory : public SocketFactory
{
public:
  static TypeId GetTypeId ();
  MpTcpSocketFactory ();
  ~MpTcpSocketFactory () override;

  Ptr<Socket> CreateSocket () override;

protected:
  void NotifyNewAggregate () override;

private:
  Ptr<Node> m_node; // owner node (set when aggregated)
};

} // namespace ns3