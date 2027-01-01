// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_common.h"

#include <string.h>

static int run_progressive(jxsv_transmission_mode transmission,
                           jxsv_packetization_mode packetization)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_span slices[4];
    jxsv_packetizer_config config =
        test_packetizer_config(transmission, packetization, JXSV_SCAN_PROGRESSIVE);
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    jxsv_packetizer packetizer;
    size_t segment_size = test_build_segment(segment, 0u, 16u, 0xaau);
    size_t count = 0u;
    size_t announced = 0u;

    CHECK(segment_size != 0u);
    frame[0].data = segment;
    frame[0].size = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &announced) == JXSV_STATUS_OK);
    for (;;)
    {
        jxsv_packetizer_packet packet = {0};
        jxsv_payload_header header;
        jxsv_status status = jxsv_packetizer_next(&packetizer, &packet);

        if (status == JXSV_STATUS_DONE)
            break;
        CHECK(status == JXSV_STATUS_OK && packet.data_size != 0u && packet.field_index == 0u);
        CHECK(jxsv_payload_header_parse(packet.payload_header, sizeof(packet.payload_header),
                                        &header) == JXSV_STATUS_OK);
        CHECK(header.transmission_mode == (uint8_t)transmission &&
              header.packetization_mode == (uint8_t)packetization && header.f_counter == 31u &&
              header.interlaced_information == 0u);
        if (packetization == JXSV_PACKETIZATION_SLICE)
        {
            CHECK((count < 8u && header.sep_counter == 2047u) ||
                  (count >= 8u && header.sep_counter == 0u));
            CHECK(header.p_counter == (uint16_t)(count < 8u ? count : count - 8u));
            CHECK(header.last_packet_in_unit == (uint8_t)(count == 7u || count == 16u));
            CHECK(packet.marker == (uint8_t)(count == 16u));
        }
        /* The count ends with the last packet, and asking afterwards leaves it untouched. */
        if (packet.marker != 0u)
            CHECK(jxsv_packetizer_frame_packets(&packetizer, &announced) ==
                  JXSV_STATUS_INVALID_ARGUMENT);
        ++count;
    }
    CHECK(count == (packetization == JXSV_PACKETIZATION_SLICE ? 17u : 16u));
    CHECK(announced == count);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &announced) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(packetizer.f_counter == 0u);
    return 0;
}

static int test_interlaced(void)
{
    uint8_t first[TEST_SEGMENT_CAPACITY];
    uint8_t second[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    size_t sizes[2];
    size_t markers = 0u;
    size_t count = 0u;
    size_t announced = 0u;

    sizes[0] = test_build_segment(first, 1u, 8u, 0xaau);
    sizes[1] = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(sizes[0] != 0u && sizes[1] != 0u);
    frame[0].data = first;
    frame[1].data = second;
    frame[0].size = sizes[0];
    frame[1].size = sizes[1];
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &announced) == JXSV_STATUS_OK);
    for (;;)
    {
        jxsv_packetizer_packet packet;
        jxsv_payload_header header;
        jxsv_status status = jxsv_packetizer_next(&packetizer, &packet);
        if (status == JXSV_STATUS_DONE)
            break;
        CHECK(status == JXSV_STATUS_OK);
        ++count;
        CHECK(jxsv_payload_header_parse(packet.payload_header, sizeof(packet.payload_header),
                                        &header) == JXSV_STATUS_OK);
        CHECK(header.f_counter == 31u &&
              header.interlaced_information == (uint8_t)(2u + packet.field_index));
        if (packet.marker != 0u)
            ++markers;
    }
    CHECK(markers == 2u && packetizer.f_counter == 0u);
    CHECK(announced == count);
    second[29] = 2u; /* another time code */
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_METADATA_MISMATCH);
    return 0;
}

static int test_errors(void)
{
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer = {0};
    jxsv_packetizer saved = packetizer;

    CHECK(jxsv_packetizer_init(NULL, &config, NULL, 0u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_INVALID_COMBINATION);
    CHECK(memcmp(&packetizer, &saved, sizeof(saved)) == 0);
    config.stream.packetization_mode = JXSV_PACKETIZATION_SLICE;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_next(&packetizer, &(jxsv_packetizer_packet){0}) ==
          JXSV_STATUS_INVALID_ARGUMENT);

    /* Only a frame in progress has a packet count, and an error leaves the count untouched. */
    size_t count = 7u;
    config = test_packetizer_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                                    JXSV_SCAN_PROGRESSIVE);
    CHECK(jxsv_packetizer_frame_packets(NULL, &count) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(NULL, &(jxsv_packetizer_packet){0}) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_next(&packetizer, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &count) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(count == 7u);

    /* A frame needs one picture segment for each of its fields. */
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    const size_t size = test_build_segment(segment, 0u, 16u, 0xaau);

    CHECK(size != 0u);
    CHECK(jxsv_packetizer_begin_frame(NULL, frame, 1u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, NULL, 1u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_INVALID_ARGUMENT);
    frame[0].data = segment;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_TRUNCATED_INPUT);
    frame[0].size = size;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 0u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_INVALID_ARGUMENT);
    config.stream.scan_mode = JXSV_SCAN_PSF;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_INVALID_ARGUMENT);
    return 0;
}

