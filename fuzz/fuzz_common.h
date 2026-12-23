// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#ifndef JXSV_FUZZ_COMMON_H
#define JXSV_FUZZ_COMMON_H

#include <stddef.h>
#include <stdint.h>

void jxsv_fuzz_payload_header_input(const uint8_t *data, size_t size);
void jxsv_fuzz_picture_segment_input(const uint8_t *data, size_t size);
void jxsv_fuzz_depacketizer_input(const uint8_t *data, size_t size);
void jxsv_fuzz_packetizer_input(const uint8_t *data, size_t size);
void jxsv_fuzz_media_parameters_input(const uint8_t *data, size_t size);

#endif
