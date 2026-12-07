cmake_minimum_required(VERSION 3.20)
project(iguana VERSION 1.5.1 LANGUAGES CXX)

string(COMPARE EQUAL "${CMAKE_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}" IGUANA_IS_TOP_LEVEL)
option(IGUANA_BUILD_TESTS "Build iguana unit tests" ${IGUANA_IS_TOP_LEVEL})
option(IGUANA_BUILD_EXAMPLES "Build iguana examples" ${IGUANA_IS_TOP_LEVEL})
option(IGUANA_BUILD_BENCHMARKS "Build iguana benchmarks" OFF)
option(IGUANA_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

if(NOT TARGET refl::refl)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/refl/CMakeLists.txt")
        message(FATAL_ERROR
            "third_party/refl not found. Run 'git submodule update --init --recursive' "
            "or provide target refl::refl before adding iguana.")
    endif()
    add_subdirectory(third_party/refl EXCLUDE_FROM_ALL)
endif()

add_library(iguana INTERFACE)
add_library(iguana::iguana ALIAS iguana)

target_include_directories(iguana INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(iguana INTERFACE refl::refl)
target_compile_features(iguana INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(iguana INTERFACE /Zc:__cplusplus /utf-8 /bigobj)
endif()

function(iguana_configure_target target)
    target_link_libraries(${target} PRIVATE iguana::iguana)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(IGUANA_ENABLE_SANITIZERS)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
endfunction()

if(IGUANA_BUILD_TESTS)
    enable_testing()

    function(iguana_add_test name source)
        add_executable(${name} ${source})
        iguana_configure_target(${name})
        target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/doctest)
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    iguana_add_test(test_core tests/test_core.cpp)
    iguana_add_test(test_reflect tests/test_reflect.cpp)
    iguana_add_test(test_json tests/test_json.cpp)
    iguana_add_test(test_json5 tests/test_json5.cpp)
    iguana_add_test(test_pb tests/test_pb.cpp)
    iguana_add_test(test_pb_ext tests/test_pb_ext.cpp)
    iguana_add_test(test_yaml tests/test_yaml.cpp)
    iguana_add_test(test_toml tests/test_toml.cpp)
    iguana_add_test(test_ini tests/test_ini.cpp)
    iguana_add_test(test_msgpack tests/test_msgpack.cpp)
    iguana_add_test(test_cbor tests/test_cbor.cpp)
    iguana_add_test(test_string tests/test_string.cpp)
    iguana_add_test(test_file tests/test_file.cpp)
endif()

if(IGUANA_BUILD_EXAMPLES)
    add_executable(basic_usage examples/basic_usage.cpp)
    iguana_configure_target(basic_usage)

    add_executable(export_proto examples/export_proto.cpp)
    iguana_configure_target(export_proto)

    add_executable(pb_wkt_delimited examples/pb_wkt_delimited.cpp)
    iguana_configure_target(pb_wkt_delimited)
endif()

if(IGUANA_BUILD_BENCHMARKS)
    add_executable(bench_all benchmarks/bench_all.cpp)
    iguana_configure_target(bench_all)
endif()
