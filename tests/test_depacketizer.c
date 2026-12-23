// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_common.h"

#include <stdlib.h>
#include <string.h>

typedef struct stored_packet
{
    jxsv_packetizer_packet packet;
} stored_packet;

static size_t packetize(const jxsv_stream_config *config, const jxsv_frame *frame,
                        stored_packet *packets, size_t capacity)
{
    jxsv_packetizer packetizer;
    jxsv_slice slices[8];
    size_t count = 0u;

    if (jxsv_packetizer_init(&packetizer, config, slices, 8u) != JXSV_STATUS_OK ||
        jxsv_packetizer_begin_frame(&packetizer, frame) != JXSV_STATUS_OK)
        return 0u;
    while (count < capacity)
    {
        const jxsv_status status = jxsv_packetizer_next(&packetizer, &packets[count].packet);
        if (status == JXSV_STATUS_DONE)
            return count;
        if (status != JXSV_STATUS_OK)
            return 0u;
        ++count;
    }
    return 0u;
}

static jxsv_status push_stored(jxsv_depacketizer *depacketizer, const stored_packet *stored,
                               uint16_t sequence, uint32_t timestamp,
                               jxsv_depacketizer_result *result)
{
    uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE + TEST_SEGMENT_CAPACITY];
    jxsv_depacketizer_packet packet;

    memcpy(payload, stored->packet.payload_header, JXSV_PAYLOAD_HEADER_SIZE);
    memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, stored->packet.data, stored->packet.data_size);
    packet.payload = payload;
    packet.payload_size = JXSV_PAYLOAD_HEADER_SIZE + stored->packet.data_size;
    packet.sequence_number = sequence;
    packet.timestamp = timestamp;
    packet.marker = stored->packet.marker;
    return jxsv_depacketizer_push(depacketizer, &packet, result);
}

/* With a display, every segment's jpvs holds a dmon box, so the boxes before the codestream
 * are longer than the minimum prefix. */
static int run_roundtrip_with_display(jxsv_transmission_mode transmission,
                                      jxsv_packetization_mode packetization, jxsv_scan_mode scan,
                                      const jxsv_mastering_display *display)
{
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    size_t order[32];
    jxsv_stream_config config = test_config(transmission, packetization, scan);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t field_count = scan == JXSV_SCAN_PROGRESSIVE ? 1u : 2u;
    size_t packet_count;
    size_t index;
    size_t completions = 0u;
    uint16_t sequence = UINT16_MAX - 4u;

    for (index = 0u; index < field_count; ++index)
    {
        frame.picture_segment_size[index] = test_build_segment_with_display(
            segments[index], (uint8_t)(scan == JXSV_SCAN_PROGRESSIVE ? 0u : 1u),
            scan == JXSV_SCAN_PROGRESSIVE ? 16u : 8u, (uint8_t)(0xaau + index), display);
        CHECK(frame.picture_segment_size[index] != 0u);
        frame.picture_segment[index] = segments[index];
    }
    packet_count = packetize(&config, &frame, packets, sizeof(packets) / sizeof(packets[0]));
    CHECK(packet_count != 0u);
    for (index = 0u; index < packet_count; ++index)
        order[index] = index;
    if (transmission == JXSV_TRANSMISSION_ARBITRARY)
    {
        for (index = 0u; index + 1u < packet_count; ++index)
            order[index] = packet_count - index - 2u;
        order[packet_count - 1u] = packet_count - 1u; /* Marker remains last. */
    }
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < packet_count; ++index)
    {
        const stored_packet *stored = &packets[order[index]];
        const uint32_t timestamp = 100u + stored->packet.field_index;
        jxsv_status status = push_stored(&depacketizer, stored, sequence++, timestamp, &result);

        if (index == 0u)
        {
            CHECK(push_stored(&depacketizer, stored, (uint16_t)(sequence - 1u), timestamp,
                              &result) == JXSV_STATUS_DUPLICATE_PACKET);
        }
        if (stored->packet.marker != 0u)
        {
            const size_t field = stored->packet.field_index;
            CHECK(status == JXSV_STATUS_COMPLETE && result.field_index == field &&
                  result.f_counter == 31u && result.timestamp == timestamp &&
                  result.metadata_mismatches == 0u &&
                  result.picture_segment_size == frame.picture_segment_size[field] &&
                  memcmp(result.picture_segment, frame.picture_segment[field],
                         result.picture_segment_size) == 0 &&
                  result.frame_complete == (uint8_t)(field + 1u == field_count));
            /* A field sent in natural order is returned in place; a T=0 field sent out of
             * order is reassembled into the caller's buffer. */
            CHECK(result.picture_segment ==
                  (transmission == JXSV_TRANSMISSION_SEQUENTIAL ? fragment_bytes : reassembly));
            ++completions;
        }
        else
        {
            CHECK(status == JXSV_STATUS_IN_PROGRESS);
        }
    }
    CHECK(completions == field_count);
    return 0;
}

static int run_roundtrip(jxsv_transmission_mode transmission, jxsv_packetization_mode packetization,
                         jxsv_scan_mode scan)
{
    const jxsv_mastering_display display = test_mastering_display();

    return run_roundtrip_with_display(transmission, packetization, scan, NULL) ||
           run_roundtrip_with_display(transmission, packetization, scan, &display);
}

/* Builds both fields of an interlaced frame, with a dmon box when display is not NULL. */
static int build_interlaced_frame(uint8_t segments[2][TEST_SEGMENT_CAPACITY], jxsv_frame *frame,
                                  const jxsv_mastering_display *display)
{
    size_t index;

    for (index = 0u; index < 2u; ++index)
    {
        frame->picture_segment_size[index] = test_build_segment_with_display(
            segments[index], 1u, 8u, (uint8_t)(0xaau + index), display);
        CHECK(frame->picture_segment_size[index] != 0u);
        frame->picture_segment[index] = segments[index];
    }
    return 0;
}

/* Appends a box of another type, filled with zeros, to the jpvs superbox of a built segment. */
static int append_unknown_child(uint8_t *segment, size_t *size, uint32_t box_size)
{
    const size_t jpvs_size = ((size_t)segment[0] << 24u) | ((size_t)segment[1] << 16u) |
                             ((size_t)segment[2] << 8u) | segment[3];
    const size_t grown = jpvs_size + box_size;

    CHECK(box_size >= 8u && box_size <= TEST_SEGMENT_CAPACITY - *size);
    memmove(segment + grown, segment + jpvs_size, *size - jpvs_size);
    memset(segment + jpvs_size, 0, box_size);
    segment[jpvs_size + 2u] = (uint8_t)(box_size >> 8u);
    segment[jpvs_size + 3u] = (uint8_t)box_size;
    memcpy(segment + jpvs_size + 4u, "xbox", 4u);
    segment[2] = (uint8_t)(grown >> 8u);
    segment[3] = (uint8_t)grown;
    *size += box_size;
    return 0;
}

/* Pushes the packets of one field and returns the status of the last; a packet before the
 * marker that does not leave the field in progress ends the push early. */
static jxsv_status push_field(jxsv_depacketizer *depacketizer, const stored_packet *packets,
                              size_t count, uint8_t field, uint32_t timestamp, uint16_t *sequence,
                              jxsv_depacketizer_result *result)
{
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;
    size_t index;

    for (index = 0u; index < count; ++index)
    {
        if (packets[index].packet.field_index != field)
            continue;
        status = push_stored(depacketizer, &packets[index], (*sequence)++, timestamp, result);
        if (packets[index].packet.marker == 0u && status != JXSV_STATUS_IN_PROGRESS)
            return status;
    }
    return status;
}

/* Sends the first field of first_frame, then the second field of second_frame, and expects the
 * statuses at their markers. */
static int expect_field_statuses(const jxsv_frame *first_frame, const jxsv_frame *second_frame,
                                 jxsv_status first_status, jxsv_status second_status)
{
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet first_packets[64];
    stored_packet second_packets[64];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t first_count = packetize(&config, first_frame, first_packets, 64u);
    size_t second_count = packetize(&config, second_frame, second_packets, 64u);
    uint16_t sequence = 0u;

    CHECK(first_count != 0u && second_count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_field(&depacketizer, first_packets, first_count, 0u, 100u, &sequence, &result) ==
          first_status);
    if (first_status == JXSV_STATUS_COMPLETE)
    {
        CHECK(push_field(&depacketizer, second_packets, second_count, 1u, 101u, &sequence,
                         &result) == second_status);
    }
    return 0;
}

/* Sends one two-field frame, each field at its own timestamp, into a new depacketizer, and keeps
 * the status at each field's marker. With other_counter the second field comes from a frame
 * with another F counter. */
