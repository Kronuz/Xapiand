# The cluster's unit tests (src/cluster, whose CMakeLists.txt holds the libraries) and the RPC decoders'
# fuzz target, in the top-level build under BUILD_TESTS (CMakeLists.txt adds this directory when TLS is
# on: consensus's transport needs OpenSSL 3).

# The cluster code builds against msgpack as the library ships it: its own exception seam and rapidjson flags.
get_directory_property(cluster_definitions COMPILE_DEFINITIONS)
set(server_definitions ${cluster_definitions})
list(FILTER server_definitions INCLUDE REGEX "^(MSGPACK_EXCEPTION_HEADER|RAPIDJSON_PARSE_DEFAULT_FLAGS|COMPRESSORS_EXCEPTION_HEADER)=")
list(FILTER cluster_definitions EXCLUDE REGEX "^(MSGPACK_EXCEPTION_HEADER|RAPIDJSON_PARSE_DEFAULT_FLAGS|COMPRESSORS_EXCEPTION_HEADER)=")
set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${cluster_definitions}")

set(CLUSTER_SRC "${PROJECT_SOURCE_DIR}/src/cluster")
# Imported targets' headers (OpenSSL's) as user includes: as -isystem they come after a compiler's
# configured -I/usr/local/include, which on Homebrew may hold another OpenSSL's headers (consensus's
# admission.h picks its calls by OPENSSL_VERSION_NUMBER).
set(CMAKE_NO_SYSTEM_FROM_IMPORTED ON)

