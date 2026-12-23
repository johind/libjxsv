// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

#include <string.h>

/* RFC 3550 Appendix A.1 MAX_MISORDER: a packet this far behind the expected sequence number
 * is late or duplicated rather than the start of a new sequence. */
#define JXSV_LATE_PACKET_WINDOW UINT16_C(100)

static int timestamp_is_forward(uint32_t newer, uint32_t older)
{
    const uint32_t difference = newer - older;
    return difference != 0u && difference < UINT32_C(0x80000000);
}

static void reset_field(jxsv_depacketizer *depacketizer)
{
    depacketizer->fragment_count = 0u;
    depacketizer->fragment_bytes_used = 0u;
}

/*
 * Drops the frame in progress and waits for a packet that can start a new frame. Frame
 * continuity is no longer checked against the last completed frame, because the dropped
 * frame broke that chain. The timestamp of a partly received frame is remembered so that its
 * remaining packets are ignored instead of each reporting another error.
 */
static void abort_frame(jxsv_depacketizer *depacketizer)
{
    if (depacketizer->fragment_count != 0u)
    {
        depacketizer->discarded_timestamp = depacketizer->timestamp;
        depacketizer->have_discarded = 1u;
    }
    reset_field(depacketizer);
    depacketizer->expected_field_index = 0u;
    depacketizer->have_previous = 0u;
    depacketizer->resynchronizing = 1u;
}