static int send_two_fields(jxsv_scan_mode scan, uint32_t first_timestamp, uint32_t second_timestamp,
                           int other_counter, jxsv_status statuses[2],
                           jxsv_depacketizer_result *result)
{
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    stored_packet other_packets[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, scan);
    jxsv_stream_config other_config = config;
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    size_t count;
    uint16_t sequence = 0u;

    other_config.initial_frame_counter = 0u;
    CHECK(build_interlaced_frame(segments, &frame, NULL) == 0);
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count != 0u && packetize(&other_config, &frame, other_packets, 64u) == count);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    statuses[0] = push_field(&depacketizer, packets, count, 0u, first_timestamp, &sequence, result);
    statuses[1] = push_field(&depacketizer, other_counter != 0 ? other_packets : packets, count, 1u,
                             second_timestamp, &sequence, result);
    return 0;
}

/* SMPTE ST 2110-10:2022 7.6.1: both segments of a PsF frame carry the same timestamp, and the
 * second interlaced field is half a frame period later (1,800 at 90 kHz and 25 frames/s).
 * RFC 9134 section 4.2 as published gave both fields the frame's timestamp; erratum 6752 lets
 * them differ. A second field earlier than the first is a discontinuity. */
static int test_field_timestamps(void)
{
    jxsv_status statuses[2];
    jxsv_depacketizer_result result = {0};

    CHECK(send_two_fields(JXSV_SCAN_PSF, 100u, 100u, 0, statuses, &result) == 0);
    CHECK(statuses[0] == JXSV_STATUS_COMPLETE && statuses[1] == JXSV_STATUS_COMPLETE &&
          result.field_index == 1u && result.frame_complete == 1u && result.timestamp == 100u);
    CHECK(send_two_fields(JXSV_SCAN_INTERLACED, 100u, 1900u, 0, statuses, &result) == 0);
    CHECK(statuses[0] == JXSV_STATUS_COMPLETE && statuses[1] == JXSV_STATUS_COMPLETE &&
          result.frame_complete == 1u && result.timestamp == 1900u);
    CHECK(send_two_fields(JXSV_SCAN_INTERLACED, 100u, 100u, 0, statuses, &result) == 0);
    CHECK(statuses[0] == JXSV_STATUS_COMPLETE && statuses[1] == JXSV_STATUS_COMPLETE &&
          result.frame_complete == 1u);
    CHECK(send_two_fields(JXSV_SCAN_INTERLACED, 100u, 99u, 0, statuses, &result) == 0);
    CHECK(statuses[0] == JXSV_STATUS_COMPLETE && statuses[1] == JXSV_STATUS_DISCONTINUITY);
    CHECK(send_two_fields(JXSV_SCAN_PSF, 100u, 99u, 0, statuses, &result) == 0);
    CHECK(statuses[0] == JXSV_STATUS_COMPLETE && statuses[1] == JXSV_STATUS_DISCONTINUITY);
    return 0;
}

/* RFC 9134 section 4.3: F identifies the frame a packet belongs to, so both fields of one frame
 * carry the same F. */
static int test_field_frame_counter(void)
{
    jxsv_status statuses[2];
    jxsv_depacketizer_result result = {0};

    CHECK(send_two_fields(JXSV_SCAN_INTERLACED, 100u, 1900u, 1, statuses, &result) == 0);
    CHECK(statuses[0] == JXSV_STATUS_COMPLETE && statuses[1] == JXSV_STATUS_DISCONTINUITY);
    return 0;
}

/* RFC 9134 section 3.4: both fields of a frame carry byte-identical boxes. The second field's
 * packets come from a frame whose boxes differ, which the packetizer itself would refuse. */
static int expect_field_box_mismatch(const jxsv_mastering_display *first,
                                     const jxsv_mastering_display *second)
{
    uint8_t first_segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t second_segments[2][TEST_SEGMENT_CAPACITY];
    jxsv_frame first_frame = {0};
    jxsv_frame second_frame = {0};

    CHECK(build_interlaced_frame(first_segments, &first_frame, first) == 0 &&
          build_interlaced_frame(second_segments, &second_frame, second) == 0);
    CHECK(expect_field_statuses(&first_frame, &second_frame, JXSV_STATUS_COMPLETE,
                                JXSV_STATUS_METADATA_MISMATCH) == 0);
    return 0;
}

static int test_field_box_mismatch(void)
{
    const jxsv_mastering_display display = test_mastering_display();
    jxsv_mastering_display brighter = display;
    uint8_t first_segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t second_segments[2][TEST_SEGMENT_CAPACITY];
    jxsv_frame first_frame = {0};
    jxsv_frame second_frame = {0};

    brighter.maximum_content_light_level = 1001u;
    CHECK(expect_field_box_mismatch(&display, &brighter) == 0 &&
          expect_field_box_mismatch(&display, NULL) == 0 &&
          expect_field_box_mismatch(NULL, &display) == 0);

    /* PREC differs: readers ignore it (ISO/IEC 21122-3 A.5.4.3), but the bytes differ. */
    CHECK(build_interlaced_frame(first_segments, &first_frame, NULL) == 0 &&
          build_interlaced_frame(second_segments, &second_frame, NULL) == 0);
    second_segments[0][51] = 1u;
    second_segments[1][51] = 1u;
    CHECK(expect_field_statuses(&first_frame, &second_frame, JXSV_STATUS_COMPLETE,
                                JXSV_STATUS_METADATA_MISMATCH) == 0);

    /* The boxes' layout sizes the prefix, so the fields' boxes are compared even when a
     * codestream header fails: SOC becomes EOC in both fields, after packetizing. */
    {
        uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
        jxsv_fragment fragments[64];
        stored_packet first_packets[64];
        stored_packet second_packets[64];
        const jxsv_stream_config config = test_config(
            JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
        jxsv_depacketizer depacketizer;
        jxsv_depacketizer_result result = {0};
        const size_t soc = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 1u;
        size_t first_count;
        size_t second_count;
        uint16_t sequence = 0u;
        uint8_t prec;

        for (prec = 0u; prec <= 1u; ++prec)
        {
            CHECK(build_interlaced_frame(first_segments, &first_frame, NULL) == 0 &&
                  build_interlaced_frame(second_segments, &second_frame, NULL) == 0);
            first_count = packetize(&config, &first_frame, first_packets, 64u);
            second_count = packetize(&config, &second_frame, second_packets, 64u);
            CHECK(first_count != 0u && second_count != 0u);
            first_segments[0][soc] = 0x11u;
            second_segments[1][soc] = 0x11u;
            second_segments[1][51] = prec;
            CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                         sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
            CHECK(push_field(&depacketizer, first_packets, first_count, 0u, 100u, &sequence,
                             &result) == JXSV_STATUS_COMPLETE &&
                  result.codestream_status == JXSV_STATUS_INVALID_COMBINATION);
            CHECK(push_field(&depacketizer, second_packets, second_count, 1u, 101u, &sequence,
                             &result) ==
                  (prec == 0u ? JXSV_STATUS_COMPLETE : JXSV_STATUS_METADATA_MISMATCH));
        }
    }
    return 0;
}

/* The depacketizer keeps up to JXSV_FIELD_PREFIX_CAPACITY bytes of the first field's prefix to
 * compare the second field's with; a longer prefix in a two-field stream is a limit. */
static int test_field_prefix_capacity(void)
{
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    jxsv_frame frame = {0};
    const uint32_t fitting = JXSV_FIELD_PREFIX_CAPACITY - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;
    size_t index;

    CHECK(build_interlaced_frame(segments, &frame, NULL) == 0);
    for (index = 0u; index < 2u; ++index)
    {
        CHECK(append_unknown_child(segments[index], &frame.picture_segment_size[index], fitting) ==
              0);
    }
    CHECK(expect_field_statuses(&frame, &frame, JXSV_STATUS_COMPLETE, JXSV_STATUS_COMPLETE) == 0);
    CHECK(build_interlaced_frame(segments, &frame, NULL) == 0);
    for (index = 0u; index < 2u; ++index)
    {
        CHECK(append_unknown_child(segments[index], &frame.picture_segment_size[index],
                                   fitting + 1u) == 0);
    }
    CHECK(expect_field_statuses(&frame, &frame, JXSV_STATUS_LIMIT_EXCEEDED,
                                JXSV_STATUS_LIMIT_EXCEEDED) == 0);
    return 0;
}

static int test_discontinuities(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count == 16u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], 1u, 1u, &result) == JXSV_STATUS_IN_PROGRESS);
    segment[0] ^= 1u;
    CHECK(push_stored(&depacketizer, &packets[0], 1u, 1u, &result) == JXSV_STATUS_DISCONTINUITY);
    segment[0] ^= 1u;
    CHECK(push_stored(&depacketizer, &packets[0], 2u, 1u, &result) == JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &packets[1], 4u, 1u, &result) == JXSV_STATUS_PACKET_LOSS);
    CHECK(push_stored(&depacketizer, &packets[0], 5u, 2u, &result) == JXSV_STATUS_IN_PROGRESS);
    packets[0].packet.payload_header[0] ^= 0x08u;
    CHECK(push_stored(&depacketizer, &packets[1], 6u, 2u, &result) == JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &packets[0], 7u, 2u, &result) == JXSV_STATUS_RESERVED_VALUE);

    packets[0].packet.payload_header[0] ^= 0x08u;
    config.maximum_payload_size = 19u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], 6u, 3u, &result) == JXSV_STATUS_LIMIT_EXCEEDED);

    config.maximum_payload_size = 20u;
    config.maximum_packets = 1u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], 7u, 4u, &result) == JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &packets[1], 8u, 4u, &result) == JXSV_STATUS_LIMIT_EXCEEDED);
    CHECK(push_stored(&depacketizer, &packets[0], 9u, 5u, &result) == JXSV_STATUS_IN_PROGRESS);
    return 0;
}

