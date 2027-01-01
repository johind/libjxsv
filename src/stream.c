// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

jxsv_status jxsv_validate_stream_config(const jxsv_stream_config *config)
{
    if ((unsigned int)config->transmission_mode > JXSV_TRANSMISSION_SEQUENTIAL ||
        (unsigned int)config->packetization_mode > JXSV_PACKETIZATION_SLICE ||
        (unsigned int)config->scan_mode > JXSV_SCAN_PSF)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if ((config->transmission_mode == JXSV_TRANSMISSION_ARBITRARY &&
         config->packetization_mode != JXSV_PACKETIZATION_SLICE) ||
        (config->scan_mode != JXSV_SCAN_PROGRESSIVE && (config->height & 1u) != 0u))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

uint32_t jxsv_segment_config_mismatches(const jxsv_stream_config *config,
                                        const jxsv_segment_info *info)
{
    const int two_fields = config->scan_mode != JXSV_SCAN_PROGRESSIVE;
    const uint32_t frame_height = (uint32_t)info->header.height * (two_fields ? 2u : 1u);
    uint32_t mismatches = 0u;

    if (info->header.width != 0u)
    {
        if (config->width != 0u && info->header.width != config->width)
        {
            mismatches |= JXSV_MEDIA_WIDTH;
        }
        if (config->height != 0u && frame_height != config->height)
        {
            mismatches |= JXSV_MEDIA_HEIGHT;
        }
    }
    if (info->frame_rate_failed == 0u && (info->metadata.interlaced != 0u) != two_fields)
    {
        mismatches |= JXSV_MEDIA_INTERLACE;
    }
    return mismatches;
}

/* Finds the end of the precincts that start at *cursor, each a header and its Lprc bytes
 * (ISO/IEC 21122-1:2022 C.2). */
static jxsv_status skip_precincts(jxsv_span codestream, size_t count, size_t header_size,
                                  size_t *cursor)
{
    for (; count != 0u; --count)
    {
        const size_t remaining = codestream.size - *cursor;
        const uint8_t *const precinct = codestream.data + *cursor;
        size_t lprc;

        if (remaining < header_size)
        {
            return JXSV_STATUS_TRUNCATED_INPUT;
        }
        lprc = ((size_t)precinct[0] << 16u) | ((size_t)precinct[1] << 8u) | precinct[2];
        if (lprc == 0u || lprc > UINT32_C(0x000fffff) || lprc > remaining - header_size)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        *cursor += header_size + lprc;
    }
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_index_segment(jxsv_span segment, jxsv_span *slices, size_t slice_capacity,
                               jxsv_segment_info *info)
{
    jxsv_span codestream;
    size_t precinct_header_size;
    size_t cursor;
    size_t rows;
    size_t slice;
    jxsv_status status = jxsv_picture_segment_inspect(segment, info, &codestream);

    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (info->header.slice_count > slice_capacity)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    precinct_header_size = 5u + (2u * info->band_count + 7u) / 8u;
    cursor = info->header_size - info->prefix_size;
    rows = info->precinct_rows;
    for (slice = 0u; slice < info->header.slice_count; ++slice)
    {
        const size_t start = cursor;
        const size_t slice_rows = rows < info->slice_height ? rows : info->slice_height;

        if (codestream.size - cursor < 6u || jxsv_read_u16(codestream.data + cursor) != JXSV_SLH ||
            jxsv_read_u16(codestream.data + cursor + 2u) != 4u ||
            jxsv_read_u16(codestream.data + cursor + 4u) != slice)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        cursor += 6u;
        status = skip_precincts(codestream, slice_rows * info->precincts_per_row,
                                precinct_header_size, &cursor);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        rows -= slice_rows;
        if (rows == 0u)
        {
            cursor += 2u; /* EOC, which inspection found at the codestream's end. */
        }
        if (cursor > codestream.size)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        slices[slice].data = codestream.data + start;
        slices[slice].size = cursor - start;
    }
    return cursor == codestream.size ? JXSV_STATUS_OK : JXSV_STATUS_INVALID_COMBINATION;
}
