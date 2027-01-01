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
/* SLH, Lslh, and Yslh. */
#define JXSV_SLICE_HEADER_SIZE 6u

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

/* frat without its Interlace_Mode. */
static jxsv_status encode_frame_rate(uint32_t numerator, uint32_t denominator, uint32_t *encoded)
{
    uint64_t rate;

    if (numerator == 0u || denominator == 0u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (numerator % denominator == 0u)
    {
        rate = numerator / denominator;
        *encoded = UINT32_C(0x01000000);
    }
    else
    {
        rate = (uint64_t)numerator * 1001u;
        if (rate % ((uint64_t)denominator * 1000u) != 0u)
        {
            return JXSV_STATUS_INVALID_COMBINATION;
        }
        rate /= (uint64_t)denominator * 1000u;
        *encoded = UINT32_C(0x02000000);
    }
    if (rate > UINT16_MAX)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    *encoded |= (uint32_t)rate;
    return JXSV_STATUS_OK;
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

/* ISO/IEC 21122-3:2019 A.5.3.2 gives tcod the ranges 0-23, 0-59, 0-59, and 1-60. VSF TR-08:2026
 * 8.1.2.5 lets a sender write all zeros and says a receiver need not use tcod, so the builder
 * also writes all zeros, and the parser accepts frame count 0 with any time. */
static int timecode_is_in_range(const jxsv_picture_segment_metadata *metadata)
{
    return metadata->timecode_hours <= 23u && metadata->timecode_minutes <= 59u &&
           metadata->timecode_seconds <= 59u && metadata->timecode_frames <= 60u;
}

/* What the builder writes. The parser checks each value where it reads it. */
static jxsv_status validate_metadata(const jxsv_picture_segment_metadata *metadata,
                                     uint32_t *frame_rate)
{
    if (metadata->maximum_bitrate_mbps == 0u || metadata->sample_bit_depth == 0u ||
        metadata->sample_bit_depth > 16u || metadata->interlaced > 1u ||
        metadata->full_range > 1u || metadata->has_buffer_model > 1u ||
        metadata->has_mastering_display > 1u || metadata->has_transport_parameters > 1u ||
        !timecode_is_in_range(metadata) ||
        (metadata->timecode_frames == 0u &&
         (metadata->timecode_hours != 0u || metadata->timecode_minutes != 0u ||
          metadata->timecode_seconds != 0u)) ||
        (metadata->has_buffer_model != 0u &&
         metadata->buffer_model.type > JXSV_BUFFER_MODEL_TYPE_MAXIMUM))
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if ((unsigned int)metadata->sampling_structure > JXSV_SAMPLING_RGB_AUX_4444)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (metadata->has_mastering_display != 0u)
    {
        const jxsv_status status = validate_mastering_display(&metadata->mastering_display);

        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
    }
    return encode_frame_rate(metadata->frame_rate_numerator, metadata->frame_rate_denominator,
                             frame_rate);
}

static jxsv_status read_marker_segment(jxsv_span codestream, size_t offset, uint16_t *marker,
                                       uint16_t *length)
{
    const size_t remaining = codestream.size - offset;

    if (remaining < 4u)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    *marker = jxsv_read_u16(codestream.data + offset);
    if (*marker <= UINT16_C(0xff00) || *marker == UINT16_C(0xffff))
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    *length = jxsv_read_u16(codestream.data + offset + 2u);
    if (*length < 2u)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    return *length > remaining - 2u ? JXSV_STATUS_TRUNCATED_INPUT : JXSV_STATUS_OK;
}

/*
 * Reads the codestream header for payload mapping: SOC, CAP, and PIH in order, the PIH fields that
 * shape the precincts and slices, CDT, WGT's band count, and the first SLH. Other marker segments
 * are skipped by their length. The input may end anywhere after SLH, or right before it: a slice
 * mode header unit does. info->header_size is then the input's size. lcod is PIH's.
 */
static jxsv_status read_codestream_header(jxsv_span codestream, jxsv_segment_info *info,
                                          uint32_t *lcod)
{
    jxsv_segment_info parsed = {0};
    jxsv_codestream_header *const header = &parsed.header;
    const uint8_t *pih;
    size_t offset = 2u;
    uint16_t marker;
    uint16_t length;
    uint16_t column_width_code;
    size_t column_width;
    uint8_t nlx;
    uint8_t nly;
    uint8_t maximum_sampling_x = 1u;
    jxsv_status status;

    if (codestream.size < 2u)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }
    if (jxsv_read_u16(codestream.data) != JXSV_SOC)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    status = read_marker_segment(codestream, offset, &marker, &length);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (marker != JXSV_CAP)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    offset += 2u + length;
    status = read_marker_segment(codestream, offset, &marker, &length);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (marker != JXSV_PIH || length != 26u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    pih = codestream.data + offset + 4u;
    *lcod = read_u32(pih);
    header->ppih = jxsv_read_u16(pih + 4u);
    header->plev = jxsv_read_u16(pih + 6u);
    header->width = jxsv_read_u16(pih + 8u);
    header->height = jxsv_read_u16(pih + 10u);
    column_width_code = jxsv_read_u16(pih + 12u);
    parsed.slice_height = jxsv_read_u16(pih + 14u);
    header->component_count = pih[16];
    nlx = (uint8_t)(pih[22] >> 4u);
    nly = (uint8_t)(pih[22] & 15u);
    if (header->width == 0u || header->height == 0u || parsed.slice_height == 0u ||
        header->component_count == 0u || header->component_count > JXSV_MAXIMUM_COMPONENTS)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (nlx == 0u || nlx > 8u || nly > nlx || nly > 6u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    offset += 2u + length;

    while (offset != codestream.size)
    {
        status = read_marker_segment(codestream, offset, &marker, &length);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (marker == JXSV_SLH)
        {
            if (length != 4u)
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
            const uint8_t *component = codestream.data + offset + 4u;
            size_t index;

            if (header->bit_depth[0] != 0u || length != 2u + 2u * header->component_count)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            for (index = 0u; index < header->component_count; ++index)
            {
                header->bit_depth[index] = component[2u * index];
                header->sampling_x[index] = (uint8_t)(component[2u * index + 1u] >> 4u);
                header->sampling_y[index] = (uint8_t)(component[2u * index + 1u] & 15u);
                /* sx sets the precinct width (A.4.4). Callers divide by both factors. */
                if (header->bit_depth[index] == 0u || header->sampling_x[index] == 0u ||
                    header->sampling_x[index] > 2u || header->sampling_y[index] == 0u)
                {
                    return JXSV_STATUS_FIELD_OUT_OF_RANGE;
                }
                if (header->sampling_x[index] > maximum_sampling_x)
                {
                    maximum_sampling_x = header->sampling_x[index];
                }
            }
        }
        else if (marker == JXSV_WGT)
        {
            /* One gain and priority pair per band; the band count sizes the precinct header. */
            if (parsed.band_count != 0u || length < 4u || (length & 1u) != 0u)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            parsed.band_count = ((size_t)length - 2u) / 2u;
        }
        offset += 2u + length;
    }
    if (header->bit_depth[0] == 0u || parsed.band_count == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    /* A precinct is 8 x Cw x max(sx[i]) x 2^NL,x samples wide, or the whole picture, and 2^NL,y
     * lines high (A.4.4). */
    column_width = column_width_code == 0u
                       ? header->width
                       : ((size_t)8u * column_width_code * maximum_sampling_x) << nlx;
    parsed.precinct_rows = (((size_t)header->height - 1u) >> nly) + 1u;
    parsed.precincts_per_row = ((size_t)header->width - 1u) / column_width + 1u;
    header->slice_count = (uint32_t)((parsed.precinct_rows - 1u) / parsed.slice_height + 1u);
    parsed.header_size = offset;
    *info = parsed;
    return JXSV_STATUS_OK;
}

/* Reads the header of a whole codestream, which Lcod, when given, measures and EOC ends. */
static jxsv_status inspect_codestream(jxsv_span codestream, jxsv_segment_info *info)
{
    uint32_t lcod;
    jxsv_status status = read_codestream_header(codestream, info, &lcod);

    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if ((lcod != 0u && lcod != codestream.size) ||
        codestream.size - info->header_size < JXSV_SLICE_HEADER_SIZE + 2u ||
        jxsv_read_u16(codestream.data + codestream.size - 2u) != JXSV_EOC)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_codestream_header_parse(const uint8_t *input, size_t input_size,
                                         jxsv_codestream_header *header)
{
    jxsv_segment_info info;
    uint32_t lcod;
    jxsv_status status;

    if (input == NULL || header == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = read_codestream_header((jxsv_span){input, input_size}, &info, &lcod);
    if (status == JXSV_STATUS_OK)
    {
        *header = info.header;
    }
    return status;
}

/* Whether the codestream's components are the ones schar will name. */
static int sample_characteristics_match(const jxsv_picture_segment_metadata *metadata,
                                        const jxsv_codestream_header *header)
{
    /* Components, then the sx and sy of the second and the third. The others have 1 and 1. */
    static const uint8_t structures[][3] = {
        [JXSV_SAMPLING_YCBCR_422] = {3u, 2u, 1u},
        [JXSV_SAMPLING_YCBCR_444] = {3u, 1u, 1u},
        [JXSV_SAMPLING_RGB_444] = {3u, 1u, 1u},
        [JXSV_SAMPLING_YCBCR_420] = {3u, 2u, 2u},
        [JXSV_SAMPLING_YCBCR_AUX_4224] = {4u, 2u, 1u},
        [JXSV_SAMPLING_YCBCR_AUX_4444] = {4u, 1u, 1u},
        [JXSV_SAMPLING_RGB_AUX_4444] = {4u, 1u, 1u},
    };
    const uint8_t *const expected = structures[metadata->sampling_structure];
    size_t index;

    if (header->component_count != expected[0] &&
        (header->component_count != 1u || metadata->sampling_structure != JXSV_SAMPLING_YCBCR_422))
    {
        return 0;
    }
    for (index = 0u; index < header->component_count; ++index)
    {
        const int chroma = index == 1u || index == 2u;

        if (header->bit_depth[index] != metadata->sample_bit_depth ||
            header->sampling_x[index] != (chroma ? expected[1] : 1u) ||
            header->sampling_y[index] != (chroma ? expected[2] : 1u))
        {
            return 0;
        }
    }
    return 1;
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
    status = validate_metadata(metadata, &frame_rate);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    prefix_size = prefix_size_for(metadata);
    status = inspect_codestream((jxsv_span){codestream, codestream_size}, &info);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (!sample_characteristics_match(metadata, &info.header))
    {
        return JXSV_STATUS_METADATA_MISMATCH;
    }
    if (output_capacity < required)
    {
        return JXSV_STATUS_BUFFER_TOO_SMALL;
    }

    colr = prefix_size - JXSV_COLR_BOX_SIZE;
    write_box_header(prefix, (uint32_t)colr, "jpvs");
    write_box_header(prefix + 8u, JXSV_BOX_HEADER_SIZE + JXSV_JPVI_PAYLOAD_SIZE, "jpvi");
    write_u32(prefix + 16u, metadata->maximum_bitrate_mbps);
    write_u32(prefix + 20u, ((uint32_t)metadata->interlaced << 30u) | frame_rate);
    write_u16(prefix + 24u, (uint16_t)(0x8000u | ((metadata->sample_bit_depth - 1u) << 4u) |
                                       (uint32_t)metadata->sampling_structure));
    prefix[26] = metadata->timecode_hours;
    prefix[27] = metadata->timecode_minutes;
    prefix[28] = metadata->timecode_seconds;
    prefix[29] = metadata->timecode_frames;
    write_box_header(prefix + 30u, JXSV_BOX_HEADER_SIZE + JXSV_JXPL_PAYLOAD_SIZE, "jxpl");
    write_u16(prefix + 38u, info.header.ppih);
    write_u16(prefix + 40u, info.header.plev);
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

    /* First the codestream, which may lie in the output, where the boxes would overwrite it. */
    memmove(output + prefix_size, codestream, codestream_size);
    memcpy(output, prefix, prefix_size);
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
    display->green_x = jxsv_read_u16(payload);
    display->green_y = jxsv_read_u16(payload + 2u);
    display->blue_x = jxsv_read_u16(payload + 4u);
    display->blue_y = jxsv_read_u16(payload + 6u);
    display->red_x = jxsv_read_u16(payload + 8u);
    display->red_y = jxsv_read_u16(payload + 10u);
    display->white_point_x = jxsv_read_u16(payload + 12u);
    display->white_point_y = jxsv_read_u16(payload + 14u);
    display->minimum_luminance = read_u32(payload + 16u);
    display->maximum_luminance = read_u32(payload + 20u);
    display->maximum_content_light_level = jxsv_read_u16(payload + 24u);
    display->maximum_frame_average_light_level = jxsv_read_u16(payload + 26u);
}

/* Tells the optional jpvs children apart. A box of another type gives 0. */
static unsigned int optional_child_bit(const box_view *box)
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
        return 4u;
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
static jxsv_status read_optional_child(unsigned int bit, const box_view *box,
                                       jxsv_picture_segment_metadata *metadata, jxsv_status *values)
{
    const uint8_t *payload = box->payload;

    if (bit == 1u)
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
        metadata->buffer_model.horizontal_blanking_coefficient_groups = jxsv_read_u16(payload + 2u);
        metadata->buffer_model.vertical_blanking_coefficient_groups = jxsv_read_u16(payload + 4u);
        metadata->has_buffer_model = 1u;
        return JXSV_STATUS_OK;
    }
    if (bit == 2u)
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
    if (payload[3] != 0u || jxsv_read_u16(payload + 4u) != 0u)
    {
        note_value(values, JXSV_STATUS_RESERVED_VALUE);
        return JXSV_STATUS_OK;
    }
    metadata->transport_parameters.slices_per_processing_unit = jxsv_read_u16(payload);
    metadata->transport_parameters.parallel_processing_units = payload[2];
    metadata->has_transport_parameters = 1u;
    return JXSV_STATUS_OK;
}

/* Reads the jpvs children: jpvi first and jxpl second (A.5.3.1), then bmdm, dmon, and jptp,
 * each at most once. A.5.3.1 fixes the position of the first two only. A box of another type may be
 * defined by another standard (A.5.3.1) and is skipped, as A.6 has readers skip boxes they do not
 * understand. */
static jxsv_status read_video_support(const box_view *jpvs, const uint8_t **jpvi,
                                      const uint8_t **jxpl, jxsv_picture_segment_metadata *metadata,
                                      jxsv_status *values)
{
    box_view child;
    size_t offset = 0u;
    size_t index = 0u;
    unsigned int seen = 0u;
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
            const unsigned int bit = optional_child_bit(&child);

            if ((seen & bit) != 0u)
            {
                return JXSV_STATUS_INVALID_COMBINATION;
            }
            seen |= bit;
            status =
                bit != 0u ? read_optional_child(bit, &child, metadata, values) : JXSV_STATUS_OK;
            if (status != JXSV_STATUS_OK)
            {
                return status;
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
 * absent. frame_rate_failed says whether frat was one that reads as unknown.
 */
static jxsv_status inspect_prefix(jxsv_span input, jxsv_picture_segment_metadata *metadata,
                                  size_t *prefix_size, jxsv_status *values,
                                  uint8_t *frame_rate_failed)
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

    status = read_box(input.data, input.size, &jpvs);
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
    status = read_box(input.data + jpvs.size, input.size - jpvs.size, &colr);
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
        parsed.interlaced = (uint8_t)(interlace_code != 0u);
        /* One rate has one encoding: 1001/1.001 is written as 1000/1. */
        status = encode_frame_rate(parsed.frame_rate_numerator, parsed.frame_rate_denominator,
                                   &canonical_frame_rate);
        if (status == JXSV_STATUS_OK &&
            canonical_frame_rate != (source_frame_rate & UINT32_C(0x3fffffff)))
        {
            status = JXSV_STATUS_INVALID_COMBINATION;
        }
        if (status != JXSV_STATUS_OK)
        {
            note_value(&noted, status);
            frame_rate_unreadable = 1u;
            parsed.frame_rate_numerator = 0u;
            parsed.frame_rate_denominator = 0u;
            parsed.interlaced = 0u;
        }
    }
    /* With Valid_Flag clear, the other schar subfields "shall be 0" (A.5.3.2), and the sample
     * characteristics are reported as unknown, with a bit depth of 0. */
    sample_characteristics = jxsv_read_u16(jpvi + 8u);
    if ((sample_characteristics & 0x8000u) == 0u)
    {
        if ((sample_characteristics & 0x00ffu) != 0u)
        {
            note_value(&noted, JXSV_STATUS_INVALID_COMBINATION);
        }
    }
    else if ((sample_characteristics & 15u) > JXSV_SAMPLING_RGB_AUX_4444)
    {
        note_value(&noted, JXSV_STATUS_RESERVED_VALUE);
    }
    else
    {
        parsed.sample_bit_depth = (uint8_t)((((uint32_t)sample_characteristics >> 4u) & 15u) + 1u);
        parsed.sampling_structure = (jxsv_sampling_structure)(sample_characteristics & 15u);
    }
    parsed.timecode_hours = jpvi[10];
    parsed.timecode_minutes = jpvi[11];
    parsed.timecode_seconds = jpvi[12];
    parsed.timecode_frames = jpvi[13];
    parsed.ppih = jxsv_read_u16(jxpl);
    parsed.plev = jxsv_read_u16(jxpl + 2u);
    parsed.colour_primaries = jxsv_read_u16(colr.payload + 3u);
    parsed.transfer_characteristics = jxsv_read_u16(colr.payload + 5u);
    parsed.matrix_coefficients = jxsv_read_u16(colr.payload + 7u);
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
    if (parsed.maximum_bitrate_mbps == 0u || !timecode_is_in_range(&parsed))
    {
        note_value(&noted, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    }

    *metadata = parsed;
    *prefix_size = jpvs.size + colr.size;
    *values = noted;
    *frame_rate_failed = frame_rate_unreadable;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_inspect_layers(jxsv_span segment, jxsv_segment_info *info,
                                                jxsv_span *codestream, jxsv_status *box_status,
                                                jxsv_status *codestream_status)
{
    jxsv_picture_segment_metadata metadata;
    jxsv_segment_info inspected = {0};
    jxsv_span view;
    size_t prefix_size;
    jxsv_status values;
    uint8_t frame_rate_failed;
    jxsv_status status;

    status = inspect_prefix(segment, &metadata, &prefix_size, &values, &frame_rate_failed);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    view.data = segment.data + prefix_size;
    view.size = segment.size - prefix_size;
    status = inspect_codestream(view, &inspected);
    if (status != JXSV_STATUS_OK)
    {
        memset(&inspected, 0, sizeof(inspected));
    }
    /* ISO/IEC 21122-3 A.5.3.3: jxpl repeats the codestream's Ppih and Plev, which a=fmtp is
     * compared with (RFC 9134 section 3.3). */
    else if (metadata.ppih != inspected.header.ppih || metadata.plev != inspected.header.plev)
    {
        note_value(&values, JXSV_STATUS_METADATA_MISMATCH);
    }
    inspected.metadata = metadata;
    inspected.prefix_size = prefix_size;
    inspected.header_size += prefix_size;
    inspected.frame_rate_failed = frame_rate_failed;
    *info = inspected;
    *codestream = view;
    *box_status = values;
    *codestream_status = status;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_inspect(jxsv_span segment, jxsv_segment_info *info,
                                         jxsv_span *codestream)
{
    jxsv_status box_status;
    jxsv_status codestream_status;
    const jxsv_status status = jxsv_picture_segment_inspect_layers(segment, info, codestream,
                                                                   &box_status, &codestream_status);

    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    return box_status != JXSV_STATUS_OK ? box_status : codestream_status;
}

jxsv_status jxsv_slice_header_unit_slice_count(jxsv_span header_unit, uint32_t *slice_count)
{
    jxsv_picture_segment_metadata metadata;
    jxsv_segment_info info;
    jxsv_span codestream;
    size_t prefix_size;
    uint32_t lcod;
    jxsv_status values;
    uint8_t frame_rate_failed;
    jxsv_status status;

    /* A value that fails in the boxes does not change the slice count. */
    status = inspect_prefix(header_unit, &metadata, &prefix_size, &values, &frame_rate_failed);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    codestream.data = header_unit.data + prefix_size;
    codestream.size = header_unit.size - prefix_size;
    status = read_codestream_header(codestream, &info, &lcod);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (info.header_size != codestream.size)
    {
        return JXSV_STATUS_INVALID_COMBINATION; /* The header unit runs into a slice. */
    }
    *slice_count = info.header.slice_count;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_picture_segment_parse(const uint8_t *input, size_t input_size,
                                       jxsv_picture_segment_metadata *metadata,
                                       jxsv_span *codestream)
{
    jxsv_segment_info info;
    jxsv_span view;
    jxsv_status status;

    if (input == NULL || metadata == NULL || codestream == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = jxsv_picture_segment_inspect((jxsv_span){input, input_size}, &info, &view);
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
    jxsv_picture_segment_metadata metadata;
    size_t size;
    jxsv_status values;
    uint8_t frame_rate_failed;
    jxsv_status status;

    if (input == NULL || prefix_size == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = inspect_prefix((jxsv_span){input, input_size}, &metadata, &size, &values,
                            &frame_rate_failed);
    if (status == JXSV_STATUS_OK)
    {
        status = values;
    }
    if (status == JXSV_STATUS_OK)
    {
        *prefix_size = size;
    }
    return status;
}