/* RFC 9134 section 4.3: in codestream mode L and M have identical values in each packet. */
static int test_codestream_last_matches_marker(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    CHECK(packetize(&config, &frame, packets, 32u) == 16u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], 0u, 1u, &result) == JXSV_STATUS_IN_PROGRESS);
    packets[1].packet.payload_header[0] |= 0x20u; /* L = 1 with M = 0 */
    CHECK(push_stored(&depacketizer, &packets[1], 1u, 1u, &result) ==
          JXSV_STATUS_INVALID_COMBINATION);
    return 0;
}

/* RFC 3550 A.1: a packet more than MAX_MISORDER (100) behind the expected sequence number is not
 * late. docs/api.md reports such a backward jump as DISCONTINUITY and a forward jump as
 * PACKET_LOSS. */
static int test_backward_sequence_jump(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    CHECK(packetize(&config, &frame, packets, 32u) == 16u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], 1000u, 1u, &result) == JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &packets[1], 800u, 1u, &result) == JXSV_STATUS_DISCONTINUITY);
    return 0;
}

/* Sends a T=0 two-slice field with the marker on the given packets, in reverse order except that
 * last_sent goes last. Packets before the first marked one are accepted, that one fails with
 * at_marker, and the rest belong to the dropped field. The same field correctly marked is
 * then delivered. */
static int expect_field_not_delivered(const size_t *marked, size_t marked_count, size_t last_sent,
                                      jxsv_status at_marker)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    stored_packet proper[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    jxsv_status expected = JXSV_STATUS_IN_PROGRESS;
    uint16_t sequence = 0u;
    size_t count;
    size_t index;

    config.maximum_payload_size = 24u;
    config.height = 8u;
    frame.picture_segment_size[0] = test_build_two_slice_segment(segment);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count == 11u && packets[10].packet.marker == 1u);
    memcpy(proper, packets, count * sizeof(packets[0]));
    for (index = 0u; index < count; ++index)
        packets[index].packet.marker = 0u;
    for (index = 0u; index < marked_count; ++index)
    {
        /* M = 1 needs L = 1; tests/test_rfc9134_wire_vectors.c lists which packets end a unit. */
        CHECK((packets[marked[index]].packet.payload_header[0] & 0x20u) != 0u);
        packets[marked[index]].packet.marker = 1u;
    }
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
    {
        /* Reverse order, with last_sent moved to the end. */
        const size_t reversed = count - 1u - index;
        const size_t packet = index + 1u == count     ? last_sent
                              : reversed <= last_sent ? reversed - 1u
                                                      : reversed;
        const jxsv_status status =
            push_stored(&depacketizer, &packets[packet], sequence++, 55u, &result);

        if (expected == JXSV_STATUS_IN_PROGRESS && packets[packet].packet.marker != 0u)
        {
            CHECK(status == at_marker);
            expected = JXSV_STATUS_IGNORED_PACKET;
        }
        else
            CHECK(status == expected);
    }
    CHECK(expected == JXSV_STATUS_IGNORED_PACKET);
    /* Packet 10, which carries the marker, goes last. */
    for (index = 0u; index < count; ++index)
        CHECK(push_stored(&depacketizer, &proper[index + 1u == count ? 10u : 9u - index],
                          sequence++, 56u, &result) ==
              (index + 1u == count ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
    CHECK(result.picture_segment_size == frame.picture_segment_size[0] &&
          memcmp(result.picture_segment, segment, result.picture_segment_size) == 0);
    return 0;
}

/* RFC 9134 section 4.2 sets M = 1 only on the last packet of a field, and Figure 8 places it, for
 * T=0, on the packet that ends the last slice with EOC. Packet 8 ends slice 0 and packet 10 ends
 * slice 1. With markers on both, packet 8's marker arrives first and ends a field that is still
 * missing packets. With the marker on packet 8 alone, sent last, every packet is present and the
 * marker is in the wrong place. Whether the marked packet must also be sent last is not
 * specified; see the ledger. */
static int test_marker_on_final_slice(void)
{
    static const size_t both[] = {8u, 10u};
    static const size_t first_slice[] = {8u};

    return expect_field_not_delivered(both, 2u, 10u, JXSV_STATUS_PACKET_LOSS) ||
           expect_field_not_delivered(first_slice, 1u, 8u, JXSV_STATUS_DISCONTINUITY);
}

/* ISO/IEC 21122-3:2019 A.5.3.2 counts tcod frames from 1, but VSF TR-08:2026 8.1.2.5 says a
 * receiver need not use tcod. A field whose time code has frame count 0 is delivered. */
static int test_timecode_frame_zero(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;
    size_t count;
    size_t index;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    CHECK(frame.picture_segment_size[0] != 0u);
    segment[26] = 10u; /* tcod 10:00:00:00 */
    memset(segment + 27u, 0, 3u);
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count == 16u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], (uint16_t)index, 1u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE &&
          result.picture_segment_size == frame.picture_segment_size[0] &&
          memcmp(result.picture_segment, segment, result.picture_segment_size) == 0);
    return 0;
}

static int test_two_slice_arbitrary(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    size_t transmitted;

    config.height = 8u;
    frame.picture_segment_size[0] = test_build_two_slice_segment(segment);
    frame.picture_segment[0] = segment;
    CHECK(frame.picture_segment_size[0] != 0u);
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count > 3u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (transmitted = 0u; transmitted < count; ++transmitted)
    {
        const size_t index = transmitted + 1u < count ? count - transmitted - 2u : count - 1u;
        const jxsv_status status =
            push_stored(&depacketizer, &packets[index], (uint16_t)transmitted, 55u, &result);

        CHECK(status ==
              (transmitted + 1u == count ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.picture_segment_size == frame.picture_segment_size[0] &&
          memcmp(result.picture_segment, segment, result.picture_segment_size) == 0);
    return 0;
}

/* RFC 9134 section 4.2: the timestamp increases only when a new frame begins. A frame whose two
 * fields share one timestamp, as section 4.2 had them before erratum 6752, is delivered; the
 * next frame repeating that timestamp is a discontinuity. */
static int test_interlaced_timestamps(void)
{
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    stored_packet next_packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_stream_config next_config;
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    size_t index;

    for (index = 0u; index < 2u; ++index)
    {
        frame.picture_segment_size[index] =
            test_build_segment(segments[index], 1u, 8u, (uint8_t)(0xaau + index));
        frame.picture_segment[index] = segments[index];
    }
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
    {
        const jxsv_status status =
            push_stored(&depacketizer, &packets[index], (uint16_t)index, 100u, &result);
        CHECK(status == (packets[index].packet.marker != 0u ? JXSV_STATUS_COMPLETE
                                                            : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.frame_complete == 1u && result.field_index == 1u && result.timestamp == 100u);
    next_config = config;
    next_config.initial_frame_counter = 0u;
    count = packetize(&next_config, &frame, next_packets, 32u);
    CHECK(count != 0u);
    CHECK(push_stored(&depacketizer, &next_packets[0], (uint16_t)count, 100u, &result) ==
          JXSV_STATUS_DISCONTINUITY);
    for (index = 0u; index < count; ++index)
    {
        const uint32_t timestamp = 200u + next_packets[index].packet.field_index;
        const jxsv_status status = push_stored(&depacketizer, &next_packets[index],
                                               (uint16_t)(index + 100u), timestamp, &result);

        /* The sequence gap is reported by the packet that reveals it, which is kept because
         * it begins the next frame. */
        CHECK(status == (next_packets[index].packet.marker != 0u ? JXSV_STATUS_COMPLETE
                         : index == 0u                           ? JXSV_STATUS_PACKET_LOSS
                                                                 : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.frame_complete == 1u && result.f_counter == 0u && result.field_index == 1u);
    return 0;
}

static int test_slice_counter_boundaries(void)
{
    uint8_t fragment_bytes[1];
    uint8_t reassembly[1];
    uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE];
    jxsv_fragment *fragments = malloc(2049u * sizeof(*fragments));
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result;
    jxsv_depacketizer_packet packet = {
        .payload = payload,
        .payload_size = sizeof(payload),
        .timestamp = 1u,
    };
    jxsv_payload_header header = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode = JXSV_PACKETIZATION_SLICE,
        .sep_counter = 2047u,
    };
    size_t position;

    CHECK(fragments != NULL);
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u;
    config.maximum_picture_size = 1u;
    config.maximum_packets = 2049u;
    config.maximum_slices = 1u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 2049u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (position = 0u; position <= 2047u; ++position)
    {
        header.p_counter = (uint16_t)position;
        packet.sequence_number = (uint16_t)position;
        CHECK(jxsv_payload_header_serialize(&header, payload, sizeof(payload)) == JXSV_STATUS_OK);
        CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_IN_PROGRESS);
    }
    header.sep_counter = 0u;
    header.p_counter = 0u;
    packet.sequence_number = 2048u;
    CHECK(jxsv_payload_header_serialize(&header, payload, sizeof(payload)) == JXSV_STATUS_OK);
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_LIMIT_EXCEEDED);

    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 2049u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    header.sep_counter = 2047u;
    header.last_packet_in_unit = 1u;
    packet.sequence_number = 0u;
    CHECK(jxsv_payload_header_serialize(&header, payload, sizeof(payload)) == JXSV_STATUS_OK);
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_IN_PROGRESS);
    header.sep_counter = 0u;
    header.last_packet_in_unit = 0u;
    packet.sequence_number = 1u;
    CHECK(jxsv_payload_header_serialize(&header, payload, sizeof(payload)) == JXSV_STATUS_OK);
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_IN_PROGRESS &&
          depacketizer.fragments[0].ordinal == 0u &&
          depacketizer.fragments[1].ordinal == UINT32_C(2048));
    free(fragments);
    return 0;
}

