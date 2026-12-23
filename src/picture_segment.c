// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

#include <string.h>

/* ISO/IEC 21122-3:2019 A.3.2 box headers, and the DBox sizes of the boxes a picture segment
 * carries (A.5.3.2 to A.5.3.6, and A.5.4.3 with METH 5). */
#define JXSV_BOX_HEADER_SIZE 8u
#define JXSV_EXTENDED_BOX_HEADER_SIZE 16u
#define JXSV_JPVI_PAYLOAD_SIZE 14u
#define JXSV_JXPL_PAYLOAD_SIZE 4u
#define JXSV_BMDM_PAYLOAD_SIZE 6u
#define JXSV_DMON_PAYLOAD_SIZE 28u
#define JXSV_JPTP_PAYLOAD_SIZE 6u
#define JXSV_COLR_PAYLOAD_SIZE 10u
#define JXSV_BMDM_BOX_SIZE (JXSV_BOX_HEADER_SIZE + JXSV_BMDM_PAYLOAD_SIZE)
#define JXSV_DMON_BOX_SIZE (JXSV_BOX_HEADER_SIZE + JXSV_DMON_PAYLOAD_SIZE)
#define JXSV_JPTP_BOX_SIZE (JXSV_BOX_HEADER_SIZE + JXSV_JPTP_PAYLOAD_SIZE)
#define JXSV_COLR_BOX_SIZE (JXSV_BOX_HEADER_SIZE + JXSV_COLR_PAYLOAD_SIZE)
/* The jpvi and jxpl boxes end 42 bytes into jpvs; the optional children follow. */
#define JXSV_OPTIONAL_CHILDREN_OFFSET 42u
#define JXSV_MAXIMUM_BUILT_PREFIX_SIZE                                                             \
    (JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + JXSV_BMDM_BOX_SIZE + JXSV_DMON_BOX_SIZE +          \
     JXSV_JPTP_BOX_SIZE)
/* bmdm Tbmd values (A.5.3.4, Table A.12). */
#define JXSV_BUFFER_MODEL_TYPE_MAXIMUM 2u
/* dmon chromaticities count steps of 0.00002 up to 50000 (A.5.3.5). */
#define JXSV_CHROMATICITY_MAXIMUM 50000u

/* ISO/IEC 21122-1:2022 Table A.5 capability bits, numbered from the most significant bit of the
 * first cap[] byte. */
#define JXSV_CAP_STAR_TETRIX 0x40u
#define JXSV_CAP_NLT 0x30u
#define JXSV_CAP_VERTICAL_SUBSAMPLING 0x08u
#define JXSV_CAP_CWD 0x04u
#define JXSV_CAP_LOSSLESS 0x02u
#define JXSV_CAP_RESERVED_FIRST 0x81u
#define JXSV_CAP_RAW_PER_PACKET 0x80u

/* ISO/IEC 21122-3 schar Sampling_Structure codes. Code 3 (4:2:0 YCbCr) is assigned by
 * ISO/IEC 21122-3:2024, as reproduced in VSF TR-07:2026 Table 1; 7 through 15 are reserved.
 * Part 3 has no code for one component (4:0:0); VSF TR-08:2026 Table 1 signals it with 0. */
#define JXSV_SAMPLING_422 0u
#define JXSV_SAMPLING_420 3u
#define JXSV_SAMPLING_4224 4u

typedef struct profile_limit
{
    uint16_t ppih;
    uint8_t maximum_bit_depth;
    uint8_t sampling_mask;
    uint8_t full_bpp;
} profile_limit;

typedef struct level_limit
{
    uint8_t code;
    uint16_t maximum_width;
    uint16_t maximum_height;
    uint32_t maximum_grid_points;
    uint32_t maximum_sample_rate;
} level_limit;

typedef struct codestream_header
{
    uint32_t lcod;
    uint16_t ppih;
    uint16_t plev;
    uint16_t width;
    uint16_t height;
    uint8_t component_count;
    uint8_t bit_depth[8];
    uint8_t sampling_factors[8];
} codestream_header;

static const profile_limit profile_limits[] = {
    {UINT16_C(0x1500), 10u, 1u << 0u, 20u},
    {UINT16_C(0x1a00), 12u, (1u << 0u) | (1u << 1u) | (1u << 2u), 36u},
    {UINT16_C(0x2500), 10u, 1u << 0u, 20u},
    {UINT16_C(0x3240), 12u, 1u << JXSV_SAMPLING_420, 18u},
    {UINT16_C(0x3540), 10u, 1u << 0u, 20u},
    {UINT16_C(0x3a40), 12u, (1u << 0u) | (1u << 1u) | (1u << 2u), 36u},
    {UINT16_C(0x3e40), 12u,
     (1u << 0u) | (1u << 1u) | (1u << 2u) | (1u << 4u) | (1u << 5u) | (1u << 6u), 48u},
    {UINT16_C(0x4240), 12u, 1u << JXSV_SAMPLING_420, 18u},
    {UINT16_C(0x4a40), 12u, (1u << 0u) | (1u << 1u) | (1u << 2u), 36u},
    {UINT16_C(0x4e40), 12u,
     (1u << 0u) | (1u << 1u) | (1u << 2u) | (1u << 4u) | (1u << 5u) | (1u << 6u), 48u},
};

static const level_limit level_limits[] = {
    {0x04u, 1280u, 5120u, UINT32_C(2621440), UINT32_C(83558400)},
    {0x10u, 2048u, 8192u, UINT32_C(4194304), UINT32_C(133693440)},
    {0x20u, 4096u, 16384u, UINT32_C(8912896), UINT32_C(267386880)},
    {0x24u, 4096u, 16384u, UINT32_C(16777216), UINT32_C(534773760)},
    {0x28u, 4096u, 16384u, UINT32_C(16777216), UINT32_C(1069547520)},
    {0x2cu, 5120u, 16384u, UINT32_C(16777216), UINT32_C(534773760)},
    {0x30u, 8192u, 32768u, UINT32_C(35651584), UINT32_C(1069547520)},
    {0x34u, 8192u, 32768u, UINT32_C(67108864), UINT32_C(2139095040)},
    {0x38u, 8192u, 32768u, UINT32_C(67108864), UINT32_C(4278190080)},
    {0x40u, 10240u, 40960u, UINT32_C(104857600), UINT32_C(3342336000)},
};

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)(((uint32_t)bytes[0] << 8u) | bytes[1]);
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24u) | ((uint32_t)bytes[1] << 16u) | ((uint32_t)bytes[2] << 8u) |
           bytes[3];
}

static void write_u16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)(value >> 8u);
    bytes[1] = (uint8_t)value;
}

static void write_u32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 24u);
    bytes[1] = (uint8_t)(value >> 16u);
    bytes[2] = (uint8_t)(value >> 8u);
    bytes[3] = (uint8_t)value;
}

static int sampling_is_supported(uint8_t sampling) { return sampling <= 6u; }

