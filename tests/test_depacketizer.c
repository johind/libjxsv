// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_common.h"

#include <string.h>

#define PACKET_CAPACITY 64u
#define PREFIX JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE

/* One frame as a sender packetized it. The packets borrow the segments, so a test that changes a
 * segment afterwards changes what is sent. */
typedef struct sent_frame
{
    jxsv_stream_config config;
    uint8_t segments[2][TEST_SEGMENT_CAPACITY];
    jxsv_span fields[2];
    jxsv_packetizer_packet packets[PACKET_CAPACITY];
    size_t count;
} sent_frame;

static int packetize(sent_frame *frame, size_t maximum_payload_size, uint8_t f_counter)
{
    const jxsv_packetizer_config config = {.stream = frame->config,
                                           .maximum_payload_size = maximum_payload_size,
                                           .initial_frame_counter = f_counter};
    jxsv_packetizer packetizer;
    jxsv_span slices[8];
    jxsv_status status = JXSV_STATUS_OK;

    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 8u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, frame->fields,
                                      frame->config.scan_mode == JXSV_SCAN_PROGRESSIVE ? 1u : 2u) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_frame_packets(&packetizer, &frame->count) == JXSV_STATUS_OK &&
          frame->count <= PACKET_CAPACITY);
    for (size_t index = 0u; index < frame->count; ++index)
    {
        status = jxsv_packetizer_next(&packetizer, &frame->packets[index]);
        CHECK(status == JXSV_STATUS_OK);
    }
    return 0;
}

/* A 16x16 frame in one slice a field, 16 data bytes a packet. */
static int make_frame_with_display(sent_frame *frame, jxsv_transmission_mode transmission,
                                   jxsv_packetization_mode packetization, jxsv_scan_mode scan,
                                   uint8_t f_counter, const jxsv_mastering_display *display)
{
    const uint8_t interlaced = scan != JXSV_SCAN_PROGRESSIVE;
    size_t field;

    frame->config = test_config(transmission, packetization, scan);
    for (field = 0u; field <= interlaced; ++field)
    {
        frame->fields[field].data = frame->segments[field];
        frame->fields[field].size = test_build_segment_with_display(
            frame->segments[field], interlaced, interlaced ? 8u : 16u, (uint8_t)(0xaau + field),
            display);
        CHECK(frame->fields[field].size != 0u);
    }
    return packetize(frame, 20u, f_counter);
}

static int make_frame(sent_frame *frame, jxsv_scan_mode scan, uint8_t f_counter)
{
    return make_frame_with_display(frame, JXSV_TRANSMISSION_SEQUENTIAL,
                                   JXSV_PACKETIZATION_CODESTREAM, scan, f_counter, NULL);
}

/* A 16x8 frame in slice mode: the header unit in packets 0 to 6, slice 0 in 7 and 8, and slice 1 in
 * 9 and 10. tests/test_rfc9134_wire_vectors.c lists their headers. */
enum
{
    SLICED_COUNT = 11,
    SLICE_0 = 7,
    SLICE_1 = 9
};

static int make_sliced_frame(sent_frame *frame, jxsv_transmission_mode transmission,
                             uint8_t f_counter)
{
    frame->config = test_config(transmission, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    frame->config.height = 8u;
    frame->fields[0].data = frame->segments[0];
    frame->fields[0].size = test_build_two_slice_segment(frame->segments[0]);
    CHECK(frame->fields[0].size != 0u && packetize(frame, 24u, f_counter) == 0);
    CHECK(frame->count == SLICED_COUNT);
    return 0;
}

typedef struct test_receiver
{
    jxsv_depacketizer depacketizer;
    jxsv_fragment fragments[PACKET_CAPACITY];
    uint8_t bytes[TEST_SEGMENT_CAPACITY];
    uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_depacketizer_result result;
    uint16_t sequence; /* Of the next packet sent. */
} test_receiver;

static int open_receiver(test_receiver *receiver, const jxsv_stream_config *config)
{
    memset(receiver, 0, sizeof(*receiver));
    CHECK(jxsv_depacketizer_init(&receiver->depacketizer, config, receiver->fragments,
                                 PACKET_CAPACITY, receiver->bytes, sizeof(receiver->bytes),
                                 receiver->reassembly,
                                 sizeof(receiver->reassembly)) == JXSV_STATUS_OK);
    return 0;
}

static jxsv_status push_at(test_receiver *receiver, const jxsv_packetizer_packet *packet,
                           uint16_t sequence, uint32_t timestamp)
{
    uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE + TEST_SEGMENT_CAPACITY];
    const jxsv_depacketizer_packet received = {
        .payload = payload,
        .payload_size = JXSV_PAYLOAD_HEADER_SIZE + packet->data_size,
        .sequence_number = sequence,
        .timestamp = timestamp,
        .marker = packet->marker,
    };

    memcpy(payload, packet->payload_header, JXSV_PAYLOAD_HEADER_SIZE);
    memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, packet->data, packet->data_size);
    return jxsv_depacketizer_push(&receiver->depacketizer, &received, &receiver->result);
}

static jxsv_status push(test_receiver *receiver, const jxsv_packetizer_packet *packet,
                        uint32_t timestamp)
{
    return push_at(receiver, packet, receiver->sequence++, timestamp);
}