static int test_invalid_slice_header_unit(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result;
    size_t count;
    size_t index;

    config.height = 8u;
    frame.picture_segment_size[0] = test_build_two_slice_segment(segment);
    frame.picture_segment[0] = segment;
    CHECK(frame.picture_segment_size[0] != 0u);
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count != 0u);

    /* PIH byte 26 encodes Nlx:Nly. Nly=7 is reserved and used to imply one slice. */
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 32u] |= 7u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
    {
        const jxsv_status status =
            push_stored(&depacketizer, &packets[index], (uint16_t)index, 1u, &result);
        CHECK(status == (packets[index].packet.marker != 0u ? JXSV_STATUS_RESERVED_VALUE
                                                            : JXSV_STATUS_IN_PROGRESS));
    }
    return 0;
}

static int test_metadata_mismatch_flags(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    size_t index;
    uint16_t sequence = 1u;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count != 0u);

    config.width = 17u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], sequence++, 10u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.metadata_mismatches == JXSV_MEDIA_WIDTH &&
          result.width == 16u && result.height == 16u);

    config.width = 16u;
    config.height = 17u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], sequence++, 11u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.metadata_mismatches == JXSV_MEDIA_HEIGHT &&
          result.width == 16u && result.height == 16u);

    /* A progressive stream whose segment signals a field order disagrees on interlace alone.
     * The packetizer refuses that segment, so frat's Interlace_Mode (byte 20, top two bits) is
     * set in the packetized segment. */
    config.height = 16u;
    segment[20] |= 0x40u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], sequence++, 12u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.metadata_mismatches == JXSV_MEDIA_INTERLACE &&
          result.height == 16u);
    return 0;
}

/* Sends the packets of one progressive picture and returns the last push's status. */
static jxsv_status push_picture(jxsv_depacketizer *depacketizer, const stored_packet *packets,
                                size_t count, uint16_t *sequence, uint32_t timestamp,
                                jxsv_depacketizer_result *result)
{
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;
    size_t index;

    for (index = 0u; index < count; ++index)
        status = push_stored(depacketizer, &packets[index], (*sequence)++, timestamp, result);
    return status;
}

/* A field whose boxes are laid out correctly completes, and a value that fails in the boxes or
 * the codestream header is reported with it. A layout that fails drops the field. The
 * packetizer refuses such segments, so each is broken after packetizing. */
static int test_value_failures_complete_field(jxsv_packetization_mode packetization)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    const jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_SEQUENTIAL, packetization, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    uint16_t sequence = 1u;
    uint32_t timestamp = 10u;
    jxsv_status status;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);

    /* tcod hour 24, out of range: reported, and the hour is read as sent. */
    segment[26] = 24u;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_FIELD_OUT_OF_RANGE &&
          result.codestream_status == JXSV_STATUS_OK && result.metadata.timecode_hours == 24u &&
          result.width == 16u && result.metadata_mismatches == 0u &&
          result.codestream.data ==
              result.picture_segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE &&
          result.codestream.size ==
              frame.picture_segment_size[0] - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE);

    /* The same with frat Interlace_Mode 1: the frat is sound, so it still disagrees with the
     * progressive stream. */
    segment[20] |= 0x40u;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_FIELD_OUT_OF_RANGE &&
          result.metadata.interlace_mode == 1u &&
          result.metadata_mismatches == JXSV_MEDIA_INTERLACE);
    segment[20] &= 0x3fu;
    segment[26] = 0u;

    /* frat Interlace_Mode 3, reserved: the frame rate reads as unknown. */
    segment[20] |= 0xc0u;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_RESERVED_VALUE &&
          result.metadata.frame_rate_numerator == 0u && result.metadata.interlace_mode == 0u);
    segment[20] &= 0x3fu;

    /* frat numerator 0 with denominator code 1, which is no rate: it reads as unknown too, and
     * so does its Interlace_Mode 1, which cannot disagree with the stream. */
    segment[20] |= 0x40u;
    segment[22] = 0u;
    segment[23] = 0u;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_FIELD_OUT_OF_RANGE &&
          result.metadata.frame_rate_numerator == 0u &&
          result.metadata.frame_rate_denominator == 0u && result.metadata.interlace_mode == 0u &&
          result.metadata_mismatches == 0u);
    segment[20] &= 0x3fu;
    segment[23] = 25u;

    /* SOC, 0xff10, becomes 0xff11. In codestream mode the codestream is handed out for a
     * decoder to judge; in slice mode the slice count is in the header it fails to read. */
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 1u] = 0x11u;
    result.picture_segment = NULL;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    if (packetization == JXSV_PACKETIZATION_SLICE)
    {
        CHECK(status == JXSV_STATUS_INVALID_COMBINATION && result.picture_segment == NULL);
    }
    else
    {
        CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_OK &&
              result.codestream_status == JXSV_STATUS_INVALID_COMBINATION &&
              result.picture_segment_size == frame.picture_segment_size[0] &&
              memcmp(result.picture_segment, segment, result.picture_segment_size) == 0 &&
              result.width == 0u && result.height == 0u && result.metadata_mismatches == 0u &&
              result.frame_complete == 1u);
    }
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 1u] = 0x10u;

    /* CAP, 0xff50, becomes PIH: the codestream header fails, not the boxes, which agree with
     * the PIH that follows. */
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 3u] = 0x12u;
    result.picture_segment = NULL;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    if (packetization == JXSV_PACKETIZATION_SLICE)
    {
        CHECK(status == JXSV_STATUS_INVALID_COMBINATION && result.picture_segment == NULL);
    }
    else
    {
        CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_OK &&
              result.codestream_status == JXSV_STATUS_INVALID_COMBINATION && result.width == 0u);
    }
    segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 3u] = 0x50u;

    /* schar one bit deeper than the codestream: a sound value that the codestream header
     * contradicts. Payload mapping does not compare the two, so both modes hand it out as
     * sound. The opt-in check refuses it: Light422.10 has no 11-bit samples. */
    segment[25] = (uint8_t)(segment[25] + 0x10u);
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_OK &&
          result.codestream_status == JXSV_STATUS_OK && result.width == 16u);
    CHECK(jxsv_picture_segment_check(result.picture_segment, result.picture_segment_size) ==
          JXSV_STATUS_UNSUPPORTED_PROFILE);
    segment[25] = (uint8_t)(segment[25] - 0x10u);

    /* jxpl's Plev differs from the codestream's PIH: a box value that fails, so the field is
     * handed out with box_status set and jxpl as sent. */
    segment[41] = (uint8_t)(segment[41] ^ 1u);
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_INVALID_COMBINATION &&
          result.codestream_status == JXSV_STATUS_OK && result.width == 16u &&
          result.metadata.plev == (uint16_t)(UINT16_C(0x1004) ^ 1u));
    segment[41] = (uint8_t)(segment[41] ^ 1u);

    /* The next sound picture completes as usual. */
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.box_status == JXSV_STATUS_OK &&
          result.codestream_status == JXSV_STATUS_OK && result.width == 16u);

    /* The jpvs box type, at byte 4, becomes xpvs. */
    segment[4] = (uint8_t)'x';
    result.picture_segment = NULL;
    status = push_picture(&depacketizer, packets, count, &sequence, timestamp++, &result);
    CHECK(status == JXSV_STATUS_INVALID_COMBINATION && result.picture_segment == NULL);
    return 0;
}

