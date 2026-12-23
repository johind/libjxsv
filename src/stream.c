// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)(((uint32_t)bytes[0] << 8u) | bytes[1]);
}

jxsv_status jxsv_validate_stream_config(const jxsv_stream_config *config)
{
    if (config == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (config->transmission_mode > JXSV_TRANSMISSION_SEQUENTIAL ||
        config->packetization_mode > JXSV_PACKETIZATION_SLICE ||
        config->scan_mode > JXSV_SCAN_PSF ||
        config->initial_frame_counter >= JXSV_F_COUNTER_MODULUS)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (config->transmission_mode == JXSV_TRANSMISSION_ARBITRARY &&
        config->packetization_mode != JXSV_PACKETIZATION_SLICE)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (config->maximum_payload_size <= JXSV_PAYLOAD_HEADER_SIZE ||
        config->maximum_picture_size == 0u || config->maximum_packets == 0u ||
        config->width == 0u || config->height == 0u ||
        (config->packetization_mode == JXSV_PACKETIZATION_SLICE && config->maximum_slices == 0u))
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (config->scan_mode != JXSV_SCAN_PROGRESSIVE && (config->height & 1u) != 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

uint32_t jxsv_segment_config_mismatches(const jxsv_stream_config *config,
                                        const jxsv_segment_info *info)
{
    const int two_fields = config->scan_mode != JXSV_SCAN_PROGRESSIVE;
    const uint32_t frame_height = two_fields ? (uint32_t)info->height * 2u : info->height;
    uint32_t mismatches = 0u;

    if (info->width != 0u)
    {
        if (info->width != config->width)
        {
            mismatches |= JXSV_MEDIA_WIDTH;
        }
        if (frame_height != config->height)
        {
            mismatches |= JXSV_MEDIA_HEIGHT;
        }
    }
    if (info->frame_rate_failed == 0u && (info->metadata.interlace_mode != 0u) != two_fields)
    {
        mismatches |= JXSV_MEDIA_INTERLACE;
    }
    return mismatches;
}

jxsv_status jxsv_index_segment(const uint8_t *segment, size_t segment_size, jxsv_slice *slices,
                               size_t slice_capacity, jxsv_segment_info *info)
{
    jxsv_segment_info parsed;
    jxsv_codestream_view codestream;
    size_t precinct_header_size;
    size_t cursor;
    size_t slice_count = 0u;
    jxsv_status status;

    status = jxsv_picture_segment_inspect(segment, segment_size, &parsed, &codestream);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (parsed.slice_count > slice_capacity)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    precinct_header_size = 5u + (2u * parsed.band_count + 7u) / 8u;
    cursor = parsed.header_size - parsed.prefix_size;
    while (slice_count < parsed.slice_count)
    {
        const size_t slice_start = cursor;
        const uint32_t expected_y = (uint32_t)slice_count;
        const size_t first_row = slice_count * parsed.slice_height;
        const size_t rows_in_slice = parsed.precinct_rows - first_row < parsed.slice_height
                                         ? parsed.precinct_rows - first_row
                                         : parsed.slice_height;
        const size_t precinct_count = rows_in_slice * parsed.precincts_per_row;
        size_t precinct;

        if (cursor > codestream.size || codestream.size - cursor < 6u ||
            read_u16(codestream.data + cursor) != JXSV_SLH ||
            read_u16(codestream.data + cursor + 2u) != 4u ||
            read_u16(codestream.data + cursor + 4u) != expected_y)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        cursor += 6u;
        for (precinct = 0u; precinct < precinct_count; ++precinct)
        {
            size_t lprc;

            if (cursor > codestream.size || codestream.size - cursor < precinct_header_size)
            {
                return JXSV_STATUS_TRUNCATED_INPUT;
            }
            lprc = ((size_t)codestream.data[cursor] << 16u) |
                   ((size_t)codestream.data[cursor + 1u] << 8u) | codestream.data[cursor + 2u];
            if (lprc == 0u || lprc > UINT32_C(0x000fffff) ||
                lprc > codestream.size - cursor - precinct_header_size)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            cursor += precinct_header_size + lprc;
        }
        if (slice_count + 1u == parsed.slice_count)
        {
            if (cursor != codestream.size - 2u || read_u16(codestream.data + cursor) != JXSV_EOC)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            cursor += 2u;
        }
        else if (codestream.size - cursor < 2u || read_u16(codestream.data + cursor) != JXSV_SLH)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        slices[slice_count].data = codestream.data + slice_start;
        slices[slice_count].size = cursor - slice_start;
        ++slice_count;
    }
    /* The last slice ended at EOC, the codestream's end. */
    *info = parsed;
    return JXSV_STATUS_OK;
}
