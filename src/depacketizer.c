// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

#include <string.h>

/* A packet this far behind the expected sequence number is late; one further behind starts a new
 * sequence. RFC 3550 Appendix A.1 uses 100 (MAX_MISORDER), which a video frame exceeds: a copy
 * from a second network path can be much later. 3000 is its MAX_DROPOUT. */
#define JXSV_LATE_PACKET_WINDOW UINT16_C(3000)

static int is_slice_mode(const jxsv_depacketizer *depacketizer)
{
    return depacketizer->config.packetization_mode == JXSV_PACKETIZATION_SLICE;
}

static int is_sequential(const jxsv_depacketizer *depacketizer)
{
    return depacketizer->config.transmission_mode == JXSV_TRANSMISSION_SEQUENTIAL;
}

static void end_field(jxsv_depacketizer *depacketizer)
{
    depacketizer->in_field = 0u;
    depacketizer->have_marker = 0u;
    depacketizer->uncertain_start = 0u;
    depacketizer->fragment_count = 0u;
    depacketizer->fragment_bytes_used = 0u;
    depacketizer->ended_units = 0u;
    depacketizer->ended_unit_packets = 0u;
}

/*
 * Drops the frame in progress and waits for a packet that can start a field. The next field is not
 * compared with the last one completed, because the dropped one came between them. The field
 * dropped is remembered, so that the rest of its packets are ignored rather than reported again.
 */
static void drop_frame(jxsv_depacketizer *depacketizer)
{
    if (depacketizer->in_field != 0u)
    {
        depacketizer->discarded_timestamp = depacketizer->timestamp;
        depacketizer->discarded_field_index = depacketizer->field_index;
        depacketizer->have_discarded = 1u;
    }
    end_field(depacketizer);
    depacketizer->expected_field_index = 0u;
    depacketizer->resynchronizing = 1u;
}