jxsv_status jxsv_depacketizer_init(jxsv_depacketizer *depacketizer,
                                   const jxsv_stream_config *config,
                                   jxsv_fragment *fragment_storage, size_t fragment_capacity,
                                   uint8_t *fragment_bytes, size_t fragment_bytes_capacity,
                                   uint8_t *reassembly, size_t reassembly_capacity)
{
    jxsv_depacketizer initialized = {0};
    jxsv_status status;

    if (depacketizer == NULL || fragment_storage == NULL || fragment_bytes == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_validate_stream_config(config);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    /* Sequential streams arrive in natural order, so their fields are always contiguous in
     * fragment storage and are returned in place. Only T=0 needs reassembly storage. */
    if (config->transmission_mode == JXSV_TRANSMISSION_ARBITRARY && reassembly == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (fragment_capacity < config->maximum_packets ||
        fragment_bytes_capacity < config->maximum_picture_size ||
        (config->transmission_mode == JXSV_TRANSMISSION_ARBITRARY &&
         reassembly_capacity < config->maximum_picture_size))
    {
        return JXSV_STATUS_BUFFER_TOO_SMALL;
    }
    initialized.config = *config;
    initialized.fragments = fragment_storage;
    initialized.fragment_capacity = fragment_capacity;
    initialized.fragment_bytes = fragment_bytes;
    initialized.fragment_bytes_capacity = fragment_bytes_capacity;
    initialized.reassembly = reassembly;
    initialized.reassembly_capacity = reassembly != NULL ? reassembly_capacity : 0u;
    initialized.resynchronizing = 1u;
    initialized.initialized = 1u;
    *depacketizer = initialized;
    return JXSV_STATUS_OK;
}

/*
 * A fragment's place in its field: its unit times 2048 plus P. In codestream mode SEP extends P.
 * In slice mode the header unit (SEP 2047) is unit 0 and slice n is unit n + 1. Neither counter
 * wraps in a frame libjxsv supports (docs/capabilities.md, Limits).
 */
static uint32_t fragment_ordinal(const jxsv_depacketizer *depacketizer, uint16_t sep, uint16_t p)
{
    const uint32_t unit = depacketizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM
                              ? (uint32_t)sep
                              : (sep == JXSV_SEP_HEADER_UNIT ? 0u : (uint32_t)sep + 1u);

    return unit * JXSV_P_COUNTER_MODULUS + p;
}

static uint32_t fragment_unit(const jxsv_fragment *fragment)
{
    return fragment->ordinal / JXSV_P_COUNTER_MODULUS;
}

static uint16_t fragment_position(const jxsv_fragment *fragment)
{
    return (uint16_t)(fragment->ordinal % JXSV_P_COUNTER_MODULUS);
}

static size_t lower_bound_fragment(const jxsv_depacketizer *depacketizer, uint32_t ordinal)
{
    size_t first = 0u;
    size_t count = depacketizer->fragment_count;

    while (count != 0u)
    {
        const size_t step = count / 2u;
        const size_t index = first + step;

        if (depacketizer->fragments[index].ordinal < ordinal)
        {
            first = index + 1u;
            count -= step + 1u;
        }
        else
        {
            count = step;
        }
    }
    return first;
}

static int fragment_is_exact(const jxsv_depacketizer *depacketizer, size_t index,
                             const jxsv_depacketizer_packet *packet,
                             const jxsv_payload_header *header)
{
    const jxsv_fragment *fragment = &depacketizer->fragments[index];
    const size_t data_size = packet->payload_size - JXSV_PAYLOAD_HEADER_SIZE;

    return fragment->sequence_number == packet->sequence_number &&
           fragment->data_size == data_size && fragment->last == header->last_packet_in_unit &&
           fragment->marker == packet->marker &&
           memcmp(depacketizer->fragment_bytes + fragment->data_offset,
                  packet->payload + JXSV_PAYLOAD_HEADER_SIZE, data_size) == 0;
}

static jxsv_status validate_sequential_order(const jxsv_depacketizer *depacketizer,
                                             const jxsv_payload_header *header)
{
    const jxsv_fragment *previous;
    uint32_t expected_ordinal;
    const uint32_t received_ordinal =
        fragment_ordinal(depacketizer, header->sep_counter, header->p_counter);

    if (depacketizer->fragment_count == 0u)
    {
        return received_ordinal == 0u ? JXSV_STATUS_OK : JXSV_STATUS_DISCONTINUITY;
    }
    previous = &depacketizer->fragments[depacketizer->fragment_count - 1u];
    if (depacketizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
    {
        expected_ordinal = previous->ordinal + 1u;
    }
    else if (previous->last != 0u)
    {
        expected_ordinal = (fragment_unit(previous) + 1u) * JXSV_P_COUNTER_MODULUS;
    }
    else
    {
        if (fragment_position(previous) + 1u == JXSV_MAXIMUM_UNIT_PACKETS)
        {
            return JXSV_STATUS_LIMIT_EXCEEDED;
        }
        expected_ordinal = previous->ordinal + 1u;
    }
    return received_ordinal == expected_ordinal ? JXSV_STATUS_OK : JXSV_STATUS_DISCONTINUITY;
}

/*
 * Checks that the fragments from *fragment_index on hold one whole packetization unit, and
 * returns its size and the index after it. When copy_to is not NULL the unit is also copied
 * there; NULL leaves it in fragment storage, which the caller returns in place. A field's units
 * hold fragment_bytes_used bytes in all, which init made fit the reassembly storage.
 */
static jxsv_status check_unit(const jxsv_depacketizer *depacketizer, uint32_t unit,
                              uint8_t *copy_to, size_t *unit_size, size_t *fragment_index)
{
    size_t index = *fragment_index;
    size_t used = 0u;
    uint16_t expected_p = 0u;
    int have_last = 0;

    while (index < depacketizer->fragment_count &&
           fragment_unit(&depacketizer->fragments[index]) == unit)
    {
        const jxsv_fragment *fragment = &depacketizer->fragments[index];

        if (fragment_position(fragment) != expected_p)
        {
            return JXSV_STATUS_IN_PROGRESS;
        }
        if (copy_to != NULL)
        {
            memcpy(copy_to + used, depacketizer->fragment_bytes + fragment->data_offset,
                   fragment->data_size);
        }
        used += fragment->data_size;
        ++index;
        ++expected_p;
        if (fragment->last != 0u)
        {
            have_last = 1;
            break;
        }
    }
    if (!have_last)
    {
        return JXSV_STATUS_IN_PROGRESS;
    }
    if (index < depacketizer->fragment_count &&
        fragment_unit(&depacketizer->fragments[index]) == unit)
    {
        return JXSV_STATUS_DISCONTINUITY;
    }
    *unit_size = used;
    *fragment_index = index;
    return JXSV_STATUS_OK;
}

/* Fragments sorted by ordinal whose bytes also lie in that order, without gaps. */
static int fragments_are_contiguous(const jxsv_depacketizer *depacketizer)
{
    size_t index;
    size_t used = 0u;

    for (index = 0u; index < depacketizer->fragment_count; ++index)
    {
        if (depacketizer->fragments[index].data_offset != used)
        {
            return 0;
        }
        used += depacketizer->fragments[index].data_size;
    }
    return 1;
}

/*
 * Returns the picture segment of a slice-mode field. When the units arrived in natural order,
 * which T=1 guarantees, the field is returned in place; otherwise it is reassembled, which only
 * T=0 needs, and init gave T=0 reassembly storage.
 */
static jxsv_status reconstruct_slices(jxsv_depacketizer *depacketizer, const uint8_t **segment,
                                      size_t *written)
{
    const int contiguous = fragments_are_contiguous(depacketizer);
    uint8_t *const copy_to = contiguous ? NULL : depacketizer->reassembly;
    const uint8_t *const base =
        contiguous ? depacketizer->fragment_bytes : depacketizer->reassembly;
    size_t used = 0u;
    size_t unit_size;
    size_t slice_count;
    size_t slice;
    size_t index;
    size_t fragment_index = 0u;
    jxsv_status status;

    status = check_unit(depacketizer, 0u, copy_to, &unit_size, &fragment_index);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    used = unit_size;
    status = jxsv_slice_header_unit_slice_count(base, used, &slice_count);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    /* The codestream header gives at least one slice. */
    if (slice_count > depacketizer->config.maximum_slices ||
        slice_count > JXSV_MAXIMUM_FIELD_SLICES)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    for (slice = 0u; slice < slice_count; ++slice)
    {
        status = check_unit(depacketizer, (uint32_t)slice + 1u,
                            copy_to != NULL ? copy_to + used : NULL, &unit_size, &fragment_index);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        used += unit_size;
    }
    if (fragment_index != depacketizer->fragment_count)
    {
        return JXSV_STATUS_DISCONTINUITY;
    }
    for (index = 0u; index < depacketizer->fragment_count; ++index)
    {
        const jxsv_fragment *fragment = &depacketizer->fragments[index];
        const int is_final = fragment_unit(fragment) == slice_count && fragment->last != 0u;
        if ((fragment->marker != 0u) != is_final)
        {
            return JXSV_STATUS_DISCONTINUITY;
        }
    }
    *segment = base;
    *written = used;
    return JXSV_STATUS_OK;
}

static jxsv_status complete_field(jxsv_depacketizer *depacketizer, jxsv_depacketizer_result *result)
{
    jxsv_segment_info info;
    jxsv_depacketizer_result completed = {0};
    const uint8_t *segment = NULL;
    size_t written = 0u;
    jxsv_status status;

    if (depacketizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
    {
        /* Codestream mode is sequential (RFC 9134 section 4.3), and validate_sequential_order
         * admitted each packet only in its place, so the field lies in fragment storage in
         * order. */
        segment = depacketizer->fragment_bytes;
        written = depacketizer->fragment_bytes_used;
    }
    else
    {
        status = reconstruct_slices(depacketizer, &segment, &written);
        if (status != JXSV_STATUS_OK)
        {
            return status == JXSV_STATUS_IN_PROGRESS ? JXSV_STATUS_PACKET_LOSS : status;
        }
    }
    /* A field whose boxes are laid out correctly is the sender's whole picture: a value that
     * fails, in the boxes or the codestream header, is reported with it and does not drop it. */
    status =
        jxsv_picture_segment_inspect_layers(segment, written, &info, &completed.codestream,
                                            &completed.box_status, &completed.codestream_status);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (depacketizer->config.scan_mode != JXSV_SCAN_PROGRESSIVE)
    {
        /* RFC 9134 section 3.4 makes both fields' boxes byte-identical. The first field's
         * segment is only valid until the next push, so its prefix is kept here. */
        if (info.prefix_size > JXSV_FIELD_PREFIX_CAPACITY)
        {
            return JXSV_STATUS_LIMIT_EXCEEDED;
        }
        if (depacketizer->field_index == 0u)
        {
            memcpy(depacketizer->first_field_prefix, segment, info.prefix_size);
            depacketizer->first_field_prefix_size = info.prefix_size;
        }
        else if (depacketizer->first_field_prefix_size != info.prefix_size ||
                 memcmp(depacketizer->first_field_prefix, segment, info.prefix_size) != 0)
        {
            return JXSV_STATUS_METADATA_MISMATCH;
        }
    }
    completed.picture_segment = segment;
    completed.picture_segment_size = written;
    completed.metadata = info.metadata;
    completed.timestamp = depacketizer->timestamp;
    completed.f_counter = depacketizer->f_counter;
    completed.field_index = depacketizer->field_index;
    completed.frame_complete = (uint8_t)(depacketizer->config.scan_mode == JXSV_SCAN_PROGRESSIVE ||
                                         depacketizer->field_index == 1u);
    completed.metadata_mismatches = jxsv_segment_config_mismatches(&depacketizer->config, &info);
    completed.width = info.width;
    completed.height = info.height;

    depacketizer->previous_timestamp = depacketizer->timestamp;
    depacketizer->previous_f_counter = depacketizer->f_counter;
    depacketizer->have_previous = 1u;
    depacketizer->expected_field_index = (uint8_t)(completed.frame_complete != 0u ? 0u : 1u);
    reset_field(depacketizer);
    *result = completed;
    return JXSV_STATUS_COMPLETE;
}

/* Validates the payload header and its agreement with the configured stream. */
static jxsv_status read_payload_header(const jxsv_depacketizer *depacketizer,
                                       const jxsv_depacketizer_packet *packet,
                                       jxsv_payload_header *header, uint8_t *field_index)
{
    jxsv_status status;

    if (packet->payload_size < JXSV_PAYLOAD_HEADER_SIZE)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    if (packet->payload_size > depacketizer->config.maximum_payload_size)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    status = jxsv_payload_header_parse(packet->payload, packet->payload_size, header);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (header->transmission_mode != (uint8_t)depacketizer->config.transmission_mode ||
        header->packetization_mode != (uint8_t)depacketizer->config.packetization_mode)
    {
        return JXSV_STATUS_DISCONTINUITY;
    }
    *field_index =
        header->interlaced_information == 0u ? 0u : (uint8_t)(header->interlaced_information - 2u);
    if ((depacketizer->config.scan_mode == JXSV_SCAN_PROGRESSIVE) !=
        (header->interlaced_information == 0u))
    {
        return JXSV_STATUS_DISCONTINUITY;
    }
    if (packet->marker != 0u && header->last_packet_in_unit == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (depacketizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM &&
        header->last_packet_in_unit != packet->marker)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

/*
 * Classifies a packet up to JXSV_LATE_PACKET_WINDOW behind the expected sequence number. An
 * exact copy of a stored fragment is a duplicate, a different packet in a stored position is a
 * conflict, and anything else is late and ignored. None of these change the frame in progress,
 * except a conflict, which drops it.
 */
static jxsv_status classify_late_packet(jxsv_depacketizer *depacketizer,
                                        const jxsv_depacketizer_packet *packet)
{
    jxsv_payload_header header;
    uint8_t field_index;
    uint32_t ordinal;
    size_t index;

    if (depacketizer->fragment_count == 0u ||
        read_payload_header(depacketizer, packet, &header, &field_index) != JXSV_STATUS_OK ||
        packet->timestamp != depacketizer->timestamp || field_index != depacketizer->field_index)
    {
        return JXSV_STATUS_IGNORED_PACKET;
    }
    ordinal = fragment_ordinal(depacketizer, header.sep_counter, header.p_counter);
    index = lower_bound_fragment(depacketizer, ordinal);
    if (index == depacketizer->fragment_count || depacketizer->fragments[index].ordinal != ordinal)
    {
        return JXSV_STATUS_IGNORED_PACKET;
    }
    if (fragment_is_exact(depacketizer, index, packet, &header))
    {
        return JXSV_STATUS_DUPLICATE_PACKET;
    }
    abort_frame(depacketizer);
    return JXSV_STATUS_DISCONTINUITY;
}

/* Whether a packet may begin a frame while the depacketizer resynchronizes. With T=1 a segment's
 * first packet is known by its position, even when the frame dropped had its timestamp: the
 * sender is sending that frame again. With T=0 only the timestamp tells frames apart. */
static int packet_starts_frame(const jxsv_depacketizer *depacketizer,
                               const jxsv_depacketizer_packet *packet, uint32_t ordinal,
                               uint8_t field_index)
{
    if (field_index != 0u)
    {
        return 0;
    }
    if (depacketizer->config.transmission_mode == JXSV_TRANSMISSION_SEQUENTIAL)
    {
        return ordinal == 0u;
    }
    return depacketizer->have_discarded == 0u ||
           packet->timestamp != depacketizer->discarded_timestamp;
}

/*
 * Whether the first packet of a field follows the field completed before it. A frame starts at a
 * later timestamp with the next F (RFC 9134 sections 4.2 and 4.3). A second field keeps the
 * frame's F and shares its timestamp or is later: PsF segments share one (SMPTE ST 2110-10:2022
 * 7.6.1), as interlaced fields did before RFC 9134 erratum 6752 let them differ.
 */
static int continues_previous_field(const jxsv_depacketizer *depacketizer,
                                    const jxsv_depacketizer_packet *packet,
                                    const jxsv_payload_header *header, uint8_t field_index)
{
    if (field_index == 0u)
    {
        return timestamp_is_forward(packet->timestamp, depacketizer->previous_timestamp) &&
               header->f_counter ==
                   (uint8_t)((depacketizer->previous_f_counter + 1u) % JXSV_F_COUNTER_MODULUS);
    }
    return (packet->timestamp == depacketizer->previous_timestamp ||
            timestamp_is_forward(packet->timestamp, depacketizer->previous_timestamp)) &&
           header->f_counter == depacketizer->previous_f_counter;
}

/* Checks that a packet continues the frame or field in progress, or validly begins the next. */
static jxsv_status check_frame_context(const jxsv_depacketizer *depacketizer,
                                       const jxsv_depacketizer_packet *packet,
                                       const jxsv_payload_header *header, uint8_t field_index)
{
    if (depacketizer->fragment_count == 0u)
    {
        if (field_index != depacketizer->expected_field_index)
        {
            return JXSV_STATUS_DISCONTINUITY;
        }
        if (depacketizer->have_previous != 0u &&
            !continues_previous_field(depacketizer, packet, header, field_index))
        {
            return JXSV_STATUS_DISCONTINUITY;
        }
    }
    else if (packet->timestamp != depacketizer->timestamp ||
             header->f_counter != depacketizer->f_counter ||
             field_index != depacketizer->field_index)
    {
        return JXSV_STATUS_DISCONTINUITY;
    }
    if (depacketizer->config.transmission_mode == JXSV_TRANSMISSION_SEQUENTIAL)
    {
        return validate_sequential_order(depacketizer, header);
    }
    return JXSV_STATUS_OK;
}

/*
 * Pushes one RTP payload. The first incident a packet reveals is the returned status; when the
 * same packet can begin the next frame, it is kept as that frame's first packet.
 */
jxsv_status jxsv_depacketizer_push(jxsv_depacketizer *depacketizer,
                                   const jxsv_depacketizer_packet *packet,
                                   jxsv_depacketizer_result *result)
{
    jxsv_payload_header header;
    jxsv_fragment fragment;
    jxsv_status incident = JXSV_STATUS_OK;
    size_t insertion = 0u;
    size_t data_size;
    uint8_t field_index = 0u;
    jxsv_status status;

    if (depacketizer == NULL || packet == NULL || result == NULL ||
        depacketizer->initialized != 1u || (packet->payload_size != 0u && packet->payload == NULL))
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (packet->marker > 1u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (depacketizer->have_sequence != 0u)
    {
        const uint16_t ahead =
            (uint16_t)(packet->sequence_number - depacketizer->expected_sequence_number);
        const uint16_t behind =
            (uint16_t)(depacketizer->expected_sequence_number - packet->sequence_number);

        if (behind != 0u && behind <= JXSV_LATE_PACKET_WINDOW)
        {
            return classify_late_packet(depacketizer, packet);
        }
        if (ahead != 0u)
        {
            incident =
                ahead < UINT16_C(0x8000) ? JXSV_STATUS_PACKET_LOSS : JXSV_STATUS_DISCONTINUITY;
            abort_frame(depacketizer);
        }
    }
    depacketizer->expected_sequence_number = (uint16_t)(packet->sequence_number + 1u);
    depacketizer->have_sequence = 1u;

    status = read_payload_header(depacketizer, packet, &header, &field_index);
    if (status != JXSV_STATUS_OK)
    {
        abort_frame(depacketizer);
        return incident != JXSV_STATUS_OK ? incident : status;
    }
    fragment.ordinal = fragment_ordinal(depacketizer, header.sep_counter, header.p_counter);
    if (depacketizer->resynchronizing == 0u)
    {
        /* The frame context comes first: a packet of another frame may start that frame even
         * when its position is one the frame in progress holds. */
        status = check_frame_context(depacketizer, packet, &header, field_index);
        if (status != JXSV_STATUS_OK)
        {
            abort_frame(depacketizer);
            if (incident == JXSV_STATUS_OK)
            {
                incident = status;
            }
        }
        else
        {
            insertion = lower_bound_fragment(depacketizer, fragment.ordinal);
            if (insertion < depacketizer->fragment_count &&
                depacketizer->fragments[insertion].ordinal == fragment.ordinal)
            {
                /* A new sequence number for a position the frame in progress holds. */
                abort_frame(depacketizer);
                return JXSV_STATUS_DISCONTINUITY;
            }
        }
    }
    if (depacketizer->resynchronizing != 0u)
    {
        if (!packet_starts_frame(depacketizer, packet, fragment.ordinal, field_index))
        {
            return incident != JXSV_STATUS_OK ? incident : JXSV_STATUS_IGNORED_PACKET;
        }
        depacketizer->resynchronizing = 0u;
        insertion = 0u;
    }
    if (incident != JXSV_STATUS_OK && packet->marker != 0u)
    {
        /* A one-packet field cannot report both the incident and its completion. */
        abort_frame(depacketizer);
        return incident;
    }
    data_size = packet->payload_size - JXSV_PAYLOAD_HEADER_SIZE;
    if (depacketizer->fragment_count >= depacketizer->config.maximum_packets ||
        depacketizer->fragment_count >= depacketizer->fragment_capacity ||
        data_size > depacketizer->config.maximum_picture_size - depacketizer->fragment_bytes_used ||
        data_size > depacketizer->fragment_bytes_capacity - depacketizer->fragment_bytes_used)
    {
        abort_frame(depacketizer);
        return incident != JXSV_STATUS_OK ? incident : JXSV_STATUS_LIMIT_EXCEEDED;
    }
    if (depacketizer->fragment_count == 0u)
    {
        depacketizer->timestamp = packet->timestamp;
        depacketizer->f_counter = header.f_counter;
        depacketizer->field_index = field_index;
    }
    fragment.data_offset = depacketizer->fragment_bytes_used;
    fragment.data_size = data_size;
    fragment.sequence_number = packet->sequence_number;
    fragment.last = header.last_packet_in_unit;
    fragment.marker = packet->marker;
    if (data_size != 0u)
    {
        memmove(depacketizer->fragment_bytes + depacketizer->fragment_bytes_used,
                packet->payload + JXSV_PAYLOAD_HEADER_SIZE, data_size);
    }
    memmove(depacketizer->fragments + insertion + 1u, depacketizer->fragments + insertion,
            (depacketizer->fragment_count - insertion) * sizeof(depacketizer->fragments[0]));
    depacketizer->fragments[insertion] = fragment;
    ++depacketizer->fragment_count;
    depacketizer->fragment_bytes_used += data_size;
    if (packet->marker == 0u)
    {
        return incident != JXSV_STATUS_OK ? incident : JXSV_STATUS_IN_PROGRESS;
    }
    status = complete_field(depacketizer, result);
    if (status != JXSV_STATUS_COMPLETE)
    {
        abort_frame(depacketizer);
    }
    return status;
}