/* A bmdm or jptp box with a reserved value is reported and read as absent. */
static int test_reserved_optional_box(void)
{
    uint8_t built[TEST_SEGMENT_CAPACITY];
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    const jxsv_stream_config config = test_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_view view;
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    uint16_t sequence = 1u;
    /* jpvs header 8, jpvi 22, jxpl 12, then the bmdm header 8: Tbmd is byte 50. bmdm is 14
     * bytes, so jptp's payload starts at 64, and its Tseq is byte 67. */
    const size_t buffer_model_type = 50u;
    const size_t transport_sequence = 67u;

    CHECK(jxsv_picture_segment_parse(built, test_build_segment(built, 0u, 16u, 0xaau), &metadata,
                                     &view) == JXSV_STATUS_OK);
    metadata.has_buffer_model = 1u;
    metadata.buffer_model.type = 2u;
    metadata.has_transport_parameters = 1u;
    metadata.transport_parameters.slices_per_processing_unit = 1u;
    CHECK(jxsv_picture_segment_build(&metadata, view.data, view.size, segment, sizeof(segment),
                                     &frame.picture_segment_size[0]) == JXSV_STATUS_OK);
    CHECK(segment[buffer_model_type] == 2u && segment[transport_sequence] == 0u);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);

    segment[buffer_model_type] = 3u;
    CHECK(push_picture(&depacketizer, packets, count, &sequence, 10u, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.box_status == JXSV_STATUS_RESERVED_VALUE &&
          result.metadata.has_buffer_model == 0u &&
          result.metadata.has_transport_parameters == 1u &&
          result.codestream_status == JXSV_STATUS_OK);
    segment[buffer_model_type] = 2u;
    segment[transport_sequence] = 1u;
    CHECK(push_picture(&depacketizer, packets, count, &sequence, 11u, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.box_status == JXSV_STATUS_RESERVED_VALUE &&
          result.metadata.has_buffer_model == 1u && result.metadata.has_transport_parameters == 0u);
    return 0;
}

/* A dmon box whose values fail is reported and read as absent, as a reserved bmdm or jptp is. */
static int test_invalid_mastering_display(void)
{
    static const jxsv_mastering_display display = {.green_x = 8500u,
                                                   .green_y = 39850u,
                                                   .blue_x = 6550u,
                                                   .blue_y = 2300u,
                                                   .red_x = 35400u,
                                                   .red_y = 14600u,
                                                   .white_point_x = 15635u,
                                                   .white_point_y = 16450u,
                                                   .maximum_luminance = 10000000u,
                                                   .minimum_luminance = 50u};
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    const jxsv_stream_config config = test_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    uint16_t sequence = 1u;
    /* jpvs header 8, jpvi 22, jxpl 12, then the dmon header 8: its first chromaticity is at 50. */
    const size_t first_chromaticity = 50u;

    frame.picture_segment_size[0] =
        test_build_segment_with_display(segment, 0u, 16u, 0xaau, &display);
    CHECK(frame.picture_segment_size[0] != 0u);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_picture(&depacketizer, packets, count, &sequence, 10u, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.box_status == JXSV_STATUS_OK && result.metadata.has_mastering_display == 1u &&
          result.metadata.mastering_display.green_x == 8500u);

    /* Above the 50000 that A.5.3.5 allows. */
    segment[first_chromaticity] = 0xffu;
    segment[first_chromaticity + 1u] = 0xffu;
    CHECK(push_picture(&depacketizer, packets, count, &sequence, 11u, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.box_status == JXSV_STATUS_FIELD_OUT_OF_RANGE &&
          result.metadata.has_mastering_display == 0u &&
          result.metadata.mastering_display.green_x == 0u &&
          result.codestream_status == JXSV_STATUS_OK);
    return 0;
}

/* Without a frame rate it can read, a two-field segment cannot be compared with the stream's
 * interlace, so a frat that fails is not also reported as an interlace mismatch. */
static int test_failed_frat_in_two_field_stream(void)
{
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    const jxsv_stream_config config = test_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    uint16_t sequence = 0u;

    CHECK(build_interlaced_frame(segments, &frame, NULL) == 0);
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count != 0u);
    /* Denominator code 3, reserved, in both fields' frat. */
    segments[0][20] = (uint8_t)((segments[0][20] & 0xc0u) | 3u);
    segments[1][20] = segments[0][20];
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_field(&depacketizer, packets, count, 0u, 100u, &sequence, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.box_status == JXSV_STATUS_RESERVED_VALUE && result.metadata_mismatches == 0u);
    CHECK(push_field(&depacketizer, packets, count, 1u, 100u, &sequence, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.box_status == JXSV_STATUS_RESERVED_VALUE && result.metadata_mismatches == 0u &&
          result.frame_complete == 1u);
    return 0;
}

/* Sends packets[order[0..count)] with consecutive sequence numbers, so that no loss shows, and
 * returns the status of the last; every other push must report the frame in progress. */
static jxsv_status push_in_order(const jxsv_stream_config *config, const stored_packet *packets,
                                 const size_t *order, size_t count)
{
    static uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    static uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    static jxsv_fragment fragments[64];
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result;
    jxsv_status status = JXSV_STATUS_INVALID_ARGUMENT;
    size_t index;

    if (jxsv_depacketizer_init(&depacketizer, config, fragments, 64u, fragment_bytes,
                               sizeof(fragment_bytes), reassembly,
                               sizeof(reassembly)) != JXSV_STATUS_OK)
        return status;
    for (index = 0u; index < count; ++index)
    {
        status = push_stored(&depacketizer, &packets[order[index]], (uint16_t)index, 7u, &result);
        if (index + 1u < count && status != JXSV_STATUS_IN_PROGRESS)
            return JXSV_STATUS_INVALID_ARGUMENT;
    }
    return status;
}

static void rewrite_header(stored_packet *packet, uint16_t sep, uint16_t p, uint8_t last)
{
    jxsv_payload_header header;

    (void)jxsv_payload_header_parse(packet->packet.payload_header, JXSV_PAYLOAD_HEADER_SIZE,
                                    &header);
    header.sep_counter = sep;
    header.p_counter = p;
    header.last_packet_in_unit = last;
    (void)jxsv_payload_header_serialize(&header, packet->packet.payload_header,
                                        JXSV_PAYLOAD_HEADER_SIZE);
}

/* With T=0 the receiver cannot check a field's packets as they arrive, only once the marker
 * closes it: each unit must run from P=0 to its L=1 packet (RFC 9134 section 4.3), and SEP must
 * name a slice the header unit gives (section 4.1). A sender that breaks this without a gap in
 * sequence numbers loses the field all the same. A receiver also refuses a field with more
 * slices than its configuration admits. */
static int test_malformed_slice_fields(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    stored_packet packets[64];
    stored_packet altered[64];
    size_t order[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    size_t count;
    size_t index;
    size_t first_slice = 0u;

    config.height = 8u;
    frame.picture_segment_size[0] = test_build_two_slice_segment(segment);
    frame.picture_segment[0] = segment;
    CHECK(frame.picture_segment_size[0] != 0u);
    count = packetize(&config, &frame, packets, 63u);
    CHECK(count != 0u);
    for (index = 0u; index < count; ++index)
    {
        jxsv_payload_header header;

        order[index] = index;
        CHECK(jxsv_payload_header_parse(packets[index].packet.payload_header,
                                        JXSV_PAYLOAD_HEADER_SIZE, &header) == JXSV_STATUS_OK);
        if (header.sep_counter == 0u && header.p_counter == 0u)
            first_slice = index;
    }
    /* The first slice has two packets, so it starts two packets before the second slice's two. */
    CHECK(first_slice + 4u == count);
    CHECK(push_in_order(&config, packets, order, count) == JXSV_STATUS_COMPLETE);

    /* The first slice's P=0 packet never sent. */
    {
        size_t skipped[64];
        size_t used = 0u;

        for (index = 0u; index < count; ++index)
            if (index != first_slice)
                skipped[used++] = index;
        CHECK(push_in_order(&config, packets, skipped, used) == JXSV_STATUS_PACKET_LOSS);
    }

    /* The first slice's P=0 packet marked last, so P=1 follows the end of the unit. */
    memcpy(altered, packets, count * sizeof(packets[0]));
    rewrite_header(&altered[first_slice], 0u, 0u, 1u);
    CHECK(push_in_order(&config, altered, order, count) == JXSV_STATUS_DISCONTINUITY);

    /* The first slice's second packet numbered P=2: the unit lacks P=1. */
    memcpy(altered, packets, count * sizeof(packets[0]));
    rewrite_header(&altered[first_slice + 1u], 0u, 2u, 1u);
    CHECK(push_in_order(&config, altered, order, count) == JXSV_STATUS_PACKET_LOSS);

    /* The same gap in the last slice, where no later unit is left to notice it. */
    memcpy(altered, packets, count * sizeof(packets[0]));
    rewrite_header(&altered[first_slice + 3u], 1u, 2u, 1u);
    CHECK(push_in_order(&config, altered, order, count) == JXSV_STATUS_PACKET_LOSS);

    /* A third slice the header unit does not give. */
    memcpy(altered, packets, count * sizeof(packets[0]));
    altered[count] = packets[first_slice + 1u];
    rewrite_header(&altered[count], 2u, 0u, 1u);
    order[count - 1u] = count;
    order[count] = count - 1u;
    CHECK(push_in_order(&config, altered, order, count + 1u) == JXSV_STATUS_DISCONTINUITY);
    order[count - 1u] = count - 1u;

    /* A receiver that admits one slice a field. */
    config.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL;
    CHECK(packetize(&config, &frame, packets, 63u) == count);
    config.maximum_slices = 2u;
    CHECK(push_in_order(&config, packets, order, count) == JXSV_STATUS_COMPLETE);
    config.maximum_slices = 1u;
    CHECK(push_in_order(&config, packets, order, count) == JXSV_STATUS_LIMIT_EXCEEDED);
    return 0;
}

static int test_push_argument_validation(void)
{
    static const uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE] = {0x80, 0, 0, 0};
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result;
    jxsv_depacketizer_packet packet = {
        .payload = payload,
        .payload_size = sizeof(payload),
        .timestamp = 1u,
    };

    /* Storage must hold the largest frame the configuration admits: maximum_packets fragments,
     * and maximum_picture_size bytes, twice for T=0, which reassembles. */
    CHECK(jxsv_depacketizer_init(NULL, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 63u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_BUFFER_TOO_SMALL);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes) - 1u, reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_BUFFER_TOO_SMALL);
    config.transmission_mode = JXSV_TRANSMISSION_ARBITRARY;
    config.packetization_mode = JXSV_PACKETIZATION_SLICE;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly) - 1u) == JXSV_STATUS_BUFFER_TOO_SMALL);
    config.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL;
    config.packetization_mode = JXSV_PACKETIZATION_CODESTREAM;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    packet.marker = 2u;
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    packet.marker = 0u;
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    packet.payload = NULL;
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_INVALID_ARGUMENT);
    /* No bytes need no buffer: an empty payload is a truncated packet. */
    packet.payload_size = 0u;
    packet.sequence_number = UINT16_MAX;
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_TRUNCATED_INPUT);
    packet.sequence_number = 0u;
    packet.payload = payload;
    packet.payload_size = JXSV_PAYLOAD_HEADER_SIZE - 1u;
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_TRUNCATED_INPUT);
    packet.payload_size = sizeof(payload);
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_IGNORED_PACKET);
    packet.sequence_number = 1u;
    CHECK(jxsv_depacketizer_push(&depacketizer, &packet, &result) == JXSV_STATUS_IN_PROGRESS);
    return 0;
}

