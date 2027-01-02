find_package(Boost 1.90 CONFIG QUIET COMPONENTS json OPTIONAL_COMPONENTS ${warp_boost_headers})
include(../WarpBoost.cmake)
set(warp_boost_found "${warp_boost_found}" PARENT_SCOPE)
