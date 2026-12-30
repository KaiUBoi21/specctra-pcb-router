cmake_minimum_required(VERSION 3.20)
project(specctra_pcb_router LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(router STATIC src/geometry.cpp src/sexpr.cpp src/dsn.cpp src/router.cpp src/check.cpp src/output.cpp)
target_include_directories(router PUBLIC include)
target_compile_options(router PRIVATE -Wall -Wextra -Wpedantic)

add_executable(dsnroute src/main.cpp)
target_link_libraries(dsnroute PRIVATE router)

include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(googletest)
enable_testing()
add_executable(router_tests tests/test_parse.cpp tests/test_geometry.cpp tests/test_router.cpp)
target_link_libraries(router_tests PRIVATE router GTest::gtest_main)
include(GoogleTest)
gtest_discover_tests(router_tests)
