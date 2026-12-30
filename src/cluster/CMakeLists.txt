# The cluster's libraries (src/cluster), added by CMakeLists.txt when TLS is on: consensus's transport
# needs OpenSSL 3. The server links `xapiand_cluster_run` (server.h) alone; tests/cluster links the rest.

# The cluster code builds against msgpack as the library ships it: its own exception seam and rapidjson flags.
get_directory_property(cluster_definitions COMPILE_DEFINITIONS)
list(FILTER cluster_definitions EXCLUDE REGEX "^(MSGPACK_EXCEPTION_HEADER|RAPIDJSON_PARSE_DEFAULT_FLAGS|COMPRESSORS_EXCEPTION_HEADER)=")
set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${cluster_definitions}")

set(CLUSTER_SRC "${CMAKE_CURRENT_SOURCE_DIR}")
# Imported targets' headers (OpenSSL's) as user includes: as -isystem they come after a compiler's
# configured -I/usr/local/include, which on Homebrew may hold another OpenSSL's headers (consensus's
# admission.h picks its calls by OPENSSL_VERSION_NUMBER).
set(CMAKE_NO_SYSTEM_FROM_IMPORTED ON)

add_library(xapiand_cluster_rpc STATIC "${CLUSTER_SRC}/rpc.cc" "${CLUSTER_SRC}/rpc_methods.cc" "${CLUSTER_SRC}/replica_calls.cc")
target_include_directories(xapiand_cluster_rpc PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(xapiand_cluster_rpc PUBLIC cxx_std_20)
target_link_libraries(xapiand_cluster_rpc PUBLIC consensus::transport msgpack::msgpack)

# Write routing: forward_write to the group's leader.
add_library(xapiand_cluster_route STATIC "${CLUSTER_SRC}/write_route.cc" "${CLUSTER_SRC}/shard_map_view.cc")
target_link_libraries(xapiand_cluster_route PUBLIC xapiand_cluster_rpc)

# Membership's admission rule, keepalive table and D8's reconcile: no transport, no msgpack.
add_library(xapiand_cluster_membership STATIC "${CLUSTER_SRC}/membership_admission.cc" "${CLUSTER_SRC}/membership_liveness.cc"
	"${CLUSTER_SRC}/reconcile.cc")
target_include_directories(xapiand_cluster_membership PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_features(xapiand_cluster_membership PUBLIC cxx_std_20)

# Membership over the transport: seeds, keepalives, the directory.
add_library(xapiand_cluster_node STATIC "${CLUSTER_SRC}/membership_node.cc")
target_link_libraries(xapiand_cluster_node PUBLIC xapiand_cluster_rpc xapiand_cluster_membership)

# The node as the server runs it: the root's records over strata::group, the loops and the transport.
add_library(xapiand_cluster_server STATIC "${CLUSTER_SRC}/membership_root.cc" "${CLUSTER_SRC}/node.cc" "${CLUSTER_SRC}/shard_map.cc"
	"${CLUSTER_SRC}/tokens.cc" "${CLUSTER_SRC}/identity.cc" "${CLUSTER_SRC}/joins.cc" "${CLUSTER_SRC}/cert_renewal.cc" "${CLUSTER_SRC}/ca_replace.cc" "${CLUSTER_SRC}/control.cc" "${CLUSTER_SRC}/departure.cc" "${CLUSTER_SRC}/groups.cc")
target_link_libraries(xapiand_cluster_server PUBLIC xapiand_cluster_node xapiand_cluster_route strata::group crc32c::crc32c)
# compressors (through strata) throws msgpack's located exceptions: one Error and THROW.
target_compile_definitions(xapiand_cluster_server PUBLIC COMPRESSORS_EXCEPTION_HEADER="msgpack_exception.h")
# Test builds read the cluster's test-only environment switches (the certificate lifetime); release builds read none.
if (BUILD_TESTS)
	target_compile_definitions(xapiand_cluster_server PRIVATE XAPIAND_CLUSTER_TEST_SWITCHES)
endif ()

# The server's one seam (server.h): no cluster, consensus or msgpack header reaches the server's sources,
# and the definitions above stay private to the cluster code.
add_library(xapiand_cluster_run STATIC "${CLUSTER_SRC}/server.cc")
target_include_directories(xapiand_cluster_run INTERFACE "${PROJECT_SOURCE_DIR}/src")
target_compile_features(xapiand_cluster_run PUBLIC cxx_std_20)
target_link_libraries(xapiand_cluster_run PRIVATE xapiand_cluster_server)