static jxsv_status push_frame(const stored_packet *packets, size_t count,
                              jxsv_depacketizer *depacketizer, uint16_t sequence,
                              uint32_t timestamp, jxsv_depacketizer_result *result)
{
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    for (index = 0u; index < count; ++index)
        status = push_stored(depacketizer, &packets[index], (uint16_t)(sequence + index), timestamp,
                             result);
    return status;
}

static int test_timestamp_wraparound(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet frames[3][32];
    static const uint32_t stamps[3] = {UINT32_C(0xffffff00), UINT32_C(0xfffffffc), 3u};
    static const uint8_t counters[3] = {31u, 0u, 1u};
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t counts[3];
    size_t frame_index;
    uint16_t sequence = UINT16_MAX - 2u;
    jxsv_status status;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    for (frame_index = 0u; frame_index < 3u; ++frame_index)
    {
        config.initial_frame_counter = counters[frame_index];
        counts[frame_index] = packetize(&config, &frame, frames[frame_index], 32u);
        CHECK(counts[frame_index] != 0u);
    }
    config.initial_frame_counter = 31u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (frame_index = 0u; frame_index < 3u; ++frame_index)
    {
        status = push_frame(frames[frame_index], counts[frame_index], &depacketizer, sequence,
                            stamps[frame_index], &result);
        CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == stamps[frame_index]);
        sequence = (uint16_t)(sequence + counts[frame_index]);
    }
    return 0;
}

static int test_recovery_completes_frame(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t count;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], 1u, 7u, &result) == JXSV_STATUS_IN_PROGRESS);
    segment[0] ^= 1u;
    CHECK(push_stored(&depacketizer, &packets[0], 1u, 7u, &result) == JXSV_STATUS_DISCONTINUITY);
    segment[0] ^= 1u;
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], (uint16_t)(index + 10u), 7u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.metadata_mismatches == 0u &&
          result.timestamp == 7u && result.picture_segment_size == frame.picture_segment_size[0] &&
          memcmp(result.picture_segment, segment, result.picture_segment_size) == 0);
    return 0;
}

/* Builds progressive codestream-mode frames whose F counters are 0, 1, 2, ... */
static size_t packetize_frames(stored_packet frames[][32], size_t frame_count, size_t *counts,
                               uint8_t *segment, jxsv_stream_config *config)
{
    jxsv_frame frame = {0};
    size_t index;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    for (index = 0u; index < frame_count; ++index)
    {
        config->initial_frame_counter = (uint8_t)(index & 31u);
        counts[index] = packetize(config, &frame, frames[index], 32u);
        if (counts[index] < 4u)
            return 0u;
    }
    return frame.picture_segment_size[0];
}

/* One lost packet costs only the frame it belonged to (RFC 9134 4.3 F counter is advisory). */
static int test_recovery_after_mid_frame_loss(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[40][32];
    size_t counts[40];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 500u;
    size_t frame_index;
    size_t index;

    CHECK(packetize_frames(frames, 40u, counts, segment, &config) != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (frame_index = 0u; frame_index < 40u; ++frame_index)
    {
        const uint32_t timestamp = 3600u * (uint32_t)(frame_index + 1u);
        for (index = 0u; index < counts[frame_index]; ++index)
        {
            const uint16_t current = sequence++;
            jxsv_status status;
            jxsv_status expected;

            if (frame_index == 1u && index == 2u)
                continue; /* Lost. */
            status = push_stored(&depacketizer, &frames[frame_index][index], current, timestamp,
                                 &result);
            if (frame_index == 1u && index == 3u)
                expected = JXSV_STATUS_PACKET_LOSS;
            else if (frame_index == 1u && index > 3u)
                expected = JXSV_STATUS_IGNORED_PACKET;
            else if (index + 1u == counts[frame_index])
                expected = JXSV_STATUS_COMPLETE;
            else
                expected = JXSV_STATUS_IN_PROGRESS;
            CHECK(status == expected);
        }
        if (frame_index != 1u)
            CHECK(result.timestamp == timestamp && result.f_counter == (frame_index & 31u));
    }
    return 0;
}

/* A lost marker packet: the next frame's first packet reports the gap and starts that frame. */
static int test_lost_marker_packet(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[3][32];
    size_t counts[3];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 0u;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    CHECK(packetize_frames(frames, 3u, counts, segment, &config) != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < counts[0]; ++index)
        status = push_stored(&depacketizer, &frames[0][index], sequence++, 10u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE);
    for (index = 0u; index + 1u < counts[1]; ++index)
        CHECK(push_stored(&depacketizer, &frames[1][index], sequence++, 20u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    ++sequence; /* Frame 1's marker packet is lost. */
    for (index = 0u; index < counts[2]; ++index)
    {
        status = push_stored(&depacketizer, &frames[2][index], sequence++, 30u, &result);
        CHECK(status == (index == 0u               ? JXSV_STATUS_PACKET_LOSS
                         : index + 1u == counts[2] ? JXSV_STATUS_COMPLETE
                                                   : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.timestamp == 30u && result.f_counter == 2u);
    return 0;
}

/* RFC 3550 A.1: a packet shortly behind the expected sequence number is late, not a restart. */
static int test_stale_packet_keeps_frame(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[2][32];
    size_t counts[2];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    CHECK(packetize_frames(frames, 2u, counts, segment, &config) != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < counts[0]; ++index)
        status = push_stored(&depacketizer, &frames[0][index], (uint16_t)index, 10u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE);
    for (index = 0u; index < counts[1]; ++index)
    {
        const uint16_t sequence = (uint16_t)(counts[0] + index);
        status = push_stored(&depacketizer, &frames[1][index], sequence, 20u, &result);
        if (index == 2u)
        {
            /* A late copy of frame 0's marker packet. */
            CHECK(push_stored(&depacketizer, &frames[0][counts[0] - 1u], (uint16_t)(counts[0] - 1u),
                              10u, &result) == JXSV_STATUS_IGNORED_PACKET);
        }
    }
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 20u);
    return 0;
}

/* A receiver that joins mid-frame ignores the rest of that frame and starts at the next. */
static int test_join_mid_frame(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[2][32];
    size_t counts[2];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 7u;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    CHECK(packetize_frames(frames, 2u, counts, segment, &config) != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 3u; index < counts[0]; ++index)
        CHECK(push_stored(&depacketizer, &frames[0][index], sequence++, 10u, &result) ==
              JXSV_STATUS_IGNORED_PACKET);
    for (index = 0u; index < counts[1]; ++index)
        status = push_stored(&depacketizer, &frames[1][index], sequence++, 20u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 20u);
    return 0;
}

/* T=0: after a loss, the rest of the dropped frame is ignored by timestamp. */
static int test_arbitrary_loss_discards_frame(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 0u;
    size_t count;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    config.height = 8u;
    frame.picture_segment_size[0] = test_build_two_slice_segment(segment);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count > 4u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &packets[0], sequence++, 1u, &result) ==
          JXSV_STATUS_IN_PROGRESS);
    ++sequence;
    CHECK(push_stored(&depacketizer, &packets[2], sequence++, 1u, &result) ==
          JXSV_STATUS_PACKET_LOSS);
    for (index = 3u; index < count; ++index)
        CHECK(push_stored(&depacketizer, &packets[index], sequence++, 1u, &result) ==
              JXSV_STATUS_IGNORED_PACKET);
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], sequence++, 2u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 2u &&
          result.picture_segment == fragment_bytes);
    return 0;
}

