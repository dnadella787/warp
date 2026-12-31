include_guard(GLOBAL)

if (CMAKE_VERSION VERSION_LESS 3.31 OR NOT "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
    message(FATAL_ERROR "Warp requires CMake 3.31+ and a C++26 compiler. Use the GCC 16.2 development image.")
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
    message(FATAL_ERROR
        "Warp requires C++26 with -freflection, #embed, <meta>, member enumeration, splicing, "
        "annotations, template for and define_aggregate with annotated members. "
        "Use GCC and libstdc++ 16.2 from the development image.\n${warp_probe_log}")
endif()
unset(warp_probe_log)
