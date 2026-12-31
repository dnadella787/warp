set(warp_cxx26_error "")
if (CMAKE_VERSION VERSION_LESS 3.31 OR NOT "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
    set(warp_cxx26_error "Warp requires CMake 3.31+ and a C++26 compiler. Use the GCC 16.2 development image.")
    return()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/warp_probe.cpp" "${CMAKE_CURRENT_LIST_DIR}/warp_probe.txt")
try_compile(warp_has_cxx26
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/warp_probe.cpp"
    CXX_STANDARD 26 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
    COMPILE_DEFINITIONS -freflection
    NO_CACHE
    OUTPUT_VARIABLE warp_probe_log)
if (NOT warp_has_cxx26)
    string(CONCAT warp_cxx26_error
        "Warp requires C++26 with -freflection, #embed, <meta>, member enumeration, splicing, "
        "annotations, template for and define_aggregate with annotated members. "
        "Use GCC and libstdc++ 16.2 from the development image.\n${warp_probe_log}")
endif()
unset(warp_probe_log)
