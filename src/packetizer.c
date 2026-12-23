// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

#include <string.h>

static size_t packet_count(size_t size, size_t maximum_data_size)
{
    return size / maximum_data_size + (size % maximum_data_size != 0u ? 1u : 0u);
}

jxsv_status jxsv_packetizer_init(jxsv_packetizer *packetizer, const jxsv_stream_config *config,
                                 jxsv_slice *slice_storage, size_t slice_capacity)
{
    jxsv_packetizer initialized = {0};
    jxsv_status status;

    if (packetizer == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_validate_stream_config(config);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (config->packetization_mode == JXSV_PACKETIZATION_SLICE &&
        (slice_storage == NULL || slice_capacity < config->maximum_slices))
    {
        return JXSV_STATUS_BUFFER_TOO_SMALL;
    }
    initialized.config = *config;
    initialized.slices = slice_storage;
    initialized.slice_capacity = slice_capacity;
    initialized.f_counter = config->initial_frame_counter;
    initialized.initialized = 1u;
    *packetizer = initialized;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_packetizer_begin_frame(jxsv_packetizer *packetizer, const jxsv_frame *frame)
{
    jxsv_packetizer next;
    jxsv_segment_info info[2];
    const size_t maximum_data_size =
        packetizer != NULL ? packetizer->config.maximum_payload_size - JXSV_PAYLOAD_HEADER_SIZE
                           : 0u;
    size_t total_slices = 0u;
    size_t total_packets = 0u;
    size_t field;
    uint8_t field_count;

    if (packetizer == NULL || frame == NULL || packetizer->initialized != 1u ||
        packetizer->active != 0u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    field_count = packetizer->config.scan_mode == JXSV_SCAN_PROGRESSIVE ? 1u : 2u;
    for (field = 0u; field < field_count; ++field)
    {
        jxsv_status status;

        if (frame->picture_segment[field] == NULL || frame->picture_segment_size[field] == 0u)
        {
            return JXSV_STATUS_INVALID_ARGUMENT;
        }
        if (frame->picture_segment_size[field] > packetizer->config.maximum_picture_size)
        {
            return JXSV_STATUS_LIMIT_EXCEEDED;
        }
        if (packetizer->config.packetization_mode == JXSV_PACKETIZATION_SLICE)
        {
            /* total_slices is at most maximum_slices, which init made fit slice_capacity. */
            status = jxsv_index_segment(frame->picture_segment[field],
                                        frame->picture_segment_size[field],
                                        packetizer->slices + total_slices,
                                        packetizer->slice_capacity - total_slices, &info[field]);
        }
        else
        {
            jxsv_codestream_view codestream;

            status = jxsv_picture_segment_inspect(frame->picture_segment[field],
                                                  frame->picture_segment_size[field], &info[field],
                                                  &codestream);
        }
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (jxsv_segment_config_mismatches(&packetizer->config, &info[field]) != 0u)
        {
            return JXSV_STATUS_METADATA_MISMATCH;
        }
        if (packetizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
        {
            const size_t count =
                packet_count(frame->picture_segment_size[field], maximum_data_size);
            if (count > JXSV_MAXIMUM_SEGMENT_PACKETS)
            {
                return JXSV_STATUS_LIMIT_EXCEEDED;
            }
            total_packets += count;
        }
        else
        {
            size_t unit;
            size_t count = packet_count(info[field].header_size, maximum_data_size);

            if (info[field].slice_count > packetizer->config.maximum_slices - total_slices ||
                info[field].slice_count > JXSV_MAXIMUM_FIELD_SLICES ||
                count > JXSV_MAXIMUM_UNIT_PACKETS)
            {
                return JXSV_STATUS_LIMIT_EXCEEDED;
            }
            total_packets += count;
            for (unit = 0u; unit < info[field].slice_count; ++unit)
            {
                count =
                    packet_count(packetizer->slices[total_slices + unit].size, maximum_data_size);
                if (count > JXSV_MAXIMUM_UNIT_PACKETS)
                {
                    return JXSV_STATUS_LIMIT_EXCEEDED;
                }
                total_packets += count;
            }
        }
        if (total_packets > packetizer->config.maximum_packets)
        {
            return JXSV_STATUS_LIMIT_EXCEEDED;
        }
        total_slices += info[field].slice_count;
    }
    /* RFC 9134 section 3.4: both field segments carry byte-identical boxes. */
    if (field_count == 2u &&
        (info[0].prefix_size != info[1].prefix_size ||
         memcmp(frame->picture_segment[0], frame->picture_segment[1], info[0].prefix_size) != 0 ||
         info[0].width != info[1].width || info[0].height != info[1].height ||
         info[0].slice_height != info[1].slice_height ||
         info[0].slice_count != info[1].slice_count))
    {
        return JXSV_STATUS_METADATA_MISMATCH;
    }

    next = *packetizer;
    next.segment[0] = frame->picture_segment[0];
    next.segment_size[0] = frame->picture_segment_size[0];
    next.header_size[0] = info[0].header_size;
    next.field_slice_offset[0] = 0u;
    next.field_slice_count[0] = info[0].slice_count;
    if (field_count == 2u)
    {
        next.segment[1] = frame->picture_segment[1];
        next.segment_size[1] = frame->picture_segment_size[1];
        next.header_size[1] = info[1].header_size;
        next.field_slice_offset[1] = info[0].slice_count;
        next.field_slice_count[1] = info[1].slice_count;
    }
    next.unit_index = 0u;
    next.unit_offset = 0u;
    next.field_index = 0u;
    next.field_count = field_count;
    next.frame_packets = total_packets;
    next.active = 1u;
    *packetizer = next;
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

static void current_unit(const jxsv_packetizer *packetizer, const uint8_t **data, size_t *size,
                         size_t *unit_count)
{
    const size_t field = packetizer->field_index;

    if (packetizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
    {
        *data = packetizer->segment[field];
        *size = packetizer->segment_size[field];
        *unit_count = 1u;
    }
    else
    {
        *unit_count = 1u + packetizer->field_slice_count[field];
        if (packetizer->unit_index == 0u)
        {
            *data = packetizer->segment[field];
            *size = packetizer->header_size[field];
        }
        else
        {
            const jxsv_slice *slice =
                &packetizer
                     ->slices[packetizer->field_slice_offset[field] + packetizer->unit_index - 1u];
            *data = slice->data;
            *size = slice->size;
        }
    }
}

jxsv_status jxsv_packetizer_next(jxsv_packetizer *packetizer, jxsv_packetizer_packet *packet)
{
    jxsv_packetizer next;
    jxsv_packetizer_packet emitted;
    jxsv_payload_header header;
    const uint8_t *unit_data;
    size_t unit_size;
    size_t unit_count;
    size_t remaining;
    size_t data_size;
    size_t maximum_data_size;
    size_t packet_index;
    uint8_t last;
    uint8_t marker;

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
    current_unit(packetizer, &unit_data, &unit_size, &unit_count);
    maximum_data_size = packetizer->config.maximum_payload_size - JXSV_PAYLOAD_HEADER_SIZE;
    packet_index = packetizer->unit_offset / maximum_data_size;
    remaining = unit_size - packetizer->unit_offset;
    data_size = remaining < maximum_data_size ? remaining : maximum_data_size;
    last = (uint8_t)(data_size == remaining);
    marker = (uint8_t)(last != 0u && packetizer->unit_index + 1u == unit_count);
    header.transmission_mode = (uint8_t)packetizer->config.transmission_mode;
    header.packetization_mode = (uint8_t)packetizer->config.packetization_mode;
    header.last_packet_in_unit = last;
    header.interlaced_information =
        packetizer->field_count == 1u ? 0u : (uint8_t)(2u + packetizer->field_index);
    header.f_counter = packetizer->f_counter;
    /* begin_frame refused the frames whose counters would wrap. */
    if (packetizer->config.packetization_mode == JXSV_PACKETIZATION_CODESTREAM)
    {
        header.sep_counter = (uint16_t)(packet_index / JXSV_P_COUNTER_MODULUS);
        header.p_counter = (uint16_t)(packet_index % JXSV_P_COUNTER_MODULUS);
    }
    else
    {
        header.sep_counter = packetizer->unit_index == 0u ? (uint16_t)JXSV_SEP_HEADER_UNIT
                                                          : (uint16_t)(packetizer->unit_index - 1u);
        header.p_counter = (uint16_t)packet_index;
    }
    /* Every field is in range: the counters cannot wrap, and the rest come from a checked
     * stream config. */
    (void)jxsv_payload_header_serialize(&header, emitted.payload_header,
                                        sizeof(emitted.payload_header));
    emitted.data = unit_data + packetizer->unit_offset;
    emitted.data_size = data_size;
    emitted.marker = marker;
    emitted.field_index = packetizer->field_index;

    next = *packetizer;
    next.unit_offset += data_size;
    if (last != 0u)
    {
        next.unit_offset = 0u;
        ++next.unit_index;
    }
    if (marker != 0u)
    {
        next.unit_index = 0u;
        if (next.field_index + 1u < next.field_count)
        {
            ++next.field_index;
        }
        else
        {
            next.active = 0u;
            next.f_counter = (uint8_t)((next.f_counter + 1u) % JXSV_F_COUNTER_MODULUS);
        }
    }
    *packet = emitted;
    *packetizer = next;
    return JXSV_STATUS_OK;
}
