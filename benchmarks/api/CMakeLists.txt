cmake_minimum_required(VERSION 3.31)
project(api_parity LANGUAGES CXX)
find_package(warp CONFIG REQUIRED)

warp_generate_stubs(
    TARGET parity_headers
    SPEC ../../examples/codegen/users_api.yaml
    OUTPUT_DIR generated)
add_executable(dispatch dispatch.cpp)
add_dependencies(dispatch parity_headers)
target_include_directories(dispatch PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" ../../examples/codegen)
target_link_libraries(dispatch PRIVATE warp::warp_http)
