// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include <jxsv/jxsv.h>

int main(void)
{
    jxsv_payload_header header = {1, 0, 0, 0, 0, 0, 0};
    jxsv_stream_config config = {JXSV_TRANSMISSION_SEQUENTIAL,
                                 JXSV_PACKETIZATION_CODESTREAM,
                                 JXSV_SCAN_PROGRESSIVE,
                                 1400u,
                                 4096u,
                                 8u,
                                 1u,
                                 1920u,
                                 1080u,
                                 0u};
    return header.transmission_mode == 1u && config.scan_mode == JXSV_SCAN_PROGRESSIVE ? 0 : 1;
}
