# ---- pure core + simulator (no gRPC dependency) -------------------------------------------
add_library(csched_core STATIC
  core/cluster_state.cpp
  core/placement_policy.cpp
  core/scheduler.cpp)
target_include_directories(csched_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_library(csched_common STATIC common/log.cpp)
target_include_directories(csched_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_library(csched_wal STATIC wal/wal.cpp)
target_link_libraries(csched_wal PUBLIC csched_core csched_common)

add_library(csched_sim_lib STATIC
  sim/workload.cpp
  sim/simulator.cpp
  sim/replay.cpp)
target_link_libraries(csched_sim_lib PUBLIC csched_core)

add_executable(csched_sim sim/sim_main.cpp)
target_link_libraries(csched_sim PRIVATE csched_sim_lib)

# ---- protobuf / gRPC code generation ------------------------------------------------------
find_package(PkgConfig REQUIRED)
pkg_check_modules(GRPCPP REQUIRED IMPORTED_TARGET grpc++ protobuf)
find_program(PROTOC protoc REQUIRED)
find_program(GRPC_CPP_PLUGIN grpc_cpp_plugin REQUIRED)

set(PROTO_FILE ${PROJECT_SOURCE_DIR}/proto/csched.proto)
set(PROTO_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${PROTO_GEN_DIR})
add_custom_command(
  OUTPUT ${PROTO_GEN_DIR}/csched.pb.cc ${PROTO_GEN_DIR}/csched.pb.h
         ${PROTO_GEN_DIR}/csched.grpc.pb.cc ${PROTO_GEN_DIR}/csched.grpc.pb.h
  COMMAND ${PROTOC}
          --proto_path=${PROJECT_SOURCE_DIR}/proto
          --cpp_out=${PROTO_GEN_DIR}
          --grpc_out=${PROTO_GEN_DIR}
          --plugin=protoc-gen-grpc=${GRPC_CPP_PLUGIN}
          ${PROTO_FILE}
  DEPENDS ${PROTO_FILE}
  COMMENT "Generating protobuf/gRPC code")

add_library(csched_proto STATIC
  ${PROTO_GEN_DIR}/csched.pb.cc ${PROTO_GEN_DIR}/csched.grpc.pb.cc)
target_include_directories(csched_proto PUBLIC ${PROTO_GEN_DIR})
target_link_libraries(csched_proto PUBLIC PkgConfig::GRPCPP)
# generated code triggers pedantic warnings we do not own
target_compile_options(csched_proto PRIVATE -w)

# ---- control plane, worker, CLI ----------------------------------------------------------
add_library(csched_control_lib STATIC
  control/control_plane.cpp
  control/grpc_server.cpp
  control/metrics.cpp)
target_link_libraries(csched_control_lib PUBLIC csched_core csched_common csched_wal csched_proto)

add_library(csched_worker_lib STATIC worker/worker_agent.cpp)
target_link_libraries(csched_worker_lib PUBLIC csched_core csched_common csched_proto)

add_executable(csched_control control/control_plane_main.cpp)
target_link_libraries(csched_control PRIVATE csched_control_lib)

add_executable(csched_worker worker/worker_main.cpp)
target_link_libraries(csched_worker PRIVATE csched_worker_lib)

add_executable(cschedctl cli/cschedctl.cpp)
target_link_libraries(cschedctl PRIVATE csched_proto)
target_include_directories(cschedctl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(csched_loadgen cli/loadgen.cpp)
target_link_libraries(csched_loadgen PRIVATE csched_proto csched_sim_lib)
target_include_directories(csched_loadgen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(csched_walbench cli/walbench.cpp)
target_link_libraries(csched_walbench PRIVATE csched_wal)

# ---- real-trace input ---------------------------------------------------------------------
find_package(ZLIB REQUIRED)
add_library(csched_trace STATIC
  trace/gz_lines.cpp
  trace/google_trace.cpp
  trace/replay_builder.cpp)
target_link_libraries(csched_trace PUBLIC csched_sim_lib ZLIB::ZLIB)

add_executable(trace_bench cli/trace_bench.cpp)
target_link_libraries(trace_bench PRIVATE csched_trace)