foreach(t rpc rpc_methods)
	add_executable(xapiand_cluster_test_${t} test_${t}.cc)
	target_include_directories(xapiand_cluster_test_${t} PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
	target_link_libraries(xapiand_cluster_test_${t} PRIVATE xapiand_cluster_rpc)
	add_dependencies(check xapiand_cluster_test_${t})
endforeach()
foreach(c unary streams statuses handler-throws versions deadline cancel lane-faults framing)
	add_test(NAME cluster_rpc_${c} COMMAND xapiand_cluster_test_rpc ${c})
	set_tests_properties(cluster_rpc_${c} PROPERTIES TIMEOUT 120)
endforeach()
foreach(c codec malformed wire replicas)
	add_test(NAME cluster_rpc_methods_${c} COMMAND xapiand_cluster_test_rpc_methods ${c})
	set_tests_properties(cluster_rpc_methods_${c} PROPERTIES TIMEOUT 120)
endforeach()

# Write routing (src/cluster/write_route*): forward_write to the group's leader, over three hosts.
add_executable(xapiand_cluster_test_route test_route.cc)
target_include_directories(xapiand_cluster_test_route PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_route PRIVATE xapiand_cluster_server xapiand_cluster_route)
add_dependencies(check xapiand_cluster_test_route)
foreach(c fresh stale election quorum unknown down bounds gone deadline lookup_deadline found_read_deadline dead_hint record_deadline paths_deadline rf1_share attributes_deadline)
	add_test(NAME cluster_route_${c} COMMAND xapiand_cluster_test_route ${c})
	set_tests_properties(cluster_route_${c} PROPERTIES TIMEOUT 120)
endforeach()

# Membership's admission rule and keepalive table: no transport, no msgpack.
add_executable(xapiand_cluster_test_membership test_membership.cc)
target_include_directories(xapiand_cluster_test_membership PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(xapiand_cluster_test_membership PRIVATE xapiand_cluster_membership)
add_dependencies(check xapiand_cluster_test_membership)
foreach(c admission histories cold liveness duplicate hello gate retry)
	add_test(NAME cluster_membership_${c} COMMAND xapiand_cluster_test_membership ${c})
	set_tests_properties(cluster_membership_${c} PROPERTIES TIMEOUT 120)
endforeach()

# D8's reconcile (src/cluster/reconcile*): what a replica does with one answer of the root's scan.
add_executable(xapiand_cluster_test_reconcile test_reconcile.cc)
target_include_directories(xapiand_cluster_test_reconcile PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(xapiand_cluster_test_reconcile PRIVATE xapiand_cluster_membership)
add_dependencies(check xapiand_cluster_test_reconcile)
foreach(c table unknown evidence)
	add_test(NAME cluster_reconcile_${c} COMMAND xapiand_cluster_test_reconcile ${c})
	set_tests_properties(cluster_reconcile_${c} PROPERTIES TIMEOUT 120)
endforeach()

# Membership over the transport (src/cluster/membership_node*): seeds, keepalives, the directory.
add_executable(xapiand_cluster_test_node test_node.cc)
target_include_directories(xapiand_cluster_test_node PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_node PRIVATE xapiand_cluster_node)
add_dependencies(check xapiand_cluster_test_node)
foreach(c form refused retired down leader_none leaders_crossed restart_window)
	add_test(NAME cluster_node_${c} COMMAND xapiand_cluster_test_node ${c})
	set_tests_properties(cluster_node_${c} PROPERTIES TIMEOUT 120)
endforeach()

# The node as the server runs it (src/cluster/node*): multicast, forged announcements, the root, standing.
add_executable(xapiand_cluster_test_server test_cluster_node.cc)
target_include_directories(xapiand_cluster_test_server PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_server PRIVATE xapiand_cluster_server)
add_dependencies(check xapiand_cluster_test_server)
foreach(c multicast forged ports crossed root root_grow root_grow_reopened root_leave root_leave3 root_leave_early root_read_handoff root_write_handoff root_write_inflight view_lead_gain view_write_answer root_read_deadline record_read_deadline paths_deadline join_record_unread departure_voters standing reachable placement paths placed join clusters resolve socket joincap root_id first_token stored_closed stored_set state_files close_home_late close_loop_late closed_unbind)
	add_test(NAME cluster_server_${c} COMMAND xapiand_cluster_test_server ${c})
	set_tests_properties(cluster_server_${c} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
endforeach()

# Certificate renewal (src/cluster/cert_renewal*): the Renewal against a founder's node at a 12 s lifetime.
add_executable(xapiand_cluster_test_cert_renewal test_cert_renewal.cc)
target_include_directories(xapiand_cluster_test_cert_renewal PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_cert_renewal PRIVATE xapiand_cluster_server)
add_dependencies(check xapiand_cluster_test_cert_renewal)
foreach(c renew skew issued retired copy seed-rejoin not-newer reload-throws close-run close-record close-join unbind-bound unbind-bound-closed unbind-reserve)
	add_test(NAME cluster_cert_renewal_${c} COMMAND xapiand_cluster_test_cert_renewal ${c})
	set_tests_properties(cluster_cert_renewal_${c} PROPERTIES TIMEOUT 120)
endforeach()

# CA replacement's formats and saves (docs/design/ca-replace.md D2-D7): the record, the directory, ca.pem, save_joined.
add_executable(xapiand_cluster_test_ca_replace test_ca_replace.cc)
target_include_directories(xapiand_cluster_test_ca_replace PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_ca_replace PRIVATE xapiand_cluster_server)
add_dependencies(check xapiand_cluster_test_ca_replace)
foreach(c record directory keepalive bundle save sign founder rules trust renewal cut driver newca errors)
	add_test(NAME cluster_ca_replace_${c} COMMAND xapiand_cluster_test_ca_replace ${c})
	set_tests_properties(cluster_ca_replace_${c} PROPERTIES TIMEOUT 60)
endforeach()

# The root's pin and name index (docs/mechanisms/root-pin-index.md): each command's aliases, and a seeded model.
add_executable(xapiand_cluster_test_root_pin_index test_root_pin_index.cc)
target_include_directories(xapiand_cluster_test_root_pin_index PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_root_pin_index PRIVATE xapiand_cluster_server)
add_dependencies(check xapiand_cluster_test_root_pin_index)
foreach(c commands model renewals)
	add_test(NAME cluster_root_pin_index_${c} COMMAND xapiand_cluster_test_root_pin_index "${CMAKE_CURRENT_BINARY_DIR}/root_pin_index_${c}" ${c})
	set_tests_properties(cluster_root_pin_index_${c} PROPERTIES TIMEOUT 300)
endforeach()

# The root leader's admission cost (docs/perf/root-admit-rate.md): prepare_admit over N node records.
add_executable(xapiand_cluster_bench_root_admit_rate test_root_admit_rate.cc)
target_include_directories(xapiand_cluster_bench_root_admit_rate PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_bench_root_admit_rate PRIVATE xapiand_cluster_server)
add_dependencies(check xapiand_cluster_bench_root_admit_rate)
add_test(NAME cluster_root_admit_rate_smoke COMMAND xapiand_cluster_bench_root_admit_rate "${CMAKE_CURRENT_BINARY_DIR}/root_admit_rate" smoke)
set_tests_properties(cluster_root_admit_rate_smoke PROPERTIES TIMEOUT 60)

# The shard map over the root's placement records (src/cluster/shard_map*): rf, joins, drains, restarts,
# drops, and index patterns over the records (src/index_pattern.cc).
add_executable(xapiand_cluster_test_shard_map test_shard_map.cc "${PROJECT_SOURCE_DIR}/src/index_pattern.cc")
target_include_directories(xapiand_cluster_test_shard_map PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_shard_map PRIVATE xapiand_cluster_server xapiand_cluster_route)
add_dependencies(check xapiand_cluster_test_shard_map)
foreach(c place join leave restart install drop read quiesce quiesce_leading destroyed patterns attributes placed_boundary changes departure_size departure_race departure_concurrent departure_retire departure_remove
		view_schema_replace view_tombstone view_erase view_fill_race view_hit_no_post view_lead_loss view_close view_bound view_readers
		view_install view_damaged)
	add_test(NAME cluster_shard_map_${c} COMMAND xapiand_cluster_test_shard_map ${c})
	set_tests_properties(cluster_shard_map_${c} PROPERTIES TIMEOUT 120)
endforeach()

# The create's coordinator at the root's leader after a delete it did not coordinate (src/cluster/shard_map.cc, place).
add_executable(xapiand_cluster_test_parity_placement test_cluster_parity_placement.cc)
target_include_directories(xapiand_cluster_test_parity_placement PRIVATE "${PROJECT_SOURCE_DIR}/tests" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(xapiand_cluster_test_parity_placement PRIVATE xapiand_cluster_server xapiand_cluster_route)
add_dependencies(check xapiand_cluster_test_parity_placement)
add_test(NAME cluster_parity_placement COMMAND xapiand_cluster_test_parity_placement)
set_tests_properties(cluster_parity_placement PROPERTIES TIMEOUT 120)

# The server's startup running the cluster side (src/manager.cc, src/cluster/server.h), as processes.
find_package(Python3 COMPONENTS Interpreter)
if (Python3_FOUND)
	foreach(c single tokens http_port_taken three multicast_two rejoin admission leave removed saved_removed peers founder_emptied name_recovery leader_restart cold_lagging journal_layout root_layout placement routing multishard fanout restarted paused ready_term schema_record schema_deadline restore_deadline restore_twice grown_schema)
		add_test(NAME cluster_process_${c} COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_cluster_process.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(cluster_process_${c} PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77
			ENVIRONMENT "CLUSTER_TEST_SERVER=$<TARGET_FILE:xapiand_cluster_test_server>")
	endforeach()
	foreach(c join off forged)  # a token join's seeds from multicast, on loopback (test_token_join_multicast.py)
		add_test(NAME cluster_token_join_multicast_${c} COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_token_join_multicast.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(cluster_token_join_multicast_${c} PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
	endforeach()
	foreach(c exchange links crash cold closed single)  # certificate renewal as processes (test_cert_renewal.py)
		add_test(NAME cluster_cert_renewal_process_${c} COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_cert_renewal.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(cluster_cert_renewal_process_${c} PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77)
	endforeach()
	foreach(c live live-file rotate-stall blip down-during down-before late-save crash-K1 crash-K2 crash-K3 crash-K4 crash-K5 crash-K6 crash-save partition-K3 partition-K5 partition-through-settle quorum-loss-trusting cold-trusting cold-resigning stall-control slow-stream)  # CA replacement as processes (test_ca_replace.py)
		add_test(NAME cluster_ca_replace_process_${c} COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_ca_replace.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(cluster_ca_replace_process_${c} PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77)
	endforeach()
	# A stop beside a root without quorum, or at a start's Ready or admission, ends in its own work
	# (tests/test_stop_quorum.py, docs/mechanisms/stop.md).
	foreach(c frozen ready admitted)
		add_test(NAME stop_quorum_${c} COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tests/test_stop_quorum.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(stop_quorum_${c} PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
	endforeach()
	# A root leader's stop with its checkpoint's install in flight (test_root_close.py): rounds of up to 60 s.
	foreach(c held_learner in_flight)
		add_test(NAME cluster_root_close_${c} COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_root_close.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(cluster_root_close_${c} PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77
			ENVIRONMENT "CLUSTER_TEST_SERVER=$<TARGET_FILE:xapiand_cluster_test_server>")
	endforeach()
	set_tests_properties(cluster_process_placement PROPERTIES TIMEOUT 300)  # a founder down past the 10 s deadline, then back
	set_tests_properties(cluster_process_routing PROPERTIES TIMEOUT 300)  # four nodes, a leader's host stopped
	set_tests_properties(cluster_process_multishard PROPERTIES TIMEOUT 300)  # two 5-shard indexes, ~300 reads
	set_tests_properties(cluster_process_fanout PROPERTIES TIMEOUT 300)  # two 5-shard indexes, 160 writes, 54 compared answers
	set_tests_properties(cluster_process_restarted PROPERTIES TIMEOUT 300)  # a root leader holding shards killed, then back
	set_tests_properties(cluster_process_paused PROPERTIES TIMEOUT 300)  # a root leader holding shards stopped, then resumed
	set_tests_properties(cluster_process_ready_term PROPERTIES TIMEOUT 300)  # up to three leaders stopped and resumed
	set_tests_properties(cluster_process_schema_record PROPERTIES TIMEOUT 300)  # three nodes, two races of schema changes
	set_tests_properties(cluster_process_grown_schema PROPERTIES TIMEOUT 300)  # a cluster of one grows to three
	# The v0.4.0 surface on indexes whose shards live on other nodes (test_cluster_parity.py's cases).
	foreach(c views delete blob delete_down delete_refused delete_removed delete_twice delete_writers delete_leader_down)
		add_test(NAME cluster_parity_${c} COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_cluster_parity.py" $<TARGET_FILE:${PROJECT_NAME}> ${c})
		set_tests_properties(cluster_parity_${c} PROPERTIES TIMEOUT 300)
	endforeach()
endif ()

# Distributed search (src/cluster/search*): the coordinator over in-process nodes holding real strata
# shards, against one node's search. It links the server's objects as tests/test_*.cc do, with the
# server's msgpack and rapidjson definitions back on.
add_executable(xapiand_cluster_test_search test_search.cc "${PROJECT_SOURCE_DIR}/tests/test_stubs.cc"
	"${CLUSTER_SRC}/shard_map_view.cc")  # src/cluster/search.cc is the server's (XAPIAND_OBJ)
target_compile_definitions(xapiand_cluster_test_search PRIVATE ${server_definitions})
target_include_directories(xapiand_cluster_test_search PRIVATE "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(xapiand_cluster_test_search PRIVATE
	XAPIAND_PACKAGE_OBJ
	XAPIAND_OBJ
	BOOLEAN_PARSER_OBJ
	prometheus-cpp::core
	YAML_OBJ
	$<TARGET_NAME_IF_EXISTS:LUA_OBJ>
	${CMAKE_THREAD_LIBS_INIT}
	${UUID_LIBRARIES}
	${M_LIBRARIES}
	${DL_LIBRARIES}
	${ZLIB_LIBRARIES}
)
add_dependencies(check xapiand_cluster_test_search)
foreach(c equal aggregations expansions failover unanswered deadline rf1_share)
	add_test(NAME cluster_search_${c} COMMAND xapiand_cluster_test_search ${c})
	set_tests_properties(cluster_search_${c} PROPERTIES TIMEOUT 300)
endforeach()

# A search part served from a node's pool for a stale map's ask (src/cluster/search_host.cc): one node in process.
add_executable(xapiand_cluster_test_parity_parts test_cluster_parity_parts.cc "${PROJECT_SOURCE_DIR}/tests/test_stubs.cc")
target_compile_definitions(xapiand_cluster_test_parity_parts PRIVATE ${server_definitions})
target_include_directories(xapiand_cluster_test_parity_parts PRIVATE "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(xapiand_cluster_test_parity_parts PRIVATE
	XAPIAND_PACKAGE_OBJ
	XAPIAND_OBJ
	BOOLEAN_PARSER_OBJ
	prometheus-cpp::core
	YAML_OBJ
	$<TARGET_NAME_IF_EXISTS:LUA_OBJ>
	${CMAKE_THREAD_LIBS_INIT}
	${UUID_LIBRARIES}
	${M_LIBRARIES}
	${DL_LIBRARIES}
	${ZLIB_LIBRARIES}
)
add_dependencies(check xapiand_cluster_test_parity_parts)
add_test(NAME cluster_parity_parts COMMAND xapiand_cluster_test_parity_parts)
set_tests_properties(cluster_parity_parts PROPERTIES TIMEOUT 120)

# Under TSan, calls libcrypto makes into intercepted functions are not reported (B9): its lock-free
# state is invisible to TSan. Our code, OpenSSL's callbacks into it included, still reports.
foreach(t rpc rpc_methods route membership node server shard_map search parity_parts parity_placement)
	target_sources(xapiand_cluster_test_${t} PRIVATE tsan_suppressions.cc)
endforeach()

# The seed corpus: one valid envelope per decoder (fuzz_rpc_seed DIR).
add_executable(fuzz_rpc_seed fuzz_rpc_seed.cc)
target_include_directories(fuzz_rpc_seed PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(fuzz_rpc_seed PRIVATE xapiand_cluster_rpc)

# libFuzzer target, built with -DFUZZ=ON like the others: it compiles the code it fuzzes itself.
if (FUZZ)
	add_executable(fuzz_rpc_methods fuzz_rpc_methods.cc "${CLUSTER_SRC}/rpc_methods.cc" "${CLUSTER_SRC}/rpc.cc")
	target_include_directories(fuzz_rpc_methods PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}")
	target_compile_features(fuzz_rpc_methods PRIVATE cxx_std_20)
	target_link_libraries(fuzz_rpc_methods PRIVATE consensus::transport msgpack::msgpack)
	target_compile_options(fuzz_rpc_methods PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
	target_link_options(fuzz_rpc_methods PRIVATE -fsanitize=fuzzer,address,undefined)
endif ()