/* Both stream objects reject the same stream configurations, and an error leaves them unchanged. */
static jxsv_status init_both(const jxsv_stream_config *config)
{
    static jxsv_fragment fragments[64];
    static uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    static uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    const jxsv_packetizer_config packetizer_config = {
        .stream = *config, .maximum_payload_size = 20u, .initial_frame_counter = 31u};
    jxsv_span slices[4];
    jxsv_packetizer packetizer = {0};
    jxsv_depacketizer depacketizer = {0};
    const jxsv_packetizer saved_packetizer = packetizer;
    const jxsv_depacketizer saved_depacketizer = depacketizer;
    const jxsv_status packetizer_status =
        jxsv_packetizer_init(&packetizer, &packetizer_config, slices, 4u);
    const jxsv_status depacketizer_status =
        jxsv_depacketizer_init(&depacketizer, config, fragments, 64u, fragment_bytes,
                               sizeof(fragment_bytes), reassembly, sizeof(reassembly));

    if (packetizer_status != depacketizer_status ||
        (packetizer_status != JXSV_STATUS_OK &&
         (memcmp(&packetizer, &saved_packetizer, sizeof(packetizer)) != 0 ||
          memcmp(&depacketizer, &saved_depacketizer, sizeof(depacketizer)) != 0)))
    {
        return (jxsv_status)-1;
    }
    return packetizer_status;
}

static int test_stream_config_errors(void)
{
    const jxsv_stream_config valid =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_INTERLACED);
    jxsv_stream_config config;

    CHECK(init_both(&valid) == JXSV_STATUS_OK);

    config = valid;
    config.transmission_mode = (jxsv_transmission_mode)2;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.packetization_mode = (jxsv_packetization_mode)2;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.scan_mode = (jxsv_scan_mode)(JXSV_SCAN_PSF + 1);
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);

    /* T=0 needs slice packetization, and two fields need an even frame height. */
    config = valid;
    config.transmission_mode = JXSV_TRANSMISSION_ARBITRARY;
    config.packetization_mode = JXSV_PACKETIZATION_CODESTREAM;
    CHECK(init_both(&config) == JXSV_STATUS_INVALID_COMBINATION);
    config = valid;
    config.height = 13u;
    CHECK(init_both(&config) == JXSV_STATUS_INVALID_COMBINATION);
    config.scan_mode = JXSV_SCAN_PSF;
    CHECK(init_both(&config) == JXSV_STATUS_INVALID_COMBINATION);
    config.scan_mode = JXSV_SCAN_PROGRESSIVE;
    CHECK(init_both(&config) == JXSV_STATUS_OK);

    /* An undeclared size is 0. */
    config = valid;
    config.width = 0u;
    config.height = 0u;
    CHECK(init_both(&config) == JXSV_STATUS_OK);
    return 0;
}

static int test_packetizer_config_errors(void)
{
    const jxsv_packetizer_config valid = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer_config config = valid;
    jxsv_packetizer packetizer = {0};
    const jxsv_packetizer saved = packetizer;
    jxsv_span slices[4];

    CHECK(jxsv_packetizer_init(&packetizer, NULL, slices, 4u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 0u) == JXSV_STATUS_INVALID_ARGUMENT);
    /* F is five bits, and the payload holds more than the four-byte JPEG XS header. */
    config.initial_frame_counter = 32u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK(memcmp(&packetizer, &saved, sizeof(saved)) == 0);
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    return 0;
}

/* Sends count packets of the frame begun, and returns the F of the last. */
static int send_packets(jxsv_packetizer *packetizer, size_t count, uint8_t *f_counter)
{
    for (; count != 0u; --count)
    {
        jxsv_packetizer_packet packet;
        jxsv_payload_header header;

        CHECK(jxsv_packetizer_next(packetizer, &packet) == JXSV_STATUS_OK);
        CHECK(jxsv_payload_header_parse(packet.payload_header, sizeof(packet.payload_header),
                                        &header) == JXSV_STATUS_OK);
        *f_counter = header.f_counter;
    }
    return 0;
}

/* F counts the frames a receiver sees (RFC 9134 section 4.3): a frame canceled before its first
 * packet leaves it alone, and one canceled later uses it up. */
