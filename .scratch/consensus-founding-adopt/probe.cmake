# Adds founding_probe to a probe-only build of Xapiand (CMAKE_PROJECT_xapiand_INCLUDE). At the top
# directory's end it drops the definitions the cluster code builds without (src/cluster/CMakeLists.txt),
# so that build's other top-level targets are not Xapiand's.
set(FOUNDING_PROBE_SRC "${CMAKE_CURRENT_LIST_DIR}/probe.cc")
function(founding_probe_target)
	get_directory_property(definitions COMPILE_DEFINITIONS)
	list(FILTER definitions EXCLUDE REGEX "^(MSGPACK_EXCEPTION_HEADER|RAPIDJSON_PARSE_DEFAULT_FLAGS|COMPRESSORS_EXCEPTION_HEADER)=")
	set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${definitions}")
	add_executable(founding_probe "${FOUNDING_PROBE_SRC}")
	target_link_libraries(founding_probe PRIVATE xapiand_cluster_server)
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL founding_probe_target)
