// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "fuzz_common.h"

#include "../tests/test_common.h"

#include <jxsv/jxsv.h>

#include <stdlib.h>
#include <string.h>

/* What the harnesses assert. A failure is a finding. */
#define REQUIRE(condition)                                                                         \
    do                                                                                             \
    {                                                                                              \
        if (!(condition))                                                                          \
        {                                                                                          \
            fprintf(stderr, "%s:%d: violated: %s\n", __FILE__, __LINE__, #condition);              \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

/* The nine modes RFC 9134 has: T=1 with K=0 and K=1 and T=0 with K=1, for each way to scan. */
static jxsv_stream_config select_mode(uint8_t selector)
{
    const unsigned int mode = selector % 9u;
    const jxsv_stream_config config = {
        .transmission_mode =
            mode % 3u == 2u ? JXSV_TRANSMISSION_ARBITRARY : JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode =
            mode % 3u == 0u ? JXSV_PACKETIZATION_CODESTREAM : JXSV_PACKETIZATION_SLICE,
        .scan_mode = (jxsv_scan_mode)(mode / 3u),
    };
    return config;
}

static size_t write_payload(const jxsv_packetizer_packet *packet, uint8_t *payload, size_t capacity)
{
    REQUIRE(packet->data_size != 0u && packet->data_size <= capacity - JXSV_PAYLOAD_HEADER_SIZE);
    memcpy(payload, packet->payload_header, JXSV_PAYLOAD_HEADER_SIZE);
    memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, packet->data, packet->data_size);
    return JXSV_PAYLOAD_HEADER_SIZE + packet->data_size;
}

/* A completed field's codestream ends where its picture segment ends. */
static void require_nested(const jxsv_depacketizer_result *result)
{
    REQUIRE(result->codestream.size < result->picture_segment.size &&
            result->codestream.data + result->codestream.size ==
                result->picture_segment.data + result->picture_segment.size);
}

void jxsv_fuzz_payload_header_input(const uint8_t *data, size_t size)
{
    jxsv_payload_header header;
    uint8_t written[JXSV_PAYLOAD_HEADER_SIZE];

    /* The seven fields fill the 32 bits, so a header that parses serializes to the same bytes. */
    if (jxsv_payload_header_parse(data, size, &header) == JXSV_STATUS_OK &&
        (jxsv_payload_header_serialize(&header, written, sizeof(written)) != JXSV_STATUS_OK ||
         memcmp(written, data, sizeof(written)) != 0))
    {
        abort();
    }
}

void jxsv_fuzz_picture_segment_input(const uint8_t *data, size_t size)
{
    static uint8_t rebuilt[8192];
    jxsv_picture_segment_metadata metadata;
    jxsv_picture_segment_metadata again;
    jxsv_codestream_header header;
    jxsv_span codestream;
    size_t prefix_size = 0u;
    size_t written = 0u;

    /* The codestream header is found in the boxes' input too, so it is also read on its own. */
    if (jxsv_codestream_header_parse(data, size, &header) == JXSV_STATUS_OK)
    {
        REQUIRE(header.width != 0u && header.height != 0u && header.slice_count != 0u &&
                header.component_count != 0u && header.component_count <= JXSV_MAXIMUM_COMPONENTS);
    }
    if (jxsv_picture_segment_parse(data, size, &metadata, &codestream) != JXSV_STATUS_OK)
    {
        return;
    }
    REQUIRE(jxsv_picture_segment_prefix_size(data, size, &prefix_size) == JXSV_STATUS_OK &&
            codestream.data == data + prefix_size && codestream.size == size - prefix_size);
    REQUIRE(jxsv_codestream_header_parse(codestream.data, codestream.size, &header) ==
            JXSV_STATUS_OK);
    /* The builder asks for more than the parser, but what it writes reads back. */
    if (jxsv_picture_segment_build(&metadata, codestream.data, codestream.size, rebuilt,
                                   sizeof(rebuilt), &written) == JXSV_STATUS_OK)
    {
        jxsv_span copied;

        REQUIRE(jxsv_picture_segment_parse(rebuilt, written, &again, &copied) == JXSV_STATUS_OK);
        REQUIRE(copied.size == codestream.size &&
                memcmp(copied.data, codestream.data, copied.size) == 0);
        REQUIRE(again.ppih == metadata.ppih && again.plev == metadata.plev &&
                again.frame_rate_numerator == metadata.frame_rate_numerator &&
                again.frame_rate_denominator == metadata.frame_rate_denominator &&
                again.interlaced == metadata.interlaced &&
                again.sampling_structure == metadata.sampling_structure &&
                again.has_mastering_display == metadata.has_mastering_display);
    }
}

enum
{
    STREAM_PACKETS = 256,
    STREAM_PAYLOAD = 80
};

typedef struct stream_packet
{
    uint8_t payload[STREAM_PAYLOAD];
    size_t size;
    uint16_t sequence_number;
    uint32_t timestamp;
    uint8_t marker;
} stream_packet;

/* One field of a stream that a sender packetized correctly. */
typedef struct stream_field
{
    uint8_t segment[2][TEST_SEGMENT_CAPACITY];
    jxsv_span spans[2];
    stream_packet packets[STREAM_PACKETS];
    size_t count;
    size_t next;
    uint32_t timestamp;
    uint8_t field_index;
    uint8_t damaged;
} stream_field;

static void begin_stream_frame(stream_field *field, jxsv_packetizer *packetizer, uint8_t number)
{
    const jxsv_scan_mode scan = packetizer->config.stream.scan_mode;
    const size_t fields = scan == JXSV_SCAN_PROGRESSIVE ? 1u : 2u;
    size_t index;

    /* Every frame has bytes of its own. */
    for (index = 0u; index < fields; ++index)
    {
        field->spans[index].data = field->segment[index];
        field->spans[index].size =
            test_build_segment(field->segment[index], scan != JXSV_SCAN_PROGRESSIVE, 8u,
                               (uint8_t)((number * 2u + index) * 8u));
        REQUIRE(field->spans[index].size != 0u);
    }
    if (fields == 1u && number % 2u != 0u)
    {
        field->spans[0].size = test_build_two_slice_segment(field->segment[0]);
        field->segment[0][field->spans[0].size - 3u] = number;
    }
    REQUIRE(jxsv_packetizer_begin_frame(packetizer, field->spans, fields) == JXSV_STATUS_OK);
}

static void begin_stream_field(stream_field *field, jxsv_packetizer *packetizer, uint32_t timestamp,
                               uint8_t field_index)
{
    jxsv_packetizer_packet packet;

    field->count = 0u;
    field->next = 0u;
    field->damaged = 0u;
    field->timestamp = timestamp;
    field->field_index = field_index;
    do
    {
        stream_packet *const stored = &field->packets[field->count];

        REQUIRE(field->count < STREAM_PACKETS);
        REQUIRE(jxsv_packetizer_next(packetizer, &packet) == JXSV_STATUS_OK);
        REQUIRE(packet.field_index == field_index);
        stored->size = write_payload(&packet, stored->payload, sizeof(stored->payload));
        stored->timestamp = timestamp;
        stored->marker = packet.marker;
        ++field->count;
    } while (packet.marker == 0u);
}

static jxsv_status push_stream_packet(jxsv_depacketizer *depacketizer, const stream_packet *packet,
                                      jxsv_depacketizer_result *result)
{
    const jxsv_depacketizer_packet received = {
        packet->payload, packet->size, packet->sequence_number, packet->timestamp, packet->marker};

    return jxsv_depacketizer_push(depacketizer, &received, result);
}

/*
 * A correct stream over a network that the input controls. Byte 0 selects the mode, byte 1 the
 * payload size, and byte 2 the first sequence number. Each byte after them sends a packet, loses
 * some, cuts the field short, repeats an old packet, or reorders what a T=0 sender sends. Whatever
 * happens, every field sent and received whole arrives byte for byte, no other does, and the packet
 * after one cut short reports it. With bit 7 of byte 0 the
 * network also alters packets, and the depacketizer only has to stay consistent.
 */
void jxsv_fuzz_depacketizer_input(const uint8_t *data, size_t size)
{
    static stream_field field;
    static stream_packet history[64];
    static jxsv_fragment fragments[STREAM_PACKETS];
    static uint8_t bytes[TEST_SEGMENT_CAPACITY];
    static uint8_t reassembly[TEST_SEGMENT_CAPACITY];
    jxsv_packetizer_config config = {0};
    jxsv_span slices[8];
    jxsv_packetizer packetizer;
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    size_t sent = 0u;
    size_t lost = 0u;
    size_t offset;
    uint32_t timestamp = UINT32_MAX - 1000u;
    uint16_t sequence;
    uint8_t number = 0u;
    uint8_t previous_arrived = 0u;
    int known_start = 0; /* The field's first packet did not follow a gap. */
    int was_cut = 0;
    int must_report = 0;
    int alters;
    int two_fields;

    if (size < 3u)
    {
        return;
    }
    config.stream = select_mode((uint8_t)(data[0] & 0x7fu));
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u + data[1] % 64u;
    alters = (data[0] & 0x80u) != 0u;
    two_fields = config.stream.scan_mode != JXSV_SCAN_PROGRESSIVE;
    sequence = (uint16_t)(0u - data[2]);
    REQUIRE(jxsv_packetizer_init(&packetizer, &config, slices, 8u) == JXSV_STATUS_OK);
    REQUIRE(jxsv_depacketizer_init(&depacketizer, &config.stream, fragments, STREAM_PACKETS, bytes,
                                   sizeof(bytes), reassembly,
                                   sizeof(reassembly)) == JXSV_STATUS_OK);
    begin_stream_frame(&field, &packetizer, number);
    begin_stream_field(&field, &packetizer, timestamp, 0u);

    for (offset = 3u; offset < size; ++offset)
    {
        const size_t argument = data[offset] >> 3u;
        const size_t losing = argument == 31u ? field.count - field.next : 1u;
        stream_packet *const packet = &field.packets[field.next];
        int last;

        switch (data[offset] & 7u)
        {
        case 4u:                 /* Lost, with the rest of the field for the largest argument. */
            if (argument == 30u) /* Never sent: the sender gave the rest of the field up. */
            {
                must_report |= known_start && field.next != 0u && field.damaged == 0u;
                was_cut = 1;
                field.damaged = 1u;
                field.next = field.count;
                break;
            }
            /* A gap of half the sequence numbers or more looks like a jump back. */
            if (lost + losing >= 0x8000u)
            {
                continue;
            }
            lost += losing;
            field.damaged = 1u;
            sequence = (uint16_t)(sequence + losing);
            field.next += losing;
            break;
        case 5u: /* An old packet again. */
            if (sent != 0u)
            {
                const size_t back = argument % (sent < 64u ? sent : 64u) + 1u;
                const stream_packet *const old = &history[(sent - back) % 64u];
                jxsv_status status;

                /* One further back than the late window looks like a sender that started anew. */
                if ((uint16_t)(sequence - old->sequence_number) > 3000u)
                {
                    continue;
                }
                status = push_stream_packet(&depacketizer, old, &result);
                REQUIRE(status == JXSV_STATUS_DUPLICATE_PACKET ||
                        status == JXSV_STATUS_IGNORED_PACKET || alters);
                REQUIRE(result.incident == JXSV_STATUS_OK || alters);
            }
            continue;
        case 6u: /* A T=0 sender sends in any order. */
            if (config.stream.transmission_mode == JXSV_TRANSMISSION_ARBITRARY)
            {
                stream_packet *const other =
                    &field.packets[field.next + argument % (field.count - field.next)];
                const stream_packet swapped = *packet;

                *packet = *other;
                *other = swapped;
            }
            continue;
        case 7u: /* An altered copy, sent before the packet. */
            if (alters && offset + 2u < size)
            {
                stream_packet altered = *packet;

                altered.sequence_number = (uint16_t)(sequence + (argument & 1u));
                altered.marker ^= (uint8_t)((argument >> 1u) & 1u);
                altered.timestamp += (uint32_t)(argument >> 2u);
                altered.payload[data[offset + 1u] % altered.size] ^= data[offset + 2u];
                altered.size -= data[offset + 2u] % altered.size;
                offset += 2u;
                if (push_stream_packet(&depacketizer, &altered, &result) == JXSV_STATUS_COMPLETE)
                {
                    require_nested(&result);
                }
            }
            continue;
        default:
        {
            jxsv_status status;

            packet->sequence_number = sequence++;
            history[sent++ % 64u] = *packet;
            last = ++field.next == field.count;
            status = push_stream_packet(&depacketizer, packet, &result);
            if (status == JXSV_STATUS_COMPLETE)
            {
                require_nested(&result);
            }
            if (alters)
            {
                break;
            }
            REQUIRE((status == JXSV_STATUS_COMPLETE) == (last && field.damaged == 0u));
            REQUIRE(status == JXSV_STATUS_COMPLETE || status == JXSV_STATUS_IN_PROGRESS ||
                    (status == JXSV_STATUS_IGNORED_PACKET && field.damaged != 0u));
            REQUIRE(result.incident != JXSV_STATUS_DISCONTINUITY || was_cut);
            REQUIRE(result.incident != JXSV_STATUS_OK || !must_report);
            was_cut = 0;
            must_report = 0;
            if (field.next == 1u)
            {
                /* A T=1 field starts with its first packet, whatever came before. */
                known_start = config.stream.transmission_mode == JXSV_TRANSMISSION_SEQUENTIAL ||
                              (sent != 1u && result.incident != JXSV_STATUS_PACKET_LOSS);
            }
            if (status == JXSV_STATUS_COMPLETE)
            {
                const jxsv_span expected = field.spans[field.field_index];

                REQUIRE(result.picture_segment.size == expected.size &&
                        memcmp(result.picture_segment.data, expected.data, expected.size) == 0);
                REQUIRE(result.timestamp == field.timestamp && result.f_counter == number % 32u &&
                        result.field_index == field.field_index &&
                        result.box_status == JXSV_STATUS_OK &&
                        result.codestream_status == JXSV_STATUS_OK &&
                        result.metadata_mismatches == 0u);
                REQUIRE(
                    result.frame_complete ==
                    (uint8_t)(!two_fields || (field.field_index == 1u && previous_arrived != 0u)));
            }
            break;
        }
        }
        if (field.next == field.count)
        {
            const uint8_t next_index = (uint8_t)(two_fields && field.field_index == 0u);

            previous_arrived = field.damaged == 0u;
            /* PsF fields share a timestamp. */
            timestamp += config.stream.scan_mode == JXSV_SCAN_PSF && next_index == 1u ? 0u : 1800u;
            if (next_index == 0u)
            {
                jxsv_packetizer_packet packet_after;

                REQUIRE(jxsv_packetizer_next(&packetizer, &packet_after) == JXSV_STATUS_DONE);
                begin_stream_frame(&field, &packetizer, ++number);
            }
            begin_stream_field(&field, &packetizer, timestamp, next_index);
        }
    }
}

/* Byte 0 selects the mode and byte 1 the payload size, and the rest is a picture segment, which
 * both fields of a frame share. */
void jxsv_fuzz_packetizer_input(const uint8_t *data, size_t size)
{
    static uint8_t bytes[4096];
    static uint8_t reassembly[4096];
    static jxsv_fragment fragments[4096];
    uint8_t payload[JXSV_PAYLOAD_HEADER_SIZE + 64u];
    jxsv_span slices[64];
    jxsv_span frame[2];
    jxsv_packetizer_config config = {0};
    jxsv_packetizer packetizer;
    jxsv_depacketizer depacketizer;
    size_t fields;
    size_t announced = 0u;
    size_t emitted = 0u;
    uint8_t field = 0u;

    if (size < 2u || size - 2u > sizeof(bytes))
    {
        return;
    }
    config.stream = select_mode(data[0]);
    config.maximum_payload_size = JXSV_PAYLOAD_HEADER_SIZE + 1u + data[1] % 64u;
    fields = config.stream.scan_mode == JXSV_SCAN_PROGRESSIVE ? 1u : 2u;
    frame[0] = (jxsv_span){data + 2u, size - 2u};
    frame[1] = frame[0];
    REQUIRE(jxsv_packetizer_init(&packetizer, &config, slices, 64u) == JXSV_STATUS_OK);
    REQUIRE(jxsv_depacketizer_init(&depacketizer, &config.stream, fragments, 4096u, bytes,
                                   sizeof(bytes), reassembly,
                                   sizeof(reassembly)) == JXSV_STATUS_OK);
    if (jxsv_packetizer_begin_frame(&packetizer, frame, fields) != JXSV_STATUS_OK)
    {
        return;
    }
    /* Senders pace with the announced count, and what they send arrives byte for byte. */
    REQUIRE(jxsv_packetizer_frame_packets(&packetizer, &announced) == JXSV_STATUS_OK);
    for (;;)
    {
        jxsv_packetizer_packet packet;
        jxsv_depacketizer_packet received = {0};
        jxsv_depacketizer_result result;
        const jxsv_status status = jxsv_packetizer_next(&packetizer, &packet);

        if (status == JXSV_STATUS_DONE)
        {
            break;
        }
        REQUIRE(status == JXSV_STATUS_OK && packet.field_index == field);
        received.payload = payload;
        received.payload_size = write_payload(&packet, payload, config.maximum_payload_size);
        received.sequence_number = (uint16_t)emitted++;
        received.timestamp = 1000u;
        received.marker = packet.marker;
        REQUIRE(jxsv_depacketizer_push(&depacketizer, &received, &result) ==
                (packet.marker != 0u ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
        REQUIRE(result.incident == JXSV_STATUS_OK);
        if (packet.marker != 0u)
        {
            require_nested(&result);
            REQUIRE(result.field_index == field && result.picture_segment.size == frame[0].size &&
                    memcmp(result.picture_segment.data, frame[0].data, frame[0].size) == 0);
            ++field;
        }
    }
    REQUIRE(emitted == announced && field == fields);
}

void jxsv_fuzz_media_parameters_input(const uint8_t *data, size_t size)
{
    char input[1024];
    char output[1024];
    jxsv_media_parameters parameters;
    jxsv_media_fault fault;
    size_t written;

    if (size > sizeof(input))
        size = sizeof(input);
    memcpy(input, data, size);
    if (jxsv_media_parameters_parse(input, size, &parameters, &fault) == JXSV_STATUS_OK)
    {
        const jxsv_stream_config config = select_mode(0u);
        uint32_t mismatches = 0u;
        jxsv_media_parameters reparsed;
        char again[1024];
        size_t rewritten;

        REQUIRE(fault.reason == JXSV_MEDIA_FAULT_NONE);
        REQUIRE((parameters.present & parameters.unrecognized) == 0u);
        REQUIRE((jxsv_media_parameters_compare(&parameters, &config, NULL, &mismatches) ==
                 JXSV_STATUS_OK) == (mismatches == 0u));
        if (parameters.unrecognized != 0u)
        {
            REQUIRE(jxsv_media_parameters_serialize(&parameters, output, sizeof(output),
                                                    &written) == JXSV_STATUS_RESERVED_VALUE);
            parameters.unrecognized = 0u;
        }
        /* A parsed set serializes, and its canonical form parses back to the same set and
         * serializes to the same text. */
        REQUIRE(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
                JXSV_STATUS_OK);
        REQUIRE(jxsv_media_parameters_parse(output, written, &reparsed, NULL) == JXSV_STATUS_OK);
        REQUIRE(jxsv_media_parameters_equal(&parameters, &reparsed));
        REQUIRE(jxsv_media_parameters_serialize(&reparsed, again, sizeof(again), &rewritten) ==
                JXSV_STATUS_OK);
        REQUIRE(rewritten == written && memcmp(again, output, written) == 0);
    }
    else
    {
        /* A refusal names a reason and an entry inside the input. */
        REQUIRE(fault.reason != JXSV_MEDIA_FAULT_NONE && fault.offset <= size &&
                fault.size <= size - fault.offset);
    }
}