static int test_cancel_frame(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    const jxsv_span frame = {segment, test_build_segment(segment, 0u, 16u, 0xaau)};
    jxsv_packetizer packetizer = {0};
    jxsv_packetizer_packet packet;
    size_t packets = 0u;
    uint8_t f_counter = 99u;

    CHECK(frame.size != 0u);
    CHECK(jxsv_packetizer_cancel_frame(NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_cancel_frame(&packetizer) == JXSV_STATUS_INVALID_ARGUMENT);
    config.initial_frame_counter = 4u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_cancel_frame(&packetizer) == JXSV_STATUS_OK);

    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_cancel_frame(&packetizer) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_DONE);

    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    CHECK(send_packets(&packetizer, 3u, &f_counter) == 0 && f_counter == 4u);
    CHECK(jxsv_packetizer_cancel_frame(&packetizer) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_cancel_frame(&packetizer) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_DONE);

    /* The next frame starts at its first packet. */
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK && packet.data == segment);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &packets) == JXSV_STATUS_OK);
    CHECK(send_packets(&packetizer, packets - 1u, &f_counter) == 0 && f_counter == 5u);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_DONE);
    /* After a whole frame there is nothing to cancel. */
    CHECK(jxsv_packetizer_cancel_frame(&packetizer) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    CHECK(send_packets(&packetizer, 1u, &f_counter) == 0 && f_counter == 6u);
    return 0;
}

/* A declared size must be the codestream's, and an undeclared one is not compared. The two fields
 * of a frame have one size either way. */
static int test_declared_size(void)
{
    uint8_t first[TEST_SEGMENT_CAPACITY];
    uint8_t second[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_span frame[2] = {{first, 0u}, {second, 0u}};
    jxsv_packetizer packetizer;
    size_t index;

    frame[0].size = test_build_segment(first, 1u, 8u, 0xaau);
    frame[1].size = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(frame[0].size != 0u && frame[1].size != 0u);
    for (index = 0u; index < 4u; ++index)
    {
        config.stream.width = index == 1u ? 17u : 0u;
        config.stream.height = index == 2u ? 18u : 0u;
        if (index == 3u)
        {
            frame[1].size = test_build_segment(second, 1u, 7u, 0xbbu);
            CHECK(frame[1].size != 0u);
        }
        CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) ==
              (index == 0u ? JXSV_STATUS_OK : JXSV_STATUS_METADATA_MISMATCH));
    }
    return 0;
}

/* The count holds when a unit ends in a packet of one byte. */
static int test_packet_count_remainder(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    const jxsv_span frame = {segment, test_build_segment(segment, 0u, 16u, 0xaau)};
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    size_t data_size;

    CHECK(frame.size != 0u);
    for (data_size = frame.size / 2u - 1u; data_size <= frame.size; ++data_size)
    {
        jxsv_packetizer packetizer;
        jxsv_packetizer_packet packet = {.marker = 0u};
        size_t announced = 0u;
        size_t count = 0u;

        config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + data_size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_frame_packets(&packetizer, &announced) == JXSV_STATUS_OK);
        while (packet.marker == 0u)
        {
            CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);
            ++count;
        }
        CHECK(count == announced);
        if (data_size == frame.size - 1u)
            CHECK(count == 2u && packet.data_size == 1u);
    }
    return 0;
}

static int test_unavailable_timecode_packetization(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_packetizer_packet packet;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    size_t segment_size = test_build_segment(segment, 0u, 16u, 0xaau);

    CHECK(segment_size != 0u);
    memset(segment + 26u, 0, 4u);
    frame[0].data = segment;
    frame[0].size = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);
    return 0;
}

/* Payload mapping does not judge the codestream (RFC 9134 section 3.3 leaves that to the
 * decoder): a profile libjxsv does not know is sent in every mode. */