jxsv_status jxsv_depacketizer_reset(jxsv_depacketizer *depacketizer)
{
    if (depacketizer == NULL || depacketizer->initialized != 1u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    drop_frame(depacketizer);
    depacketizer->have_discarded = 0u;
    depacketizer->have_sequence = 0u;
    depacketizer->after_gap = 1u;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_depacketizer_init(jxsv_depacketizer *depacketizer,
                                   const jxsv_stream_config *config,
                                   jxsv_fragment *fragment_storage, size_t fragment_capacity,
                                   uint8_t *fragment_bytes, size_t fragment_bytes_capacity,
                                   uint8_t *reassembly, size_t reassembly_capacity)
{
    jxsv_depacketizer initialized = {0};
    jxsv_status status;

    if (depacketizer == NULL || config == NULL || fragment_storage == NULL ||
        fragment_capacity == 0u || fragment_bytes == NULL || fragment_bytes_capacity == 0u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_validate_stream_config(config);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    initialized.config = *config;
    /* T=1 fields arrive in natural order and are returned in place. */
    if (!is_sequential(&initialized))
    {
        if (reassembly == NULL)
        {
            return JXSV_STATUS_INVALID_ARGUMENT;
        }
        if (reassembly_capacity < fragment_bytes_capacity)
        {
            return JXSV_STATUS_BUFFER_TOO_SMALL;
        }
    }
    initialized.fragments = fragment_storage;
    initialized.fragment_capacity = fragment_capacity;
    initialized.fragment_bytes = fragment_bytes;
    initialized.fragment_bytes_capacity = fragment_bytes_capacity;
    initialized.reassembly = reassembly;
    initialized.initialized = 1u;
    status = jxsv_depacketizer_reset(&initialized);
    *depacketizer = initialized;
    return status;
}

/*
 * A packet's place in its field: its unit times 2048 plus P. In codestream mode SEP extends P. In
 * slice mode the header unit (SEP 2047) is unit 0 and slice n is unit n + 1. read_payload_header
 * refuses a field whose counters would wrap.
 */
static uint32_t packet_ordinal(const jxsv_depacketizer *depacketizer,
                               const jxsv_payload_header *header)
{
    uint32_t unit = header->sep_counter;

    if (is_slice_mode(depacketizer))
    {
        unit = unit == JXSV_SEP_HEADER_UNIT ? 0u : unit + 1u;
    }
    return unit * JXSV_P_COUNTER_MODULUS + header->p_counter;
}

/* The place after a fragment: the next unit's start when the fragment ends its unit. */
static uint32_t next_ordinal(const jxsv_fragment *fragment)
{
    return fragment->last != 0u
               ? (fragment->ordinal / JXSV_P_COUNTER_MODULUS + 1u) * JXSV_P_COUNTER_MODULUS
               : fragment->ordinal + 1u;
}

/* The index of the first fragment at or after a place. */
static size_t find_fragment(const jxsv_depacketizer *depacketizer, uint32_t ordinal)
{
    size_t first = 0u;
    size_t count = depacketizer->fragment_count;

    while (count != 0u)
    {
        const size_t step = count / 2u;

        if (depacketizer->fragments[first + step].ordinal < ordinal)
        {
            first += step + 1u;
            count -= step + 1u;
        }
        else
        {
            count = step;
        }
    }
    return first;
}

static const jxsv_fragment *held_fragment(const jxsv_depacketizer *depacketizer, uint32_t ordinal)
{
    const size_t index = find_fragment(depacketizer, ordinal);

    return index < depacketizer->fragment_count && depacketizer->fragments[index].ordinal == ordinal
               ? &depacketizer->fragments[index]
               : NULL;
}

/* Fragments sorted by place whose bytes also lie in that order. */
static int fragments_are_in_order(const jxsv_depacketizer *depacketizer)
{
    size_t index;

    for (index = 1u; index < depacketizer->fragment_count; ++index)
    {
        if (depacketizer->fragments[index].data_offset <
            depacketizer->fragments[index - 1u].data_offset)
        {
            return 0;
        }
    }
    return 1;
}

/*
 * Returns the picture segment of a slice-mode field: a header unit and as many slices as its
 * codestream header gives, each from P=0 to its L=1 packet. Units that arrived in natural order, as
 * T=1 has them, are returned in place, and others reassembled.
 */
static jxsv_status assemble_slices(const jxsv_depacketizer *depacketizer, jxsv_span *segment)
{
    const int in_order = fragments_are_in_order(depacketizer);
    uint32_t expected = 0u;
    uint32_t slice_count = 0u;
    size_t used = 0u;
    size_t header_size = 0u;
    size_t index;
    jxsv_status status;

    for (index = 0u; index < depacketizer->fragment_count; ++index)
    {
        const jxsv_fragment *fragment = &depacketizer->fragments[index];

        if (fragment->ordinal != expected)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        expected = next_ordinal(fragment);
        if (!in_order)
        {
            memcpy(depacketizer->reassembly + used,
                   depacketizer->fragment_bytes + fragment->data_offset, fragment->data_size);
        }
        used += fragment->data_size;
        if (fragment->ordinal < JXSV_P_COUNTER_MODULUS)
        {
            header_size = used;
        }
    }
    segment->data = in_order ? depacketizer->fragment_bytes : depacketizer->reassembly;
    segment->size = used;
    status =
        jxsv_slice_header_unit_slice_count((jxsv_span){segment->data, header_size}, &slice_count);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    return expected == (slice_count + 1u) * JXSV_P_COUNTER_MODULUS
               ? JXSV_STATUS_OK
               : JXSV_STATUS_INVALID_COMBINATION;
}

/* FNV-1a. The first field's segment is gone when the second completes, so this stands for its
 * boxes. */
static uint64_t hash_bytes(const uint8_t *bytes, size_t size)
{
    uint64_t hash = UINT64_C(0xcbf29ce484222325);
    size_t index;

    for (index = 0u; index < size; ++index)
    {
        hash = (hash ^ bytes[index]) * UINT64_C(0x100000001b3);
    }
    return hash;
}

static jxsv_status complete_field(jxsv_depacketizer *depacketizer, jxsv_depacketizer_result *result)
{
    const int second = depacketizer->field_index == 1u;
    /* drop_frame clears expected_field_index, so the first field was returned right before. */
    const int pair = second && depacketizer->expected_field_index == 1u;
    const int progressive = depacketizer->config.scan_mode == JXSV_SCAN_PROGRESSIVE;
    jxsv_segment_info info;
    jxsv_depacketizer_result completed = {0};
    uint64_t boxes;
    jxsv_status status;

    /* fits_position admitted codestream mode packets only in order. */
    completed.picture_segment.data = depacketizer->fragment_bytes;
    completed.picture_segment.size = depacketizer->fragment_bytes_used;
    if (is_slice_mode(depacketizer))
    {
        status = assemble_slices(depacketizer, &completed.picture_segment);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
    }
    /* A field whose boxes are laid out correctly is the sender's whole picture: a value that
     * fails, in the boxes or the codestream header, is reported with it and does not drop it. */
    status =
        jxsv_picture_segment_inspect_layers(completed.picture_segment, &info, &completed.codestream,
                                            &completed.box_status, &completed.codestream_status);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    /* RFC 9134 section 3.4: both fields' boxes are byte-identical. */
    boxes = hash_bytes(completed.picture_segment.data, info.prefix_size);
    if (pair && boxes != depacketizer->first_field_boxes && completed.box_status == JXSV_STATUS_OK)
    {
        completed.box_status = JXSV_STATUS_METADATA_MISMATCH;
    }
    completed.incident = result->incident;
    completed.metadata = info.metadata;
    completed.codestream_header = info.header;
    completed.metadata_mismatches = jxsv_segment_config_mismatches(&depacketizer->config, &info);
    completed.timestamp = depacketizer->timestamp;
    completed.f_counter = depacketizer->f_counter;
    completed.field_index = depacketizer->field_index;
    completed.frame_complete = (uint8_t)(progressive || pair);

    depacketizer->first_field_boxes = boxes;
    depacketizer->expected_field_index = (uint8_t)(!progressive && !second);
    end_field(depacketizer);
    *result = completed;
    return JXSV_STATUS_COMPLETE;
}

/* Validates the payload header, its agreement with the configured stream, and that SEP and P do
 * not go on to wrap (docs/capabilities.md, Limits). */
static jxsv_status read_payload_header(const jxsv_depacketizer *depacketizer,
                                       const jxsv_depacketizer_packet *packet,
                                       jxsv_payload_header *header)
{
    const int slice_mode = is_slice_mode(depacketizer);
    const jxsv_status status =
        jxsv_payload_header_parse(packet->payload, packet->payload_size, header);

    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (header->transmission_mode != (uint8_t)depacketizer->config.transmission_mode ||
        header->packetization_mode != (uint8_t)depacketizer->config.packetization_mode ||
        (header->interlaced_information == 0u) !=
            (depacketizer->config.scan_mode == JXSV_SCAN_PROGRESSIVE))
    {
        return JXSV_STATUS_METADATA_MISMATCH;
    }
    /* L is set whenever the marker is, and in codestream mode only then. */
    if (slice_mode ? packet->marker > header->last_packet_in_unit
                   : packet->marker != header->last_packet_in_unit)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if ((header->last_packet_in_unit == 0u && header->p_counter == JXSV_P_COUNTER_MODULUS - 1u &&
         (slice_mode || header->sep_counter == JXSV_SEP_COUNTER_MODULUS - 1u)) ||
        (slice_mode && header->last_packet_in_unit != 0u && packet->marker == 0u &&
         header->sep_counter == JXSV_MAXIMUM_FIELD_SLICES - 1u))
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    return JXSV_STATUS_OK;
}

static uint8_t packet_field(const jxsv_payload_header *header)
{
    return header->interlaced_information == 3u ? 1u : 0u;
}

static int is_field_in_progress(const jxsv_depacketizer *depacketizer,
                                const jxsv_depacketizer_packet *packet,
                                const jxsv_payload_header *header)
{
    return depacketizer->in_field != 0u && packet->timestamp == depacketizer->timestamp &&
           header->f_counter == depacketizer->f_counter &&
           packet_field(header) == depacketizer->field_index;
}

/*
 * Whether a packet belongs to the field that follows the one completed before it. A frame starts at
 * a later timestamp with the next F (RFC 9134 sections 4.2 and 4.3). A second field keeps the
 * frame's F and shares its timestamp or is later: PsF segments share one (SMPTE ST 2110-10:2022
 * 7.6.1), as interlaced fields did before RFC 9134 erratum 6752 let them differ.
 */
static int follows_completed_field(const jxsv_depacketizer *depacketizer,
                                   const jxsv_depacketizer_packet *packet,
                                   const jxsv_payload_header *header)
{
    const uint32_t step = packet->timestamp - depacketizer->timestamp;
    const uint8_t field_index = packet_field(header);

    if (field_index != depacketizer->expected_field_index || step >= UINT32_C(0x80000000))
    {
        return 0;
    }
    return field_index == 1u ? header->f_counter == depacketizer->f_counter
                             : step != 0u && header->f_counter == (depacketizer->f_counter + 1u) %
                                                                      JXSV_F_COUNTER_MODULUS;
}

/* Whether the field in progress, or the one that starts, has a place for a packet: the next one
 * with T=1, and any that is free with T=0. */
static int fits_position(const jxsv_depacketizer *depacketizer, uint32_t ordinal)
{
    if (!is_sequential(depacketizer))
    {
        return held_fragment(depacketizer, ordinal) == NULL;
    }
    return ordinal ==
           (depacketizer->in_field == 0u
                ? 0u
                : next_ordinal(&depacketizer->fragments[depacketizer->fragment_count - 1u]));
}

/* Whether a packet may start a field while the depacketizer resynchronizes. With T=1 a field's
 * first packet is known by its position, even when the field dropped had its timestamp: the sender
 * is sending it again. With T=0 only the timestamp and the field tell fields apart. */
static int can_start_field(const jxsv_depacketizer *depacketizer,
                           const jxsv_depacketizer_packet *packet,
                           const jxsv_payload_header *header, uint32_t ordinal)
{
    if (is_sequential(depacketizer))
    {
        return ordinal == 0u;
    }
    return depacketizer->have_discarded == 0u ||
           packet->timestamp != depacketizer->discarded_timestamp ||
           packet_field(header) != depacketizer->discarded_field_index;
}

/* Whether a packet comes where the depacketizer expects one: in the field in progress, at the start
 * of the next one, or at the start of any while it resynchronizes. */
static int is_expected(const jxsv_depacketizer *depacketizer,
                       const jxsv_depacketizer_packet *packet, const jxsv_payload_header *header,
                       uint32_t ordinal)
{
    if (depacketizer->resynchronizing != 0u)
    {
        return can_start_field(depacketizer, packet, header, ordinal);
    }
    return (depacketizer->in_field != 0u ? is_field_in_progress(depacketizer, packet, header)
                                         : follows_completed_field(depacketizer, packet, header)) &&
           fits_position(depacketizer, ordinal);
}

/* Adds a packet to the field in progress. */
static jxsv_status store_packet(jxsv_depacketizer *depacketizer,
                                const jxsv_depacketizer_packet *packet,
                                const jxsv_payload_header *header, uint32_t ordinal)
{
    const size_t data_size = packet->payload_size - JXSV_PAYLOAD_HEADER_SIZE;
    const size_t index = find_fragment(depacketizer, ordinal);
    jxsv_fragment *const fragment = depacketizer->fragments + index;

    if (depacketizer->fragment_count == depacketizer->fragment_capacity ||
        data_size > depacketizer->fragment_bytes_capacity - depacketizer->fragment_bytes_used)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    memmove(fragment + 1u, fragment, (depacketizer->fragment_count - index) * sizeof(*fragment));
    fragment->data_offset = depacketizer->fragment_bytes_used;
    fragment->data_size = data_size;
    fragment->ordinal = ordinal;
    fragment->sequence_number = packet->sequence_number;
    fragment->last = header->last_packet_in_unit;
    memcpy(depacketizer->fragment_bytes + depacketizer->fragment_bytes_used,
           packet->payload + JXSV_PAYLOAD_HEADER_SIZE, data_size);
    ++depacketizer->fragment_count;
    depacketizer->fragment_bytes_used += data_size;
    if (header->last_packet_in_unit != 0u)
    {
        ++depacketizer->ended_units;
        depacketizer->ended_unit_packets += (size_t)header->p_counter + 1u;
    }
    if (packet->marker != 0u)
    {
        if (depacketizer->have_marker != 0u)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        depacketizer->have_marker = 1u;
        depacketizer->marker_unit = ordinal / JXSV_P_COUNTER_MODULUS;
    }
    /* The marker is on the last slice's last packet (RFC 9134 Figure 8). */
    if (depacketizer->have_marker != 0u &&
        depacketizer->fragments[depacketizer->fragment_count - 1u].ordinal /
                JXSV_P_COUNTER_MODULUS >
            depacketizer->marker_unit)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

/* Whether the field in progress has all its packets. With T=1 the marker comes last. With T=0 it
 * may come before others, so the packets are counted: L gives each unit's number of packets, and
 * the marker the number of units. */
static int field_is_whole(const jxsv_depacketizer *depacketizer)
{
    if (depacketizer->have_marker == 0u)
    {
        return 0;
    }
    return is_sequential(depacketizer) ||
           (depacketizer->ended_units == (size_t)depacketizer->marker_unit + 1u &&
            depacketizer->fragment_count >= depacketizer->ended_unit_packets);
}

/* A late packet changes nothing: it is one the field in progress holds, or it is ignored. */
static jxsv_status classify_late_packet(const jxsv_depacketizer *depacketizer,
                                        const jxsv_depacketizer_packet *packet)
{
    jxsv_payload_header header;
    const jxsv_fragment *held;

    if (read_payload_header(depacketizer, packet, &header) != JXSV_STATUS_OK ||
        !is_field_in_progress(depacketizer, packet, &header))
    {
        return JXSV_STATUS_IGNORED_PACKET;
    }
    held = held_fragment(depacketizer, packet_ordinal(depacketizer, &header));
    return held != NULL && held->sequence_number == packet->sequence_number
               ? JXSV_STATUS_DUPLICATE_PACKET
               : JXSV_STATUS_IGNORED_PACKET;
}

/* Checks the sequence number. Returns 0 for a late packet. */
static int advance_sequence(jxsv_depacketizer *depacketizer, uint16_t sequence_number,
                            jxsv_status *incident)
{
    const uint16_t ahead = (uint16_t)(sequence_number - depacketizer->expected_sequence_number);

    if (depacketizer->have_sequence != 0u && ahead != 0u)
    {
        if (ahead >= UINT16_MAX - JXSV_LATE_PACKET_WINDOW + 1u)
        {
            return 0;
        }
        *incident = ahead < UINT16_C(0x8000) ? JXSV_STATUS_PACKET_LOSS : JXSV_STATUS_DISCONTINUITY;
        drop_frame(depacketizer);
        depacketizer->after_gap = 1u;
    }
    depacketizer->expected_sequence_number = (uint16_t)(sequence_number + 1u);
    depacketizer->have_sequence = 1u;
    return 1;
}

jxsv_status jxsv_depacketizer_push(jxsv_depacketizer *depacketizer,
                                   const jxsv_depacketizer_packet *packet,
                                   jxsv_depacketizer_result *result)
{
    jxsv_payload_header header;
    uint32_t ordinal;
    jxsv_status status;

    if (result == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    result->incident = JXSV_STATUS_OK;
    if (depacketizer == NULL || packet == NULL || depacketizer->initialized != 1u ||
        packet->marker > 1u || (packet->payload_size != 0u && packet->payload == NULL))
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (!advance_sequence(depacketizer, packet->sequence_number, &result->incident))
    {
        return classify_late_packet(depacketizer, packet);
    }
    /* A sender may insert empty packets (RFC 9134 section 4.1). */
    if (packet->payload_size == 0u)
    {
        return JXSV_STATUS_IGNORED_PACKET;
    }
    status = read_payload_header(depacketizer, packet, &header);
    if (status != JXSV_STATUS_OK)
    {
        drop_frame(depacketizer);
        depacketizer->after_gap = 1u;
        return status;
    }
    ordinal = packet_ordinal(depacketizer, &header);
    if (!is_expected(depacketizer, packet, &header, ordinal))
    {
        /* A packet without data that is out of place takes nothing from the frame. */
        if (packet->payload_size == JXSV_PAYLOAD_HEADER_SIZE)
        {
            return JXSV_STATUS_IGNORED_PACKET;
        }
        if (depacketizer->resynchronizing == 0u)
        {
            /* A T=0 field whose first packet followed a gap may lack packets for a reason already
             * known. */
            if (depacketizer->uncertain_start == 0u ||
                is_field_in_progress(depacketizer, packet, &header))
            {
                result->incident = JXSV_STATUS_DISCONTINUITY;
            }
            drop_frame(depacketizer);
        }
        if (!can_start_field(depacketizer, packet, &header, ordinal))
        {
            depacketizer->after_gap = 0u;
            return JXSV_STATUS_IGNORED_PACKET;
        }
    }
    if (depacketizer->in_field == 0u)
    {
        depacketizer->uncertain_start =
            (uint8_t)(depacketizer->after_gap != 0u && !is_sequential(depacketizer));
        depacketizer->after_gap = 0u;
        depacketizer->resynchronizing = 0u;
        /* The dropped field is over, and its timestamp can return with another one. */
        depacketizer->have_discarded = 0u;
        depacketizer->in_field = 1u;
        depacketizer->timestamp = packet->timestamp;
        depacketizer->f_counter = header.f_counter;
        depacketizer->field_index = packet_field(&header);
    }
    status = store_packet(depacketizer, packet, &header, ordinal);
    if (status == JXSV_STATUS_OK)
    {
        if (!field_is_whole(depacketizer))
        {
            return JXSV_STATUS_IN_PROGRESS;
        }
        status = complete_field(depacketizer, result);
    }
    if (status != JXSV_STATUS_COMPLETE)
    {
        drop_frame(depacketizer);
    }
    return status;
}
