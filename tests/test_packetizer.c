// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_common.h"

#include <string.h>

static int run_progressive(jxsv_transmission_mode transmission,
                           jxsv_packetization_mode packetization)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_slice slices[4];
    jxsv_stream_config config = test_config(transmission, packetization, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_packetizer packetizer;
    size_t segment_size = test_build_segment(segment, 0u, 16u, 0xaau);
    size_t count = 0u;
    size_t announced = 0u;

    CHECK(segment_size != 0u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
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
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t sizes[2];
    size_t markers = 0u;
    size_t count = 0u;
    size_t announced = 0u;

    sizes[0] = test_build_segment(first, 1u, 8u, 0xaau);
    sizes[1] = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(sizes[0] != 0u && sizes[1] != 0u);
    frame.picture_segment[0] = first;
    frame.picture_segment[1] = second;
    frame.picture_segment_size[0] = sizes[0];
    frame.picture_segment_size[1] = sizes[1];
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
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
    second[29] = 2u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_METADATA_MISMATCH);
    return 0;
}

static int test_errors(void)
{
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_ARBITRARY,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer = {0};
    jxsv_packetizer saved = packetizer;

    CHECK(jxsv_packetizer_init(NULL, &config, NULL, 0u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_INVALID_COMBINATION);
    CHECK(memcmp(&packetizer, &saved, sizeof(saved)) == 0);
    config.packetization_mode = JXSV_PACKETIZATION_SLICE;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_BUFFER_TOO_SMALL);
    CHECK(jxsv_packetizer_next(&packetizer, &(jxsv_packetizer_packet){0}) ==
          JXSV_STATUS_INVALID_ARGUMENT);

    /* Only a frame in progress has a packet count, and an error leaves the count untouched. */
    size_t count = 7u;
    config = test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                         JXSV_SCAN_PROGRESSIVE);
    CHECK(jxsv_packetizer_frame_packets(NULL, &count) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &count) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(count == 7u);

    /* A frame needs a picture segment for each field. */
    jxsv_frame frame = {0};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    CHECK(jxsv_packetizer_begin_frame(NULL, &frame) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_INVALID_ARGUMENT);
    frame.picture_segment[0] = segment;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_INVALID_ARGUMENT);
    return 0;
}

/* Both stream objects reject the same configurations, and leave the object unchanged. */
static jxsv_status init_both(const jxsv_stream_config *config)
{
    static jxsv_fragment fragments[64];
    static uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    static uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_slice slices[4];
    jxsv_packetizer packetizer = {0};
    jxsv_depacketizer depacketizer = {0};
    const jxsv_packetizer saved_packetizer = packetizer;
    const jxsv_depacketizer saved_depacketizer = depacketizer;
    const jxsv_status packetizer_status = jxsv_packetizer_init(&packetizer, config, slices, 4u);
    const jxsv_status depacketizer_status =
        jxsv_depacketizer_init(&depacketizer, config, fragments, 64u, fragment_bytes,
                               sizeof(fragment_bytes), reassembly, sizeof(reassembly));

    if (packetizer_status != depacketizer_status)
    {
        return (jxsv_status)-1;
    }
    if (packetizer_status != JXSV_STATUS_OK &&
        (memcmp(&packetizer, &saved_packetizer, sizeof(packetizer)) != 0 ||
         memcmp(&depacketizer, &saved_depacketizer, sizeof(depacketizer)) != 0))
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
    CHECK(init_both(NULL) == JXSV_STATUS_INVALID_ARGUMENT);

    config = valid;
    config.transmission_mode = (jxsv_transmission_mode)2;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.packetization_mode = (jxsv_packetization_mode)2;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.scan_mode = (jxsv_scan_mode)(JXSV_SCAN_PSF + 1);
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.initial_frame_counter = 32u; /* F is five bits */
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);

    /* The payload must hold more than the four-byte JPEG XS header. */
    config = valid;
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.maximum_picture_size = 0u;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.maximum_packets = 0u;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.maximum_slices = 0u;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    /* K=0 never splits a segment into slices, so it needs no slice bound. */
    config.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL;
    config.packetization_mode = JXSV_PACKETIZATION_CODESTREAM;
    CHECK(init_both(&config) == JXSV_STATUS_OK);
    config = valid;
    config.width = 0u;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    config = valid;
    config.height = 0u;
    CHECK(init_both(&config) == JXSV_STATUS_FIELD_OUT_OF_RANGE);

    /* T=0 needs slice packetization, and two fields need an even frame height. */
    config = valid;
    config.transmission_mode = JXSV_TRANSMISSION_ARBITRARY;
    config.packetization_mode = JXSV_PACKETIZATION_CODESTREAM;
    CHECK(init_both(&config) == JXSV_STATUS_INVALID_COMBINATION);
    config = valid;
    config.height = 13u;
    CHECK(init_both(&config) == JXSV_STATUS_INVALID_COMBINATION);
    config.scan_mode = JXSV_SCAN_PROGRESSIVE;
    CHECK(init_both(&config) == JXSV_STATUS_OK);
    config = valid;
    config.height = 14u;
    CHECK(init_both(&config) == JXSV_STATUS_OK);
    return 0;
}

