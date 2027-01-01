# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Jori Hinderfeld

cmake_minimum_required(VERSION 3.25)

# The header holds the version.
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/include/jxsv/jxsv.h JXSV_VERSION_LINES
     REGEX "^#define JXSV_VERSION_(MAJOR|MINOR|PATCH) ")
foreach(part MAJOR MINOR PATCH)
    string(REGEX REPLACE ".*#define JXSV_VERSION_${part} ([0-9]+).*" "\\1" JXSV_VERSION_${part}
                         "${JXSV_VERSION_LINES}")
endforeach()

project(libjxsv VERSION ${JXSV_VERSION_MAJOR}.${JXSV_VERSION_MINOR}.${JXSV_VERSION_PATCH}
        LANGUAGES C)

include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

option(JXSV_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(JXSV_BUILD_FUZZERS "Build the libFuzzer targets, which need clang" OFF)
option(JXSV_BUILD_EXAMPLES "Build the examples" ${PROJECT_IS_TOP_LEVEL})
option(JXSV_BUILD_TESTS "Build libjxsv tests" ${PROJECT_IS_TOP_LEVEL})
option(JXSV_BUILD_RTP_INTEGRATION "Build the librtp integration test and sender" OFF)

set(JXSV_RTP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../librtp" CACHE PATH
    "Path to the librtp source tree")
set(JXSV_RTP_PICTURE_SEGMENT
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/svt/main422-320x180-picture-segment.bin")

# Not passed on to consumers: the public header only needs C99.
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(JXSV_SOURCES src/payload_header.c src/picture_segment.c src/stream.c src/packetizer.c
                 src/depacketizer.c src/media_parameters.c)

add_library(jxsv ${JXSV_SOURCES})
add_library(jxsv::jxsv ALIAS jxsv)
target_include_directories(
    jxsv PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(jxsv PUBLIC JXSV_SHARED PRIVATE JXSV_BUILDING_LIBRARY)
endif()
set_target_properties(
    jxsv
    PROPERTIES C_VISIBILITY_PRESET hidden
               VERSION ${PROJECT_VERSION}
               # Any 0.x release may break the ABI, so before 1.0 the minor version is part of it.
               SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})

# Warnings are errors only in this project's own build, so a newer compiler cannot break a
# consumer that adds libjxsv as a subdirectory.
function(jxsv_project_options target)
    if(MSVC)
        # C4204 and C4221 report initializers that C99 allows, and C4996 standard functions such as
        # fopen.
        target_compile_options(${target} PRIVATE /W4 /wd4204 /wd4221 /wd4996
                               $<$<BOOL:${PROJECT_IS_TOP_LEVEL}>:/WX>)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion
                               -Wsign-conversion -Wshadow -Wundef
                               $<$<BOOL:${PROJECT_IS_TOP_LEVEL}>:-Werror>)
    endif()

    # By default, UndefinedBehaviorSanitizer only prints what it finds, and the test passes.
    if(JXSV_ENABLE_SANITIZERS)
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined
                               -fno-sanitize-recover=all -fno-omit-frame-pointer)
        target_link_options(${target} PUBLIC -fsanitize=address,undefined)
    endif()
endfunction()

jxsv_project_options(jxsv)

