# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Jori Hinderfeld

# Checks the requirements ledgers in docs/standards/*-requirements.yaml.
#
# A ledger starts with `schema_version: 1`, `sources`, `profile`, and `requirements`. Each
# requirement has `id`, `section`, `strength`, `owner`, `disposition`, and `requirement`, and may
# have `implementation`, `evidence`, `related_requirements`, and `references`.
# `disposition` is implemented, partial, deferred, or external.
#
# Requirement ids are unique across all ledgers, and related requirements name existing ids. Every
# repository path a ledger mentions must exist, and in `path:symbol`, the symbol must appear in that
# file, so a renamed test or function cannot leave its ledger entry behind.

# Script mode starts without the project's policies; IN_LIST needs CMP0057.
cmake_minimum_required(VERSION 3.25)

file(GLOB ledgers "${JXSV_SOURCE_DIR}/docs/standards/*-requirements.yaml")
set(allowed_fields id section strength owner disposition requirement implementation evidence
                   related_requirements references)
set(all_ids "")
set(all_related_lines "")
set(problems "")

foreach(ledger IN LISTS ledgers)
    file(READ "${ledger}" contents)
    if(NOT contents MATCHES "^schema_version: 1\n" OR NOT contents MATCHES "\nsources:\n" OR
       NOT contents MATCHES "\nprofile: [^\n]+\n" OR NOT contents MATCHES "\nrequirements:\n")
        message(FATAL_ERROR "${ledger} does not follow requirements schema version 1")
    endif()

    file(STRINGS "${ledger}" ids REGEX "^  - id: ")
    file(STRINGS "${ledger}" owners REGEX "^    owner: ")
    file(STRINGS "${ledger}" dispositions REGEX "^    disposition: ")
    file(STRINGS "${ledger}" requirements REGEX "^    requirement: ")
    list(LENGTH ids id_count)
    list(LENGTH owners owner_count)
    list(LENGTH dispositions disposition_count)
    list(LENGTH requirements requirement_count)
    if(NOT id_count EQUAL owner_count OR NOT id_count EQUAL disposition_count OR
       NOT id_count EQUAL requirement_count)
        message(FATAL_ERROR "${ledger} has incomplete requirement records")
    endif()

    file(STRINGS "${ledger}" field_lines REGEX "^    [a-z_]+:")
    foreach(line IN LISTS field_lines)
        string(REGEX REPLACE "^    ([a-z_]+):.*" "\\1" field "${line}")
        if(NOT field IN_LIST allowed_fields)
            list(APPEND problems "${ledger}: unknown field `${field}`")
        endif()
    endforeach()

    foreach(disposition IN LISTS dispositions)
        if(NOT disposition MATCHES
           "^    disposition: (implemented|partial|deferred|external)$")
            list(APPEND problems "${ledger}: unsupported disposition: ${disposition}")
        endif()
    endforeach()
    foreach(id_line IN LISTS ids)
        string(REGEX REPLACE "^  - id: " "" id "${id_line}")
        if(id IN_LIST all_ids)
            list(APPEND problems "duplicate requirement id: ${id}")
        endif()
        list(APPEND all_ids "${id}")
    endforeach()
    file(STRINGS "${ledger}" related_lines REGEX "^    related_requirements: ")
    list(APPEND all_related_lines ${related_lines})

    string(REGEX MATCHALL
           "(src|include|tests|fuzz|examples|docs)/[A-Za-z0-9_./-]*[A-Za-z0-9_](:[A-Za-z_][A-Za-z0-9_]*)?"
           references "${contents}")
    list(REMOVE_DUPLICATES references)
    foreach(reference IN LISTS references)
        string(REGEX REPLACE ":.*" "" path "${reference}")
        if(NOT EXISTS "${JXSV_SOURCE_DIR}/${path}")
            list(APPEND problems "${ledger}: `${path}` does not exist")
        elseif(reference MATCHES ":(.+)$")
            set(symbol "${CMAKE_MATCH_1}")
            file(READ "${JXSV_SOURCE_DIR}/${path}" referenced)
            if(NOT referenced MATCHES "(^|[^A-Za-z0-9_])${symbol}([^A-Za-z0-9_]|$)")
                list(APPEND problems "${ledger}: `${symbol}` does not appear in ${path}")
            endif()
        endif()
    endforeach()
endforeach()

foreach(line IN LISTS all_related_lines)
    string(REGEX MATCHALL "[A-Z][A-Z0-9.-]+" related_ids "${line}")
    foreach(related_id IN LISTS related_ids)
        if(NOT related_id IN_LIST all_ids)
            list(APPEND problems "unknown related requirement id: ${related_id}")
        endif()
    endforeach()
endforeach()

if(problems)
    list(JOIN problems "\n" report)
    message(FATAL_ERROR "${report}")
endif()