static int test_unavailable_timecode_packetization(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_packetizer_packet packet;
    jxsv_frame frame = {0};
    size_t segment_size = test_build_segment(segment, 0u, 16u, 0xaau);

    CHECK(segment_size != 0u);
    memset(segment + 26u, 0, 4u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);
    return 0;
}

/* Payload mapping does not judge the codestream (RFC 9134 section 3.3 leaves that to the
 * decoder): a profile libjxsv does not know is sent in every mode, and only the opt-in
 * jxsv_picture_segment_check refuses it. */
static int test_conformance_left_to_caller(void)
{
    static const jxsv_transmission_mode transmissions[] = {
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_TRANSMISSION_SEQUENTIAL, JXSV_TRANSMISSION_ARBITRARY};
    static const jxsv_packetization_mode packetizations[] = {
        JXSV_PACKETIZATION_CODESTREAM, JXSV_PACKETIZATION_SLICE, JXSV_PACKETIZATION_SLICE};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    jxsv_slice slices[4];
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_view view;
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
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_RESERVED_VALUE);
    for (index = 0u; index < sizeof(transmissions) / sizeof(transmissions[0]); ++index)
    {
        const jxsv_stream_config config =
            test_config(transmissions[index], packetizations[index], JXSV_SCAN_PROGRESSIVE);
        jxsv_packetizer packetizer;
        jxsv_packetizer_packet packet;
        jxsv_frame frame = {0};
        jxsv_status status;
        size_t count = 0u;

        frame.picture_segment[0] = segment;
        frame.picture_segment_size[0] = segment_size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
        while ((status = jxsv_packetizer_next(&packetizer, &packet)) == JXSV_STATUS_OK)
        {
            ++count;
        }
        CHECK(status == JXSV_STATUS_DONE && count != 0u && packet.marker == 1u);
    }

    /* The boxes are the payload format's own, though: a jxpl that contradicts PIH is not sent. */
    segment[39] = 0x35u;
    {
        const jxsv_stream_config config = test_config(
            JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
        jxsv_packetizer packetizer;
        jxsv_frame frame = {0};

        frame.picture_segment[0] = segment;
        frame.picture_segment_size[0] = segment_size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_INVALID_COMBINATION);
    }
    return 0;
}

static int test_precinct_slice_indexing(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t sli_segment[TEST_SEGMENT_CAPACITY];
    jxsv_slice slices[4];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t size = test_build_two_slice_segment(segment);
    size_t sli_size = test_build_two_slice_segment(sli_segment);
    size_t slice_packets[2] = {0u, 0u};

    CHECK(size != 0u && sli_size == size);
    config.height = 8u;
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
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
    frame.picture_segment[0] = sli_segment;
    frame.picture_segment_size[0] = sli_size;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_UNSUPPORTED_PROFILE);
    sli_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 72u + 1u] = 0x20u;
    sli_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 96u + 1u] = 0x21u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_INVALID_COMBINATION);

    /* The second SLH starts at codestream offset 96; Yslh is slice ordinal 1. */
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = size;
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 96u + 5u] = 3u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_INVALID_COMBINATION);

    /* Three precinct rows in slices of two: the last slice holds the one row left. */
    size = test_build_sliced_segment(segment, 3u);
    CHECK(size != 0u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = size;
    config.height = 6u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    CHECK(packetizer.field_slice_count[0] == 2u && slices[0].size == 6u + 2u * 9u &&
          slices[1].size == 6u + 9u + 2u);
    return 0;
}