static int test_conformance_left_to_caller(void)
{
    static const jxsv_transmission_mode transmissions[] = {
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_TRANSMISSION_SEQUENTIAL, JXSV_TRANSMISSION_ARBITRARY};
    static const jxsv_packetization_mode packetizations[] = {
        JXSV_PACKETIZATION_CODESTREAM, JXSV_PACKETIZATION_SLICE, JXSV_PACKETIZATION_SLICE};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_span slices[4];
    jxsv_picture_segment_metadata metadata;
    jxsv_span view;
    size_t segment_size = test_build_segment(segment, 0u, 16u, 0xaau);
    size_t prefix_size = 0u;
    size_t pih;
    size_t index;

    CHECK(segment_size != 0u);
    CHECK(jxsv_picture_segment_prefix_size(segment, segment_size, &prefix_size) == JXSV_STATUS_OK);
    /* SOC, then CAP, whose length gives where PIH starts; Ppih is PIH's byte 8, and jxpl's
     * Ppih is byte 38 of the segment. */
    pih =
        prefix_size + 4u + (((size_t)segment[prefix_size + 4u] << 8u) | segment[prefix_size + 5u]);
    CHECK(segment[pih] == 0xffu && segment[pih + 1u] == 0x12u);
    segment[pih + 8u] = 0x12u;
    segment[pih + 9u] = 0x34u;
    segment[38] = 0x12u;
    segment[39] = 0x34u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK &&
          metadata.ppih == UINT16_C(0x1234));
    for (index = 0u; index < sizeof(transmissions) / sizeof(transmissions[0]); ++index)
    {
        const jxsv_packetizer_config config = test_packetizer_config(
            transmissions[index], packetizations[index], JXSV_SCAN_PROGRESSIVE);
        jxsv_packetizer packetizer;
        jxsv_packetizer_packet packet;
        jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
        jxsv_status status;
        size_t count = 0u;

        frame[0].data = segment;
        frame[0].size = segment_size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
        while ((status = jxsv_packetizer_next(&packetizer, &packet)) == JXSV_STATUS_OK)
        {
            ++count;
        }
        CHECK(status == JXSV_STATUS_DONE && count != 0u && packet.marker == 1u);
    }

    /* The boxes are the payload format's own, though: a jxpl that contradicts PIH is not sent. */
    segment[39] = 0x35u;
    {
        const jxsv_packetizer_config config = test_packetizer_config(
            JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
        jxsv_packetizer packetizer;
        jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};

        frame[0].data = segment;
        frame[0].size = segment_size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_METADATA_MISMATCH);
    }
    return 0;
}

static int test_precinct_slice_indexing(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t sli_segment[TEST_SEGMENT_CAPACITY];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    size_t size = test_build_two_slice_segment(segment);
    size_t sli_size = test_build_two_slice_segment(sli_segment);
    size_t slice_packets[2] = {0u, 0u};

    CHECK(size != 0u && sli_size == size);
    config.stream.height = 8u;
    frame[0].data = segment;
    frame[0].size = size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    for (;;)
    {
        jxsv_packetizer_packet packet;
        jxsv_payload_header header;
        jxsv_status status = jxsv_packetizer_next(&packetizer, &packet);

        if (status == JXSV_STATUS_DONE)
            break;
        CHECK(status == JXSV_STATUS_OK);
        CHECK(jxsv_payload_header_parse(packet.payload_header, sizeof(packet.payload_header),
                                        &header) == JXSV_STATUS_OK);
        if (header.sep_counter < 2u)
            ++slice_packets[header.sep_counter];
    }
    CHECK(slice_packets[0] == 2u && slice_packets[1] == 2u);

    /* SLI (0xff21), the TDC slice header of later editions, is reserved in ISO/IEC
     * 21122-1:2022 Table A.2 and starts no slice, here at the first or at a later boundary. */
    sli_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 72u + 1u] = 0x21u;
    frame[0].data = sli_segment;
    frame[0].size = sli_size;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_UNSUPPORTED_PROFILE);
    sli_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 72u + 1u] = 0x20u;
    sli_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 96u + 1u] = 0x21u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_INVALID_COMBINATION);

    /* The second SLH starts at codestream offset 96; Yslh is slice ordinal 1. */
    frame[0].data = segment;
    frame[0].size = size;
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 96u + 5u] = 3u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_INVALID_COMBINATION);

    /* Three precinct rows in slices of two: the last slice holds the one row left. */
    size = test_build_sliced_segment(segment, 3u);
    CHECK(size != 0u);
    frame[0].data = segment;
    frame[0].size = size;
    config.stream.height = 6u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(packetizer.field_slice_count[0] == 2u && slices[0].size == 6u + 2u * 9u &&
          slices[1].size == 6u + 9u + 2u);
    return 0;
}

static int test_active_and_resource_limits(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t two_slice[TEST_SEGMENT_CAPACITY];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    size_t size = test_build_segment(segment, 0u, 16u, 0xaau);
    size_t two_slice_size = test_build_two_slice_segment(two_slice);

    CHECK(size != 0u && two_slice_size != 0u);
    frame[0].data = segment;
    frame[0].size = size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_INVALID_ARGUMENT);

    frame[0].data = two_slice;
    frame[0].size = two_slice_size;
    config = test_packetizer_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE,
                                    JXSV_SCAN_PROGRESSIVE);
    config.stream.height = 8u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 2u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK &&
          packetizer.field_slice_count[0] == 2u);
    /* Storage for one slice: the segment's second is refused, and nothing is written past the
     * storage. */
    slices[1].data = two_slice;
    slices[1].size = 12345u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_LIMIT_EXCEEDED);
    CHECK(slices[1].data == two_slice && slices[1].size == 12345u);
    return 0;
}

/* RFC 9134 section 3.4: the two fields of a frame repeat the same boxes byte for byte, dmon
 * included. */
