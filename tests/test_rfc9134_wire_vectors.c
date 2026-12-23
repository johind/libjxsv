// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_common.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The RFC 9134 payload headers, written out by hand, that the packetizer must emit for each packet
 * of the test segment in each mode. tests/vectors/rfc9134-payload-header.csv covers the header
 * fields on their own. */
static const uint8_t CODESTREAM_HEADERS[8][JXSV_PAYLOAD_HEADER_SIZE] = {
    {0x81u, 0x40u, 0x00u, 0x00u}, {0x81u, 0x40u, 0x00u, 0x01u}, {0x81u, 0x40u, 0x00u, 0x02u},
    {0x81u, 0x40u, 0x00u, 0x03u}, {0x81u, 0x40u, 0x00u, 0x04u}, {0x81u, 0x40u, 0x00u, 0x05u},
    {0x81u, 0x40u, 0x00u, 0x06u}, {0xa1u, 0x40u, 0x00u, 0x07u},
};

static const uint8_t SEQUENTIAL_SLICE_HEADERS[11][JXSV_PAYLOAD_HEADER_SIZE] = {
    {0xc2u, 0x7fu, 0xf8u, 0x00u}, {0xc2u, 0x7fu, 0xf8u, 0x01u}, {0xc2u, 0x7fu, 0xf8u, 0x02u},
    {0xc2u, 0x7fu, 0xf8u, 0x03u}, {0xc2u, 0x7fu, 0xf8u, 0x04u}, {0xc2u, 0x7fu, 0xf8u, 0x05u},
    {0xe2u, 0x7fu, 0xf8u, 0x06u}, {0xc2u, 0x40u, 0x00u, 0x00u}, {0xe2u, 0x40u, 0x00u, 0x01u},
    {0xc2u, 0x40u, 0x08u, 0x00u}, {0xe2u, 0x40u, 0x08u, 0x01u},
};

static const uint8_t ARBITRARY_SLICE_HEADERS[11][JXSV_PAYLOAD_HEADER_SIZE] = {
    {0x44u, 0x7fu, 0xf8u, 0x00u}, {0x44u, 0x7fu, 0xf8u, 0x01u}, {0x44u, 0x7fu, 0xf8u, 0x02u},
    {0x44u, 0x7fu, 0xf8u, 0x03u}, {0x44u, 0x7fu, 0xf8u, 0x04u}, {0x44u, 0x7fu, 0xf8u, 0x05u},
    {0x64u, 0x7fu, 0xf8u, 0x06u}, {0x44u, 0x40u, 0x00u, 0x00u}, {0x64u, 0x40u, 0x00u, 0x01u},
    {0x44u, 0x40u, 0x08u, 0x00u}, {0x64u, 0x40u, 0x08u, 0x01u},
};

static int test_codestream_packet_headers(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t segment_size;
    size_t index;

    config.maximum_payload_size = 24u;
    config.maximum_packets = 8u;
    config.height = 2u;
    config.initial_frame_counter = 5u;
    segment_size = test_build_segment(segment, 0u, config.height, 0x10u);
    CHECK(segment_size == 144u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);

    for (index = 0u; index < sizeof(CODESTREAM_HEADERS) / sizeof(CODESTREAM_HEADERS[0]); ++index)
    {
        jxsv_packetizer_packet packet;
        const size_t expected_size =
            index + 1u == sizeof(CODESTREAM_HEADERS) / sizeof(CODESTREAM_HEADERS[0]) ? 4u : 20u;

        CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);
        CHECK(memcmp(packet.payload_header, CODESTREAM_HEADERS[index], JXSV_PAYLOAD_HEADER_SIZE) ==
              0);
        CHECK(packet.data == segment + index * 20u && packet.data_size == expected_size);
        CHECK(packet.marker ==
              (uint8_t)(index + 1u == sizeof(CODESTREAM_HEADERS) / sizeof(CODESTREAM_HEADERS[0])));
    }
    CHECK(jxsv_packetizer_next(&packetizer, &(jxsv_packetizer_packet){0}) == JXSV_STATUS_DONE);
    return 0;
}