static int test_active_and_resource_limits(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t two_slice[TEST_SEGMENT_CAPACITY];
    jxsv_slice slices[4];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t size = test_build_segment(segment, 0u, 16u, 0xaau);
    size_t two_slice_size = test_build_two_slice_segment(two_slice);

    CHECK(size != 0u && two_slice_size != 0u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_INVALID_ARGUMENT);

    config.maximum_picture_size = size - 1u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_LIMIT_EXCEEDED);

    config.maximum_picture_size = TEST_SEGMENT_CAPACITY;
    config.maximum_packets = 3u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_LIMIT_EXCEEDED);

    frame.picture_segment[0] = two_slice;
    frame.picture_segment_size[0] = two_slice_size;
    config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    config.height = 8u;
    config.maximum_slices = 2u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 2u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK &&
          packetizer.field_slice_count[0] == 2u);
    /* Storage for one slice: the segment's second is refused, and nothing is written past the
     * storage. */
    config.maximum_slices = 1u;
    slices[1].data = two_slice;
    slices[1].size = 12345u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 1u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_LIMIT_EXCEEDED);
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
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {{first, second}, {0u, 0u}};

    brighter.maximum_frame_average_light_level = 401u;
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    frame.picture_segment_size[0] = test_build_segment_with_display(first, 1u, 8u, 0xaau, &display);
    frame.picture_segment_size[1] =
        test_build_segment_with_display(second, 1u, 8u, 0xbbu, &display);
    CHECK(frame.picture_segment_size[0] != 0u && frame.picture_segment_size[1] != 0u);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    frame.picture_segment_size[1] =
        test_build_segment_with_display(second, 1u, 8u, 0xbbu, &brighter);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_METADATA_MISMATCH);
    frame.picture_segment_size[1] = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_METADATA_MISMATCH);
    return 0;
}

/* A segment that leaves frat and schar unknown (ISO/IEC 21122-3 A.5.3.2) is sent in a progressive
 * stream. frat = 0 also leaves Interlace_Mode 0, progressive, which an interlaced stream's
 * fields cannot carry (RFC 9134 section 3.4). */