static int test_interlaced_field_boxes(void)
{
    const jxsv_mastering_display display = test_mastering_display();
    jxsv_mastering_display brighter = display;
    uint8_t first[TEST_SEGMENT_CAPACITY];
    uint8_t second[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{first, 0u}, {second, 0u}};

    brighter.maximum_frame_average_light_level = 401u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    frame[0].size = test_build_segment_with_display(first, 1u, 8u, 0xaau, &display);
    frame[1].size = test_build_segment_with_display(second, 1u, 8u, 0xbbu, &display);
    CHECK(frame[0].size != 0u && frame[1].size != 0u);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    frame[1].size = test_build_segment_with_display(second, 1u, 8u, 0xbbu, &brighter);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_METADATA_MISMATCH);
    frame[1].size = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_METADATA_MISMATCH);
    return 0;
}

/* A segment that leaves frat and schar unknown (ISO/IEC 21122-3 A.5.3.2) is sent in a progressive
 * stream. frat = 0 also leaves Interlace_Mode 0, progressive, which an interlaced stream's
 * fields cannot carry (RFC 9134 section 3.4). */
static int test_unknown_video_information_packetization(void)
{
    uint8_t first[TEST_SEGMENT_CAPACITY];
    uint8_t second[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_packetizer_packet packet;
    jxsv_span frame[2] = {{first, 0u}, {second, 0u}};

    frame[0].size = test_build_segment(first, 0u, 16u, 0xaau);
    CHECK(frame[0].size != 0u);
    memset(first + 20u, 0, 6u); /* frat and schar */
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);

    config = test_packetizer_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                                    JXSV_SCAN_INTERLACED);
    frame[0].size = test_build_segment(first, 1u, 8u, 0xaau);
    frame[1].size = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(frame[0].size != 0u && frame[1].size != 0u);
    memset(first + 20u, 0, 4u);
    memset(second + 20u, 0, 4u);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 2u) == JXSV_STATUS_METADATA_MISMATCH);
    return 0;
}

/* The slice indexer follows each precinct's Lprc (ISO/IEC 21122-1:2022 C.3) to find the slice
 * boundaries, and refuses a codestream whose lengths do not end exactly at EOC. In the two-slice
 * codestream, slice 0 starts at 72 and slice 1 at 96, each with two 9-byte precincts after its
 * SLH, and EOC is at 120. */
static int test_broken_precinct_lengths(void)
{
    enum
    {
        CASE_PAST_END,
        CASE_ZERO,
        CASE_HEADER_CUT,
        CASE_BYTE_BEFORE_EOC,
        CASE_EOC_TWICE,
        CASE_COUNT
    };
    static const jxsv_status expected[CASE_COUNT] = {
        JXSV_STATUS_INVALID_COMBINATION, JXSV_STATUS_INVALID_COMBINATION,
        JXSV_STATUS_TRUNCATED_INPUT, JXSV_STATUS_INVALID_COMBINATION,
        JXSV_STATUS_INVALID_COMBINATION};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t *const codestream = segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    int index;

    config.stream.height = 8u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    for (index = 0; index < CASE_COUNT; ++index)
    {
        size_t size = test_build_two_slice_segment(segment);

        CHECK(size == JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 122u);
        switch (index)
        {
        case CASE_PAST_END:
            /* Slice 0's first precinct, whose data starts at 86, runs one byte past the
             * codestream's 122. */
            codestream[80] = 37u;
            break;
        case CASE_ZERO:
            codestream[80] = 0u; /* An Lprc of zero. */
            break;
        case CASE_HEADER_CUT:
            /* Slice 1's first precinct ends 2 bytes before the end, where the next precinct's
             * 8-byte header cannot fit. */
            codestream[104] = 10u;
            break;
        case CASE_BYTE_BEFORE_EOC:
            /* A byte between the last precinct and EOC, with Lcod counting it. */
            codestream[13] = 0x7bu;
            codestream[120] = 0u;
            codestream[121] = 0xffu;
            codestream[122] = 0x11u;
            ++size;
            break;
        default:
            /* EOC after the last precinct, and two bytes more that the slices do not cover. */
            codestream[13] = 0x7cu;
            codestream[122] = 0xffu;
            codestream[123] = 0x11u;
            size += 2u;
            break;
        }
        frame[0].data = segment;
        frame[0].size = size;
        CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == expected[index]);
    }
    return 0;
}

#define SEGMENT_PACKET_LIMIT ((size_t)2048u * 2048u)
#define UNIT_PACKET_LIMIT 2048u

