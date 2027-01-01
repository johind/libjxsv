// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#ifndef JXSV_TEST_COMMON_H
#define JXSV_TEST_COMMON_H

#include "test_check.h"

#include <jxsv/jxsv.h>

#include <string.h>

#define TEST_SEGMENT_CAPACITY 512u

static inline jxsv_picture_segment_metadata test_metadata(uint8_t interlaced)
{
    const jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .frame_rate_numerator = 25u,
        .frame_rate_denominator = 1u,
        .interlaced = interlaced,
        .sample_bit_depth = 10u,
        .sampling_structure = JXSV_SAMPLING_YCBCR_422,
        .timecode_frames = 1u,
        .colour_primaries = 1u,
        .transfer_characteristics = 1u,
        .matrix_coefficients = 1u,
    };
    return metadata;
}

/* A mastering display for segments that carry a dmon box: P3 primaries, D65, 0.005 to 1,000
 * cd/m2, MaxCLL 1,000 cd/m2, MaxFALL 400 cd/m2. */
static inline jxsv_mastering_display test_mastering_display(void)
{
    const jxsv_mastering_display display = {13250u, 34500u, 7500u, 3000u,     34000u, 16000u,
                                            15635u, 16450u, 50u,   10000000u, 1000u,  400u};
    return display;
}