if(JXSV_BUILD_TESTS)
    enable_testing()
    enable_language(CXX)

    set(JXSV_VECTORS ${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors)
    function(jxsv_add_test name)
        string(REPLACE "-" "_" source ${name})
        add_executable(jxsv_${source}_test tests/test_${source}.c)
        target_compile_definitions(jxsv_${source}_test PRIVATE ${ARGN})
        target_link_libraries(jxsv_${source}_test PRIVATE jxsv::jxsv)
        jxsv_project_options(jxsv_${source}_test)
        add_test(NAME ${name} COMMAND jxsv_${source}_test)
    endfunction()
    jxsv_add_test(payload-header
                  JXSV_PAYLOAD_HEADER_VECTORS="${JXSV_VECTORS}/rfc9134-payload-header.csv")
    jxsv_add_test(picture-segment
                  JXSV_PICTURE_SEGMENT_VECTORS="${JXSV_VECTORS}/iso21122-3-picture-segment.csv"
                  JXSV_ENCODER_CODESTREAMS="${JXSV_VECTORS}/svt")
    jxsv_add_test(packetizer)
    jxsv_add_test(depacketizer)
    jxsv_add_test(media-parameters)
    jxsv_add_test(rfc9134-wire-vectors JXSV_RTP_PICTURE_SEGMENT="${JXSV_RTP_PICTURE_SEGMENT}")

    add_executable(jxsv_compile_cpp tests/compile_cpp.cpp)
    target_link_libraries(jxsv_compile_cpp PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_compile_cpp)
    set_target_properties(jxsv_compile_cpp PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON
                                                      CXX_EXTENSIONS OFF)
    add_test(NAME public-header-cpp COMMAND jxsv_compile_cpp)

    if(NOT JXSV_ENABLE_SANITIZERS)
        add_test(
            NAME downstream-packages
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DBINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -DINSTALL_BINDIR=${CMAKE_INSTALL_BINDIR}
                -DINSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}
                -DC_COMPILER=${CMAKE_C_COMPILER}
                -DCONFIG=$<CONFIG>
                -DVERSION=${PROJECT_VERSION}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_downstream.cmake)
    endif()

    # Every seed and past finding, without libFuzzer.
    add_executable(jxsv_fuzz_regressions_test tests/test_fuzz_regressions.c fuzz/fuzz_common.c)
    target_link_libraries(jxsv_fuzz_regressions_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_fuzz_regressions_test)
    foreach(target payload-header picture-segment packetizer depacketizer media-parameters)
        file(GLOB inputs CONFIGURE_DEPENDS
             ${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/corpus/${target}/*)
        add_test(NAME fuzz-regressions-${target}
                 COMMAND jxsv_fuzz_regressions_test ${target} ${inputs})
    endforeach()

    add_test(
        NAME requirements-ledgers
        COMMAND ${CMAKE_COMMAND} -DJXSV_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_requirements.cmake)

    if(JXSV_BUILD_EXAMPLES)
        add_test(NAME roundtrip-example COMMAND jxsv_roundtrip_example)
    endif()
endif()

if(JXSV_BUILD_EXAMPLES)
    add_executable(jxsv_roundtrip_example examples/roundtrip.c)
    target_link_libraries(jxsv_roundtrip_example PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_roundtrip_example)
endif()

if(JXSV_BUILD_RTP_INTEGRATION)
    if(NOT EXISTS "${JXSV_RTP_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "JXSV_RTP_SOURCE_DIR does not contain CMakeLists.txt")
    endif()

    add_subdirectory("${JXSV_RTP_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/librtp"
                     EXCLUDE_FROM_ALL)

    add_executable(jxsv_rtp_integration tests/test_rtp_integration.c)
    target_link_libraries(jxsv_rtp_integration PRIVATE jxsv::jxsv rtp::rtp)
    jxsv_project_options(jxsv_rtp_integration)
    if(JXSV_BUILD_TESTS)
        add_test(NAME rtp-integration COMMAND jxsv_rtp_integration "${JXSV_RTP_PICTURE_SEGMENT}")
    endif()

    if(UNIX)
        add_executable(jxsv_rtp_sender examples/rtp_sender.c)
        target_link_libraries(jxsv_rtp_sender PRIVATE jxsv::jxsv rtp::rtp)
        jxsv_project_options(jxsv_rtp_sender)
        if(JXSV_BUILD_TESTS)
            add_test(NAME rtp-sender-one-frame
                     COMMAND jxsv_rtp_sender "${JXSV_RTP_PICTURE_SEGMENT}" 127.0.0.1 5004 1)
        endif()
    endif()
endif()

if(JXSV_BUILD_FUZZERS)
    # The library needs coverage too. Without libFuzzer, which Apple's clang lacks, linking fails.
    target_compile_options(jxsv PRIVATE -fsanitize=fuzzer-no-link)
    foreach(name payload_header picture_segment packetizer depacketizer media_parameters)
        add_executable(jxsv_fuzz_${name} fuzz/fuzz_${name}.c fuzz/fuzz_common.c)
        target_link_libraries(jxsv_fuzz_${name} PRIVATE jxsv::jxsv)
        jxsv_project_options(jxsv_fuzz_${name})
        target_compile_options(jxsv_fuzz_${name} PRIVATE -fsanitize=fuzzer)
        target_link_options(jxsv_fuzz_${name} PRIVATE -fsanitize=fuzzer)
    endforeach()
endif()

# Developer targets exist only in this project's own build, where their names cannot collide with a
# consumer's.
if(PROJECT_IS_TOP_LEVEL)
    file(GLOB_RECURSE JXSV_FORMAT_FILES
        RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
        CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h
        ${CMAKE_CURRENT_SOURCE_DIR}/src/*.[ch]
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.[ch]
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/fuzz/*.[ch]
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/*.c)

    # Homebrew LLVM, on Apple silicon and on Intel.
    set(JXSV_LLVM_HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin)

    find_program(
        JXSV_CLANG_FORMAT
        NAMES clang-format
        HINTS ${JXSV_LLVM_HINTS})
    if(JXSV_CLANG_FORMAT)
        add_custom_target(
            format
            COMMAND ${JXSV_CLANG_FORMAT} -i ${JXSV_FORMAT_FILES}
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            COMMENT "Formatting project source")
        add_custom_target(
            format-check
            COMMAND ${JXSV_CLANG_FORMAT} --dry-run --Werror ${JXSV_FORMAT_FILES}
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            COMMENT "Checking project source formatting")
    endif()

    find_program(
        JXSV_CLANG_TIDY
        NAMES clang-tidy
        HINTS ${JXSV_LLVM_HINTS})
    if(JXSV_CLANG_TIDY)
        set(JXSV_CLANG_TIDY_PLATFORM_ARGS "")
        if(APPLE)
            execute_process(
                COMMAND xcrun --show-sdk-path
                OUTPUT_VARIABLE JXSV_APPLE_SDK
                OUTPUT_STRIP_TRAILING_WHITESPACE)
            list(APPEND JXSV_CLANG_TIDY_PLATFORM_ARGS --extra-arg=-isysroot
                 --extra-arg=${JXSV_APPLE_SDK})
        endif()
        add_custom_target(
            static-analysis
            COMMAND ${JXSV_CLANG_TIDY} -p ${CMAKE_BINARY_DIR} ${JXSV_CLANG_TIDY_PLATFORM_ARGS}
                    ${JXSV_SOURCES}
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            COMMENT "Running clang-tidy on project source")
    endif()
endif()

install(TARGETS jxsv EXPORT jxsvTargets)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT jxsvTargets
    FILE jxsvConfig.cmake
    NAMESPACE jxsv::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/jxsv)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/jxsvConfigVersion.cmake
    COMPATIBILITY SameMinorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/jxsvConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/jxsv)

set(JXSV_PKG_CONFIG_CFLAGS "")
if(BUILD_SHARED_LIBS)
    set(JXSV_PKG_CONFIG_CFLAGS "-DJXSV_SHARED")
endif()
configure_file(cmake/jxsv.pc.in ${CMAKE_CURRENT_BINARY_DIR}/jxsv.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/jxsv.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