static int test_slice_packet_headers(jxsv_transmission_mode transmission,
                                     uint8_t initial_frame_counter,
                                     const uint8_t expected_headers[11][JXSV_PAYLOAD_HEADER_SIZE])
{
    static const size_t expected_data_sizes[] = {20u, 20u, 20u, 20u, 20u, 20u,
                                                 12u, 20u, 4u,  20u, 6u};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_slice slices[4];
    jxsv_stream_config config =
        test_config(transmission, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t segment_size;
    size_t index;

    config.maximum_payload_size = 24u;
    config.maximum_packets = 11u;
    config.height = 8u;
    config.initial_frame_counter = initial_frame_counter;
    segment_size = test_build_two_slice_segment(segment);
    CHECK(segment_size == 182u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);

    for (index = 0u; index < sizeof(expected_data_sizes) / sizeof(expected_data_sizes[0]); ++index)
    {
        jxsv_packetizer_packet packet;
        const uint8_t expected_marker =
            (uint8_t)(index + 1u == sizeof(expected_data_sizes) / sizeof(expected_data_sizes[0]));

        CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);
        CHECK(memcmp(packet.payload_header, expected_headers[index], JXSV_PAYLOAD_HEADER_SIZE) ==
              0);
        CHECK(packet.data_size == expected_data_sizes[index] && packet.marker == expected_marker);
    }
    CHECK(jxsv_packetizer_next(&packetizer, &(jxsv_packetizer_packet){0}) == JXSV_STATUS_DONE);
    return 0;
}

/* tests/vectors/svt/main422-320x180-picture-segment.bin, sent four bytes per packet so that the
 * codestream unit needs more than 2048 packets. */
enum
{
    LONG_SEGMENT_SIZE = 14460u,
    LONG_PACKET_DATA = 4u,
    LONG_PACKET_COUNT = LONG_SEGMENT_SIZE / LONG_PACKET_DATA,
};

/* RFC 9134 Figure 5: T (1 bit), K (1), L (1), I (2), F (5), SEP (11), P (11). */
static void write_header(uint8_t header[JXSV_PAYLOAD_HEADER_SIZE], unsigned last, unsigned f,
                         unsigned sep, unsigned p)
{
    header[0] = (uint8_t)(0x80u | last << 5u | f >> 2u); /* T = 1, K = 0, I = 00 */
    header[1] = (uint8_t)((f & 3u) << 6u | sep >> 5u);
    header[2] = (uint8_t)((sep & 31u) << 3u | p >> 8u);
    header[3] = (uint8_t)p;
}

static int read_long_segment(uint8_t segment[LONG_SEGMENT_SIZE])
{
    FILE *file = fopen(JXSV_RTP_PICTURE_SEGMENT, "rb");
    size_t size;

    if (file == NULL)
    {
        perror(JXSV_RTP_PICTURE_SEGMENT);
        return 1;
    }
    size = fread(segment, 1u, LONG_SEGMENT_SIZE, file);
    if (fgetc(file) != EOF)
        size = 0u;
    fclose(file);
    CHECK(size == LONG_SEGMENT_SIZE);
    return 0;
}

static jxsv_stream_config long_config(void)
{
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);

    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + LONG_PACKET_DATA;
    config.maximum_picture_size = LONG_SEGMENT_SIZE;
    config.maximum_packets = LONG_PACKET_COUNT;
    config.width = 320u;
    config.height = 180u;
    config.initial_frame_counter = 5u;
    return config;
}

/* RFC 9134 section 4.3: in codestream mode P counts modulo 2048 and SEP counts its overruns, so
 * packet 2048 of a unit carries SEP = 1, P = 0. */