/* Grows the first precinct of a test_build_two_slice_segment segment to lprc bytes. */
static size_t widen_first_precinct(uint8_t *segment, size_t size, size_t capacity, size_t lprc)
{
    const size_t codestream = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;
    const size_t data = codestream + 78u + 8u;
    const size_t extra = lprc - 1u;
    const size_t codestream_size = size + extra - codestream;

    if (extra > capacity - size)
    {
        return 0u;
    }
    memmove(segment + data + 1u + extra, segment + data + 1u, size - data - 1u);
    memset(segment + data + 1u, 0x55, extra);
    segment[codestream + 78u] = (uint8_t)(lprc >> 16u);
    segment[codestream + 79u] = (uint8_t)(lprc >> 8u);
    segment[codestream + 80u] = (uint8_t)lprc;
    segment[codestream + 10u] = (uint8_t)(codestream_size >> 24u);
    segment[codestream + 11u] = (uint8_t)(codestream_size >> 16u);
    segment[codestream + 12u] = (uint8_t)(codestream_size >> 8u);
    segment[codestream + 13u] = (uint8_t)codestream_size;
    return size + extra;
}

/* SEP and P must not wrap within a frame (docs/capabilities.md, Limits): a codestream unit has at
 * most 2048 x 2048 packets, and a slice unit 2048. One data byte per packet makes the packet
 * count the size. */
static int test_packet_count_limits(void)
{
    static uint8_t large[SEGMENT_PACKET_LIMIT + 1u];
    uint8_t segment[TEST_SEGMENT_CAPACITY + 2048u];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    size_t size = test_build_segment(segment, 0u, 1u, 0xaau);
    size_t codestream_size;
    size_t packets = 0u;
    size_t lprc;

    /* Codestream mode reads no precincts, so padding before EOC only lengthens the unit. */
    CHECK(size != 0u);
    memcpy(large, segment, size - 2u);
    memset(large + size - 2u, 0, sizeof(large) - size);
    large[sizeof(large) - 2u] = 0xffu;
    large[sizeof(large) - 1u] = 0x11u;
    codestream_size = sizeof(large) - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;
    large[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 10u] = (uint8_t)(codestream_size >> 24u);
    large[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 11u] = (uint8_t)(codestream_size >> 16u);
    large[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 12u] = (uint8_t)(codestream_size >> 8u);
    large[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 13u] = (uint8_t)codestream_size;
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u;
    config.stream.height = 1u;
    frame[0].data = large;
    frame[0].size = sizeof(large);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_LIMIT_EXCEEDED);
    /* One byte less fits: move EOC forward and shorten Lcod. */
    large[sizeof(large) - 3u] = 0xffu;
    large[sizeof(large) - 2u] = 0x11u;
    large[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 13u] = (uint8_t)(codestream_size - 1u);
    frame[0].size = sizeof(large) - 1u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &packets) == JXSV_STATUS_OK &&
          packets == SEGMENT_PACKET_LIMIT);

    /* A slice unit of SLH (6 bytes), the widened precinct (8 + Lprc), and a 9-byte precinct. */
    config.stream.packetization_mode = JXSV_PACKETIZATION_SLICE;
    config.stream.height = 8u;
    for (lprc = 2025u; lprc <= 2026u; ++lprc)
    {
        size = widen_first_precinct(segment, test_build_two_slice_segment(segment), sizeof(segment),
                                    lprc);
        CHECK(size != 0u);
        frame[0].data = segment;
        frame[0].size = size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        if (lprc == 2025u)
            CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK &&
                  slices[0].size == UNIT_PACKET_LIMIT);
        else
            CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) ==
                  JXSV_STATUS_LIMIT_EXCEEDED);
    }
    return 0;
}

/* A one-slice segment, 4 lines of 2-line precincts (NL,y 1), width pixels wide in columns of Cw
 * 1, with precincts_per_row 9-byte precincts in each of its two rows. chroma_factors is the CDT
 * sampling byte of components 1 and 2: 0x21 for 4:2:2, 0x11 for 4:4:4. */
static size_t build_column_segment(uint8_t *segment, uint16_t width, uint8_t chroma_factors,
                                   size_t precincts_per_row)
{
    uint8_t codestream[TEST_SEGMENT_CAPACITY];
    const uint8_t precinct[9] = {0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x5au};
    const uint8_t slh[6] = {0xffu, 0x20u, 0x00u, 0x04u, 0x00u, 0x00u};
    jxsv_picture_segment_metadata metadata = test_metadata(0u);
    size_t cursor = 72u;
    size_t index;
    size_t written = 0u;

    /* The header of test_build_sliced_segment. */
    if (test_build_sliced_segment(segment, 2u) == 0u ||
        72u + sizeof(slh) + 2u * precincts_per_row * sizeof(precinct) + 2u > sizeof(codestream))
    {
        return 0u;
    }
    memcpy(codestream, segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE, 72u);
    codestream[18] = (uint8_t)(width >> 8u);
    codestream[19] = (uint8_t)width;
    codestream[20] = 0u;
    codestream[21] = 4u;
    codestream[23] = 1u; /* Cw */
    codestream[41] = chroma_factors;
    codestream[43] = chroma_factors;
    memcpy(codestream + cursor, slh, sizeof(slh));
    cursor += sizeof(slh);
    for (index = 0u; index < 2u * precincts_per_row; ++index)
    {
        memcpy(codestream + cursor, precinct, sizeof(precinct));
        cursor += sizeof(precinct);
    }
    codestream[cursor++] = 0xffu;
    codestream[cursor++] = 0x11u;
    codestream[10] = 0u;
    codestream[11] = 0u;
    codestream[12] = (uint8_t)(cursor >> 8u);
    codestream[13] = (uint8_t)cursor;
    if (chroma_factors == 0x11u)
    {
        metadata.sampling_structure = JXSV_SAMPLING_YCBCR_444;
    }
    if (jxsv_picture_segment_build(&metadata, codestream, cursor, segment, TEST_SEGMENT_CAPACITY,
                                   &written) != JXSV_STATUS_OK)
    {
        return 0u;
    }
    return written;
}

