function(csched_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE csched_sim_lib GTest::gtest_main)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 120)
endfunction()

csched_test(core_tests cluster_state_test.cpp policies_test.cpp scheduler_test.cpp)
csched_test(sim_tests simulator_test.cpp)
csched_test(wal_tests wal_test.cpp)
target_link_libraries(wal_tests PRIVATE csched_wal)

# Integration tests: real gRPC, real subprocesses.
function(csched_integration_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE csched_sim_lib csched_control_lib csched_worker_lib
                                        GTest::gtest_main)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  # Cluster tests are timing-sensitive (heartbeat deadlines): never run two at once, so they do
  # not starve each other's heartbeats. Unit tests still run in parallel.
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST DISCOVERY_TIMEOUT 60
                       PROPERTIES TIMEOUT 180 RESOURCE_LOCK csched_cluster)
endfunction()

csched_integration_test(integration_tests integration_test.cpp)
csched_integration_test(failure_tests failure_test.cpp)
csched_integration_test(restart_tests restart_test.cpp)
csched_integration_test(metrics_tests metrics_test.cpp)
csched_integration_test(control_plane_tests control_plane_test.cpp)
csched_integration_test(reconnect_tests reconnect_test.cpp)

# Trace input and replay engine. The real-trace test reads data/ if present and skips otherwise.
csched_test(trace_tests trace_test.cpp replay_test.cpp)
target_link_libraries(trace_tests PRIVATE csched_trace)
target_compile_definitions(trace_tests PRIVATE CSCHED_TRACE_DIR="${PROJECT_SOURCE_DIR}/data")
