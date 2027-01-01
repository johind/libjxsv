cmake_minimum_required(VERSION 3.25)
project(jxsv_downstream LANGUAGES C)

if(JXSV_SOURCE_DIR)
    add_subdirectory("${JXSV_SOURCE_DIR}" jxsv)
    get_property(enabled_languages GLOBAL PROPERTY ENABLED_LANGUAGES)
    if(JXSV_BUILD_TESTS OR CXX IN_LIST enabled_languages)
        message(FATAL_ERROR "libjxsv subproject enabled its developer tests")
    endif()
else()
    find_package(jxsv ${JXSV_VERSION} EXACT CONFIG REQUIRED)
endif()

add_executable(jxsv_downstream main.c)
target_link_libraries(jxsv_downstream PRIVATE jxsv::jxsv)

# The public header promises C99. As a system header, it would not be checked.
set_target_properties(jxsv_downstream PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON
                                                 C_EXTENSIONS OFF NO_SYSTEM_FROM_IMPORTED ON)
if(NOT MSVC)
    target_compile_options(jxsv_downstream PRIVATE -pedantic-errors)
endif()