static int test_codestream_sep_extension(void)
{
    static const uint8_t packet_2047[JXSV_PAYLOAD_HEADER_SIZE] = {0x81u, 0x40u, 0x07u, 0xffu};
    static const uint8_t packet_2048[JXSV_PAYLOAD_HEADER_SIZE] = {0x81u, 0x40u, 0x08u, 0x00u};
    static const uint8_t last_packet[JXSV_PAYLOAD_HEADER_SIZE] = {0xa1u, 0x40u, 0x0eu, 0x1eu};
    static uint8_t segment[LONG_SEGMENT_SIZE];
    const jxsv_stream_config config = long_config();
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t index;

    CHECK(read_long_segment(segment) == 0);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = LONG_SEGMENT_SIZE;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    for (index = 0u; index < LONG_PACKET_COUNT; ++index)
    {
        jxsv_packetizer_packet packet;
        uint8_t expected[JXSV_PAYLOAD_HEADER_SIZE];
        const unsigned last = index + 1u == LONG_PACKET_COUNT;

        write_header(expected, last, 5u, (unsigned)(index / 2048u), (unsigned)(index % 2048u));
        CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);
        CHECK(memcmp(packet.payload_header, expected, JXSV_PAYLOAD_HEADER_SIZE) == 0);
        CHECK(packet.data == segment + index * LONG_PACKET_DATA &&
              packet.data_size == LONG_PACKET_DATA && packet.marker == (uint8_t)last);
        if (index == 2047u)
            CHECK(memcmp(packet.payload_header, packet_2047, JXSV_PAYLOAD_HEADER_SIZE) == 0);
        if (index == 2048u)
            CHECK(memcmp(packet.payload_header, packet_2048, JXSV_PAYLOAD_HEADER_SIZE) == 0);
        if (last)
            CHECK(memcmp(packet.payload_header, last_packet, JXSV_PAYLOAD_HEADER_SIZE) == 0);
    }
    CHECK(jxsv_packetizer_next(&packetizer, &(jxsv_packetizer_packet){0}) == JXSV_STATUS_DONE);
    return 0;
}

/* The same unit with headers written from RFC 9134 Figure 5 reassembles into the same picture
 * segment. */
static int test_codestream_sep_reassembly(void)
{
    static uint8_t segment[LONG_SEGMENT_SIZE];
    static uint8_t fragment_bytes[LONG_SEGMENT_SIZE];
    static jxsv_fragment fragments[LONG_PACKET_COUNT];
    const jxsv_stream_config config = long_config();
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t index;

    CHECK(read_long_segment(segment) == 0);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, LONG_PACKET_COUNT,
                                 fragment_bytes, sizeof(fragment_bytes), NULL,
                                 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < LONG_PACKET_COUNT; ++index)
    {
        uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE + LONG_PACKET_DATA];
        const unsigned last = index + 1u == LONG_PACKET_COUNT;
        const jxsv_depacketizer_packet packet = {payload, sizeof(payload), (uint16_t)index, 900u,
                                                 (uint8_t)last};

        write_header(payload, last, 5u, (unsigned)(index / 2048u), (unsigned)(index % 2048u));
        memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, segment + index * LONG_PACKET_DATA,
               LONG_PACKET_DATA);
        CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) ==
              (last ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.picture_segment_size == LONG_SEGMENT_SIZE &&
          memcmp(result.picture_segment, segment, LONG_SEGMENT_SIZE) == 0);
    return 0;
}

int main(void)
{
    return test_codestream_sep_extension() || test_codestream_sep_reassembly() ||
           test_codestream_packet_headers() ||
           test_slice_packet_headers(JXSV_TRANSMISSION_SEQUENTIAL, 9u, SEQUENTIAL_SLICE_HEADERS) ||
           test_slice_packet_headers(JXSV_TRANSMISSION_ARBITRARY, 17u, ARBITRARY_SLICE_HEADERS);
}
