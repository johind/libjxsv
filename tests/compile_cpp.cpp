// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include <jxsv/jxsv.h>

int main()
{
    const jxsv_payload_header header{1u, 0u, 0u, 0u, 0u, 0u, 0u};
    uint8_t bytes[JXSV_PAYLOAD_HEADER_SIZE];
    jxsv_depacketizer depacketizer{};

    return jxsv_payload_header_serialize(&header, bytes, sizeof(bytes)) == JXSV_STATUS_OK &&
                   bytes[0] == 0x80u &&
                   jxsv_depacketizer_reset(&depacketizer) == JXSV_STATUS_INVALID_ARGUMENT
               ? 0
               : 1;
}