/* Builds a segment whose jpvs holds a dmon box when display is not NULL. */
static inline size_t test_build_segment_with_display(uint8_t *segment, uint8_t interlaced,
                                                     uint16_t height, uint8_t entropy,
                                                     const jxsv_mastering_display *display)
{
    uint8_t codestream[196] = {
        0xffu, 0x10u, 0xffu, 0x50u, 0x00u, 0x02u, 0xffu, 0x12u, 0x00u, 0x1au, 0x00u, 0x00u,
        0x00u, 0x00u, 0x15u, 0x00u, 0x10u, 0x04u, 0x00u, 0x10u, 0x00u, 0x10u, 0x00u, 0x00u,
        0x00u, 0x10u, 0x03u, 0x04u, 0x08u, 0x14u, 0x84u, 0x00u, 0x10u, 0x00u, 0xffu, 0x13u,
        0x00u, 0x08u, 0x0au, 0x11u, 0x0au, 0x21u, 0x0au, 0x21u, 0xffu, 0x14u, 0x00u, 0x0eu,
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    const uint8_t precinct[8] = {0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u};
    jxsv_picture_segment_metadata metadata = test_metadata(interlaced);
    size_t cursor = 60u;
    size_t written = 0u;
    size_t precinct_index;

    if (display != NULL)
    {
        metadata.has_mastering_display = 1u;
        metadata.mastering_display = *display;
    }
    codestream[20] = (uint8_t)(height >> 8u);
    codestream[21] = (uint8_t)height;
    codestream[24] = (uint8_t)(height >> 8u);
    codestream[25] = (uint8_t)height;
    codestream[cursor++] = 0xffu;
    codestream[cursor++] = 0x20u;
    codestream[cursor++] = 0x00u;
    codestream[cursor++] = 0x04u;
    codestream[cursor++] = 0x00u;
    codestream[cursor++] = 0x00u;
    for (precinct_index = 0u; precinct_index < height; ++precinct_index)
    {
        memcpy(codestream + cursor, precinct, sizeof(precinct));
        codestream[cursor + 7u] = (uint8_t)(entropy + precinct_index);
        cursor += sizeof(precinct);
    }
    codestream[cursor++] = 0xffu;
    codestream[cursor++] = 0x11u;
    codestream[10] = (uint8_t)(cursor >> 24u);
    codestream[11] = (uint8_t)(cursor >> 16u);
    codestream[12] = (uint8_t)(cursor >> 8u);
    codestream[13] = (uint8_t)cursor;
    if (jxsv_picture_segment_build(&metadata, codestream, cursor, segment, TEST_SEGMENT_CAPACITY,
                                   &written) != JXSV_STATUS_OK)
    {
        return 0u;
    }
    return written;
}

static inline size_t test_build_segment(uint8_t *segment, uint8_t interlaced, uint16_t height,
                                        uint8_t entropy)
{
    return test_build_segment_with_display(segment, interlaced, height, entropy, NULL);
}

/* A 16-pixel-wide segment of precinct_rows (at most 4) precinct rows, two lines each, in slices
 * of two rows. A row is one precinct; the last slice is shorter when precinct_rows is odd. */
static inline size_t test_build_sliced_segment(uint8_t *segment, uint8_t precinct_rows)
{
    uint8_t codestream[128] = {
        0xffu, 0x10u, 0xffu, 0x50u, 0x00u, 0x02u, 0xffu, 0x12u, 0x00u, 0x1au, 0x00u, 0x00u,
        0x00u, 0x7au, 0x15u, 0x00u, 0x10u, 0x04u, 0x00u, 0x10u, 0x00u, 0x08u, 0x00u, 0x00u,
        0x00u, 0x02u, 0x03u, 0x04u, 0x08u, 0x14u, 0x84u, 0x00u, 0x11u, 0x00u, 0xffu, 0x13u,
        0x00u, 0x08u, 0x0au, 0x11u, 0x0au, 0x21u, 0x0au, 0x21u, 0xffu, 0x14u, 0x00u, 0x1au,
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    const uint8_t precinct[9] = {0x00u, 0x00u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xaau};
    jxsv_picture_segment_metadata metadata = test_metadata(0u);
    size_t cursor = 72u;
    size_t written = 0u;
    size_t slice;
    size_t precinct_index;

    if (precinct_rows == 0u || precinct_rows > 4u)
    {
        return 0u;
    }
    codestream[21] = (uint8_t)(precinct_rows * 2u);
    for (slice = 0u; slice * 2u < precinct_rows; ++slice)
    {
        const uint8_t slh[6] = {0xffu, 0x20u, 0x00u, 0x04u, 0x00u, (uint8_t)slice};
        memcpy(codestream + cursor, slh, sizeof(slh));
        cursor += sizeof(slh);
        for (precinct_index = 0u;
             precinct_index < 2u && slice * 2u + precinct_index < precinct_rows; ++precinct_index)
        {
            memcpy(codestream + cursor, precinct, sizeof(precinct));
            codestream[cursor + 8u] = (uint8_t)(0xaau + slice * 2u + precinct_index);
            cursor += sizeof(precinct);
        }
    }
    codestream[cursor++] = 0xffu;
    codestream[cursor++] = 0x11u;
    codestream[13] = (uint8_t)cursor;
    if (jxsv_picture_segment_build(&metadata, codestream, cursor, segment, TEST_SEGMENT_CAPACITY,
                                   &written) != JXSV_STATUS_OK)
    {
        return 0u;
    }
    return written;
}

static inline size_t test_build_two_slice_segment(uint8_t *segment)
{
    return test_build_sliced_segment(segment, 4u);
}

static inline jxsv_stream_config test_config(jxsv_transmission_mode transmission,
                                             jxsv_packetization_mode packetization,
                                             jxsv_scan_mode scan)
{
    const jxsv_stream_config config = {
        .transmission_mode = transmission,
        .packetization_mode = packetization,
        .scan_mode = scan,
        .width = 16u,
        .height = 16u,
    };
    return config;
}

/* 16 data bytes a packet, and an F that wraps after the first frame. */
static inline jxsv_packetizer_config test_packetizer_config(jxsv_transmission_mode transmission,
                                                            jxsv_packetization_mode packetization,
                                                            jxsv_scan_mode scan)
{
    const jxsv_packetizer_config config = {
        .stream = test_config(transmission, packetization, scan),
        .maximum_payload_size = 20u,
        .initial_frame_counter = 31u,
    };
    return config;
}

#endif
