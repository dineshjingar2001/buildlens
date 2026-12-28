cmake_minimum_required(VERSION 3.20)
project(buildlens VERSION 0.7.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILDLENS_BUILD_TESTS "Build unit tests" ON)

add_library(buildlens_core STATIC
    src/text_encoding.cpp
    src/ninja_log_parser.cpp
    src/time_trace_parser.cpp
    src/compiler_report_parser.cpp
    src/include_graph.cpp
    src/critical_path.cpp
    src/analyzer.cpp
    src/diff.cpp
    src/reporter.cpp
)

target_include_directories(buildlens_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if (MSVC)
    target_compile_options(buildlens_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(buildlens_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(buildlens src/main.cpp)
target_link_libraries(buildlens PRIVATE buildlens_core)

if (BUILDLENS_BUILD_TESTS)
    enable_testing()
    add_executable(buildlens_tests tests/test_main.cpp)
    target_link_libraries(buildlens_tests PRIVATE buildlens_core)
    add_test(NAME buildlens_unit_tests COMMAND buildlens_tests)
endif()

include(GNUInstallDirs)

install(TARGETS buildlens buildlens_core
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