static int test_unknown_video_information_packetization(void)
{
    uint8_t first[TEST_SEGMENT_CAPACITY];
    uint8_t second[TEST_SEGMENT_CAPACITY];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_packetizer_packet packet;
    jxsv_frame frame = {{first, second}, {0u, 0u}};

    frame.picture_segment_size[0] = test_build_segment(first, 0u, 16u, 0xaau);
    CHECK(frame.picture_segment_size[0] != 0u);
    memset(first + 20u, 0, 6u); /* frat and schar */
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_next(&packetizer, &packet) == JXSV_STATUS_OK);

    config = test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                         JXSV_SCAN_INTERLACED);
    frame.picture_segment_size[0] = test_build_segment(first, 1u, 8u, 0xaau);
    frame.picture_segment_size[1] = test_build_segment(second, 1u, 8u, 0xbbu);
    CHECK(frame.picture_segment_size[0] != 0u && frame.picture_segment_size[1] != 0u);
    memset(first + 20u, 0, 4u);
    memset(second + 20u, 0, 4u);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_METADATA_MISMATCH);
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
    jxsv_slice slices[4];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    int index;

    config.height = 8u;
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
        frame.picture_segment[0] = segment;
        frame.picture_segment_size[0] = size;
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == expected[index]);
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
    jxsv_slice slices[4];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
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
    config.maximum_picture_size = sizeof(large);
    config.maximum_packets = SIZE_MAX;
    config.height = 1u;
    frame.picture_segment[0] = large;
    frame.picture_segment_size[0] = sizeof(large);
    CHECK(jxsv_packetizer_init(&packetizer, &config, NULL, 0u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_LIMIT_EXCEEDED);
    /* One byte less fits: move EOC forward and shorten Lcod. */
    large[sizeof(large) - 3u] = 0xffu;
    large[sizeof(large) - 2u] = 0x11u;
    large[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 13u] = (uint8_t)(codestream_size - 1u);
    frame.picture_segment_size[0] = sizeof(large) - 1u;
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &packets) == JXSV_STATUS_OK &&
          packets == SEGMENT_PACKET_LIMIT);

    /* A slice unit of SLH (6 bytes), the widened precinct (8 + Lprc), and a 9-byte precinct. */
    config.packetization_mode = JXSV_PACKETIZATION_SLICE;
    config.height = 8u;
    for (lprc = 2025u; lprc <= 2026u; ++lprc)
    {
        size = widen_first_precinct(segment, test_build_two_slice_segment(segment), sizeof(segment),
                                    lprc);
        CHECK(size != 0u);
        frame.picture_segment[0] = segment;
        frame.picture_segment_size[0] = size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        if (lprc == 2025u)
            CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK &&
                  slices[0].size == UNIT_PACKET_LIMIT);
        else
            CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_LIMIT_EXCEEDED);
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
        metadata.sampling_structure = 1u;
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
    jxsv_slice slices[4];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    size_t index;

    config.width = 33u;
    config.height = 4u;
    frame.picture_segment[0] = segment;
    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        const size_t per_row = cases[index].precincts_per_row;

        frame.picture_segment_size[0] =
            build_column_segment(segment, 33u, cases[index].chroma_factors, per_row);
        CHECK(frame.picture_segment_size[0] != 0u);
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
        CHECK(packetizer.field_slice_count[0] == 1u &&
              slices[0].size == 6u + 2u * per_row * 9u + 2u);
        frame.picture_segment_size[0] =
            build_column_segment(segment, 33u, cases[index].chroma_factors, per_row - 1u);
        CHECK(frame.picture_segment_size[0] != 0u);
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_TRUNCATED_INPUT);
    }
    return 0;
}

/* Lprc is a u(24) field of 1 to 2^20 - 1 (ISO/IEC 21122-1:2022 C.2 Table C.1): a precinct of
 * 65,537 bytes, whose length has its high byte set, is one precinct. */
static int test_long_precinct(void)
{
    static uint8_t segment[TEST_SEGMENT_CAPACITY + 65536u];
    jxsv_slice slices[4];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    const size_t lprc = 65537u;
    size_t size;

    config.height = 8u;
    config.maximum_payload_size = 1400u;
    config.maximum_picture_size = sizeof(segment);
    size =
        widen_first_precinct(segment, test_build_two_slice_segment(segment), sizeof(segment), lprc);
    CHECK(size != 0u);
    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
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
    jxsv_slice slices[4];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_packetizer packetizer;
    jxsv_frame frame = {0};
    const size_t header = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 72u;
    size_t extra;

    config.height = 8u;
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u;
    config.maximum_picture_size = sizeof(segment);
    config.maximum_packets = SIZE_MAX;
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
        frame.picture_segment[0] = segment;
        frame.picture_segment_size[0] = size;
        CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 4u) == JXSV_STATUS_OK);
        if (header + extra == UNIT_PACKET_LIMIT)
        {
            size_t packets = 0u;

            CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
            CHECK(jxsv_packetizer_frame_packets(&packetizer, &packets) == JXSV_STATUS_OK &&
                  packets == UNIT_PACKET_LIMIT + slices[0].size + slices[1].size);
        }
        else
        {
            CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_LIMIT_EXCEEDED);
        }
    }
    return 0;
}

int main(void)
{
    return run_progressive(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM) ||
           run_progressive(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE) ||
           run_progressive(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE) ||
           test_interlaced() || test_precinct_slice_indexing() || test_errors() ||
           test_stream_config_errors() || test_unavailable_timecode_packetization() ||
           test_active_and_resource_limits() || test_interlaced_field_boxes() ||
           test_unknown_video_information_packetization() || test_conformance_left_to_caller() ||
           test_broken_precinct_lengths() || test_packet_count_limits() ||
           test_precinct_columns() || test_long_precinct() || test_header_unit_packet_limit();
}
