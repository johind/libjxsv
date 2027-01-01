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
option(JXSV_BUILD_EXAMPLES "Build framework-neutral public API examples" ${PROJECT_IS_TOP_LEVEL})
option(JXSV_BUILD_TESTS "Build libjxsv tests" ${PROJECT_IS_TOP_LEVEL})
option(JXSV_BUILD_RTP_INTEGRATION "Build the librtp integration test and sender" OFF)

set(JXSV_RTP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../librtp" CACHE PATH
    "Path to the librtp source tree")
set(JXSV_RTP_PICTURE_SEGMENT
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/svt/main422-320x180-picture-segment.bin")

set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(JXSV_SOURCES src/payload_header.c src/picture_segment.c src/stream.c src/packetizer.c
                 src/depacketizer.c src/media_parameters.c)
set(JXSV_PUBLIC_HEADERS include/jxsv/jxsv.h)

add_library(jxsv ${JXSV_SOURCES})
add_library(jxsv::jxsv ALIAS jxsv)
target_include_directories(
    jxsv PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_definitions(jxsv PRIVATE JXSV_BUILDING_LIBRARY)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(jxsv PUBLIC JXSV_SHARED)
endif()
set_target_properties(
    jxsv
    PROPERTIES C_VISIBILITY_PRESET hidden
               VISIBILITY_INLINES_HIDDEN YES
               VERSION ${PROJECT_VERSION}
               # Any 0.x release may break the ABI, so before 1.0 the minor version is part of it.
               SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})

# Warnings are errors only in this project's own build, so a newer compiler cannot break a
# consumer that adds libjxsv as a subdirectory.
function(jxsv_project_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${PROJECT_IS_TOP_LEVEL}>:/WX>
                                                 $<$<COMPILE_LANGUAGE:CXX>:/permissive->)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion
                               -Wsign-conversion -Wshadow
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

    add_executable(jxsv_payload_header_test tests/test_payload_header.c)
    target_compile_definitions(
        jxsv_payload_header_test
        PRIVATE JXSV_PAYLOAD_HEADER_VECTORS="${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/rfc9134-payload-header.csv")
    target_link_libraries(jxsv_payload_header_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_payload_header_test)
    add_test(NAME payload-header COMMAND jxsv_payload_header_test)

    add_executable(jxsv_packetizer_test tests/test_packetizer.c)
    target_link_libraries(jxsv_packetizer_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_packetizer_test)
    add_test(NAME packetizer COMMAND jxsv_packetizer_test)

    add_executable(jxsv_picture_segment_test tests/test_picture_segment.c)
    target_compile_definitions(
        jxsv_picture_segment_test
        PRIVATE JXSV_PICTURE_SEGMENT_VECTORS="${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/iso21122-3-picture-segment.csv"
                JXSV_ENCODER_CODESTREAMS="${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/svt")
    target_link_libraries(jxsv_picture_segment_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_picture_segment_test)
    add_test(NAME picture-segment COMMAND jxsv_picture_segment_test)

    add_executable(jxsv_depacketizer_test tests/test_depacketizer.c)
    target_link_libraries(jxsv_depacketizer_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_depacketizer_test)
    add_test(NAME depacketizer COMMAND jxsv_depacketizer_test)

    add_executable(jxsv_media_parameters_test tests/test_media_parameters.c)
    target_link_libraries(jxsv_media_parameters_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_media_parameters_test)
    add_test(NAME media-parameters COMMAND jxsv_media_parameters_test)

    add_executable(jxsv_rfc9134_wire_vectors_test tests/test_rfc9134_wire_vectors.c)
    target_compile_definitions(jxsv_rfc9134_wire_vectors_test
                               PRIVATE JXSV_RTP_PICTURE_SEGMENT="${JXSV_RTP_PICTURE_SEGMENT}")
    target_link_libraries(jxsv_rfc9134_wire_vectors_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_rfc9134_wire_vectors_test)
    add_test(NAME rfc9134-wire-vectors COMMAND jxsv_rfc9134_wire_vectors_test)

    add_executable(jxsv_c_header_check tests/compile_c.c)
    target_link_libraries(jxsv_c_header_check PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_c_header_check)
    add_test(NAME public-header-c17 COMMAND jxsv_c_header_check)

    add_executable(jxsv_cpp_header_check tests/compile_cpp.cpp)
    target_compile_features(jxsv_cpp_header_check PRIVATE cxx_std_11)
    target_link_libraries(jxsv_cpp_header_check PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_cpp_header_check)
    add_test(NAME public-header-cpp COMMAND jxsv_cpp_header_check)

    if(NOT JXSV_ENABLE_SANITIZERS)
        add_test(
            NAME downstream-packages
            COMMAND
                ${CMAKE_COMMAND} -DJXSV_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                -DJXSV_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -DJXSV_C_COMPILER=${CMAKE_C_COMPILER}
                -DJXSV_C_COMPILER_ID=${CMAKE_C_COMPILER_ID}
                -DJXSV_INSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}
                -DJXSV_INSTALL_BINDIR=${CMAKE_INSTALL_BINDIR}
                -DJXSV_EXECUTABLE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX}
                -DJXSV_RUNTIME_DIR=$<TARGET_FILE_DIR:jxsv>
                -DJXSV_CONFIG=$<CONFIG>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_downstream.cmake)
    endif()

    add_executable(jxsv_fuzz_regressions_test tests/test_fuzz_regressions.c fuzz/fuzz_common.c)
    target_compile_definitions(
        jxsv_fuzz_regressions_test
        PRIVATE JXSV_FUZZ_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/corpus")
    target_link_libraries(jxsv_fuzz_regressions_test PRIVATE jxsv::jxsv)
    jxsv_project_options(jxsv_fuzz_regressions_test)
    add_test(NAME fuzz-regressions COMMAND jxsv_fuzz_regressions_test)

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

    set(_jxsv_saved_build_testing "${BUILD_TESTING}")
    set(BUILD_TESTING OFF)
    add_subdirectory("${JXSV_RTP_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/librtp"
                     EXCLUDE_FROM_ALL)
    set(BUILD_TESTING "${_jxsv_saved_build_testing}")
    unset(_jxsv_saved_build_testing)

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
                     COMMAND jxsv_rtp_sender "${JXSV_RTP_PICTURE_SEGMENT}" --frames 1
                             --ssrc 1)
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

configure_package_config_file(
    cmake/jxsvConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/jxsvConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/jxsv)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/jxsvConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion)
set(JXSV_PKG_CONFIG_CFLAGS "")
if(BUILD_SHARED_LIBS AND WIN32)
    set(JXSV_PKG_CONFIG_CFLAGS "-DJXSV_SHARED")
endif()
configure_file(cmake/jxsv.pc.in ${CMAKE_CURRENT_BINARY_DIR}/jxsv-install.pc @ONLY)
configure_file(cmake/jxsv-uninstalled.pc.in ${CMAKE_CURRENT_BINARY_DIR}/jxsv.pc @ONLY)

install(TARGETS jxsv EXPORT jxsvTargets)
export(
    EXPORT jxsvTargets
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jxsvTargets.cmake
    NAMESPACE jxsv::)
install(FILES ${JXSV_PUBLIC_HEADERS} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/jxsv)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/jxsvConfig.cmake
              ${CMAKE_CURRENT_BINARY_DIR}/jxsvConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/jxsv)
install(
    EXPORT jxsvTargets
    FILE jxsvTargets.cmake
    NAMESPACE jxsv::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/jxsv)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/jxsv-install.pc
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
        RENAME jxsv.pc)
