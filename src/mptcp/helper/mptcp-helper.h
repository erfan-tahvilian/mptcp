#pragma once

#include "ns3/object.h"
#include "ns3/ptr.h"

namespace ns3 {

class Node;

class MpTcpHelper
{
public:
  // Aggregate MpTcpSocketFactory on a node (needed for Socket::CreateSocket with MpTcp type)
  static void Install (Ptr<Node> node);
};

} // namespace ns3