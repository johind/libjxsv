// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include <jxsv/jxsv.h>

int main(void)
{
    const uint8_t bytes[JXSV_PAYLOAD_HEADER_SIZE] = {0x80, 0, 0, 0};
    jxsv_payload_header header;
    const jxsv_picture_segment_metadata metadata = {0};
    size_t segment_size = 0u;
    return jxsv_payload_header_parse(bytes, sizeof(bytes), &header) != JXSV_STATUS_OK ||
                   jxsv_picture_segment_size(&metadata, 1u, &segment_size) != JXSV_STATUS_OK ||
                   segment_size != JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 1u
               ? 1
               : 0;
}
