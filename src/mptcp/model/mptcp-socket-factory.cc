#include "mptcp-socket-factory.h"
#include "mptcp-socket-base.h"

#include "ns3/log.h"
#include "ns3/node.h"
#include "ns3/object.h"

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("MpTcpSocketFactory");
NS_OBJECT_ENSURE_REGISTERED (MpTcpSocketFactory);

TypeId
MpTcpSocketFactory::GetTypeId ()
{
  static TypeId tid =
    TypeId ("ns3::MpTcpSocketFactory")
      .SetParent<SocketFactory> ()
      .SetGroupName ("Internet")
      .AddConstructor<MpTcpSocketFactory> ();
  return tid;
}

MpTcpSocketFactory::MpTcpSocketFactory () = default;
MpTcpSocketFactory::~MpTcpSocketFactory () = default;

void
MpTcpSocketFactory::NotifyNewAggregate ()
{
  if (!m_node)
    {
      m_node = GetObject<Node> ();
      if (m_node)
        {
          NS_LOG_INFO ("MpTcpSocketFactory aggregated on node " << m_node->GetId ());
        }
    }
  SocketFactory::NotifyNewAggregate ();
}

Ptr<Socket>
MpTcpSocketFactory::CreateSocket ()
{
  NS_LOG_DEBUG ("CreateSocket()");

  Ptr<MpTcpSocketBase> s = CreateObject<MpTcpSocketBase> ();

  // IMPORTANT: inject node into the meta-socket (like TcpSocketFactoryImpl does)
  s->SetNodePtr (m_node);

  return s;
}

} // namespace ns3