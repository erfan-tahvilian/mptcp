# src/mptcp/CMakeLists.txt

set(mptcp_sources
  model/mptcp-socket-base.cc
  model/mptcp-socket-factory.cc
  model/mptcp-coupled-manager.cc
  model/mptcp-coupled-cc-ops.cc
  helper/mptcp-helper.cc
)

set(mptcp_headers
  model/mptcp-socket-base.h
  model/mptcp-socket-factory.h
  model/mptcp-coupled-manager.h
  model/mptcp-coupled-cc-ops.h
  helper/mptcp-helper.h
)

build_lib(
  LIBNAME mptcp
  SOURCE_FILES ${mptcp_sources}
  HEADER_FILES ${mptcp_headers}
  LIBRARIES_TO_LINK
    ${libcore}
    ${libnetwork}
    ${libinternet}
    ${libapplications}
)