/* A sender that stops a frame early and keeps its sequence numbers: the next frame's first
 * packet reveals it with no gap. It reports the discontinuity and starts that frame. A packet of
 * another frame mid-frame, at the same timestamp but another F, cannot start a frame: it reports
 * the discontinuity, and the rest of its frame is ignored. */
static int test_frame_cut_short_without_gap(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[7][32];
    size_t counts[7];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 0u;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;
    const size_t segment_size = packetize_frames(frames, 7u, counts, segment, &config);

    CHECK(segment_size != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < counts[0]; ++index)
        status = push_stored(&depacketizer, &frames[0][index], sequence++, 10u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE);
    for (index = 0u; index < 3u; ++index)
        CHECK(push_stored(&depacketizer, &frames[1][index], sequence++, 20u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    for (index = 0u; index < counts[2]; ++index)
    {
        status = push_stored(&depacketizer, &frames[2][index], sequence++, 30u, &result);
        CHECK(status == (index == 0u               ? JXSV_STATUS_DISCONTINUITY
                         : index + 1u == counts[2] ? JXSV_STATUS_COMPLETE
                                                   : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.timestamp == 30u && result.f_counter == 2u);

    for (index = 0u; index < 2u; ++index)
        CHECK(push_stored(&depacketizer, &frames[3][index], sequence++, 40u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &frames[4][2], sequence++, 40u, &result) ==
          JXSV_STATUS_DISCONTINUITY);
    for (index = 3u; index < counts[4]; ++index)
        CHECK(push_stored(&depacketizer, &frames[4][index], sequence++, 40u, &result) ==
              JXSV_STATUS_IGNORED_PACKET);
    for (index = 0u; index < counts[5]; ++index)
        status = push_stored(&depacketizer, &frames[5][index], sequence++, 50u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 50u && result.f_counter == 5u);

    /* With no frame in progress, a next frame that begins after its first packet. */
    CHECK(push_stored(&depacketizer, &frames[6][1], sequence++, 60u, &result) ==
          JXSV_STATUS_DISCONTINUITY);
    for (index = 2u; index < counts[6]; ++index)
        CHECK(push_stored(&depacketizer, &frames[6][index], sequence++, 60u, &result) ==
              JXSV_STATUS_IGNORED_PACKET);

    /* A first packet sent again mid-frame drops the frame and, with T=1, starts it again, so a
     * sender that sends the frame again from the start has it delivered. */
    CHECK(counts[0] > 3u);
    for (index = 0u; index < 3u; ++index)
        CHECK(push_stored(&depacketizer, &frames[0][index], sequence++, 70u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &frames[0][0], sequence++, 70u, &result) ==
          JXSV_STATUS_DISCONTINUITY);
    for (index = 1u; index < counts[0]; ++index)
        CHECK(push_stored(&depacketizer, &frames[0][index], sequence++, 70u, &result) ==
              (index + 1u == counts[0] ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
    CHECK(result.timestamp == 70u && result.f_counter == 0u &&
          result.picture_segment_size == segment_size &&
          memcmp(result.picture_segment, segment, segment_size) == 0);
    for (index = 0u; index < counts[1]; ++index)
        status = push_stored(&depacketizer, &frames[1][index], sequence++, 80u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 80u);
    return 0;
}

/* A packet that reveals a loss and also fails, by its payload header or by a limit, is dropped,
 * and the push reports the loss. */
static int test_loss_reported_before_packet_error(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[2][32];
    size_t counts[2];
    stored_packet altered;
    jxsv_payload_header header;
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};

    CHECK(packetize_frames(frames, 2u, counts, segment, &config) != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &frames[0][0], 0u, 10u, &result) == JXSV_STATUS_IN_PROGRESS);
    /* The next frame's first packet, after a gap, says K=1 in a codestream-mode stream. */
    altered = frames[1][0];
    CHECK(jxsv_payload_header_parse(altered.packet.payload_header, JXSV_PAYLOAD_HEADER_SIZE,
                                    &header) == JXSV_STATUS_OK);
    header.packetization_mode = 1u;
    CHECK(jxsv_payload_header_serialize(&header, altered.packet.payload_header,
                                        JXSV_PAYLOAD_HEADER_SIZE) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &altered, 2u, 20u, &result) == JXSV_STATUS_PACKET_LOSS);
    CHECK(push_stored(&depacketizer, &frames[1][1], 3u, 20u, &result) ==
          JXSV_STATUS_IGNORED_PACKET);

    /* A receiver whose pictures are smaller than one packet's data. */
    config.maximum_picture_size = frames[1][0].packet.data_size - 1u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_stored(&depacketizer, &frames[0][0], 0u, 10u, &result) ==
          JXSV_STATUS_LIMIT_EXCEEDED);
    CHECK(push_stored(&depacketizer, &frames[1][0], 2u, 20u, &result) == JXSV_STATUS_PACKET_LOSS);
    CHECK(push_stored(&depacketizer, &frames[1][1], 3u, 20u, &result) ==
          JXSV_STATUS_IGNORED_PACKET);
    return 0;
}

/* maximum_picture_size bounds a field's bytes in all, not each packet's: the packet that takes
 * the field past it is refused, and a field of exactly that size completes. */
static int test_picture_size_limit(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[1][32];
    size_t counts[1];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    const size_t size = packetize_frames(frames, 1u, counts, segment, &config);
    uint16_t sequence = 0u;
    size_t index;

    CHECK(size != 0u);
    config.maximum_picture_size = size;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_picture(&depacketizer, frames[0], counts[0], &sequence, 10u, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.picture_segment_size == size);

    config.maximum_picture_size = size - 1u;
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index + 1u < counts[0]; ++index)
    {
        CHECK(frames[0][index].packet.data_size < config.maximum_picture_size);
        CHECK(push_stored(&depacketizer, &frames[0][index], (uint16_t)index, 10u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    }
    CHECK(push_stored(&depacketizer, &frames[0][index], (uint16_t)index, 10u, &result) ==
          JXSV_STATUS_LIMIT_EXCEEDED);
    return 0;
}

/* RFC 3550 A.1: a late packet for a position the frame does not hold yet is ignored and leaves
 * the frame intact. A packet with a new sequence number for a position already filled is not
 * late: it drops the frame, and the depacketizer waits for the next. */
static int test_late_and_repeated_positions(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    static stored_packet frames[3][32];
    size_t counts[3];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 10u;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    CHECK(packetize_frames(frames, 3u, counts, segment, &config) != 0u);
    CHECK(counts[0] > 6u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < 3u; ++index)
        CHECK(push_stored(&depacketizer, &frames[0][index], sequence++, 10u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &frames[0][5], 11u, 10u, &result) ==
          JXSV_STATUS_IGNORED_PACKET);
    for (index = 3u; index < counts[0]; ++index)
        status = push_stored(&depacketizer, &frames[0][index], sequence++, 10u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 10u &&
          result.picture_segment_size == test_build_segment(segment, 0u, 16u, 0xaau) &&
          memcmp(result.picture_segment, segment, result.picture_segment_size) == 0);

    for (index = 0u; index < 4u; ++index)
        CHECK(push_stored(&depacketizer, &frames[1][index], sequence++, 20u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &frames[1][3], sequence++, 20u, &result) ==
          JXSV_STATUS_DISCONTINUITY);
    for (index = 4u; index < counts[1]; ++index)
        CHECK(push_stored(&depacketizer, &frames[1][index], sequence++, 20u, &result) ==
              JXSV_STATUS_IGNORED_PACKET);
    for (index = 0u; index < counts[2]; ++index)
        status = push_stored(&depacketizer, &frames[2][index], sequence++, 30u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 30u && result.f_counter == 2u);
    return 0;
}

/* T=0 has no order to check, so a new sequence number for a position the frame holds is caught
 * by the position itself. It drops the frame; the rest of it is ignored by timestamp. */
static int test_arbitrary_repeated_position(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    jxsv_stream_config config =
        test_config(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 0u;
    size_t count;
    size_t index;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    config.height = 8u;
    frame.picture_segment_size[0] = test_build_two_slice_segment(segment);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count > 4u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (index = 0u; index < 2u; ++index)
        CHECK(push_stored(&depacketizer, &packets[index], sequence++, 1u, &result) ==
              JXSV_STATUS_IN_PROGRESS);
    CHECK(push_stored(&depacketizer, &packets[1], sequence++, 1u, &result) ==
          JXSV_STATUS_DISCONTINUITY);
    for (index = 2u; index < count; ++index)
        CHECK(push_stored(&depacketizer, &packets[index], sequence++, 1u, &result) ==
              JXSV_STATUS_IGNORED_PACKET);
    for (index = 0u; index < count; ++index)
        status = push_stored(&depacketizer, &packets[index], sequence++, 2u, &result);
    CHECK(status == JXSV_STATUS_COMPLETE && result.timestamp == 2u);
    return 0;
}

/* A field sent in one packet that follows a gap starts a frame and ends it in the same push. It
 * reports the gap and is not delivered; the next one-packet field completes. */
static int test_one_packet_field_after_loss(void)
{
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[3][2];
    static const uint32_t stamps[3] = {10u, 20u, 30u};
    static const uint16_t sequences[3] = {0u, 2u, 3u};
    static const jxsv_status expected[3] = {JXSV_STATUS_COMPLETE, JXSV_STATUS_PACKET_LOSS,
                                            JXSV_STATUS_COMPLETE};
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t index;

    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + TEST_SEGMENT_CAPACITY;
    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    for (index = 0u; index < 3u; ++index)
    {
        config.initial_frame_counter = (uint8_t)index;
        CHECK(packetize(&config, &frame, packets[index], 2u) == 1u);
    }
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < 3u; ++index)
    {
        result.timestamp = 0u;
        CHECK(push_stored(&depacketizer, &packets[index][0], sequences[index], stamps[index],
                          &result) == expected[index]);
        CHECK(result.timestamp == (expected[index] == JXSV_STATUS_COMPLETE ? stamps[index] : 0u));
    }
    return 0;
}

/* A first field where the second belongs, with no sequence gap: the frame's second field is
 * reported missing, and the new first field starts the next frame. */
static int test_first_field_where_second_belongs(void)
{
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[64];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 0u;
    size_t count;
    size_t index;
    size_t first_in_field = 0u;
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;

    CHECK(build_interlaced_frame(segments, &frame, NULL) == 0);
    count = packetize(&config, &frame, packets, 64u);
    CHECK(count != 0u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    CHECK(push_field(&depacketizer, packets, count, 0u, 100u, &sequence, &result) ==
          JXSV_STATUS_COMPLETE);
    CHECK(result.field_index == 0u && result.frame_complete == 0u);
    for (index = 0u; index < count; ++index)
    {
        if (packets[index].packet.field_index != 0u)
            continue;
        status = push_stored(&depacketizer, &packets[index], sequence++, 200u, &result);
        CHECK(status == (first_in_field == 0u           ? JXSV_STATUS_DISCONTINUITY
                         : packets[index].packet.marker ? JXSV_STATUS_COMPLETE
                                                        : JXSV_STATUS_IN_PROGRESS));
        ++first_in_field;
    }
    CHECK(result.timestamp == 200u && result.field_index == 0u);
    CHECK(push_field(&depacketizer, packets, count, 1u, 200u, &sequence, &result) ==
          JXSV_STATUS_COMPLETE);
    CHECK(result.field_index == 1u && result.frame_complete == 1u);
    return 0;
}

/* RFC 9134 section 4.3: T and K stay constant for the stream, I is 00 for progressive payloads,
 * and L is set whenever the marker is. A packet whose header disagrees with the configured
 * stream fails, and a whole frame after it still completes. */
static int test_payload_header_against_stream(void)
{
    static const uint8_t flips[2] = {0x40u, 0x10u}; /* K = 1; I = 10 (first field). */
    uint8_t segment[TEST_SEGMENT_CAPACITY];
    uint8_t fragment_bytes[TEST_SEGMENT_CAPACITY];
    jxsv_fragment fragments[64];
    stored_packet packets[32];
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_frame frame = {0};
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    uint16_t sequence = 0u;
    size_t count;
    size_t index;

    frame.picture_segment_size[0] = test_build_segment(segment, 0u, 16u, 0xaau);
    frame.picture_segment[0] = segment;
    count = packetize(&config, &frame, packets, 32u);
    CHECK(count > 1u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), NULL, 0u) == JXSV_STATUS_OK);
    for (index = 0u; index < 2u; ++index)
    {
        packets[0].packet.payload_header[0] ^= flips[index];
        CHECK(push_stored(&depacketizer, &packets[0], sequence++, 1u, &result) ==
              JXSV_STATUS_DISCONTINUITY);
        packets[0].packet.payload_header[0] ^= flips[index];
    }
    packets[0].packet.marker = 1u; /* M = 1 with L = 0. */
    CHECK(push_stored(&depacketizer, &packets[0], sequence++, 1u, &result) ==
          JXSV_STATUS_INVALID_COMBINATION);
    packets[0].packet.marker = 0u;
    CHECK(push_frame(packets, count, &depacketizer, sequence, 2u, &result) ==
              JXSV_STATUS_COMPLETE &&
          result.timestamp == 2u);
    return 0;
}

int main(void)
{
    return run_roundtrip(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                         JXSV_SCAN_PROGRESSIVE) ||
           run_roundtrip(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE,
                         JXSV_SCAN_PROGRESSIVE) ||
           run_roundtrip(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE,
                         JXSV_SCAN_PROGRESSIVE) ||
           run_roundtrip(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                         JXSV_SCAN_INTERLACED) ||
           run_roundtrip(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PSF) ||
           test_two_slice_arbitrary() || test_interlaced_timestamps() || test_discontinuities() ||
           test_slice_counter_boundaries() || test_invalid_slice_header_unit() ||
           test_metadata_mismatch_flags() ||
           test_value_failures_complete_field(JXSV_PACKETIZATION_CODESTREAM) ||
           test_value_failures_complete_field(JXSV_PACKETIZATION_SLICE) ||
           test_failed_frat_in_two_field_stream() || test_reserved_optional_box() ||
           test_invalid_mastering_display() || test_push_argument_validation() ||
           test_malformed_slice_fields() || test_loss_reported_before_packet_error() ||
           test_timestamp_wraparound() || test_recovery_completes_frame() ||
           test_recovery_after_mid_frame_loss() || test_lost_marker_packet() ||
           test_stale_packet_keeps_frame() || test_join_mid_frame() ||
           test_arbitrary_loss_discards_frame() || test_field_box_mismatch() ||
           test_field_prefix_capacity() || test_field_timestamps() || test_field_frame_counter() ||
           test_codestream_last_matches_marker() || test_backward_sequence_jump() ||
           test_marker_on_final_slice() || test_timecode_frame_zero() ||
           test_frame_cut_short_without_gap() || test_late_and_repeated_positions() ||
           test_arbitrary_repeated_position() || test_one_packet_field_after_loss() ||
           test_first_field_where_second_belongs() || test_payload_header_against_stream() ||
           test_picture_size_limit();
}
