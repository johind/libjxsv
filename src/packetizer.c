// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

#include <string.h>

jxsv_status jxsv_packetizer_init(jxsv_packetizer *packetizer, const jxsv_packetizer_config *config,
                                 jxsv_span *slice_storage, size_t slice_capacity)
{
    jxsv_packetizer initialized = {0};
    jxsv_status status;

    if (packetizer == NULL || config == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_validate_stream_config(&config->stream);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (config->maximum_payload_size <= JXSV_PAYLOAD_HEADER_SIZE ||
        config->initial_frame_counter >= JXSV_F_COUNTER_MODULUS)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (config->stream.packetization_mode == JXSV_PACKETIZATION_SLICE &&
        (slice_storage == NULL || slice_capacity == 0u))
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    initialized.config = *config;
    initialized.slices = slice_storage;
    initialized.slice_capacity = slice_capacity;
    initialized.f_counter = config->initial_frame_counter;
    initialized.initialized = 1u;
    *packetizer = initialized;
    return JXSV_STATUS_OK;
}

/* Adds the packets of one unit, which may be no more than maximum, to *count. */
static jxsv_status count_packets(const jxsv_packetizer *packetizer, size_t unit_size,
                                 size_t maximum, size_t *count)
{
    const size_t data_size = packetizer->config.maximum_payload_size - JXSV_PAYLOAD_HEADER_SIZE;
    const size_t packets = (unit_size - 1u) / data_size + 1u;

    if (packets > maximum)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    *count += packets;
    return JXSV_STATUS_OK;
}

/* Inspects one field's segment, finds its units, and adds its packets to next->frame_packets. */
static jxsv_status begin_field(jxsv_packetizer *next, size_t field, jxsv_span segment,
                               jxsv_segment_info *info)
{
    const size_t first_slice = field == 0u ? 0u : next->field_slice_count[0];
    size_t index;
    jxsv_status status;

    next->segment[field] = segment;
    next->field_slice_offset[field] = first_slice;
    next->field_slice_count[field] = 0u;
    if (next->config.stream.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
    {
        jxsv_span codestream;

        status = jxsv_picture_segment_inspect(segment, info, &codestream);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        return count_packets(next, segment.size, JXSV_MAXIMUM_SEGMENT_PACKETS,
                             &next->frame_packets);
    }
    status = jxsv_index_segment(segment, next->slices + first_slice,
                                next->slice_capacity - first_slice, info);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (info->header.slice_count > JXSV_MAXIMUM_FIELD_SLICES)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    next->header_size[field] = info->header_size;
    next->field_slice_count[field] = info->header.slice_count;
    status =
        count_packets(next, info->header_size, JXSV_MAXIMUM_UNIT_PACKETS, &next->frame_packets);
    for (index = 0u; status == JXSV_STATUS_OK && index < info->header.slice_count; ++index)
    {
        status = count_packets(next, next->slices[first_slice + index].size,
                               JXSV_MAXIMUM_UNIT_PACKETS, &next->frame_packets);
    }
    return status;
}

jxsv_status jxsv_packetizer_begin_frame(jxsv_packetizer *packetizer,
                                        const jxsv_span *picture_segments,
                                        size_t picture_segment_count)
{
    jxsv_packetizer next;
    jxsv_segment_info info[2];
    size_t field;
    uint8_t field_count;

    if (packetizer == NULL || picture_segments == NULL || packetizer->initialized != 1u ||
        packetizer->active != 0u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    field_count = packetizer->config.stream.scan_mode == JXSV_SCAN_PROGRESSIVE ? 1u : 2u;
    if (picture_segment_count != field_count)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    next = *packetizer;
    next.frame_packets = 0u;
    for (field = 0u; field < field_count; ++field)
    {
        jxsv_status status;

        if (picture_segments[field].data == NULL)
        {
            return JXSV_STATUS_INVALID_ARGUMENT;
        }
        status = begin_field(&next, field, picture_segments[field], &info[field]);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (jxsv_segment_config_mismatches(&next.config.stream, &info[field]) != 0u)
        {
            return JXSV_STATUS_METADATA_MISMATCH;
        }
    }
    /* RFC 9134 section 3.4: both field segments carry byte-identical boxes. */
    if (field_count == 2u &&
        (info[0].prefix_size != info[1].prefix_size ||
         memcmp(next.segment[0].data, next.segment[1].data, info[0].prefix_size) != 0 ||
         info[0].header.width != info[1].header.width ||
         info[0].header.height != info[1].header.height))
    {
        return JXSV_STATUS_METADATA_MISMATCH;
    }
    next.unit_index = 0u;
    next.unit_offset = 0u;
    next.field_index = 0u;
    next.field_count = field_count;
    next.active = 1u;
    next.sent = 0u;
    *packetizer = next;
    return JXSV_STATUS_OK;
}

static void end_frame(jxsv_packetizer *packetizer)
{
    packetizer->active = 0u;
    packetizer->f_counter = (uint8_t)((packetizer->f_counter + 1u) % JXSV_F_COUNTER_MODULUS);
}

jxsv_status jxsv_packetizer_cancel_frame(jxsv_packetizer *packetizer)
{
    if (packetizer == NULL || packetizer->initialized != 1u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (packetizer->active != 0u && packetizer->sent != 0u)
    {
        end_frame(packetizer);
    }
    packetizer->active = 0u;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_packetizer_frame_packets(const jxsv_packetizer *packetizer, size_t *count)
{
    if (packetizer == NULL || count == NULL || packetizer->initialized != 1u ||
        packetizer->active == 0u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    *count = packetizer->frame_packets;
    return JXSV_STATUS_OK;
}

/* The unit to send from, and whether it is its field's last. */
static jxsv_span current_unit(const jxsv_packetizer *packetizer, int *is_last)
{
    const size_t field = packetizer->field_index;
    jxsv_span unit = packetizer->segment[field];

    *is_last = packetizer->unit_index == packetizer->field_slice_count[field];
    if (packetizer->unit_index != 0u)
    {
        return packetizer
            ->slices[packetizer->field_slice_offset[field] + packetizer->unit_index - 1u];
    }
    if (packetizer->config.stream.packetization_mode == JXSV_PACKETIZATION_SLICE)
    {
        unit.size = packetizer->header_size[field];
    }
    return unit;
}

jxsv_status jxsv_packetizer_next(jxsv_packetizer *packetizer, jxsv_packetizer_packet *packet)
{
    jxsv_packetizer_packet emitted;
    jxsv_payload_header header;
    jxsv_span unit;
    size_t maximum_data_size;
    size_t packet_index;
    int is_last_unit;
    jxsv_status status;

    if (packetizer == NULL || packet == NULL || packetizer->initialized != 1u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (packetizer->active == 0u)
    {
        return JXSV_STATUS_DONE;
    }
    /* unit_offset is inside the unit: units are never empty, and it returns to 0 after a
     * unit's last packet. */
    unit = current_unit(packetizer, &is_last_unit);
    maximum_data_size = packetizer->config.maximum_payload_size - JXSV_PAYLOAD_HEADER_SIZE;
    packet_index = packetizer->unit_offset / maximum_data_size;
    emitted.data = unit.data + packetizer->unit_offset;
    emitted.data_size = unit.size - packetizer->unit_offset;
    if (emitted.data_size > maximum_data_size)
    {
        emitted.data_size = maximum_data_size;
    }
    header.last_packet_in_unit =
        (uint8_t)(packetizer->unit_offset + emitted.data_size == unit.size);
    emitted.marker = (uint8_t)(is_last_unit && header.last_packet_in_unit != 0u);
    emitted.field_index = packetizer->field_index;

    header.transmission_mode = (uint8_t)packetizer->config.stream.transmission_mode;
    header.packetization_mode = (uint8_t)packetizer->config.stream.packetization_mode;
    header.interlaced_information =
        packetizer->field_count == 1u ? 0u : (uint8_t)(2u + packetizer->field_index);
    header.f_counter = packetizer->f_counter;
    /* begin_frame refused the frames whose counters would wrap. */
    header.p_counter = (uint16_t)(packet_index % JXSV_P_COUNTER_MODULUS);
    if (packetizer->config.stream.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
    {
        header.sep_counter = (uint16_t)(packet_index / JXSV_P_COUNTER_MODULUS);
    }
    else
    {
        header.sep_counter = packetizer->unit_index == 0u ? (uint16_t)JXSV_SEP_HEADER_UNIT
                                                          : (uint16_t)(packetizer->unit_index - 1u);
    }
    status = jxsv_payload_header_serialize(&header, emitted.payload_header,
                                           sizeof(emitted.payload_header));
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }

    packetizer->sent = 1u;
    packetizer->unit_offset += emitted.data_size;
    if (header.last_packet_in_unit != 0u)
    {
        packetizer->unit_offset = 0u;
        ++packetizer->unit_index;
    }
    if (emitted.marker != 0u)
    {
        packetizer->unit_index = 0u;
        ++packetizer->field_index;
        if (packetizer->field_index == packetizer->field_count)
        {
            end_frame(packetizer);
        }
    }
    *packet = emitted;
    return JXSV_STATUS_OK;
}