/* ISO/IEC 21122-1:2022 A.4.4 Table A.7: with Cw > 0 a precinct is 8 x Cw x max(sx[i]) x 2^NL,x
 * sample positions wide, the rightmost narrower. 33 pixels in NL,x 1 are two precincts a row in
 * 4:2:2 (32 wide), three in 4:4:4 (16 wide). A slice that holds one precinct fewer a row ends
 * where its last precincts' headers should be. */
static int test_precinct_columns(void)
{
    static const struct
    {
        uint8_t chroma_factors;
        size_t precincts_per_row;
    } cases[] = {{0x21u, 2u}, {0x11u, 3u}};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    size_t index;

    config.stream.width = 33u;
    config.stream.height = 4u;
    frame[0].data = segment;
    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        const size_t per_row = cases[index].precincts_per_row;

        frame[0].size = build_column_segment(segment, 33u, cases[index].chroma_factors, per_row);
        CHECK(frame[0].size != 0u);
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
        CHECK(packetizer.field_slice_count[0] == 1u &&
              slices[0].size == 6u + 2u * per_row * 9u + 2u);
        frame[0].size =
            build_column_segment(segment, 33u, cases[index].chroma_factors, per_row - 1u);
        CHECK(frame[0].size != 0u);
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_TRUNCATED_INPUT);
    }
    return 0;
}

/* Lprc is a u(24) field of 1 to 2^20 - 1 (ISO/IEC 21122-1:2022 C.2 Table C.1): a precinct of
 * 65,537 bytes, whose length has its high byte set, is one precinct. */
static int test_long_precinct(void)
{
    static uint8_t segment[TEST_SEGMENT_CAPACITY + 65536u];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    const size_t lprc = 65537u;
    size_t size;

    config.stream.height = 8u;
    config.maximum_payload_size = 1400u;
    size =
        widen_first_precinct(segment, test_build_two_slice_segment(segment), sizeof(segment), lprc);
    CHECK(size != 0u);
    frame[0].data = segment;
    frame[0].size = size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
    CHECK(packetizer.field_slice_count[0] == 2u && slices[0].size == 6u + 8u + lprc + 9u &&
          slices[1].size == 6u + 2u * 9u + 2u);
    return 0;
}

/* The header unit is limited like a slice unit: 2048 packets fit, 2049 do not. A COM marker
 * segment (ISO/IEC 21122-1 A.4.10) before the first slice header lengthens it, at one data byte
 * a packet. */
static int test_header_unit_packet_limit(void)
{
    static uint8_t segment[TEST_SEGMENT_CAPACITY + UNIT_PACKET_LIMIT];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_span frame[2] = {{NULL, 0u}, {NULL, 0u}};
    const size_t header = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 72u;
    size_t extra;

    config.stream.height = 8u;
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u;
    for (extra = UNIT_PACKET_LIMIT - header; extra <= UNIT_PACKET_LIMIT - header + 1u; ++extra)
    {
        size_t size = test_build_two_slice_segment(segment);
        uint8_t *const com = segment + header;
        const size_t codestream_size = size + extra - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;

        CHECK(size != 0u);
        memmove(com + extra, com, size - header);
        memset(com, 0, extra);
        com[0] = 0xffu;
        com[1] = 0x15u;
        com[2] = (uint8_t)((extra - 2u) >> 8u);
        com[3] = (uint8_t)(extra - 2u);
        com[4] = 0x80u; /* Tcom: vendor-specific */
        size += extra;
        segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 12u] = (uint8_t)(codestream_size >> 8u);
        segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 13u] = (uint8_t)codestream_size;
        frame[0].data = segment;
        frame[0].size = size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        if (header + extra == UNIT_PACKET_LIMIT)
        {
            size_t packets = 0u;

            CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) == JXSV_STATUS_OK);
            CHECK(jxsv_packetizer_frame_packets(&packetizer, &packets) == JXSV_STATUS_OK &&
                  packets == UNIT_PACKET_LIMIT + slices[0].size + slices[1].size);
        }
        else
        {
            CHECK(jxsv_packetizer_begin_frame(&packetizer, frame, 1u) ==
                  JXSV_STATUS_LIMIT_EXCEEDED);
        }
    }
    return 0;
}