static jxsv_status encode_frame_rate(uint32_t numerator, uint32_t denominator,
                                     uint8_t interlace_mode, uint32_t *encoded)
{
    uint64_t candidate;

    if (numerator == 0u || denominator == 0u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (numerator % denominator == 0u)
    {
        candidate = numerator / denominator;
        if (candidate > UINT16_MAX)
        {
            return JXSV_STATUS_FIELD_OUT_OF_RANGE;
        }
        *encoded = ((uint32_t)interlace_mode << 30u) | UINT32_C(0x01000000) | (uint32_t)candidate;
        return JXSV_STATUS_OK;
    }

    candidate = (uint64_t)numerator * UINT64_C(1001);
    if (candidate % ((uint64_t)denominator * UINT64_C(1000)) != 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    candidate /= (uint64_t)denominator * UINT64_C(1000);
    if (candidate == 0u || candidate > UINT16_MAX)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    *encoded = ((uint32_t)interlace_mode << 30u) | UINT32_C(0x02000000) | (uint32_t)candidate;
    return JXSV_STATUS_OK;
}

/*
 * ISO/IEC 21122-3:2019 A.5.3.2 gives tcod the ranges 0-23, 0-59, 0-59, and 1-60. VSF TR-08:2026
 * 8.1.2.5 lets a sender write all zeros and says a receiver need not use tcod, so the builder
 * also writes all zeros and parsing accepts frame count 0 with any time.
 */
static int timecode_is_valid(const jxsv_picture_segment_metadata *metadata, int parsing)
{
    if (metadata->timecode_hours > 23u || metadata->timecode_minutes > 59u ||
        metadata->timecode_seconds > 59u || metadata->timecode_frames > 60u)
    {
        return 0;
    }
    return metadata->timecode_frames != 0u || parsing ||
           (metadata->timecode_hours == 0u && metadata->timecode_minutes == 0u &&
            metadata->timecode_seconds == 0u);
}

/* frat = 0 (ISO/IEC 21122-3 A.5.3.2), which the parser reports as 0/0, progressive. */
static int frame_rate_is_unknown(const jxsv_picture_segment_metadata *metadata)
{
    return metadata->frame_rate_numerator == 0u && metadata->frame_rate_denominator == 0u &&
           metadata->interlace_mode == 0u;
}

/* schar with Valid_Flag clear (A.5.3.2), which the parser reports with a bit depth of 0. */
static int sample_characteristics_are_unknown(const jxsv_picture_segment_metadata *metadata)
{
    return metadata->sample_bit_depth == 0u;
}

static jxsv_status validate_mastering_display(const jxsv_mastering_display *display)
{
    const uint16_t chromaticities[] = {
        display->green_x, display->green_y, display->blue_x,        display->blue_y,
        display->red_x,   display->red_y,   display->white_point_x, display->white_point_y};
    size_t index;

    for (index = 0u; index < sizeof(chromaticities) / sizeof(chromaticities[0]); ++index)
    {
        if (chromaticities[index] > JXSV_CHROMATICITY_MAXIMUM)
        {
            return JXSV_STATUS_FIELD_OUT_OF_RANGE;
        }
    }
    if (display->minimum_luminance >= display->maximum_luminance)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

/* With parsing set, as for the parser and the packetizer, it also accepts the values that say a
 * sender does not know a field (frat = 0 and schar with Valid_Flag clear, ISO/IEC 21122-3
 * A.5.3.2) and tcod frame count 0 with any time (timecode_is_valid). The builder writes every
 * field. */
static jxsv_status validate_metadata(const jxsv_picture_segment_metadata *metadata,
                                     uint32_t *frame_rate, int parsing)
{
    jxsv_status status;

    if (metadata->maximum_bitrate_mbps == 0u || metadata->sample_bit_depth > 16u ||
        (sample_characteristics_are_unknown(metadata) &&
         (!parsing || metadata->sampling_structure != 0u)))
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (!timecode_is_valid(metadata, parsing))
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (metadata->interlace_mode > 2u || metadata->full_range > 1u ||
        metadata->has_buffer_model > 1u || metadata->has_mastering_display > 1u ||
        metadata->has_transport_parameters > 1u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (metadata->has_buffer_model != 0u &&
        metadata->buffer_model.type > JXSV_BUFFER_MODEL_TYPE_MAXIMUM)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (!sampling_is_supported(metadata->sampling_structure))
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (metadata->has_mastering_display != 0u)
    {
        status = validate_mastering_display(&metadata->mastering_display);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
    }
    if (parsing && frame_rate_is_unknown(metadata))
    {
        *frame_rate = 0u;
        return JXSV_STATUS_OK;
    }
    status = encode_frame_rate(metadata->frame_rate_numerator, metadata->frame_rate_denominator,
                               metadata->interlace_mode, frame_rate);
    return status;
}

static const profile_limit *find_profile(uint16_t ppih)
{
    size_t index;

    for (index = 0u; index < sizeof(profile_limits) / sizeof(profile_limits[0]); ++index)
    {
        if (profile_limits[index].ppih == ppih)
        {
            return &profile_limits[index];
        }
    }
    return NULL;
}

static const level_limit *find_level(uint8_t code)
{
    size_t index;

    for (index = 0u; index < sizeof(level_limits) / sizeof(level_limits[0]); ++index)
    {
        if (level_limits[index].code == code)
        {
            return &level_limits[index];
        }
    }
    return NULL;
}

static jxsv_status read_marker_segment(const uint8_t *codestream, size_t codestream_size,
                                       size_t offset, uint16_t *marker, uint16_t *length)
{
    if (offset > codestream_size || codestream_size - offset < 4u)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    *marker = read_u16(codestream + offset);
    if (codestream[offset] != UINT8_C(0xff) || codestream[offset + 1u] == 0u ||
        codestream[offset + 1u] == UINT8_C(0xff))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    *length = read_u16(codestream + offset + 2u);
    if (*length < 2u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if ((size_t)*length > codestream_size - offset - 2u)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    return JXSV_STATUS_OK;
}

/* The sampling factors each schar Sampling_Structure code (0 to 6, which sampling_is_supported
 * admits) gives the components. Code 0 also stands for a single component (4:0:0). Any other code
 * matches nothing. */
static int sampling_matches(const codestream_header *header, uint8_t sampling)
{
    static const struct
    {
        uint8_t count;
        uint8_t factors[4];
    } structures[7] = {
        {3u, {0x11u, 0x21u, 0x21u}},        {3u, {0x11u, 0x11u, 0x11u}},
        {3u, {0x11u, 0x11u, 0x11u}},        {3u, {0x11u, 0x22u, 0x22u}},
        {4u, {0x11u, 0x21u, 0x21u, 0x11u}}, {4u, {0x11u, 0x11u, 0x11u, 0x11u}},
        {4u, {0x11u, 0x11u, 0x11u, 0x11u}},
    };

    if (sampling == 0u && header->component_count == 1u)
    {
        return header->sampling_factors[0] == 0x11u;
    }
    return sampling < sizeof(structures) / sizeof(structures[0]) &&
           header->component_count == structures[sampling].count &&
           memcmp(header->sampling_factors, structures[sampling].factors,
                  structures[sampling].count) == 0;
}

/* Fills in the bit depth and sampling structure from the codestream, for a segment whose schar
 * does not signal them. A 4:4:4 codestream does not say whether it carries YCbCr or RGB; every
 * profile admits both or neither, so the YCbCr code stands for either. */
static jxsv_status codestream_sample_characteristics(const codestream_header *header,
                                                     jxsv_picture_segment_metadata *metadata)
{
    static const uint8_t structures[] = {JXSV_SAMPLING_422, 1u, JXSV_SAMPLING_420,
                                         JXSV_SAMPLING_4224, 5u};
    size_t index;

    for (index = 1u; index < header->component_count; ++index)
    {
        if (header->bit_depth[index] != header->bit_depth[0])
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
    }
    for (index = 0u; index < sizeof(structures); ++index)
    {
        if (sampling_matches(header, structures[index]))
        {
            metadata->sample_bit_depth = header->bit_depth[0];
            metadata->sampling_structure = structures[index];
            return JXSV_STATUS_OK;
        }
    }
    return JXSV_STATUS_INVALID_COMBINATION;
}

static jxsv_status validate_profile_and_resources(const codestream_header *header,
                                                  const jxsv_picture_segment_metadata *metadata,
                                                  size_t codestream_size)
{
    const profile_limit *profile = NULL;
    const level_limit *level = NULL;
    const uint8_t level_code = (uint8_t)(header->plev >> 8u);
    const uint8_t sublevel_code = (uint8_t)header->plev;
    uint8_t nominal_bpp = 0u;
    /* Each product below fits in 64 bits: Wf and Hf have 16 bits, and the limits 32. */
    uint64_t grid_points;
    size_t index;

    if (header->ppih != 0u)
    {
        profile = find_profile(header->ppih);
        if (profile == NULL)
        {
            return JXSV_STATUS_RESERVED_VALUE;
        }
        if (metadata->sample_bit_depth != 8u && metadata->sample_bit_depth != 10u &&
            !(profile->maximum_bit_depth == 12u && metadata->sample_bit_depth == 12u))
        {
            return JXSV_STATUS_UNSUPPORTED_PROFILE;
        }
        if ((profile->sampling_mask & (1u << metadata->sampling_structure)) == 0u)
        {
            return JXSV_STATUS_UNSUPPORTED_PROFILE;
        }
    }

    if (level_code != 0u)
    {
        level = find_level(level_code);
        if (level == NULL)
        {
            return JXSV_STATUS_RESERVED_VALUE;
        }
    }
    switch (sublevel_code)
    {
    case 0x00u:
        break;
    case 0x80u:
        if (profile == NULL)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        nominal_bpp = profile->full_bpp;
        break;
    case 0x10u:
        nominal_bpp = 12u;
        break;
    case 0x0cu:
        nominal_bpp = 9u;
        break;
    case 0x08u:
        nominal_bpp = 6u;
        break;
    case 0x06u:
        /* Sublev4bpp; see docs/capabilities.md. */
        nominal_bpp = 4u;
        break;
    case 0x04u:
        nominal_bpp = 3u;
        break;
    case 0x03u:
        /* Sublev2bpp (ISO/IEC 21122-2:2024); Nbpp=2 */
        nominal_bpp = 2u;
        break;
    default:
        return JXSV_STATUS_RESERVED_VALUE;
    }

    for (index = 0u; index < header->component_count; ++index)
    {
        if (header->bit_depth[index] != metadata->sample_bit_depth)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
    }
    if (!sampling_matches(header, metadata->sampling_structure))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }

    if (level == NULL)
    {
        return JXSV_STATUS_OK;
    }
    if (header->width > level->maximum_width || header->height > level->maximum_height)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    grid_points = (uint64_t)header->width * header->height;
    if (grid_points > level->maximum_grid_points)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    /* Rs,max counts sampling grid points per second: grid points x field rate <= Rs,max, with
     * the rate numerator / denominator. An interlaced picture segment is one field, and ISO/IEC
     * 21122-3 A.5.3.2 makes the field rate twice the frame rate. For integers, a x n > r exactly
     * when a > floor(r / n), which cannot overflow. An unknown frame rate, whose numerator is 0,
     * cannot be checked. */
    if (metadata->frame_rate_numerator != 0u &&
        grid_points > (uint64_t)level->maximum_sample_rate * metadata->frame_rate_denominator /
                          ((uint64_t)metadata->frame_rate_numerator *
                           (metadata->interlace_mode != 0u ? 2u : 1u)))
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }

    if (nominal_bpp == 0u)
    {
        return JXSV_STATUS_OK;
    }
    if (codestream_size > (uint64_t)level->maximum_grid_points * nominal_bpp / 8u ||
        (uint64_t)metadata->maximum_bitrate_mbps * UINT64_C(1000000) >
            (uint64_t)level->maximum_sample_rate * nominal_bpp)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    return JXSV_STATUS_OK;
}

/* ISO/IEC 21122-1:2022 A.4.3: the CAP payload, which payload mapping does not read. */
static jxsv_status check_capabilities(const uint8_t *payload, size_t payload_size,
                                      uint8_t *cap_first, uint8_t *cap_second)
{
    *cap_first = 0u;
    *cap_second = 0u;
    if (payload_size == 0u)
    {
        return JXSV_STATUS_OK;
    }
    if (payload[payload_size - 1u] == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    *cap_first = payload[0];
    if ((*cap_first & (JXSV_CAP_STAR_TETRIX | JXSV_CAP_LOSSLESS)) != 0u)
    {
        return JXSV_STATUS_UNSUPPORTED_PROFILE;
    }
    if ((*cap_first & JXSV_CAP_RESERVED_FIRST) != 0u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (payload_size > 1u)
    {
        *cap_second = payload[1];
        if ((*cap_second & (uint8_t)~JXSV_CAP_RAW_PER_PACKET) != 0u)
        {
            return JXSV_STATUS_RESERVED_VALUE;
        }
    }
    /* The last byte is not 0, so a longer payload sets a bit beyond cap[15], which this edition
     * does not define. */
    if (payload_size > 2u)
    {
        return JXSV_STATUS_UNSUPPORTED_PROFILE;
    }
    return JXSV_STATUS_OK;
}

/* ISO/IEC 21122-1:2022 A.4.4: the PIH fields that do not shape the slices. pih points at the
 * PIH marker. */
static jxsv_status check_picture_header(const uint8_t *pih, uint8_t cap_first, uint8_t cap_second)
{
    const uint8_t bw = pih[23];
    const uint8_t fq = (uint8_t)(pih[24] >> 4u);
    const uint8_t br = (uint8_t)(pih[24] & 15u);
    const uint8_t cpih = (uint8_t)(pih[25] & 15u);
    const uint8_t rl = (uint8_t)(((uint32_t)pih[27] >> 6u) & 1u);

    if (pih[21] != 4u || pih[22] != 8u || br != 4u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if ((pih[25] & 0xf0u) != 0u || (pih[27] & 0x2au) != 0u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (cpih == 3u)
    {
        return JXSV_STATUS_UNSUPPORTED_PROFILE;
    }
    if (cpih > 1u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (fq == 0u)
    {
        return JXSV_STATUS_UNSUPPORTED_PROFILE;
    }
    if (!((bw == 20u && fq == 8u && (cap_first & JXSV_CAP_NLT) == 0u) ||
          (bw == 18u && fq == 6u && (cap_first & JXSV_CAP_NLT) != 0u)))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if ((rl != 0u) != ((cap_second & JXSV_CAP_RAW_PER_PACKET) != 0u))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

/* ISO/IEC 21122-1:2022 A.4.5: a CDT entry beyond its horizontal sampling factor. */
static jxsv_status check_component(size_t component, uint8_t bit_depth, uint8_t sx, uint8_t sy,
                                   const jxsv_picture_segment_metadata *metadata)
{
    if (bit_depth < 8u || bit_depth > 16u || sy == 0u || sy > sx ||
        (component != 1u && component != 2u && sx != 1u))
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    /* sy is at most sx, which is at most 2 (Table A.15). */
    if (sy == 2u && !sample_characteristics_are_unknown(metadata) &&
        metadata->sampling_structure != JXSV_SAMPLING_420)
    {
        return JXSV_STATUS_UNSUPPORTED_PROFILE;
    }
    return JXSV_STATUS_OK;
}

typedef struct optional_markers
{
    int have_nlt;
    int have_cwd;
    int have_crg;
    uint8_t suppressed_components;
} optional_markers;

/* ISO/IEC 21122-1:2022 A.4.6 to A.4.10: the header marker segments that payload
 * mapping skips by their length. segment points at the marker. */
static jxsv_status check_optional_marker(uint16_t marker, uint16_t length, const uint8_t *segment,
                                         uint8_t component_count, optional_markers *seen)
{
    if (marker == JXSV_NLT)
    {
        if (seen->have_nlt || (length != 5u && length != 12u) ||
            !((segment[4] == 1u && length == 5u) || (segment[4] == 2u && length == 12u)))
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        seen->have_nlt = 1;
    }
    else if (marker == JXSV_CWD)
    {
        if (seen->have_cwd || length != 3u || component_count <= 3u || segment[4] == 0u ||
            segment[4] >= component_count)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        seen->have_cwd = 1;
        seen->suppressed_components = segment[4];
    }
    else if (marker == JXSV_CTS)
    {
        return length != 4u ? JXSV_STATUS_INVALID_COMBINATION : JXSV_STATUS_UNSUPPORTED_PROFILE;
    }
    else if (marker == JXSV_CRG)
    {
        if (seen->have_crg || length != (uint16_t)(2u + 4u * component_count))
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        seen->have_crg = 1;
    }
    else if (marker == JXSV_COM && length < 4u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

/* What the whole header implies once every marker segment is read: the capability bits
 * against the markers present, the WGT length, and the colour transform. */
static jxsv_status check_header_consistency(const codestream_header *header, uint8_t cap_first,
                                            uint8_t cpih, uint8_t nlx, uint8_t nly,
                                            uint16_t wgt_length, uint8_t vertically_subsampled,
                                            const optional_markers *seen)
{
    /* ISO/IEC 21122-1:2022 B.3 and B.4: NL = (Nc - Sd) * Nbeta + Sd bands, and WGT lists only
     * existing bands. A vertically subsampled component that takes part in the decomposition
     * lacks two wavelet filter types (B.3 NOTE 3). */
    const uint8_t suppressed = seen->suppressed_components;
    const uint16_t expected_wgt_length =
        (uint16_t)(2u + 2u * ((header->component_count - suppressed) * (1u + nlx + 2u * nly) +
                              suppressed - 2u * vertically_subsampled));
    size_t component;

    if (((cap_first & JXSV_CAP_NLT) != 0u) != (seen->have_nlt != 0) ||
        ((cap_first & JXSV_CAP_CWD) != 0u) != (seen->have_cwd != 0) ||
        ((cap_first & JXSV_CAP_VERTICAL_SUBSAMPLING) != 0u) != (vertically_subsampled != 0u))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    /* Table A.7 requires NL,y >= max log2(sy[i]). */
    if (vertically_subsampled != 0u && nly == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (wgt_length != expected_wgt_length)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    for (component = header->component_count - suppressed; component < header->component_count;
         ++component)
    {
        if (header->sampling_factors[component] != 0x11u)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
    }
    /* ISO/IEC 21122-1:2022 F.2: Cpih is 0 with fewer than three components, or when one of the
     * first three is subsampled. */
    if (cpih != 0u &&
        (header->component_count < 3u || header->sampling_factors[0] != 0x11u ||
         header->sampling_factors[1] != 0x11u || header->sampling_factors[2] != 0x11u))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

/* ISO/IEC 21122-3 A.5.3.3: jxpl repeats the codestream's Ppih and Plev, which a=fmtp is
 * compared with (RFC 9134 section 3.3). */
static int profile_matches_codestream(const jxsv_picture_segment_metadata *metadata,
                                      const jxsv_segment_info *info)
{
    return metadata->ppih == info->ppih && metadata->plev == info->plev;
}

/*
 * Reads the codestream header for payload mapping: SOC, CAP, and PIH in order, EOC at the end, the
 * PIH fields that shape the precincts and slices, CDT's horizontal sampling factors, WGT's band
 * count, and the first SLH. Other marker segments are skipped by their length.
 *
 * The callers compare the Ppih and Plev it reports with jxpl (profile_matches_codestream).
 *
 * With conformance set, as for jxsv_picture_segment_check only, it also checks what a decoder
 * relies on and payload mapping does not (RFC 9134 section 3.3): the rest of ISO/IEC 21122-1,
 * the profile, level, and sublevel limits of ISO/IEC 21122-2, and the codestream's agreement
 * with schar.
 */
static jxsv_status inspect_codestream(const uint8_t *codestream, size_t codestream_size,
                                      const jxsv_picture_segment_metadata *metadata,
                                      size_t prefix_size, int header_only, int conformance,
                                      jxsv_segment_info *info)
{
    codestream_header header = {0};
    jxsv_segment_info parsed = {0};
    jxsv_picture_segment_metadata effective;
    optional_markers seen = {0};
    size_t offset = 0u;
    uint16_t marker;
    uint16_t length;
    uint8_t cap_first = 0u;
    uint8_t cap_second = 0u;
    uint8_t cpih;
    uint8_t nlx;
    uint8_t nly;
    uint16_t column_width_code = 0u;
    uint16_t slice_height = 0u;
    uint16_t wgt_length = 0u;
    uint8_t vertically_subsampled = 0u;
    uint8_t maximum_sampling_x = 1u;
    int have_cdt = 0;
    int have_wgt = 0;
    jxsv_status status;

    if (codestream_size < 2u)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    if (read_u16(codestream) != JXSV_SOC)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (!header_only && read_u16(codestream + codestream_size - 2u) != JXSV_EOC)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    offset = 2u;

    status = read_marker_segment(codestream, codestream_size, offset, &marker, &length);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (marker != JXSV_CAP)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (conformance)
    {
        status = check_capabilities(codestream + offset + 4u, (size_t)length - 2u, &cap_first,
                                    &cap_second);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
    }
    offset += 2u + length;

    status = read_marker_segment(codestream, codestream_size, offset, &marker, &length);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (marker != JXSV_PIH || length != 26u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    header.lcod = read_u32(codestream + offset + 4u);
    header.ppih = read_u16(codestream + offset + 8u);
    header.plev = read_u16(codestream + offset + 10u);
    header.width = read_u16(codestream + offset + 12u);
    header.height = read_u16(codestream + offset + 14u);
    column_width_code = read_u16(codestream + offset + 16u);
    slice_height = read_u16(codestream + offset + 18u);
    header.component_count = codestream[offset + 20u];
    cpih = (uint8_t)(codestream[offset + 25u] & 15u);
    nlx = (uint8_t)(codestream[offset + 26u] >> 4u);
    nly = (uint8_t)(codestream[offset + 26u] & 15u);

    if (!header_only && header.lcod != 0u &&
        (codestream_size > UINT32_MAX || header.lcod != (uint32_t)codestream_size))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (header.width == 0u || header.height == 0u || slice_height == 0u ||
        header.component_count == 0u || header.component_count > 8u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (nlx == 0u || nlx > 8u || nly > nlx || nly > 6u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (conformance)
    {
        status = check_picture_header(codestream + offset, cap_first, cap_second);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
    }
    offset += 2u + length;

    for (;;)
    {
        if (header_only && offset == codestream_size)
        {
            break;
        }
        status = read_marker_segment(codestream, codestream_size, offset, &marker, &length);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (marker == JXSV_SLH)
        {
            if (header_only || length != 4u || offset + 2u + length > codestream_size - 2u)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            break;
        }
        if (marker == JXSV_SOC || marker == JXSV_EOC || marker == JXSV_CAP || marker == JXSV_PIH)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        if (marker == JXSV_SLI)
        {
            /* A TDC slice header where SLH belongs: slices libjxsv cannot find. */
            return JXSV_STATUS_UNSUPPORTED_PROFILE;
        }

        if (marker == JXSV_CDT)
        {
            size_t component;

            if (have_cdt || length != (uint16_t)(2u + 2u * header.component_count))
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            for (component = 0u; component < header.component_count; ++component)
            {
                const uint8_t bit_depth = codestream[offset + 4u + component * 2u];
                const uint8_t factors = codestream[offset + 5u + component * 2u];
                const uint8_t sx = (uint8_t)(factors >> 4u);
                const uint8_t sy = (uint8_t)(factors & 15u);

                /* sx sets the precinct width (A.4.4). */
                if (sx == 0u || sx > 2u)
                {
                    return JXSV_STATUS_FIELD_OUT_OF_RANGE;
                }
                if (conformance)
                {
                    status = check_component(component, bit_depth, sx, sy, metadata);
                    if (status != JXSV_STATUS_OK)
                    {
                        return status;
                    }
                }
                header.bit_depth[component] = bit_depth;
                header.sampling_factors[component] = factors;
                if (sx > maximum_sampling_x)
                {
                    maximum_sampling_x = sx;
                }
                if (sy > 1u)
                {
                    ++vertically_subsampled;
                }
            }
            have_cdt = 1;
        }
        else if (marker == JXSV_WGT)
        {
            /* One gain and priority pair per band; the band count sizes the precinct header. */
            if (have_wgt || length < 4u || (length & 1u) != 0u)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            have_wgt = 1;
            wgt_length = length;
        }
        else if (conformance)
        {
            status = check_optional_marker(marker, length, codestream + offset,
                                           header.component_count, &seen);
            if (status != JXSV_STATUS_OK)
            {
                return status;
            }
        }
        offset += 2u + length;
    }

    if (!have_cdt || !have_wgt)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (conformance)
    {
        status = check_header_consistency(&header, cap_first, cpih, nlx, nly, wgt_length,
                                          vertically_subsampled, &seen);
        if (status == JXSV_STATUS_OK && !header_only)
        {
            /* With schar's Valid_Flag clear, the codestream alone gives the bit depth and
             * sampling that the profile and the level depend on. The reported metadata keeps
             * them unknown. */
            effective = *metadata;
            if (sample_characteristics_are_unknown(metadata))
            {
                status = codestream_sample_characteristics(&header, &effective);
            }
            if (status == JXSV_STATUS_OK)
            {
                status = validate_profile_and_resources(&header, &effective, codestream_size);
            }
        }
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
    }

    {
        /* A precinct is 8 x Cw x max(sx[i]) x 2^NL,x samples wide (A.4.4). */
        const size_t column_width =
            column_width_code == 0u
                ? header.width
                : (size_t)8u * column_width_code * maximum_sampling_x * ((size_t)1u << nlx);
        const size_t precinct_rows =
            ((size_t)header.height + ((size_t)1u << nly) - 1u) / ((size_t)1u << nly);

        parsed.metadata = *metadata;
        parsed.ppih = header.ppih;
        parsed.plev = header.plev;
        parsed.width = header.width;
        parsed.height = header.height;
        parsed.slice_height = slice_height;
        parsed.precinct_rows = precinct_rows;
        parsed.precincts_per_row = ((size_t)header.width + column_width - 1u) / column_width;
        parsed.band_count = ((size_t)wgt_length - 2u) / 2u;
        parsed.prefix_size = prefix_size;
        parsed.header_size = prefix_size + offset;
        parsed.slice_count = (precinct_rows + slice_height - 1u) / slice_height;
        if (info != NULL)
        {
            *info = parsed;
        }
    }
    return JXSV_STATUS_OK;
}

static void write_box_header(uint8_t *output, uint32_t size, const char type[4])
{
    write_u32(output, size);
    memcpy(output + 4u, type, 4u);
}

static size_t prefix_size_for(const jxsv_picture_segment_metadata *metadata)
{
    return JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE +
           (metadata->has_buffer_model != 0u ? JXSV_BMDM_BOX_SIZE : 0u) +
           (metadata->has_mastering_display != 0u ? JXSV_DMON_BOX_SIZE : 0u) +
           (metadata->has_transport_parameters != 0u ? JXSV_JPTP_BOX_SIZE : 0u);
}

jxsv_status jxsv_picture_segment_size(const jxsv_picture_segment_metadata *metadata,
                                      size_t codestream_size, size_t *picture_segment_size)
{
    size_t prefix_size;

    if (metadata == NULL || picture_segment_size == NULL || codestream_size == 0u)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    prefix_size = prefix_size_for(metadata);
    if (codestream_size > SIZE_MAX - prefix_size)
    {
        return JXSV_STATUS_LIMIT_EXCEEDED;
    }
    *picture_segment_size = prefix_size + codestream_size;
    return JXSV_STATUS_OK;
}

static void write_buffer_model(uint8_t *output, const jxsv_buffer_model *model)
{
    write_box_header(output, JXSV_BMDM_BOX_SIZE, "bmdm");
    output[8] = model->type;
    output[9] = 0u; /* Rd */
    write_u16(output + 10u, model->horizontal_blanking_coefficient_groups);
    write_u16(output + 12u, model->vertical_blanking_coefficient_groups);
}

static void write_transport_parameters(uint8_t *output, const jxsv_transport_parameters *parameters)
{
    write_box_header(output, JXSV_JPTP_BOX_SIZE, "jptp");
    write_u16(output + 8u, parameters->slices_per_processing_unit);
    output[10] = parameters->parallel_processing_units;
    output[11] = 0u;             /* Tseq */
    write_u16(output + 12u, 0u); /* MTU */
}

static void write_mastering_display(uint8_t *output, const jxsv_mastering_display *display)
{
    write_box_header(output, JXSV_DMON_BOX_SIZE, "dmon");
    write_u16(output + 8u, display->green_x);
    write_u16(output + 10u, display->green_y);
    write_u16(output + 12u, display->blue_x);
    write_u16(output + 14u, display->blue_y);
    write_u16(output + 16u, display->red_x);
    write_u16(output + 18u, display->red_y);
    write_u16(output + 20u, display->white_point_x);
    write_u16(output + 22u, display->white_point_y);
    write_u32(output + 24u, display->minimum_luminance);
    write_u32(output + 28u, display->maximum_luminance);
    write_u16(output + 32u, display->maximum_content_light_level);
    write_u16(output + 34u, display->maximum_frame_average_light_level);
}

jxsv_status jxsv_picture_segment_build(const jxsv_picture_segment_metadata *metadata,
                                       const uint8_t *codestream, size_t codestream_size,
                                       uint8_t *output, size_t output_capacity, size_t *written)
{
    uint8_t prefix[JXSV_MAXIMUM_BUILT_PREFIX_SIZE] = {0};
    jxsv_segment_info info;
    size_t prefix_size;
    size_t child = JXSV_OPTIONAL_CHILDREN_OFFSET;
    size_t colr;
    size_t required;
    uint32_t frame_rate;
    jxsv_status status;

    if (metadata == NULL || codestream == NULL || output == NULL || written == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_picture_segment_size(metadata, codestream_size, &required);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    status = validate_metadata(metadata, &frame_rate, 0);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    prefix_size = prefix_size_for(metadata);
    status = inspect_codestream(codestream, codestream_size, metadata, prefix_size, 0, 0, &info);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (!profile_matches_codestream(metadata, &info))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (output_capacity < required)
    {
        return JXSV_STATUS_BUFFER_TOO_SMALL;
    }

    colr = prefix_size - JXSV_COLR_BOX_SIZE;
    write_box_header(prefix, (uint32_t)colr, "jpvs");
    write_box_header(prefix + 8u, JXSV_BOX_HEADER_SIZE + JXSV_JPVI_PAYLOAD_SIZE, "jpvi");
    write_u32(prefix + 16u, metadata->maximum_bitrate_mbps);
    write_u32(prefix + 20u, frame_rate);
    write_u16(prefix + 24u, (uint16_t)(0x8000u | ((metadata->sample_bit_depth - 1u) << 4u) |
                                       metadata->sampling_structure));
    prefix[26] = metadata->timecode_hours;
    prefix[27] = metadata->timecode_minutes;
    prefix[28] = metadata->timecode_seconds;
    prefix[29] = metadata->timecode_frames;
    write_box_header(prefix + 30u, JXSV_BOX_HEADER_SIZE + JXSV_JXPL_PAYLOAD_SIZE, "jxpl");
    write_u16(prefix + 38u, metadata->ppih);
    write_u16(prefix + 40u, metadata->plev);
    if (metadata->has_buffer_model != 0u)
    {
        write_buffer_model(prefix + child, &metadata->buffer_model);
        child += JXSV_BMDM_BOX_SIZE;
    }
    if (metadata->has_mastering_display != 0u)
    {
        write_mastering_display(prefix + child, &metadata->mastering_display);
        child += JXSV_DMON_BOX_SIZE;
    }
    if (metadata->has_transport_parameters != 0u)
    {
        write_transport_parameters(prefix + child, &metadata->transport_parameters);
    }
    write_box_header(prefix + colr, JXSV_COLR_BOX_SIZE, "colr");
    prefix[colr + 8u] = 5u;
    write_u16(prefix + colr + 11u, metadata->colour_primaries);
    write_u16(prefix + colr + 13u, metadata->transfer_characteristics);
    write_u16(prefix + colr + 15u, metadata->matrix_coefficients);
    prefix[colr + 17u] = (uint8_t)(metadata->full_range << 7u);

    memcpy(output, prefix, prefix_size);
    memcpy(output + prefix_size, codestream, codestream_size);
    *written = required;
    return JXSV_STATUS_OK;
}

typedef struct box_view
{
    const uint8_t *type;
    const uint8_t *payload;
    size_t payload_size;
    size_t size;
} box_view;

/* Reads the box at the start of input (ISO/IEC 21122-3:2019 A.3.2). A box sized to the end of
 * the file (LBox = 0) is refused: in a picture segment the codestream follows the boxes. */
static jxsv_status read_box(const uint8_t *input, size_t input_size, box_view *box)
{
    uint64_t size;
    size_t header_size = JXSV_BOX_HEADER_SIZE;

    if (input_size < JXSV_BOX_HEADER_SIZE)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    size = read_u32(input);
    if (size == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    if (size == 1u)
    {
        if (input_size < JXSV_EXTENDED_BOX_HEADER_SIZE)
        {
            return JXSV_STATUS_TRUNCATED_INPUT;
        }
        size = ((uint64_t)read_u32(input + 8u) << 32u) | read_u32(input + 12u);
        header_size = JXSV_EXTENDED_BOX_HEADER_SIZE;
        if (size < JXSV_EXTENDED_BOX_HEADER_SIZE)
        {
            return JXSV_STATUS_FIELD_OUT_OF_RANGE;
        }
    }
    else if (size < JXSV_BOX_HEADER_SIZE)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (size > (uint64_t)input_size)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    box->type = input + 4u;
    box->payload = input + header_size;
    box->payload_size = (size_t)size - header_size;
    box->size = (size_t)size;
    return JXSV_STATUS_OK;
}

static int box_type_is(const box_view *box, const char type[4])
{
    return memcmp(box->type, type, 4u) == 0;
}

static void read_mastering_display(const uint8_t *payload, jxsv_mastering_display *display)
{
    display->green_x = read_u16(payload);
    display->green_y = read_u16(payload + 2u);
    display->blue_x = read_u16(payload + 4u);
    display->blue_y = read_u16(payload + 6u);
    display->red_x = read_u16(payload + 8u);
    display->red_y = read_u16(payload + 10u);
    display->white_point_x = read_u16(payload + 12u);
    display->white_point_y = read_u16(payload + 14u);
    display->minimum_luminance = read_u32(payload + 16u);
    display->maximum_luminance = read_u32(payload + 20u);
    display->maximum_content_light_level = read_u16(payload + 24u);
    display->maximum_frame_average_light_level = read_u16(payload + 26u);
}

/* The ranks of the optional jpvs children in ISO/IEC 21122-3:2019 Figure A.7. A box of another
 * type has rank 0. */
static unsigned int optional_child_rank(const box_view *box)
{
    if (box_type_is(box, "bmdm"))
    {
        return 1u;
    }
    if (box_type_is(box, "dmon"))
    {
        return 2u;
    }
    /* Table A.2 gives jptp's type as 0x646d7370, which spells dmsp; A.3.2 makes the character
     * string normative and the hexadecimal value informative. */
    if (box_type_is(box, "jptp"))
    {
        return 3u;
    }
    return 0u;
}

/* Keeps the first value that fails. */
static void note_value(jxsv_status *values, jxsv_status status)
{
    if (*values == JXSV_STATUS_OK)
    {
        *values = status;
    }
}

/* A box of the wrong size fails; a reserved value is noted in values, and the box is left out
 * of the metadata. */
static jxsv_status read_optional_child(unsigned int rank, const box_view *box,
                                       jxsv_picture_segment_metadata *metadata, jxsv_status *values)
{
    const uint8_t *payload = box->payload;

    if (rank == 1u)
    {
        if (box->payload_size != JXSV_BMDM_PAYLOAD_SIZE)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        /* Tbmd is 0, 1, or 2, and Rd is 0; other values are reserved (Table A.12). */
        if (payload[0] > JXSV_BUFFER_MODEL_TYPE_MAXIMUM || payload[1] != 0u)
        {
            note_value(values, JXSV_STATUS_RESERVED_VALUE);
            return JXSV_STATUS_OK;
        }
        metadata->buffer_model.type = payload[0];
        metadata->buffer_model.horizontal_blanking_coefficient_groups = read_u16(payload + 2u);
        metadata->buffer_model.vertical_blanking_coefficient_groups = read_u16(payload + 4u);
        metadata->has_buffer_model = 1u;
        return JXSV_STATUS_OK;
    }
    if (rank == 2u)
    {
        if (box->payload_size != JXSV_DMON_PAYLOAD_SIZE)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        read_mastering_display(payload, &metadata->mastering_display);
        metadata->has_mastering_display = 1u;
        return JXSV_STATUS_OK;
    }
    if (box->payload_size != JXSV_JPTP_PAYLOAD_SIZE)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    /* Tseq and MTU are 0; other values are reserved (Tables A.14 and A.15). */
    if (payload[3] != 0u || read_u16(payload + 4u) != 0u)
    {
        note_value(values, JXSV_STATUS_RESERVED_VALUE);
        return JXSV_STATUS_OK;
    }
    metadata->transport_parameters.slices_per_processing_unit = read_u16(payload);
    metadata->transport_parameters.parallel_processing_units = payload[2];
    metadata->has_transport_parameters = 1u;
    return JXSV_STATUS_OK;
}

/* Reads the jpvs children: jpvi first and jxpl second (A.5.3.1), then bmdm, dmon, and jptp, each
 * at most once and in the order of Figure A.7. A box of another type may be defined by another
 * standard (A.5.3.1) and is skipped, as A.6 has readers skip boxes they do not understand. */
static jxsv_status read_video_support(const box_view *jpvs, const uint8_t **jpvi,
                                      const uint8_t **jxpl, jxsv_picture_segment_metadata *metadata,
                                      jxsv_status *values)
{
    box_view child;
    size_t offset = 0u;
    size_t index = 0u;
    unsigned int previous_rank = 0u;
    unsigned int rank;
    jxsv_status status;

    while (offset < jpvs->payload_size)
    {
        status = read_box(jpvs->payload + offset, jpvs->payload_size - offset, &child);
        if (status == JXSV_STATUS_TRUNCATED_INPUT)
        {
            return JXSV_STATUS_INVALID_COMBINATION; /* The child overruns jpvs. */
        }
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (index == 0u)
        {
            if (!box_type_is(&child, "jpvi") || child.payload_size != JXSV_JPVI_PAYLOAD_SIZE)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            *jpvi = child.payload;
        }
        else if (index == 1u)
        {
            if (!box_type_is(&child, "jxpl") || child.payload_size != JXSV_JXPL_PAYLOAD_SIZE)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            *jxpl = child.payload;
        }
        else if (box_type_is(&child, "jpvi") || box_type_is(&child, "jxpl"))
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        else
        {
            rank = optional_child_rank(&child);
            if (rank != 0u)
            {
                if (rank <= previous_rank)
                {
                    return JXSV_STATUS_INVALID_COMBINATION;
                }
                previous_rank = rank;
                status = read_optional_child(rank, &child, metadata, values);
                if (status != JXSV_STATUS_OK)
                {
                    return status;
                }
            }
        }
        offset += child.size;
        ++index;
    }
    return index < 2u ? JXSV_STATUS_INVALID_COMBINATION : JXSV_STATUS_OK;
}

/*
 * Reads the jpvs and colr boxes. A layout that fails (a box's size, type, or order, or a colr
 * method other than CICP) fails the call. A value that fails is noted in values, the first one
 * only, and the metadata holds the boxes as read: a frat or schar that cannot be decoded reads
 * as unknown (ISO/IEC 21122-3 A.5.3.2), and a bmdm, dmon, or jptp box whose values fail as
 * absent. frame_rate_failed, when not NULL, says whether frat was one that reads as unknown.
 */
static jxsv_status inspect_prefix(const uint8_t *input, size_t input_size,
                                  jxsv_picture_segment_metadata *metadata, size_t *prefix_size,
                                  jxsv_status *values, uint8_t *frame_rate_failed)
{
    jxsv_picture_segment_metadata parsed = {0};
    jxsv_status noted = JXSV_STATUS_OK;
    uint8_t frame_rate_unreadable = 0u;
    box_view jpvs;
    box_view colr;
    const uint8_t *jpvi = NULL;
    const uint8_t *jxpl = NULL;
    uint32_t source_frame_rate;
    uint32_t canonical_frame_rate;
    uint16_t sample_characteristics;
    uint8_t denominator_code;
    uint8_t interlace_code;
    jxsv_status status;

    status = read_box(input, input_size, &jpvs);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (!box_type_is(&jpvs, "jpvs"))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    status = read_video_support(&jpvs, &jpvi, &jxpl, &parsed, &noted);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    status = read_box(input + jpvs.size, input_size - jpvs.size, &colr);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (!box_type_is(&colr, "colr") || colr.payload_size == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    /* METH 5, CICP, is the only method defined (A.5.4.3, Table A.18); a box of another method
     * may be longer, so the method is read before the size. RFC 9134 section 3.4 puts exactly
     * one colr box in a picture segment, so a later box with METH 5 cannot stand in for it. */
    if (colr.payload[0] != 5u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (colr.payload_size != JXSV_COLR_PAYLOAD_SIZE)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }

    /* Framerate_Reserved and Sample_Reserved "should be 0", CICP_RESERVED is reserved for
     * future use, and readers "shall ignore" PREC and APPROX (ISO/IEC 21122-3 A.5.3.2 and
     * A.5.4.3). The parser therefore ignores all of them; the builder writes zero. */
    parsed.maximum_bitrate_mbps = read_u32(jpvi);
    source_frame_rate = read_u32(jpvi + 4u) & ~UINT32_C(0x00ff0000);
    interlace_code = (uint8_t)(source_frame_rate >> 30u);
    denominator_code = (uint8_t)((source_frame_rate >> 24u) & 0x3fu);
    /* frat = 0 says the frame rate is unknown (A.5.3.2); it is reported as 0/0, progressive. */
    if (interlace_code == 3u ||
        (source_frame_rate != 0u && denominator_code != 1u && denominator_code != 2u))
    {
        note_value(&noted, JXSV_STATUS_RESERVED_VALUE);
        frame_rate_unreadable = 1u;
    }
    else if (source_frame_rate != 0u)
    {
        parsed.frame_rate_numerator = source_frame_rate & UINT32_C(0xffff);
        parsed.frame_rate_denominator = 1u;
        if (denominator_code == 2u)
        {
            parsed.frame_rate_numerator *= 1000u;
            parsed.frame_rate_denominator = 1001u;
        }
        parsed.interlace_mode = interlace_code;
        /* One rate has one encoding: 1001/1.001 is written as 1000/1. */
        status = encode_frame_rate(parsed.frame_rate_numerator, parsed.frame_rate_denominator,
                                   parsed.interlace_mode, &canonical_frame_rate);
        if (status == JXSV_STATUS_OK && canonical_frame_rate != source_frame_rate)
        {
            status = JXSV_STATUS_INVALID_COMBINATION;
        }
        if (status != JXSV_STATUS_OK)
        {
            note_value(&noted, status);
            frame_rate_unreadable = 1u;
            parsed.frame_rate_numerator = 0u;
            parsed.frame_rate_denominator = 0u;
            parsed.interlace_mode = 0u;
        }
    }
    /* With Valid_Flag clear, the other schar subfields "shall be 0" (A.5.3.2), and the sample
     * characteristics are reported as unknown, with a bit depth of 0. */
    sample_characteristics = read_u16(jpvi + 8u);
    if ((sample_characteristics & 0x8000u) == 0u)
    {
        if ((sample_characteristics & 0x00ffu) != 0u)
        {
            note_value(&noted, JXSV_STATUS_INVALID_COMBINATION);
        }
    }
    else if (!sampling_is_supported((uint8_t)(sample_characteristics & 15u)))
    {
        note_value(&noted, JXSV_STATUS_RESERVED_VALUE);
    }
    else
    {
        parsed.sample_bit_depth = (uint8_t)((((uint32_t)sample_characteristics >> 4u) & 15u) + 1u);
        parsed.sampling_structure = (uint8_t)(sample_characteristics & 15u);
    }
    parsed.timecode_hours = jpvi[10];
    parsed.timecode_minutes = jpvi[11];
    parsed.timecode_seconds = jpvi[12];
    parsed.timecode_frames = jpvi[13];
    parsed.ppih = read_u16(jxpl);
    parsed.plev = read_u16(jxpl + 2u);
    parsed.colour_primaries = read_u16(colr.payload + 3u);
    parsed.transfer_characteristics = read_u16(colr.payload + 5u);
    parsed.matrix_coefficients = read_u16(colr.payload + 7u);
    parsed.full_range = (uint8_t)(colr.payload[9] >> 7u);
    if (parsed.has_mastering_display != 0u)
    {
        status = validate_mastering_display(&parsed.mastering_display);
        if (status != JXSV_STATUS_OK)
        {
            note_value(&noted, status);
            parsed.has_mastering_display = 0u;
            memset(&parsed.mastering_display, 0, sizeof(parsed.mastering_display));
        }
    }
    /* The remaining checks: brat and tcod. */
    status = validate_metadata(&parsed, &canonical_frame_rate, 1);
    if (status != JXSV_STATUS_OK)
    {
        note_value(&noted, status);
    }

    *metadata = parsed;
    *prefix_size = jpvs.size + colr.size;
    *values = noted;
    if (frame_rate_failed != NULL)
    {
        *frame_rate_failed = frame_rate_unreadable;
    }
    return JXSV_STATUS_OK;
}

/* inspect_prefix, failing on a value as well. */
static jxsv_status read_prefix(const uint8_t *input, size_t input_size, size_t *prefix_size)
{
    jxsv_picture_segment_metadata metadata;
    size_t size;
    jxsv_status values;
    const jxsv_status status = inspect_prefix(input, input_size, &metadata, &size, &values, NULL);

    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (values != JXSV_STATUS_OK)
    {
        return values;
    }
    *prefix_size = size;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_inspect_layers(const uint8_t *input, size_t input_size,
                                                jxsv_segment_info *info,
                                                jxsv_codestream_view *codestream,
                                                jxsv_status *box_status,
                                                jxsv_status *codestream_status)
{
    jxsv_picture_segment_metadata metadata;
    jxsv_segment_info inspected = {0};
    jxsv_codestream_view view;
    size_t prefix_size;
    jxsv_status values;
    uint8_t frame_rate_failed;
    jxsv_status status;

    if (input == NULL || info == NULL || codestream == NULL || box_status == NULL ||
        codestream_status == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status =
        inspect_prefix(input, input_size, &metadata, &prefix_size, &values, &frame_rate_failed);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }

    view.data = input + prefix_size;
    view.size = input_size - prefix_size;
    status = view.size == 0u ? JXSV_STATUS_TRUNCATED_INPUT
                             : inspect_codestream(view.data, view.size, &metadata, prefix_size, 0,
                                                  0, &inspected);
    if (status != JXSV_STATUS_OK)
    {
        memset(&inspected, 0, sizeof(inspected));
        inspected.metadata = metadata;
        inspected.prefix_size = prefix_size;
    }
    else if (values == JXSV_STATUS_OK && !profile_matches_codestream(&metadata, &inspected))
    {
        values = JXSV_STATUS_INVALID_COMBINATION;
    }
    inspected.frame_rate_failed = frame_rate_failed;
    *info = inspected;
    *codestream = view;
    *box_status = values;
    *codestream_status = status;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_inspect(const uint8_t *input, size_t input_size,
                                         jxsv_segment_info *info, jxsv_codestream_view *codestream)
{
    jxsv_segment_info inspected;
    jxsv_codestream_view view;
    jxsv_status box_status;
    jxsv_status codestream_status;
    jxsv_status status;

    status = jxsv_picture_segment_inspect_layers(input, input_size, &inspected, &view, &box_status,
                                                 &codestream_status);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (box_status != JXSV_STATUS_OK)
    {
        return box_status;
    }
    if (codestream_status != JXSV_STATUS_OK)
    {
        return codestream_status;
    }
    *info = inspected;
    *codestream = view;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_slice_header_unit_slice_count(const uint8_t *header_unit, size_t header_unit_size,
                                               size_t *slice_count)
{
    jxsv_picture_segment_metadata metadata;
    jxsv_segment_info info;
    size_t prefix_size;
    jxsv_status values;
    jxsv_status status;

    /* A value that fails in the boxes does not change the slice count. */
    status = inspect_prefix(header_unit, header_unit_size, &metadata, &prefix_size, &values, NULL);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    status = inspect_codestream(header_unit + prefix_size, header_unit_size - prefix_size,
                                &metadata, prefix_size, 1, 0, &info);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    *slice_count = info.slice_count;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_parse(const uint8_t *input, size_t input_size,
                                       jxsv_picture_segment_metadata *metadata,
                                       jxsv_codestream_view *codestream)
{
    jxsv_segment_info info;
    jxsv_codestream_view view;
    jxsv_status status;

    if (metadata == NULL || codestream == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_picture_segment_inspect(input, input_size, &info, &view);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    *metadata = info.metadata;
    *codestream = view;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_prefix_size(const uint8_t *input, size_t input_size,
                                             size_t *prefix_size)
{
    if (input == NULL || prefix_size == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    return read_prefix(input, input_size, prefix_size);
}

/* Everything the parser checks, then the conformance checks: a segment the parser refuses fails
 * here with the same status. */
jxsv_status jxsv_picture_segment_check(const uint8_t *input, size_t input_size)
{
    jxsv_segment_info info;
    jxsv_codestream_view codestream;
    const jxsv_status status = jxsv_picture_segment_inspect(input, input_size, &info, &codestream);

    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    return inspect_codestream(codestream.data, codestream.size, &info.metadata, info.prefix_size, 0,
                              1, NULL);
}
