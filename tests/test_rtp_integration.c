// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

/* Sends one frame through libjxsv and librtp and back: packetize, write each RTP packet with the
 * payload built in place, parse it, and reassemble. The sequence numbers wrap during the frame. */

#include "test_check.h"

#include <jxsv/jxsv.h>
#include <rtp/rtp.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum
{
    /* tests/vectors/svt/main422-320x180-picture-segment.bin */
    SEGMENT_SIZE = 14460u,
    WIDTH = 320u,
    HEIGHT = 180u,
    MAXIMUM_PAYLOAD_SIZE = 1436u,
    PACKET_DATA_SIZE = MAXIMUM_PAYLOAD_SIZE - JXSV_PAYLOAD_HEADER_SIZE,
    PACKET_COUNT = (SEGMENT_SIZE + PACKET_DATA_SIZE - 1u) / PACKET_DATA_SIZE,
    PAYLOAD_TYPE = 96u,
    FRAME_COUNTER = 23u,
};

static int read_segment(const char *path, uint8_t segment[SEGMENT_SIZE])
{
    FILE *file = fopen(path, "rb");
    size_t size;

    if (file == NULL)
    {
        perror(path);
        return 1;
    }
    size = fread(segment, 1u, SEGMENT_SIZE, file);
    CHECK(size == SEGMENT_SIZE && fgetc(file) == EOF);
    CHECK(fclose(file) == 0);
    return 0;
}

static int run_roundtrip(const char *path)
{
    static uint8_t segment[SEGMENT_SIZE];
    static uint8_t fragment_bytes[SEGMENT_SIZE];
    static jxsv_fragment fragments[PACKET_COUNT];
    const jxsv_packetizer_config config = {
        .stream = {.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
                   .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
                   .scan_mode = JXSV_SCAN_PROGRESSIVE,
                   .width = WIDTH,
                   .height = HEIGHT},
        .maximum_payload_size = MAXIMUM_PAYLOAD_SIZE,
        .initial_frame_counter = FRAME_COUNTER,
    };
    const uint16_t first_sequence = UINT16_MAX - 2u;
    const uint32_t timestamp = UINT32_C(0x12345678);
    const uint32_t ssrc = UINT32_C(0x01020304);
    jxsv_packetizer packetizer;
    jxsv_depacketizer depacketizer;
    const jxsv_span frame = {segment, SEGMENT_SIZE};
    uint16_t sequence = first_sequence;
    size_t count = 0u;

    CHECK(read_segment(path, segment) == 0);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config.stream, fragments, PACKET_COUNT,
                                 fragment_bytes, sizeof(fragment_bytes), NULL,
                                 0u) == JXSV_STATUS_OK);

    for (;;)
    {
        uint8_t datagram[RTP_FIXED_HEADER_SIZE + MAXIMUM_PAYLOAD_SIZE];
        uint8_t *payload = datagram + RTP_FIXED_HEADER_SIZE;
        const int last = count + 1u == PACKET_COUNT;
        jxsv_packetizer_packet emitted = {0};
        jxsv_payload_header header;
        jxsv_depacketizer_packet incoming;
        jxsv_depacketizer_result result = {0};
        rtp_header outgoing = {0};
        size_t payload_size;
        rtp_packet_view parsed;
        size_t written = 0u;
        jxsv_status status = jxsv_packetizer_next(&packetizer, &emitted);

        if (status == JXSV_STATUS_DONE)
        {
            break;
        }
        CHECK(status == JXSV_STATUS_OK && count < PACKET_COUNT);
        CHECK(emitted.marker == (uint8_t)last);
        CHECK(emitted.data_size ==
              (last ? SEGMENT_SIZE - (PACKET_COUNT - 1u) * PACKET_DATA_SIZE : PACKET_DATA_SIZE));
        CHECK(jxsv_payload_header_parse(emitted.payload_header, JXSV_PAYLOAD_HEADER_SIZE,
                                        &header) == JXSV_STATUS_OK);
        CHECK(header.transmission_mode == 1u && header.packetization_mode == 0u &&
              header.last_packet_in_unit == (uint8_t)last && header.f_counter == FRAME_COUNTER &&
              header.sep_counter == 0u && header.p_counter == count);

        memcpy(payload, emitted.payload_header, JXSV_PAYLOAD_HEADER_SIZE);
        memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, emitted.data, emitted.data_size);
        payload_size = JXSV_PAYLOAD_HEADER_SIZE + emitted.data_size;
        outgoing.timestamp = timestamp;
        outgoing.ssrc = ssrc;
        outgoing.sequence_number = sequence;
        outgoing.payload_type = PAYLOAD_TYPE;
        outgoing.marker = emitted.marker;
        CHECK(rtp_packet_write(&outgoing, payload, payload_size, datagram, sizeof(datagram),
                               &written) == RTP_STATUS_OK);
        CHECK(written == RTP_FIXED_HEADER_SIZE + payload_size);

        CHECK(rtp_packet_parse(datagram, written, &parsed) == RTP_STATUS_OK);
        CHECK(parsed.payload == payload && parsed.payload_size == payload_size &&
              parsed.sequence_number == sequence && parsed.timestamp == timestamp &&
              parsed.ssrc == ssrc && parsed.payload_type == PAYLOAD_TYPE &&
              parsed.marker == emitted.marker);

        incoming.payload = parsed.payload;
        incoming.payload_size = parsed.payload_size;
        incoming.sequence_number = parsed.sequence_number;
        incoming.timestamp = parsed.timestamp;
        incoming.marker = parsed.marker;
        status = jxsv_depacketizer_push(&depacketizer, &incoming, &result);
        CHECK(status == (last ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
        if (last)
        {
            CHECK(result.picture_segment.size == SEGMENT_SIZE && result.timestamp == timestamp &&
                  result.f_counter == FRAME_COUNTER && result.field_index == 0u &&
                  result.frame_complete != 0u && result.metadata_mismatches == 0u &&
                  result.box_status == JXSV_STATUS_OK &&
                  result.codestream_status == JXSV_STATUS_OK &&
                  memcmp(result.picture_segment.data, segment, SEGMENT_SIZE) == 0);
        }
        sequence = (uint16_t)(sequence + 1u);
        ++count;
    }
    CHECK(count == PACKET_COUNT && sequence < first_sequence);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: %s PICTURE_SEGMENT\n", argv[0]);
        return EXIT_FAILURE;
    }
    return run_roundtrip(argv[1]);
}