/* SEP numbers the slices of a field from 0, and 2047 is the header unit (RFC 9134 section 4.3), so
 * slice mode sends at most 2047 slices a field. Codestream mode does not count them. */
static int test_slice_count_limit(void)
{
    static uint8_t codestream[72u + 2048u * 24u + 2u];
    static uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + sizeof(codestream)];
    static jxsv_span slices[2048];
    uint8_t model[TEST_SEGMENT_CAPACITY];
    const jxsv_picture_segment_metadata metadata = test_metadata(0u);
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    size_t count;

    /* The 72-byte header and one 24-byte slice of two precincts, four lines. */
    CHECK(test_build_two_slice_segment(model) != 0u);
    for (count = 2047u; count <= 2048u; ++count)
    {
        const size_t size = 72u + count * 24u + 2u;
        jxsv_packetizer packetizer;
        jxsv_span frame = {segment, 0u};
        size_t index;

        memcpy(codestream, model + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE, 72u);
        for (index = 0u; index < count; ++index)
        {
            uint8_t *const slice = codestream + 72u + index * 24u;

            memcpy(slice, model + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 72u, 24u);
            slice[4] = (uint8_t)(index >> 8u);
            slice[5] = (uint8_t)index;
        }
        codestream[size - 2u] = 0xffu;
        codestream[size - 1u] = 0x11u;
        codestream[11] = (uint8_t)(size >> 16u);
        codestream[12] = (uint8_t)(size >> 8u);
        codestream[13] = (uint8_t)size;
        codestream[20] = (uint8_t)((count * 4u) >> 8u);
        codestream[21] = (uint8_t)(count * 4u);
        CHECK(jxsv_picture_segment_build(&metadata, codestream, size, segment, sizeof(segment),
                                         &frame.size) == JXSV_STATUS_OK);
        config.stream.height = (uint16_t)(count * 4u);
        config.stream.packetization_mode = JXSV_PACKETIZATION_SLICE;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 2048u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) ==
              (count == 2047u ? JXSV_STATUS_OK : JXSV_STATUS_LIMIT_EXCEEDED));
        config.stream.packetization_mode = JXSV_PACKETIZATION_CODESTREAM;
        CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    }
    return 0;
}

/* A precinct header has two bits for each band (ISO/IEC 21122-1:2022 C.2), rounded up to a byte: 9
 * bands take the 3 bytes that 12 do. */
static int test_precinct_header_rounding(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t *const codestream = segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;
    jxsv_span frame = {segment, test_build_two_slice_segment(segment)};
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;

    CHECK(frame.size == JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 122u && codestream[47] == 26u);
    memmove(codestream + 66u, codestream + 72u, 50u);
    codestream[47] = 20u;  /* Lwgt */
    codestream[13] = 116u; /* Lcod */
    frame.size -= 6u;
    config.stream.height = 8u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
    CHECK(slices[0].size == 24u && slices[1].size == 26u);
    return 0;
}

/* The longest Lprc is 2^20 - 1 (ISO/IEC 21122-1:2022 C.2 Table C.1). */
static int test_longest_precinct(void)
{
    static uint8_t segment[TEST_SEGMENT_CAPACITY + 0x100000u];
    jxsv_span slices[4];
    jxsv_packetizer_config config = test_packetizer_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    size_t lprc;

    config.stream.height = 8u;
    config.maximum_payload_size = 1400u;
    for (lprc = 0xfffffu; lprc <= 0x100000u; ++lprc)
    {
        jxsv_packetizer packetizer;
        const jxsv_span frame = {
            segment, widen_first_precinct(segment, test_build_two_slice_segment(segment),
                                          sizeof(segment), lprc)};

        CHECK(frame.size != 0u);
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) ==
              (lprc == 0xfffffu ? JXSV_STATUS_OK : JXSV_STATUS_INVALID_COMBINATION));
    }
    return 0;
}

int main(void)
{
    return run_progressive(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM) ||
           run_progressive(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE) ||
           run_progressive(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE) ||
           test_interlaced() || test_precinct_slice_indexing() || test_errors() ||
           test_stream_config_errors() || test_packetizer_config_errors() || test_cancel_frame() ||
           test_declared_size() || test_packet_count_remainder() || test_slice_count_limit() ||
           test_precinct_header_rounding() || test_longest_precinct() ||
           test_unavailable_timecode_packetization() || test_active_and_resource_limits() ||
           test_interlaced_field_boxes() || test_unknown_video_information_packetization() ||
           test_conformance_left_to_caller() || test_broken_precinct_lengths() ||
           test_packet_count_limits() || test_precinct_columns() || test_long_precinct() ||
           test_header_unit_packet_limit();
}
