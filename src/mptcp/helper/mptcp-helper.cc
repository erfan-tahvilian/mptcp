#include "mptcp-helper.h"

#include "ns3/node.h"
#include "ns3/ptr.h"
#include "ns3/object.h"
#include "ns3/log.h"

#include "../model/mptcp-socket-factory.h"

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("MpTcpHelper");

void
MpTcpHelper::Install (Ptr<Node> node)
{
  if (!node)
    {
      return;
    }

  // Avoid double-install
  Ptr<MpTcpSocketFactory> existing = node->GetObject<MpTcpSocketFactory> ();
  if (existing)
    {
      return;
    }

  node->AggregateObject (CreateObject<MpTcpSocketFactory> ());
}

} // namespace ns3