#define CHECK_PUSH(receiver, packet, timestamp, expected, expected_incident)                       \
    CHECK(push((receiver), (packet), (timestamp)) == JXSV_STATUS_##expected &&                     \
          (receiver)->result.incident == JXSV_STATUS_##expected_incident)

/* Sends packets first to last - 1 of a frame and expects each to give one status and no incident.
 */
static int send_range(test_receiver *receiver, const sent_frame *frame, size_t first, size_t last,
                      uint32_t timestamp, jxsv_status expected)
{
    for (; first < last; ++first)
    {
        CHECK(push(receiver, &frame->packets[first], timestamp) == expected);
        CHECK(receiver->result.incident == JXSV_STATUS_OK);
    }
    return 0;
}

/* Sends one whole field and returns the last push's status, or the first before the marker that is
 * not IN_PROGRESS. *incident keeps the first push's. */
static jxsv_status send_field(test_receiver *receiver, const sent_frame *frame, uint8_t field,
                              uint32_t timestamp, jxsv_status *incident)
{
    jxsv_status status = JXSV_STATUS_INVALID_ARGUMENT;
    int first = 1;
    size_t index;

    for (index = 0u; index < frame->count; ++index)
    {
        if (frame->packets[index].field_index != field)
        {
            continue;
        }
        status = push(receiver, &frame->packets[index], timestamp);
        if (first != 0)
        {
            *incident = receiver->result.incident;
            first = 0;
        }
        if (frame->packets[index].marker == 0u && status != JXSV_STATUS_IN_PROGRESS)
        {
            return status;
        }
    }
    return status;
}

#define CHECK_FIELD(receiver, frame, field, timestamp, expected, expected_incident)                \
    do                                                                                             \
    {                                                                                              \
        jxsv_status incident_ = JXSV_STATUS_INVALID_ARGUMENT;                                      \
        CHECK(send_field((receiver), (frame), (field), (timestamp), &incident_) ==                 \
                  JXSV_STATUS_##expected &&                                                        \
              incident_ == JXSV_STATUS_##expected_incident);                                       \
    } while (0)

/* The result is the field as it was sent. */
static int holds_field(const test_receiver *receiver, const sent_frame *frame, uint8_t field,
                       uint32_t timestamp)
{
    const jxsv_depacketizer_result *const result = &receiver->result;

    return result->field_index == field && result->timestamp == timestamp &&
           result->picture_segment.size == frame->fields[field].size &&
           memcmp(result->picture_segment.data, frame->fields[field].data,
                  result->picture_segment.size) == 0;
}

static void set_header(jxsv_packetizer_packet *packet, uint16_t sep, uint16_t p, uint8_t last)
{
    jxsv_payload_header header = {0};

    if (jxsv_payload_header_parse(packet->payload_header, JXSV_PAYLOAD_HEADER_SIZE, &header) !=
        JXSV_STATUS_OK)
    {
        return;
    }
    header.sep_counter = sep;
    header.p_counter = p;
    header.last_packet_in_unit = last;
    if (jxsv_payload_header_serialize(&header, packet->payload_header, JXSV_PAYLOAD_HEADER_SIZE) !=
        JXSV_STATUS_OK)
    {
        memset(packet->payload_header, 0, JXSV_PAYLOAD_HEADER_SIZE);
    }
}

/* Each mode returns what was sent, across a sequence number wrap. With T=0 the marker packet goes
 * first, in the middle, or last, and the others in reverse. */
static int test_roundtrip(void)
{
    static const struct
    {
        jxsv_transmission_mode transmission;
        jxsv_packetization_mode packetization;
        jxsv_scan_mode scan;
    } modes[] = {
        {JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE},
        {JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED},
        {JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PSF},
        {JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE},
        {JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_INTERLACED},
        {JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PSF},
        {JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE},
        {JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_INTERLACED},
        {JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PSF},
    };
    const jxsv_mastering_display display = test_mastering_display();
    static sent_frame frame;
    static test_receiver receiver;
    size_t mode;
    size_t variant;

    for (mode = 0u; mode < sizeof(modes) / sizeof(modes[0]); ++mode)
    {
        const int arbitrary = modes[mode].transmission == JXSV_TRANSMISSION_ARBITRARY;
        const uint8_t field_count = modes[mode].scan == JXSV_SCAN_PROGRESSIVE ? 1u : 2u;

        /* The boxes with and without an optional one, and three places for a T=0 marker. */
        for (variant = 0u; variant < 6u; ++variant)
        {
            size_t start = 0u;
            uint8_t field;

            CHECK(make_frame_with_display(&frame, modes[mode].transmission,
                                          modes[mode].packetization, modes[mode].scan, 31u,
                                          variant < 3u ? NULL : &display) == 0);
            CHECK(open_receiver(&receiver, &frame.config) == 0);
            receiver.sequence = UINT16_MAX - 4u;
            for (field = 0u; field < field_count; ++field)
            {
                const uint32_t timestamp = 100u + field;
                const size_t count = frame.count / field_count;
                const size_t marker_place = variant % 3u == 0u   ? 0u
                                            : variant % 3u == 1u ? count / 2u
                                                                 : count - 1u;
                size_t sent;

                for (sent = 0u; sent < count; ++sent)
                {
                    const size_t place = sent == marker_place  ? count - 1u
                                         : sent < marker_place ? count - 2u - sent
                                                               : count - 1u - sent;
                    const jxsv_packetizer_packet *const packet =
                        &frame.packets[start + (arbitrary ? place : sent)];

                    CHECK(packet->field_index == field);
                    CHECK(push(&receiver, packet, timestamp) ==
                          (sent + 1u == count ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
                    CHECK(receiver.result.incident == JXSV_STATUS_OK);
                    if (sent + 1u != count)
                        CHECK(push_at(&receiver, packet, (uint16_t)(receiver.sequence - 1u),
                                      timestamp) == JXSV_STATUS_DUPLICATE_PACKET);
                }
                CHECK(holds_field(&receiver, &frame, field, timestamp));
                CHECK(receiver.result.f_counter == 31u &&
                      receiver.result.metadata_mismatches == 0u &&
                      receiver.result.box_status == JXSV_STATUS_OK &&
                      receiver.result.codestream_status == JXSV_STATUS_OK &&
                      receiver.result.frame_complete == (uint8_t)(field + 1u == field_count));
                /* T=1 fields are returned in place. */
                CHECK(receiver.result.picture_segment.data ==
                      (arbitrary ? receiver.reassembly : receiver.bytes));
                CHECK(receiver.result.codestream.data + receiver.result.codestream.size ==
                      receiver.result.picture_segment.data + receiver.result.picture_segment.size);
                start += count;
            }
            CHECK(start == frame.count);
        }
    }
    return 0;
}

static int test_init_and_reset(void)
{
    static sent_frame frame;
    static test_receiver receiver;
    jxsv_depacketizer depacketizer = {0};
    jxsv_stream_config config = test_config(JXSV_TRANSMISSION_SEQUENTIAL,
                                            JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    jxsv_fragment fragment;
    uint8_t bytes[2];

    CHECK(jxsv_depacketizer_init(NULL, &config, &fragment, 1u, bytes, 2u, NULL, 0u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, NULL, &fragment, 1u, bytes, 2u, NULL, 0u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, NULL, 1u, bytes, 2u, NULL, 0u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, &fragment, 0u, bytes, 2u, NULL, 0u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, &fragment, 1u, NULL, 2u, NULL, 0u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, &fragment, 1u, bytes, 0u, NULL, 0u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_reset(NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_reset(&depacketizer) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, &fragment, 1u, bytes, 2u, NULL, 0u) ==
          JXSV_STATUS_OK);
    /* T=0 also reassembles, in a buffer as large as the first. */
    config =
        test_config(JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, &fragment, 1u, bytes, 2u, NULL, 2u) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, &fragment, 1u, bytes, 1u, bytes + 1, 0u) ==
          JXSV_STATUS_BUFFER_TOO_SMALL);

    /* After a reset, any sequence number and timestamp start anew, without an incident. */
    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 3u) == 0);
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    receiver.sequence = 5000u;
    CHECK(send_range(&receiver, &frame, 0u, 3u, 900u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK(jxsv_depacketizer_reset(&receiver.depacketizer) == JXSV_STATUS_OK);
    receiver.sequence = 4000u;
    CHECK_FIELD(&receiver, &frame, 0u, 10u, COMPLETE, OK);
    CHECK(holds_field(&receiver, &frame, 0u, 10u));
    return 0;
}

static int test_push_arguments(void)
{
    static const uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE + 1u] = {0x80u, 0u, 0u, 0u, 1u};
    static test_receiver receiver;
    const jxsv_stream_config config = test_config(
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_PROGRESSIVE);
    const jxsv_depacketizer uninitialized = {0};
    jxsv_depacketizer_packet packet = {.payload = payload, .payload_size = sizeof(payload)};
    jxsv_depacketizer before;

    CHECK(open_receiver(&receiver, &config) == 0);
    before = receiver.depacketizer;
    CHECK(jxsv_depacketizer_push(NULL, &packet, &receiver.result) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_push(&receiver.depacketizer, NULL, &receiver.result) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_depacketizer_push(&receiver.depacketizer, &packet, NULL) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    packet.marker = 2u;
    receiver.result.incident = JXSV_STATUS_PACKET_LOSS;
    CHECK(jxsv_depacketizer_push(&receiver.depacketizer, &packet, &receiver.result) ==
              JXSV_STATUS_INVALID_ARGUMENT &&
          receiver.result.incident == JXSV_STATUS_OK);
    packet.marker = 0u;
    packet.payload = NULL;
    CHECK(jxsv_depacketizer_push(&receiver.depacketizer, &packet, &receiver.result) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(memcmp(&receiver.depacketizer, &before, sizeof(before)) == 0);
    receiver.depacketizer = uninitialized;
    packet.payload = payload;
    CHECK(jxsv_depacketizer_push(&receiver.depacketizer, &packet, &receiver.result) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    return 0;
}

/* RFC 9134 section 4.1 mentions empty RTP packets, and does not say whether they carry a payload
 * header. One without a payload takes a sequence number only. One with a header alone counts where
 * its counters fit, and is ignored elsewhere. */
static int test_empty_packets(void)
{
    static sent_frame frame;
    static test_receiver receiver;
    jxsv_depacketizer_packet empty = {.payload = NULL, .payload_size = 0u, .timestamp = 10u};
    jxsv_packetizer_packet header_only;
    size_t index;

    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    for (index = 0u; index < frame.count; ++index)
    {
        /* Before every packet, one without a payload, and one that repeats the last header. */
        empty.sequence_number = receiver.sequence++;
        CHECK(jxsv_depacketizer_push(&receiver.depacketizer, &empty, &receiver.result) ==
                  JXSV_STATUS_IGNORED_PACKET &&
              receiver.result.incident == JXSV_STATUS_OK);
        if (index != 0u)
        {
            header_only = frame.packets[index - 1u];
            header_only.data_size = 0u;
            CHECK_PUSH(&receiver, &header_only, 10u, IGNORED_PACKET, OK);
        }
        CHECK(push(&receiver, &frame.packets[index], 10u) ==
              (index + 1u == frame.count ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
        CHECK(receiver.result.incident == JXSV_STATUS_OK);
    }
    CHECK(holds_field(&receiver, &frame, 0u, 10u));

    /* One that takes P=3 in the middle, and the packets after it numbered on. */
    for (index = 0u; index < frame.count; ++index)
        set_header(&frame.packets[index], 0u, (uint16_t)(index < 3u ? index : index + 1u),
                   frame.packets[index].marker);
    header_only = frame.packets[1];
    header_only.data_size = 0u;
    set_header(&header_only, 0u, 3u, 0u);
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    CHECK(send_range(&receiver, &frame, 0u, 3u, 10u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_PUSH(&receiver, &header_only, 10u, IN_PROGRESS, OK);
    CHECK(send_range(&receiver, &frame, 3u, frame.count - 1u, 10u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_PUSH(&receiver, &frame.packets[frame.count - 1u], 10u, COMPLETE, OK);
    CHECK(holds_field(&receiver, &frame, 0u, 10u));

    /* One to three bytes hold no payload header. */
    empty.payload = frame.packets[0].payload_header;
    for (index = 1u; index < JXSV_PAYLOAD_HEADER_SIZE; ++index)
    {
        empty.payload_size = index;
        empty.sequence_number = receiver.sequence++;
        CHECK(jxsv_depacketizer_push(&receiver.depacketizer, &empty, &receiver.result) ==
              JXSV_STATUS_TRUNCATED_INPUT);
    }
    return 0;
}

/* SMPTE ST 2110-10:2022 7.6.1: both segments of a PsF frame carry the same timestamp, and the
 * second interlaced field is half a frame period later (1,800 at 90 kHz and 25 frames/s).
 * RFC 9134 section 4.2 as published gave both fields the frame's timestamp; erratum 6752 lets
 * them differ. F identifies the frame, so both fields carry one F (section 4.3). A second field
 * that is earlier, or has another F, belongs to a frame whose first field is missing. */
static int test_second_field(void)
{
    static const struct
    {
        jxsv_scan_mode scan;
        uint32_t second_timestamp;
        uint8_t second_f;
        uint8_t paired;
    } cases[] = {
        {JXSV_SCAN_PSF, 100u, 7u, 1u},        {JXSV_SCAN_INTERLACED, 1900u, 7u, 1u},
        {JXSV_SCAN_INTERLACED, 100u, 7u, 1u}, {JXSV_SCAN_INTERLACED, 99u, 7u, 0u},
        {JXSV_SCAN_PSF, 99u, 7u, 0u},         {JXSV_SCAN_INTERLACED, 1900u, 8u, 0u},
    };
    static sent_frame first;
    static sent_frame second;
    static test_receiver receiver;
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        jxsv_status incident = JXSV_STATUS_OK;

        CHECK(make_frame(&first, cases[index].scan, 7u) == 0 &&
              make_frame(&second, cases[index].scan, cases[index].second_f) == 0);
        CHECK(open_receiver(&receiver, &first.config) == 0);
        CHECK_FIELD(&receiver, &first, 0u, 100u, COMPLETE, OK);
        CHECK(holds_field(&receiver, &first, 0u, 100u) && receiver.result.frame_complete == 0u);
        CHECK(send_field(&receiver, &second, 1u, cases[index].second_timestamp, &incident) ==
              JXSV_STATUS_COMPLETE);
        CHECK(incident == (cases[index].paired ? JXSV_STATUS_OK : JXSV_STATUS_DISCONTINUITY));
        CHECK(holds_field(&receiver, &second, 1u, cases[index].second_timestamp) &&
              receiver.result.frame_complete == cases[index].paired);
    }
    return 0;
}

/* A receiver that loses or never saw the first field still delivers the second. */
static int test_lone_second_field(void)
{
    static sent_frame frame;
    static test_receiver receiver;
    size_t mode;

    for (mode = 0u; mode < 2u; ++mode)
    {
        CHECK(make_frame_with_display(
                  &frame, mode == 0u ? JXSV_TRANSMISSION_SEQUENTIAL : JXSV_TRANSMISSION_ARBITRARY,
                  JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PSF, 0u, NULL) == 0);
        CHECK(open_receiver(&receiver, &frame.config) == 0);
        CHECK(send_range(&receiver, &frame, 0u, 2u, 50u, JXSV_STATUS_IN_PROGRESS) == 0);
        ++receiver.sequence;
        CHECK_PUSH(&receiver, &frame.packets[3], 50u, IGNORED_PACKET, PACKET_LOSS);
        CHECK(send_range(&receiver, &frame, 4u, frame.count / 2u, 50u,
                         JXSV_STATUS_IGNORED_PACKET) == 0);
        CHECK_FIELD(&receiver, &frame, 1u, 50u, COMPLETE, OK);
        CHECK(holds_field(&receiver, &frame, 1u, 50u) && receiver.result.frame_complete == 0u);

        CHECK(open_receiver(&receiver, &frame.config) == 0);
        CHECK_FIELD(&receiver, &frame, 1u, 50u, COMPLETE, OK);
        CHECK(receiver.result.frame_complete == 0u);
    }
    return 0;
}

/* A first field where the second belongs: the second is reported missing, and the new frame
 * starts. */
static int test_first_field_where_second_belongs(void)
{
    static sent_frame frame;
    static test_receiver receiver;

    CHECK(make_frame(&frame, JXSV_SCAN_INTERLACED, 0u) == 0);
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    CHECK_FIELD(&receiver, &frame, 0u, 100u, COMPLETE, OK);
    CHECK_FIELD(&receiver, &frame, 0u, 200u, COMPLETE, DISCONTINUITY);
    CHECK(holds_field(&receiver, &frame, 0u, 200u) && receiver.result.frame_complete == 0u);
    CHECK_FIELD(&receiver, &frame, 1u, 200u, COMPLETE, OK);
    CHECK(receiver.result.frame_complete == 1u);
    return 0;
}

/* RFC 9134 section 4.2: the timestamp increases when a new frame begins, so a frame that repeats
 * the one before it is a discontinuity, and so is a skipped F. */
static int test_frame_succession(void)
{
    static const struct
    {
        uint32_t timestamp;
        uint8_t f_counter;
        uint8_t continuous;
    } cases[] = {
        {101u, 0u, 1u},
        {100u, 0u, 0u},
        {99u, 0u, 0u},
        {101u, 31u, 0u},
        {101u, 1u, 0u},
        {100u + UINT32_C(0x7fffffff), 0u, 1u},
        {100u + UINT32_C(0x80000000), 0u, 0u},
    };
    static sent_frame first;
    static sent_frame second;
    static test_receiver receiver;
    size_t index;

    CHECK(make_frame(&first, JXSV_SCAN_PROGRESSIVE, 31u) == 0);
    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        jxsv_status incident = JXSV_STATUS_OK;

        CHECK(make_frame(&second, JXSV_SCAN_PROGRESSIVE, cases[index].f_counter) == 0);
        CHECK(open_receiver(&receiver, &first.config) == 0);
        CHECK_FIELD(&receiver, &first, 0u, 100u, COMPLETE, OK);
        CHECK(send_field(&receiver, &second, 0u, cases[index].timestamp, &incident) ==
              JXSV_STATUS_COMPLETE);
        CHECK(incident == (cases[index].continuous ? JXSV_STATUS_OK : JXSV_STATUS_DISCONTINUITY));
        CHECK(holds_field(&receiver, &second, 0u, cases[index].timestamp));
    }

    /* The timestamp wraps. */
    CHECK(make_frame(&second, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    CHECK(open_receiver(&receiver, &first.config) == 0);
    CHECK_FIELD(&receiver, &first, 0u, UINT32_C(0xffffff00), COMPLETE, OK);
    CHECK_FIELD(&receiver, &second, 0u, 3u, COMPLETE, OK);
    return 0;
}

/* RFC 9134 section 3.4: both fields of a frame carry byte-identical boxes. A second field whose
 * boxes differ is delivered and says so. */
static int test_field_box_mismatch(void)
{
    const jxsv_mastering_display display = test_mastering_display();
    jxsv_mastering_display brighter = display;
    const jxsv_mastering_display *const boxes[][2] = {
        {&display, &display}, {&display, &brighter}, {&display, NULL}, {NULL, &display}};
    static sent_frame first;
    static sent_frame second;
    static test_receiver receiver;
    size_t index;

    brighter.maximum_content_light_level = 1001u;
    for (index = 0u; index < 4u; ++index)
    {
        CHECK(make_frame_with_display(&first, JXSV_TRANSMISSION_SEQUENTIAL,
                                      JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED, 0u,
                                      boxes[index][0]) == 0 &&
              make_frame_with_display(&second, JXSV_TRANSMISSION_SEQUENTIAL,
                                      JXSV_PACKETIZATION_CODESTREAM, JXSV_SCAN_INTERLACED, 0u,
                                      boxes[index][1]) == 0);
        CHECK(open_receiver(&receiver, &first.config) == 0);
        CHECK_FIELD(&receiver, &first, 0u, 100u, COMPLETE, OK);
        CHECK(receiver.result.box_status == JXSV_STATUS_OK);
        CHECK_FIELD(&receiver, &second, 1u, 101u, COMPLETE, OK);
        CHECK(receiver.result.box_status ==
              (index == 0u ? JXSV_STATUS_OK : JXSV_STATUS_METADATA_MISMATCH));
        CHECK(holds_field(&receiver, &second, 1u, 101u) && receiver.result.frame_complete == 1u);
        /* A lone second field has nothing to differ from. */
        CHECK_FIELD(&receiver, &second, 1u, 201u, COMPLETE, DISCONTINUITY);
        CHECK(receiver.result.box_status == JXSV_STATUS_OK);
    }

    /* PREC differs: readers ignore it (ISO/IEC 21122-3 A.5.4.3), but the bytes differ. The boxes
     * are compared even when a codestream header fails: here SOC becomes EOC. */
    CHECK(make_frame(&first, JXSV_SCAN_INTERLACED, 0u) == 0);
    first.segments[1][51] = 1u;
    first.segments[1][PREFIX + 1u] = 0x11u;
    CHECK(open_receiver(&receiver, &first.config) == 0);
    CHECK_FIELD(&receiver, &first, 0u, 100u, COMPLETE, OK);
    CHECK_FIELD(&receiver, &first, 1u, 101u, COMPLETE, OK);
    CHECK(receiver.result.box_status == JXSV_STATUS_METADATA_MISMATCH &&
          receiver.result.codestream_status == JXSV_STATUS_INVALID_COMBINATION);
    return 0;
}

/* A gap costs the frame in progress, and the packet that reveals it may start the next one. */
static int test_packet_loss(void)
{
    static sent_frame frames[3];
    static test_receiver receiver;
    size_t index;

    for (index = 0u; index < 3u; ++index)
        CHECK(make_frame(&frames[index], JXSV_SCAN_PROGRESSIVE, (uint8_t)index) == 0);

    /* Inside a frame: the rest of it is ignored, and the next is whole. */
    CHECK(open_receiver(&receiver, &frames[0].config) == 0);
    CHECK(send_range(&receiver, &frames[0], 0u, 2u, 10u, JXSV_STATUS_IN_PROGRESS) == 0);
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &frames[0].packets[3], 10u, IGNORED_PACKET, PACKET_LOSS);
    CHECK(send_range(&receiver, &frames[0], 4u, frames[0].count, 10u, JXSV_STATUS_IGNORED_PACKET) ==
          0);
    CHECK_FIELD(&receiver, &frames[1], 0u, 20u, COMPLETE, OK);

    /* The marker packet: the next frame's first packet reveals the gap. */
    CHECK(send_range(&receiver, &frames[2], 0u, frames[2].count - 1u, 30u,
                     JXSV_STATUS_IN_PROGRESS) == 0);
    ++receiver.sequence;
    CHECK_FIELD(&receiver, &frames[0], 0u, 40u, COMPLETE, PACKET_LOSS);
    CHECK(holds_field(&receiver, &frames[0], 0u, 40u));

    /* Whole frames between two frames. */
    receiver.sequence = (uint16_t)(receiver.sequence + 2u * frames[1].count);
    CHECK_FIELD(&receiver, &frames[1], 0u, 90u, COMPLETE, PACKET_LOSS);
    return 0;
}

/* A field in one packet right after a gap is delivered, with the gap as its incident. */
static int test_one_packet_field_after_loss(void)
{
    static sent_frame frame;
    static test_receiver receiver;

    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    CHECK(packetize(&frame, JXSV_PAYLOAD_HEADER_SIZE + TEST_SEGMENT_CAPACITY, 0u) == 0 &&
          frame.count == 1u);
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    CHECK_PUSH(&receiver, &frame.packets[0], 10u, COMPLETE, OK);
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &frame.packets[0], 20u, COMPLETE, PACKET_LOSS);
    CHECK(holds_field(&receiver, &frame, 0u, 20u));
    return 0;
}

/* A receiver that joins in the middle of a frame ignores its rest. */
static int test_join_mid_frame(void)
{
    static sent_frame frame;
    static test_receiver receiver;

    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    CHECK(send_range(&receiver, &frame, 3u, frame.count, 10u, JXSV_STATUS_IGNORED_PACKET) == 0);
    CHECK_FIELD(&receiver, &frame, 0u, 20u, COMPLETE, OK);
    return 0;
}

/* A packet up to 3000 behind the expected sequence number is late, and a frame in progress survives
 * it. Beyond that the sender started anew. */
static int test_sequence_windows(void)
{
    static const struct
    {
        uint16_t ahead; /* Of the expected sequence number. */
        jxsv_status incident;
        uint8_t late;
    } cases[] = {
        {1u, JXSV_STATUS_PACKET_LOSS, 0u},
        {0x7fffu, JXSV_STATUS_PACKET_LOSS, 0u},
        {0x8000u, JXSV_STATUS_DISCONTINUITY, 0u},
        {UINT16_C(0xf447) /* -3001 */, JXSV_STATUS_DISCONTINUITY, 0u},
        {UINT16_C(0xf448) /* -3000 */, JXSV_STATUS_OK, 1u},
        {UINT16_MAX, JXSV_STATUS_OK, 1u},
    };
    static sent_frame frame;
    static test_receiver receiver;
    size_t index;

    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        CHECK(open_receiver(&receiver, &frame.config) == 0);
        receiver.sequence = 1000u;
        CHECK(send_range(&receiver, &frame, 0u, 2u, 10u, JXSV_STATUS_IN_PROGRESS) == 0);
        /* A position the frame does not hold yet. */
        CHECK(push_at(&receiver, &frame.packets[5], (uint16_t)(1002u + cases[index].ahead), 10u) ==
              JXSV_STATUS_IGNORED_PACKET);
        CHECK(receiver.result.incident == cases[index].incident);
        if (cases[index].late != 0u)
        {
            CHECK(send_range(&receiver, &frame, 2u, frame.count - 1u, 10u,
                             JXSV_STATUS_IN_PROGRESS) == 0);
            CHECK_PUSH(&receiver, &frame.packets[frame.count - 1u], 10u, COMPLETE, OK);
            CHECK(holds_field(&receiver, &frame, 0u, 10u));
        }
        else
        {
            receiver.sequence = (uint16_t)(1003u + cases[index].ahead);
            CHECK_FIELD(&receiver, &frame, 0u, 20u, COMPLETE, OK);
        }
    }
    return 0;
}

/* Two network paths carry the same packets (SMPTE ST 2022-7), one a frame behind the other. The
 * copies never disturb the stream, whatever was in progress. */
static int test_late_copies(void)
{
    static sent_frame frames[4];
    static test_receiver receiver;
    size_t field_packets;
    size_t sent;

    for (sent = 0u; sent < 4u; ++sent)
        CHECK(make_frame(&frames[sent], JXSV_SCAN_INTERLACED, (uint8_t)sent) == 0);
    field_packets = frames[0].count / 2u;
    CHECK(open_receiver(&receiver, &frames[0].config) == 0);
    for (sent = 0u; sent < 4u * frames[0].count; ++sent)
    {
        const size_t position = sent % frames[0].count;
        const jxsv_packetizer_packet *const packet =
            &frames[sent / frames[0].count].packets[position];

        CHECK(
            push_at(&receiver, packet, (uint16_t)sent, (uint32_t)(100u * (sent / field_packets))) ==
            (packet->marker != 0u ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
        CHECK(receiver.result.incident == JXSV_STATUS_OK);
        /* The copy from a field ago, a first-field packet during the second field or the other way
         * round, and the one just sent. */
        if (sent >= field_packets)
        {
            const size_t old = sent - field_packets;

            CHECK(push_at(&receiver, &frames[old / frames[0].count].packets[old % frames[0].count],
                          (uint16_t)old,
                          (uint32_t)(100u * (old / field_packets))) == JXSV_STATUS_IGNORED_PACKET);
            CHECK(receiver.result.incident == JXSV_STATUS_OK);
        }
        CHECK(
            push_at(&receiver, packet, (uint16_t)sent, (uint32_t)(100u * (sent / field_packets))) ==
            (packet->marker != 0u ? JXSV_STATUS_IGNORED_PACKET : JXSV_STATUS_DUPLICATE_PACKET));
    }
    return 0;
}

/* A sender that stops a frame early and keeps its sequence numbers: the next frame's first packet
 * reveals it. */
static int test_frame_cut_short(void)
{
    static sent_frame frames[3];
    static test_receiver receiver;
    size_t index;

    for (index = 0u; index < 3u; ++index)
        CHECK(make_frame(&frames[index], JXSV_SCAN_PROGRESSIVE, (uint8_t)index) == 0);
    CHECK(open_receiver(&receiver, &frames[0].config) == 0);
    CHECK(send_range(&receiver, &frames[0], 0u, 3u, 20u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[1], 0u, 30u, COMPLETE, DISCONTINUITY);

    /* One that joins another frame midway cannot start it. */
    CHECK(send_range(&receiver, &frames[2], 0u, 2u, 40u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_PUSH(&receiver, &frames[0].packets[2], 40u, IGNORED_PACKET, DISCONTINUITY);
    CHECK(send_range(&receiver, &frames[0], 3u, frames[0].count, 40u, JXSV_STATUS_IGNORED_PACKET) ==
          0);
    CHECK_FIELD(&receiver, &frames[1], 0u, 50u, COMPLETE, OK);

    /* A frame that begins after its first packet. */
    CHECK_PUSH(&receiver, &frames[2].packets[1], 60u, IGNORED_PACKET, DISCONTINUITY);
    CHECK(send_range(&receiver, &frames[2], 2u, frames[2].count, 60u, JXSV_STATUS_IGNORED_PACKET) ==
          0);

    /* A frame sent again from its start is delivered. */
    CHECK(send_range(&receiver, &frames[0], 0u, 3u, 70u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[0], 0u, 70u, COMPLETE, DISCONTINUITY);
    CHECK(holds_field(&receiver, &frames[0], 0u, 70u));
    return 0;
}

/* A new sequence number for a position already filled is not a duplicate. It drops the frame. */
static int test_repeated_position(void)
{
    static sent_frame frame;
    static test_receiver receiver;
    size_t mode;

    for (mode = 0u; mode < 2u; ++mode)
    {
        CHECK(make_sliced_frame(
                  &frame, mode == 0u ? JXSV_TRANSMISSION_SEQUENTIAL : JXSV_TRANSMISSION_ARBITRARY,
                  0u) == 0);
        CHECK(open_receiver(&receiver, &frame.config) == 0);
        CHECK(send_range(&receiver, &frame, 0u, 4u, 10u, JXSV_STATUS_IN_PROGRESS) == 0);
        CHECK_PUSH(&receiver, &frame.packets[3], 10u, IGNORED_PACKET, DISCONTINUITY);
        CHECK(send_range(&receiver, &frame, 4u, frame.count, 10u, JXSV_STATUS_IGNORED_PACKET) == 0);
        CHECK_FIELD(&receiver, &frame, 0u, 20u, COMPLETE, OK);
    }
    return 0;
}

/* With T=0 the packets of a field come in any order, so a receiver that joins one, or sees a gap
 * before one, learns that it lacks packets only when the next field begins. The join or the gap has
 * explained that, so it is no second incident. A frame cut short later is. */
static int test_arbitrary_resynchronization(void)
{
    static sent_frame frames[4];
    static test_receiver receiver;
    jxsv_packetizer_packet refused;
    size_t index;

    for (index = 0u; index < 4u; ++index)
        CHECK(make_sliced_frame(&frames[index], JXSV_TRANSMISSION_ARBITRARY, (uint8_t)index) == 0);

    /* Joined. */
    CHECK(open_receiver(&receiver, &frames[0].config) == 0);
    CHECK(send_range(&receiver, &frames[0], 2u, frames[0].count, 10u, JXSV_STATUS_IN_PROGRESS) ==
          0);
    CHECK_FIELD(&receiver, &frames[1], 0u, 20u, COMPLETE, OK);
    CHECK_FIELD(&receiver, &frames[2], 0u, 30u, COMPLETE, OK);

    /* A gap within a field, whose rest is known by its timestamp. */
    CHECK_PUSH(&receiver, &frames[3].packets[0], 40u, IN_PROGRESS, OK);
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &frames[3].packets[2], 40u, IGNORED_PACKET, PACKET_LOSS);
    CHECK(send_range(&receiver, &frames[3], 3u, frames[3].count, 40u, JXSV_STATUS_IGNORED_PACKET) ==
          0);
    CHECK_FIELD(&receiver, &frames[0], 0u, 50u, COMPLETE, OK);
    CHECK_FIELD(&receiver, &frames[1], 0u, 60u, COMPLETE, OK);

    /* A gap that takes the start of a field. */
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &frames[2].packets[1], 70u, IN_PROGRESS, PACKET_LOSS);
    CHECK(send_range(&receiver, &frames[2], 2u, frames[2].count, 70u, JXSV_STATUS_IN_PROGRESS) ==
          0);
    CHECK_FIELD(&receiver, &frames[3], 0u, 80u, COMPLETE, OK);

    /* A skipped F and a frame cut short, with every packet accounted for. */
    CHECK_FIELD(&receiver, &frames[1], 0u, 90u, COMPLETE, DISCONTINUITY);
    CHECK(send_range(&receiver, &frames[2], 0u, 5u, 100u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[3], 0u, 110u, COMPLETE, DISCONTINUITY);

    /* After a loss whose frame is known, the next frame starts for certain, so cutting it short is
     * a second incident, and so is cutting the one after it. */
    /* F went from 3 to 0. */
    CHECK_PUSH(&receiver, &frames[0].packets[0], 120u, IN_PROGRESS, DISCONTINUITY);
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &frames[0].packets[2], 120u, IGNORED_PACKET, PACKET_LOSS);
    CHECK(send_range(&receiver, &frames[1], 0u, 5u, 130u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_PUSH(&receiver, &frames[2].packets[0], 140u, IN_PROGRESS, DISCONTINUITY);
    CHECK(send_range(&receiver, &frames[2], 1u, 5u, 140u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[3], 0u, 150u, COMPLETE, DISCONTINUITY);

    /* The same after joining: only the joined frame may lack packets without an incident. */
    CHECK(open_receiver(&receiver, &frames[0].config) == 0);
    CHECK(send_range(&receiver, &frames[0], 2u, frames[0].count, 10u, JXSV_STATUS_IN_PROGRESS) ==
          0);
    CHECK(send_range(&receiver, &frames[1], 0u, 4u, 20u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[2], 0u, 30u, COMPLETE, DISCONTINUITY);

    /* An empty packet or one that is refused does not say where the gap before it ended. */
    receiver.sequence = (uint16_t)(receiver.sequence + 2u);
    CHECK(jxsv_depacketizer_push(
              &receiver.depacketizer,
              &(jxsv_depacketizer_packet){.sequence_number = receiver.sequence++, .timestamp = 40u},
              &receiver.result) == JXSV_STATUS_IGNORED_PACKET &&
          receiver.result.incident == JXSV_STATUS_PACKET_LOSS);
    CHECK(send_range(&receiver, &frames[3], 2u, 5u, 40u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[0], 0u, 50u, COMPLETE, OK);
    refused = frames[1].packets[0];
    refused.payload_header[0] ^= 0x80u; /* T = 1 */
    CHECK_PUSH(&receiver, &refused, 60u, METADATA_MISMATCH, OK);
    CHECK(send_range(&receiver, &frames[1], 1u, 5u, 60u, JXSV_STATUS_IN_PROGRESS) == 0);
    CHECK_FIELD(&receiver, &frames[2], 0u, 70u, COMPLETE, OK);
    return 0;
}

/* The packets left of a dropped T=0 frame are known by its timestamp until the next frame starts.
 * A later frame with that timestamp, after the 32 bits wrapped or a clip restarted, is another. */
static int test_dropped_timestamp_returns(void)
{
    static sent_frame frames[3];
    static test_receiver receiver;
    size_t index;

    for (index = 0u; index < 3u; ++index)
        CHECK(make_sliced_frame(&frames[index], JXSV_TRANSMISSION_ARBITRARY, (uint8_t)index) == 0);
    CHECK(open_receiver(&receiver, &frames[0].config) == 0);
    CHECK_PUSH(&receiver, &frames[0].packets[0], 100u, IN_PROGRESS, OK);
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &frames[0].packets[2], 100u, IGNORED_PACKET, PACKET_LOSS);
    CHECK_FIELD(&receiver, &frames[1], 0u, 200u, COMPLETE, OK);
    ++receiver.sequence;
    CHECK_FIELD(&receiver, &frames[2], 0u, 100u, COMPLETE, PACKET_LOSS);
    CHECK(holds_field(&receiver, &frames[2], 0u, 100u));
    return 0;
}

/* RFC 9134 section 4.3: T and K stay constant for the stream, I is 00 for progressive payloads, and
 * L is set whenever the marker is, in codestream mode only then. A packet that breaks this is
 * refused and drops the frame. */
static int test_payload_header_against_stream(void)
{
    static sent_frame frame;
    static sent_frame sliced;
    static test_receiver receiver;
    jxsv_packetizer_packet altered;

    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    CHECK(make_sliced_frame(&sliced, JXSV_TRANSMISSION_SEQUENTIAL, 0u) == 0);
    CHECK(open_receiver(&receiver, &frame.config) == 0);

#define CHECK_ALTERED(source, expected)                                                            \
    CHECK_PUSH(&receiver, &(source).packets[0], 10u, IN_PROGRESS, OK);                             \
    CHECK_PUSH(&receiver, &altered, 10u, expected, OK);                                            \
    CHECK_PUSH(&receiver, &(source).packets[2], 10u, IGNORED_PACKET, OK)
    altered = frame.packets[1];
    altered.payload_header[0] ^= 0x40u; /* K = 1 */
    CHECK_ALTERED(frame, METADATA_MISMATCH);
    altered = frame.packets[1];
    altered.payload_header[0] ^= 0x10u; /* I = 10, a first field */
    CHECK_ALTERED(frame, METADATA_MISMATCH);
    altered = frame.packets[1];
    altered.payload_header[0] ^= 0x08u; /* I = 01, reserved */
    CHECK_ALTERED(frame, RESERVED_VALUE);
    altered = frame.packets[1];
    altered.payload_header[0] ^= 0x20u; /* L without the marker */
    CHECK_ALTERED(frame, INVALID_COMBINATION);
    altered = frame.packets[1];
    altered.marker = 1u; /* The marker without L */
    CHECK_ALTERED(frame, INVALID_COMBINATION);

    CHECK(open_receiver(&receiver, &sliced.config) == 0);
    altered = sliced.packets[1];
    altered.payload_header[0] ^= 0x80u; /* T = 0 */
    CHECK_ALTERED(sliced, METADATA_MISMATCH);
    altered = sliced.packets[1];
    altered.marker = 1u;
    CHECK_ALTERED(sliced, INVALID_COMBINATION);
#undef CHECK_ALTERED

    /* A packet that is refused can also reveal a gap. */
    CHECK_PUSH(&receiver, &sliced.packets[0], 20u, IN_PROGRESS, OK);
    ++receiver.sequence;
    CHECK_PUSH(&receiver, &altered, 20u, INVALID_COMBINATION, PACKET_LOSS);
    CHECK_FIELD(&receiver, &sliced, 0u, 30u, COMPLETE, OK);
    return 0;
}

/* SEP and P number 2^22 packets of a codestream unit, 2048 of a slice unit, and 2047 slices. A
 * packet that is not the last where its counters end announces a field they cannot number. */
static int test_counter_limits(void)
{
    static const struct
    {
        jxsv_packetization_mode packetization;
        uint16_t sep;
        uint16_t p;
        uint8_t last;
        uint8_t marker;
        uint8_t over;
    } cases[] = {
        {JXSV_PACKETIZATION_CODESTREAM, 2047u, 2047u, 0u, 0u, 1u},
        {JXSV_PACKETIZATION_CODESTREAM, 2047u, 2047u, 1u, 1u, 0u},
        {JXSV_PACKETIZATION_CODESTREAM, 2047u, 2046u, 0u, 0u, 0u},
        {JXSV_PACKETIZATION_CODESTREAM, 0u, 2047u, 0u, 0u, 0u},
        {JXSV_PACKETIZATION_SLICE, 2047u, 2047u, 0u, 0u, 1u},
        {JXSV_PACKETIZATION_SLICE, 5u, 2047u, 0u, 0u, 1u},
        {JXSV_PACKETIZATION_SLICE, 5u, 2047u, 1u, 0u, 0u},
        {JXSV_PACKETIZATION_SLICE, 2046u, 3u, 1u, 0u, 1u},
        {JXSV_PACKETIZATION_SLICE, 2046u, 3u, 1u, 1u, 0u},
        {JXSV_PACKETIZATION_SLICE, 2046u, 3u, 0u, 0u, 0u},
        {JXSV_PACKETIZATION_SLICE, 2047u, 3u, 1u, 0u, 0u},
    };
    static test_receiver receiver;
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        const jxsv_stream_config config = test_config(
            JXSV_TRANSMISSION_SEQUENTIAL, cases[index].packetization, JXSV_SCAN_PROGRESSIVE);
        const jxsv_payload_header header = {
            .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
            .packetization_mode = (uint8_t)cases[index].packetization,
            .last_packet_in_unit = cases[index].last,
            .sep_counter = cases[index].sep,
            .p_counter = cases[index].p,
        };
        jxsv_packetizer_packet packet = {
            .data = receiver.reassembly, .data_size = 1u, .marker = cases[index].marker};

        CHECK(jxsv_payload_header_serialize(&header, packet.payload_header,
                                            JXSV_PAYLOAD_HEADER_SIZE) == JXSV_STATUS_OK);
        CHECK(open_receiver(&receiver, &config) == 0);
        CHECK(push(&receiver, &packet, 1u) ==
              (cases[index].over != 0u ? JXSV_STATUS_LIMIT_EXCEEDED : JXSV_STATUS_IGNORED_PACKET));
    }
    return 0;
}

/* The storage bounds a field: the packet past it is refused, and a field that just fits completes.
 */
static int test_storage_limits(void)
{
    static sent_frame frame;
    static test_receiver receiver;
    size_t variant;

    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    for (variant = 0u; variant < 3u; ++variant)
    {
        const size_t packets = frame.count - (variant == 1u ? 1u : 0u);
        const size_t bytes = frame.fields[0].size - (variant == 2u ? 1u : 0u);

        memset(&receiver, 0, sizeof(receiver));
        CHECK(jxsv_depacketizer_init(&receiver.depacketizer, &frame.config, receiver.fragments,
                                     packets, receiver.bytes, bytes, NULL, 0u) == JXSV_STATUS_OK);
        CHECK(send_range(&receiver, &frame, 0u, frame.count - 1u, 10u, JXSV_STATUS_IN_PROGRESS) ==
              0);
        if (variant == 0u)
            CHECK_PUSH(&receiver, &frame.packets[frame.count - 1u], 10u, COMPLETE, OK);
        else
            CHECK_PUSH(&receiver, &frame.packets[frame.count - 1u], 10u, LIMIT_EXCEEDED, OK);
    }
    return 0;
}

/* RFC 9134 section 4.2 and Figure 8: the marker is on the packet that ends the last slice. A field
 * that is marked elsewhere or twice, whose units do not run from P=0 to L=1, or that has other
 * slices than its header gives, is refused or never completes. */
static int test_malformed_slice_fields(void)
{
    static sent_frame frame;
    static sent_frame next;
    static sent_frame altered;
    static test_receiver receiver;
    size_t mode;

    for (mode = 0u; mode < 2u; ++mode)
    {
        const jxsv_transmission_mode transmission =
            mode == 0u ? JXSV_TRANSMISSION_SEQUENTIAL : JXSV_TRANSMISSION_ARBITRARY;
        const int arbitrary = mode == 1u;

        CHECK(make_sliced_frame(&frame, transmission, 0u) == 0 &&
              make_sliced_frame(&next, transmission, 1u) == 0);

#define CHECK_MALFORMED(count, expected)                                                           \
    do                                                                                             \
    {                                                                                              \
        CHECK(open_receiver(&receiver, &frame.config) == 0);                                       \
        CHECK(send_range(&receiver, &altered, 0u, (count) - 1u, 10u, JXSV_STATUS_IN_PROGRESS) ==   \
              0);                                                                                  \
        CHECK(push(&receiver, &altered.packets[(count) - 1u], 10u) == (expected));                 \
    } while (0)

        if (arbitrary)
        {
            /* The marker on slice 0 as well. Sent first, before the header unit's first packet, it
             * leaves no place for slice 1. Sent after slice 1's, it is the second. */
            altered = frame;
            altered.packets[SLICE_0 + 1].marker = 1u;
            altered.packets[0] = altered.packets[SLICE_0 + 1];
            altered.packets[SLICE_0 + 1] = altered.packets[SLICE_1];
            CHECK_MALFORMED((size_t)SLICE_0 + 2u, JXSV_STATUS_INVALID_COMBINATION);
            altered = frame;
            altered.packets[SLICE_0 + 1].marker = 1u;
            altered.packets[0] = frame.packets[SLICE_1 + 1];
            CHECK_MALFORMED((size_t)SLICE_0 + 2u, JXSV_STATUS_INVALID_COMBINATION);
        }

        /* A third slice, which the header does not give. */
        altered = frame;
        altered.packets[SLICE_1 + 1].marker = 0u;
        altered.packets[SLICED_COUNT] = frame.packets[SLICE_1 + 1];
        set_header(&altered.packets[SLICED_COUNT], 2u, 0u, 1u);
        CHECK_MALFORMED((size_t)SLICED_COUNT + 1u, JXSV_STATUS_INVALID_COMBINATION);

        /* One slice where the header gives two. */
        altered = frame;
        altered.packets[SLICE_0 + 1].marker = 1u;
        CHECK_MALFORMED((size_t)SLICE_0 + 2u, JXSV_STATUS_INVALID_COMBINATION);

        /* PIH byte 26 holds NL,x and NL,y; NL,y = 7 is reserved and leaves the slice count
         * unknown. */
        altered = frame;
        frame.segments[0][PREFIX + 32u] |= 7u;
        CHECK_MALFORMED((size_t)SLICED_COUNT, JXSV_STATUS_RESERVED_VALUE);
        frame.segments[0][PREFIX + 32u] = (uint8_t)(frame.segments[0][PREFIX + 32u] & 0xf0u) | 1u;

        /* A unit without its P=1 packet, which has no gap in the sequence numbers. With T=0 the
         * field waits for it, and the next field shows that it will not come. */
        altered = frame;
        set_header(&altered.packets[SLICE_0 + 1], 0u, 2u, 1u);
        if (arbitrary)
        {
            CHECK_MALFORMED((size_t)SLICED_COUNT, JXSV_STATUS_IN_PROGRESS);
            CHECK_FIELD(&receiver, &next, 0u, 20u, COMPLETE, OK); /* The field was joined. */
        }
        else
        {
            CHECK_MALFORMED((size_t)SLICE_0 + 2u, JXSV_STATUS_IGNORED_PACKET);
            CHECK(receiver.result.incident == JXSV_STATUS_DISCONTINUITY);
        }

        /* A unit that ends twice has the same outcome. */
        altered = frame;
        set_header(&altered.packets[SLICE_0], 0u, 0u, 1u);
        if (arbitrary)
        {
            CHECK_MALFORMED((size_t)SLICED_COUNT, JXSV_STATUS_IN_PROGRESS);
            CHECK_FIELD(&receiver, &next, 0u, 20u, COMPLETE, OK);
        }
        else
        {
            CHECK_MALFORMED((size_t)SLICE_0 + 2u, JXSV_STATUS_IGNORED_PACKET);
        }
#undef CHECK_MALFORMED
    }
    return 0;
}

/* The result says what the payload contradicts, and nothing about a size that was not declared. */
static int test_metadata_mismatches(void)
{
    static const struct
    {
        uint16_t width;
        uint16_t height;
        uint32_t mismatches;
    } cases[] = {
        {16u, 16u, 0u}, {17u, 16u, JXSV_MEDIA_WIDTH}, {16u, 18u, JXSV_MEDIA_HEIGHT},
        {0u, 0u, 0u},   {0u, 18u, JXSV_MEDIA_HEIGHT},
    };
    static const jxsv_scan_mode scans[] = {JXSV_SCAN_PROGRESSIVE, JXSV_SCAN_INTERLACED};
    static sent_frame frame;
    static test_receiver receiver;
    size_t scan;
    size_t index;

    for (scan = 0u; scan < 2u; ++scan)
    {
        CHECK(make_frame(&frame, scans[scan], 0u) == 0);
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
        {
            frame.config.width = cases[index].width;
            frame.config.height = cases[index].height;
            CHECK(open_receiver(&receiver, &frame.config) == 0);
            CHECK_FIELD(&receiver, &frame, 0u, 10u, COMPLETE, OK);
            CHECK(receiver.result.metadata_mismatches == cases[index].mismatches);
            CHECK(receiver.result.codestream_header.width == 16u &&
                  receiver.result.codestream_header.height == (scan == 0u ? 16u : 8u) &&
                  receiver.result.codestream_header.component_count == 3u &&
                  receiver.result.codestream_header.slice_count == 1u);
        }
    }

    /* frat's Interlace_Mode, the top two bits of byte 20, against a progressive stream. */
    CHECK(make_frame(&frame, JXSV_SCAN_PROGRESSIVE, 0u) == 0);
    frame.segments[0][20] |= 0x40u;
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    CHECK_FIELD(&receiver, &frame, 0u, 10u, COMPLETE, OK);
    CHECK(receiver.result.metadata_mismatches == JXSV_MEDIA_INTERLACE);

    /* A frat that cannot be read says nothing about interlace: denominator code 3, reserved. */
    CHECK(make_frame(&frame, JXSV_SCAN_INTERLACED, 0u) == 0);
    frame.segments[0][20] = 0x43u;
    CHECK(open_receiver(&receiver, &frame.config) == 0);
    CHECK_FIELD(&receiver, &frame, 0u, 10u, COMPLETE, OK);
    CHECK(receiver.result.box_status == JXSV_STATUS_RESERVED_VALUE &&
          receiver.result.metadata_mismatches == 0u);
    return 0;
}

/* A field whose boxes are laid out correctly completes, and a value that fails in the boxes or the
 * codestream header is reported with it. A layout that fails drops the field. */
static int test_value_failures(void)
{
    static sent_frame frame;
    static test_receiver receiver;
    const jxsv_depacketizer_result *const result = &receiver.result;
    size_t mode;

    for (mode = 0u; mode < 2u; ++mode)
    {
        const int slice_mode = mode == 1u;
        uint8_t *const segment = frame.segments[0];
        uint32_t timestamp = 0u;
        jxsv_status incident;

        CHECK(make_frame_with_display(&frame, JXSV_TRANSMISSION_SEQUENTIAL,
                                      slice_mode ? JXSV_PACKETIZATION_SLICE
                                                 : JXSV_PACKETIZATION_CODESTREAM,
                                      JXSV_SCAN_PROGRESSIVE, 0u, NULL) == 0);
        CHECK(open_receiver(&receiver, &frame.config) == 0);

/* Sends the segment with one byte changed. */
#define SEND_CHANGED(offset, value, expected)                                                      \
    do                                                                                             \
    {                                                                                              \
        const uint8_t original = segment[offset];                                                  \
        segment[offset] = (uint8_t)(value);                                                        \
        receiver.result.picture_segment.data = NULL;                                               \
        timestamp += 10u;                                                                          \
        CHECK(send_field(&receiver, &frame, 0u, timestamp, &incident) == JXSV_STATUS_##expected);  \
        CHECK((result->picture_segment.data == NULL) ==                                            \
              (JXSV_STATUS_##expected != JXSV_STATUS_COMPLETE));                                   \
        segment[offset] = original;                                                                \
    } while (0)

        /* tcod hour 24, out of range, is returned as sent. */
        SEND_CHANGED(26u, 24u, COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_FIELD_OUT_OF_RANGE &&
              result->codestream_status == JXSV_STATUS_OK &&
              result->metadata.timecode_hours == 24u && result->codestream_header.width == 16u &&
              result->metadata_mismatches == 0u);
        /* Frame count 0 is accepted with any time (VSF TR-08:2026 8.1.2.5). */
        SEND_CHANGED(29u, 0u, COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_OK);
        /* frat Interlace_Mode 3 is reserved: the frame rate reads as unknown. */
        SEND_CHANGED(20u, segment[20] | 0xc0u, COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_RESERVED_VALUE &&
              result->metadata.frame_rate_numerator == 0u && result->metadata.interlaced == 0u &&
              result->metadata_mismatches == 0u);
        /* A frame rate of 0. */
        SEND_CHANGED(23u, 0u, COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_FIELD_OUT_OF_RANGE &&
              result->metadata.frame_rate_denominator == 0u);
        /* schar one bit deeper than the codestream: payload mapping does not compare the two. */
        SEND_CHANGED(25u, segment[25] + 0x10u, COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_OK && result->metadata.sample_bit_depth == 11u &&
              result->codestream_header.bit_depth[0] == 10u);
        /* jxpl's Plev differs from the codestream's. */
        SEND_CHANGED(41u, segment[41] ^ 1u, COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_METADATA_MISMATCH &&
              result->codestream_status == JXSV_STATUS_OK &&
              result->metadata.plev == (UINT16_C(0x1004) ^ 1u) &&
              result->codestream_header.plev == UINT16_C(0x1004));

        /* SOC, then CAP, becomes another marker. Codestream mode hands the field out for a decoder
         * to judge. Slice mode needs the slice count that the header no longer gives. */
        if (slice_mode)
        {
            SEND_CHANGED(PREFIX + 1u, 0x11u, INVALID_COMBINATION);
            SEND_CHANGED(PREFIX + 3u, 0x12u, INVALID_COMBINATION);
        }
        else
        {
            SEND_CHANGED(PREFIX + 1u, 0x11u, COMPLETE);
            CHECK(result->box_status == JXSV_STATUS_OK &&
                  result->codestream_status == JXSV_STATUS_INVALID_COMBINATION &&
                  result->codestream_header.width == 0u && result->metadata_mismatches == 0u &&
                  result->codestream.size == frame.fields[0].size - PREFIX &&
                  result->frame_complete == 1u);
            SEND_CHANGED(PREFIX + 3u, 0x12u, COMPLETE);
            CHECK(result->codestream_status == JXSV_STATUS_INVALID_COMBINATION);
        }
        /* The jpvs box type. */
        SEND_CHANGED(4u, 'x', INVALID_COMBINATION);
        SEND_CHANGED(4u, 'j', COMPLETE);
        CHECK(result->box_status == JXSV_STATUS_OK && result->codestream_status == JXSV_STATUS_OK);
#undef SEND_CHANGED
    }
    return 0;
}

/* A bmdm, dmon, or jptp box whose values fail is reported and read as absent. */
static int test_optional_box_values(void)
{
    /* jpvs header 8, jpvi 22, jxpl 12, then bmdm (14), dmon (36), and jptp (14), each with a header
     * of 8: Tbmd, the first chromaticity, and Tseq. */
    static const size_t offsets[] = {50u, 64u, 103u};
    static const uint8_t values[] = {3u, 0xffu, 1u};
    static sent_frame frame;
    static test_receiver receiver;
    const jxsv_depacketizer_result *const result = &receiver.result;
    uint8_t built[TEST_SEGMENT_CAPACITY];
    jxsv_picture_segment_metadata metadata;
    jxsv_span codestream;
    size_t index;

    CHECK(jxsv_picture_segment_parse(built, test_build_segment(built, 0u, 16u, 0xaau), &metadata,
                                     &codestream) == JXSV_STATUS_OK);
    metadata.has_buffer_model = 1u;
    metadata.buffer_model.type = 2u;
    metadata.has_mastering_display = 1u;
    metadata.mastering_display = test_mastering_display();
    metadata.has_transport_parameters = 1u;
    frame.config = test_config(JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_CODESTREAM,
                               JXSV_SCAN_PROGRESSIVE);
    frame.fields[0].data = frame.segments[0];
    CHECK(jxsv_picture_segment_build(&metadata, codestream.data, codestream.size, frame.segments[0],
                                     TEST_SEGMENT_CAPACITY,
                                     &frame.fields[0].size) == JXSV_STATUS_OK);
    CHECK(packetize(&frame, 20u, 0u) == 0);
    for (index = 0u; index < 4u; ++index)
    {
        uint8_t original = 0u;

        if (index < 3u)
        {
            original = frame.segments[0][offsets[index]];
            frame.segments[0][offsets[index]] = values[index];
        }
        CHECK(open_receiver(&receiver, &frame.config) == 0);
        CHECK_FIELD(&receiver, &frame, 0u, 10u, COMPLETE, OK);
        CHECK(result->metadata.has_buffer_model == (index != 0u) &&
              result->metadata.has_mastering_display == (index != 1u) &&
              result->metadata.has_transport_parameters == (index != 2u));
        CHECK(result->box_status == (index == 1u   ? JXSV_STATUS_FIELD_OUT_OF_RANGE
                                     : index == 3u ? JXSV_STATUS_OK
                                                   : JXSV_STATUS_RESERVED_VALUE) &&
              result->codestream_status == JXSV_STATUS_OK);
        if (index < 3u)
            frame.segments[0][offsets[index]] = original;
    }
    return 0;
}

int main(void)
{
    return test_roundtrip() || test_init_and_reset() || test_push_arguments() ||
           test_empty_packets() || test_second_field() || test_lone_second_field() ||
           test_first_field_where_second_belongs() || test_frame_succession() ||
           test_field_box_mismatch() || test_packet_loss() || test_one_packet_field_after_loss() ||
           test_join_mid_frame() || test_sequence_windows() || test_late_copies() ||
           test_frame_cut_short() || test_repeated_position() ||
           test_arbitrary_resynchronization() || test_dropped_timestamp_returns() ||
           test_payload_header_against_stream() || test_counter_limits() || test_storage_limits() ||
           test_malformed_slice_fields() || test_metadata_mismatches() || test_value_failures() ||
           test_optional_box_values();
}
