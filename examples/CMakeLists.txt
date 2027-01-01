if (TARGET warp_db_postgres)
    add_executable(warp_example_server)
    target_sources(warp_example_server
        PRIVATE
            server.cpp)
    target_link_libraries(warp_example_server
        PRIVATE
            warp_http
            warp_db_postgres)

    add_executable(warp_compile_time_server)
    target_sources(warp_compile_time_server
            PRIVATE
            compile_time.cpp)
    target_link_libraries(warp_compile_time_server
            PRIVATE
            warp_http
            warp_db_postgres)
endif ()

add_executable(warp_example_request)
target_sources(warp_example_request
    PRIVATE
        request.cpp)
target_link_libraries(warp_example_request
    PRIVATE
        warp_http
        Boost::headers)

add_executable(warp_custom_logger_server)
target_sources(warp_custom_logger_server
    PRIVATE
        custom_logger_server.cpp)
target_link_libraries(warp_custom_logger_server
    PRIVATE
        warp_http)

add_executable(users_validation_example codegen/users_validation_example.cpp)
target_link_libraries(users_validation_example PRIVATE warp_json)

add_executable(reflected_users_example consumer/users.cpp)
target_link_libraries(reflected_users_example PRIVATE warp_json)

add_executable(users_resource_example codegen/users_resource_example.cpp)
warp_generate_stubs(
    TARGET users_resource_example
    SPEC codegen/users_api.yaml
    OUTPUT_DIR generated
    MODEL_HEADER users_types.hpp
    RESOURCE_HEADER users_resources.hpp)
target_link_libraries(users_resource_example PRIVATE warp_http)

add_executable(orders_example codegen/orders_example.cpp)
warp_generate_stubs(
    TARGET orders_example
    SPEC codegen/orders_api.yaml
    OUTPUT_DIR generated
    MODEL_HEADER orders_types.hpp
    RESOURCE_HEADER orders_resources.hpp)
target_link_libraries(orders_example PRIVATE warp_json)

add_executable(embedded_users_example consumer/embedded_main.cpp codegen/embedded_users.cpp)
target_include_directories(embedded_users_example PRIVATE codegen)
target_link_libraries(embedded_users_example PRIVATE warp_json)

add_executable(embedded_server codegen/embedded_server.cpp codegen/embedded_users.cpp)
target_link_libraries(embedded_server PRIVATE warp_http)
