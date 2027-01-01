// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

#include <string.h>

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

typedef struct named_value
{
    const char *name;
    uint16_t value;
} named_value;

/* The profile, level, and sublevel names of ISO/IEC 21122-2, and TDC444.12 from VSF TR-08:2026
 * Table 1. */
static const named_value profiles[] = {
    {"Unrestricted", 0x0000u},        {"Light422.10", 0x1500u}, {"Light444.12", 0x1a00u},
    {"Light-Subline422.10", 0x2500u}, {"Main420.12", 0x3240u},  {"Main422.10", 0x3540u},
    {"Main444.12", 0x3a40u},          {"Main4444.12", 0x3e40u}, {"High420.12", 0x4240u},
    {"High444.12", 0x4a40u},          {"High4444.12", 0x4e40u}, {"TDC444.12", 0x4a45u},
};

static const named_value levels[] = {
    {"Unrestricted", 0x00u}, {"1k-1", 0x04u}, {"2k-1", 0x10u},  {"4k-1", 0x20u},
    {"4k-2", 0x24u},         {"4k-3", 0x28u}, {"5k-1", 0x2cu},  {"8k-1", 0x30u},
    {"8k-2", 0x34u},         {"8k-3", 0x38u}, {"10k-1", 0x40u},
};

static const named_value sublevels[] = {
    {"Unrestricted", 0x00u}, {"Full", 0x80u},       {"Sublev12bpp", 0x10u}, {"Sublev9bpp", 0x0cu},
    {"Sublev6bpp", 0x08u},   {"Sublev4bpp", 0x06u}, {"Sublev3bpp", 0x04u},  {"Sublev2bpp", 0x03u},
};

static const named_value samplings[] = {
    {"YCbCr-4:4:4", JXSV_MEDIA_SAMPLING_YCBCR_444},
    {"YCbCr-4:2:2", JXSV_MEDIA_SAMPLING_YCBCR_422},
    {"YCbCr-4:2:0", JXSV_MEDIA_SAMPLING_YCBCR_420},
    {"CLYCbCr-4:4:4", JXSV_MEDIA_SAMPLING_CLYCBCR_444},
    {"CLYCbCr-4:2:2", JXSV_MEDIA_SAMPLING_CLYCBCR_422},
    {"CLYCbCr-4:2:0", JXSV_MEDIA_SAMPLING_CLYCBCR_420},
    {"ICtCp-4:4:4", JXSV_MEDIA_SAMPLING_ICTCP_444},
    {"ICtCp-4:2:2", JXSV_MEDIA_SAMPLING_ICTCP_422},
    {"ICtCp-4:2:0", JXSV_MEDIA_SAMPLING_ICTCP_420},
    {"RGB", JXSV_MEDIA_SAMPLING_RGB},
    {"XYZ", JXSV_MEDIA_SAMPLING_XYZ},
    {"KEY", JXSV_MEDIA_SAMPLING_KEY},
    {"UNSPECIFIED", JXSV_MEDIA_SAMPLING_UNSPECIFIED},
};

static const named_value colorimetries[] = {
    {"BT601-5", JXSV_MEDIA_COLORIMETRY_BT601_5},
    {"BT709-2", JXSV_MEDIA_COLORIMETRY_BT709_2},
    {"SMPTE240M", JXSV_MEDIA_COLORIMETRY_SMPTE240M},
    {"BT601", JXSV_MEDIA_COLORIMETRY_BT601},
    {"BT709", JXSV_MEDIA_COLORIMETRY_BT709},
    {"BT2020", JXSV_MEDIA_COLORIMETRY_BT2020},
    {"BT2100", JXSV_MEDIA_COLORIMETRY_BT2100},
    {"ST2065-1", JXSV_MEDIA_COLORIMETRY_ST2065_1},
    {"ST2065-3", JXSV_MEDIA_COLORIMETRY_ST2065_3},
    {"XYZ", JXSV_MEDIA_COLORIMETRY_XYZ},
    {"UNSPECIFIED", JXSV_MEDIA_COLORIMETRY_UNSPECIFIED},
};

static const named_value tcs_values[] = {
    {"SDR", JXSV_MEDIA_TCS_SDR},
    {"PQ", JXSV_MEDIA_TCS_PQ},
    {"HLG", JXSV_MEDIA_TCS_HLG},
    {"UNSPECIFIED", JXSV_MEDIA_TCS_UNSPECIFIED},
};

static const named_value ranges[] = {
    {"NARROW", JXSV_MEDIA_RANGE_NARROW},
    {"FULLPROTECT", JXSV_MEDIA_RANGE_FULLPROTECT},
    {"FULL", JXSV_MEDIA_RANGE_FULL},
};

typedef enum parameter_kind
{
    KIND_NUMBER, /* minimum to maximum */
    KIND_NAME,   /* one of names */
    KIND_FLAG,   /* no value */
    KIND_RATIO   /* exactframerate */
} parameter_kind;

/* The a=fmtp parameters of RFC 9134 section 7.1. Entry i has the presence bit 1 << i. */
static const struct parameter
{
    const char *name;
    parameter_kind kind;
    uint32_t minimum;
    uint32_t maximum;
    const named_value *names;
    size_t name_count;
} table[] = {
    {"rate", KIND_NUMBER, 90000u, 90000u, NULL, 0u},
    {"packetmode", KIND_NUMBER, 0u, 1u, NULL, 0u},
    {"transmode", KIND_NUMBER, 0u, 1u, NULL, 0u},
    {"profile", KIND_NAME, 0u, 0u, profiles, COUNT_OF(profiles)},
    {"level", KIND_NAME, 0u, 0u, levels, COUNT_OF(levels)},
    {"sublevel", KIND_NAME, 0u, 0u, sublevels, COUNT_OF(sublevels)},
    {"depth", KIND_NUMBER, 1u, UINT8_MAX, NULL, 0u},
    {"width", KIND_NUMBER, 1u, 32767u, NULL, 0u},
    {"height", KIND_NUMBER, 1u, 32767u, NULL, 0u},
    {"exactframerate", KIND_RATIO, 0u, 0u, NULL, 0u},
    {"interlace", KIND_FLAG, 0u, 0u, NULL, 0u},
    {"segmented", KIND_FLAG, 0u, 0u, NULL, 0u},
    {"sampling", KIND_NAME, 0u, 0u, samplings, COUNT_OF(samplings)},
    {"colorimetry", KIND_NAME, 0u, 0u, colorimetries, COUNT_OF(colorimetries)},
    {"TCS", KIND_NAME, 0u, 0u, tcs_values, COUNT_OF(tcs_values)},
    {"RANGE", KIND_NAME, 0u, 0u, ranges, COUNT_OF(ranges)},
};

#define PARAMETER_COUNT COUNT_OF(table)
#define BIT(index) (UINT32_C(1) << (index))
/* What `present` may hold: every parameter but rate, which belongs in a=rtpmap (section 8.1). */
#define PRESENT_BITS ((BIT(PARAMETER_COUNT) - 1u) & ~(uint32_t)JXSV_MEDIA_RATE)

static int is_present(const jxsv_media_parameters *parameters, uint32_t bit)
{
    return (parameters->present & bit) != 0u;
}

/* The one place that maps a presence bit to its field. exactframerate has two fields and the flags
 * none, so they read as 0. */
static uint32_t get_value(const jxsv_media_parameters *parameters, uint32_t bit)
{
    switch (bit)
    {
    case JXSV_MEDIA_PACKETMODE:
        return parameters->packetmode;
    case JXSV_MEDIA_TRANSMODE:
        return parameters->transmode;
    case JXSV_MEDIA_PROFILE:
        return parameters->profile;
    case JXSV_MEDIA_LEVEL:
        return parameters->level;
    case JXSV_MEDIA_SUBLEVEL:
        return parameters->sublevel;
    case JXSV_MEDIA_DEPTH:
        return parameters->depth;
    case JXSV_MEDIA_WIDTH:
        return parameters->width;
    case JXSV_MEDIA_HEIGHT:
        return parameters->height;
    case JXSV_MEDIA_SAMPLING:
        return (uint32_t)parameters->sampling;
    case JXSV_MEDIA_COLORIMETRY:
        return (uint32_t)parameters->colorimetry;
    case JXSV_MEDIA_TCS:
        return (uint32_t)parameters->tcs;
    case JXSV_MEDIA_RANGE:
        return (uint32_t)parameters->range;
    default:
        return 0u;
    }
}

/* value is one the table admits, so it fits the field. */
static void set_value(jxsv_media_parameters *parameters, uint32_t bit, uint32_t value)
{
    switch (bit)
    {
    case JXSV_MEDIA_PACKETMODE:
        parameters->packetmode = (uint8_t)value;
        break;
    case JXSV_MEDIA_TRANSMODE:
        parameters->transmode = (uint8_t)value;
        break;
    case JXSV_MEDIA_PROFILE:
        parameters->profile = (uint16_t)value;
        break;
    case JXSV_MEDIA_LEVEL:
        parameters->level = (uint8_t)value;
        break;
    case JXSV_MEDIA_SUBLEVEL:
        parameters->sublevel = (uint8_t)value;
        break;
    case JXSV_MEDIA_DEPTH:
        parameters->depth = (uint8_t)value;
        break;
    case JXSV_MEDIA_WIDTH:
        parameters->width = (uint16_t)value;
        break;
    case JXSV_MEDIA_HEIGHT:
        parameters->height = (uint16_t)value;
        break;
    case JXSV_MEDIA_SAMPLING:
        parameters->sampling = (jxsv_media_sampling)value;
        break;
    case JXSV_MEDIA_COLORIMETRY:
        parameters->colorimetry = (jxsv_media_colorimetry)value;
        break;
    case JXSV_MEDIA_TCS:
        parameters->tcs = (jxsv_media_tcs)value;
        break;
    case JXSV_MEDIA_RANGE:
        parameters->range = (jxsv_media_range)value;
        break;
    default: /* rate is only checked. */
        break;
    }
}

static const char *name_of(const struct parameter *entry, uint32_t value)
{
    size_t index;

    for (index = 0u; index < entry->name_count; ++index)
    {
        if (entry->names[index].value == value)
        {
            return entry->names[index].name;
        }
    }
    return NULL;
}

/* The values RFC 9134 section 7.1 assumes when a parameter is left out: transmode 1, and RANGE
 * NARROW, or FULL with colorimetry=UNSPECIFIED. */
static uint8_t transmode_in_effect(const jxsv_media_parameters *parameters)
{
    return is_present(parameters, JXSV_MEDIA_TRANSMODE) ? parameters->transmode : 1u;
}

static jxsv_media_range range_in_effect(const jxsv_media_parameters *parameters)
{
    if (is_present(parameters, JXSV_MEDIA_RANGE))
    {
        return parameters->range;
    }
    return is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
                   parameters->colorimetry == JXSV_MEDIA_COLORIMETRY_UNSPECIFIED
               ? JXSV_MEDIA_RANGE_FULL
               : JXSV_MEDIA_RANGE_NARROW;
}

/* ISO/IEC 21122-3:2019 A.5.3.2 and A.5.3.3: frat = 0 and a clear schar Valid_Flag leave the frame
 * rate and the sample characteristics unknown, which the parser reports as zero. An unknown
 * value cannot disagree with a declared one. */
static int payload_gives_frame_rate(const jxsv_picture_segment_metadata *metadata)
{
    return metadata->frame_rate_denominator != 0u;
}

static int payload_gives_sample_characteristics(const jxsv_picture_segment_metadata *metadata)
{
    return metadata->sample_bit_depth != 0u;
}

/* Rec. ITU-T H.273 (07/2024) code 2 is "Unspecified" in Tables 2, 3, and 4: the payload leaves
 * the value to the application, so it agrees with any declaration. */
#define JXSV_CICP_UNSPECIFIED 2u
/* H.273 Table 4: the identity matrix, which R'G'B' samples carry, and the matrices that say how
 * luminance is carried: BT.2020 constant luminance, the chromaticity-derived one, and BT.2100
 * ICtCp. */
#define JXSV_CICP_IDENTITY_MATRIX 0u
#define JXSV_CICP_BT2020_CONSTANT 10u
#define JXSV_CICP_DERIVED_CONSTANT 13u
#define JXSV_CICP_ICTCP 14u

/* RFC 9134 section 7.1 names YCbCr for non-constant luminance, CLYCbCr for constant luminance, and
 * ICtCp for constant intensity. */
static int sampling_matches_matrix(jxsv_media_sampling sampling, uint16_t matrix)
{
    const int constant =
        matrix == JXSV_CICP_BT2020_CONSTANT || matrix == JXSV_CICP_DERIVED_CONSTANT;

    if (matrix == JXSV_CICP_UNSPECIFIED)
    {
        return 1;
    }
    switch (sampling)
    {
    case JXSV_MEDIA_SAMPLING_YCBCR_444:
    case JXSV_MEDIA_SAMPLING_YCBCR_422:
    case JXSV_MEDIA_SAMPLING_YCBCR_420:
        return !constant && matrix != JXSV_CICP_ICTCP && matrix != JXSV_CICP_IDENTITY_MATRIX;
    case JXSV_MEDIA_SAMPLING_CLYCBCR_444:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_422:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_420:
        return constant;
    case JXSV_MEDIA_SAMPLING_ICTCP_444:
    case JXSV_MEDIA_SAMPLING_ICTCP_422:
    case JXSV_MEDIA_SAMPLING_ICTCP_420:
        return matrix == JXSV_CICP_ICTCP;
    case JXSV_MEDIA_SAMPLING_RGB:
    case JXSV_MEDIA_SAMPLING_XYZ:
        return matrix == JXSV_CICP_IDENTITY_MATRIX;
    default:
        return 1;
    }
}

static int is_rgb(jxsv_sampling_structure structure)
{
    return structure == JXSV_SAMPLING_RGB_444 || structure == JXSV_SAMPLING_RGB_AUX_4444;
}

static int sampling_matches_structure(jxsv_media_sampling sampling,
                                      jxsv_sampling_structure structure)
{
    switch (sampling)
    {
    case JXSV_MEDIA_SAMPLING_YCBCR_444:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_444:
    case JXSV_MEDIA_SAMPLING_ICTCP_444:
        return structure == JXSV_SAMPLING_YCBCR_444 || structure == JXSV_SAMPLING_YCBCR_AUX_4444;
    case JXSV_MEDIA_SAMPLING_YCBCR_422:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_422:
    case JXSV_MEDIA_SAMPLING_ICTCP_422:
        return structure == JXSV_SAMPLING_YCBCR_422 || structure == JXSV_SAMPLING_YCBCR_AUX_4224;
    case JXSV_MEDIA_SAMPLING_YCBCR_420:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_420:
    case JXSV_MEDIA_SAMPLING_ICTCP_420:
        return structure == JXSV_SAMPLING_YCBCR_420;
    case JXSV_MEDIA_SAMPLING_RGB:
    case JXSV_MEDIA_SAMPLING_XYZ:
        return is_rgb(structure);
    case JXSV_MEDIA_SAMPLING_KEY:
        /* VSF TR-08:2026 Table 1 sends a single key component with code 0, the code of 4:2:2,
         * so the boxes cannot tell KEY from YCbCr-4:2:2. */
        return structure == JXSV_SAMPLING_YCBCR_422;
    default: /* An unspecified sampling agrees with any payload; a value past the enum with none. */
        return sampling == JXSV_MEDIA_SAMPLING_UNSPECIFIED;
    }
}

static int colorimetry_matches_metadata(jxsv_media_colorimetry colorimetry,
                                        const jxsv_picture_segment_metadata *metadata)
{
    const uint16_t primaries = metadata->colour_primaries;
    const uint16_t matrix = metadata->matrix_coefficients;
    /* No matrix converts R'G'B' samples. A payload that does not signal its sampling may carry
     * either. */
    const int unknown_sampling = !payload_gives_sample_characteristics(metadata);
    const int rgb = !unknown_sampling && is_rgb(metadata->sampling_structure);
    uint16_t expected_primaries;
    int matrix_matches;

    switch (colorimetry)
    {
    case JXSV_MEDIA_COLORIMETRY_BT601_5:
    case JXSV_MEDIA_COLORIMETRY_BT601:
        /* H.273 Tables 2 and 4 give BT.601 two codes: 5 for 625 lines and 6 for 525. */
        expected_primaries = primaries == 5u ? 5u : 6u;
        matrix_matches = matrix == 5u || matrix == 6u;
        break;
    case JXSV_MEDIA_COLORIMETRY_BT709_2:
    case JXSV_MEDIA_COLORIMETRY_BT709:
        expected_primaries = 1u;
        matrix_matches = matrix == 1u;
        break;
    case JXSV_MEDIA_COLORIMETRY_SMPTE240M:
        expected_primaries = 7u;
        matrix_matches = matrix == 7u;
        break;
    case JXSV_MEDIA_COLORIMETRY_BT2020:
        expected_primaries = 9u;
        matrix_matches = matrix == 9u || matrix == JXSV_CICP_BT2020_CONSTANT;
        break;
    case JXSV_MEDIA_COLORIMETRY_BT2100:
        expected_primaries = 9u;
        matrix_matches = matrix == 9u || matrix == JXSV_CICP_ICTCP;
        break;
    case JXSV_MEDIA_COLORIMETRY_XYZ:
        expected_primaries = 10u;
        matrix_matches = matrix == JXSV_CICP_IDENTITY_MATRIX;
        break;
    default:
        /* No exact H.273 tuple is imposed for ACES/ADX here. A value past the enum agrees with
         * no payload. */
        return colorimetry == JXSV_MEDIA_COLORIMETRY_UNSPECIFIED ||
               colorimetry == JXSV_MEDIA_COLORIMETRY_ST2065_1 ||
               colorimetry == JXSV_MEDIA_COLORIMETRY_ST2065_3;
    }
    if (rgb)
    {
        matrix_matches = matrix == JXSV_CICP_IDENTITY_MATRIX;
    }
    else if (unknown_sampling)
    {
        matrix_matches = matrix_matches || matrix == JXSV_CICP_IDENTITY_MATRIX;
    }
    return (primaries == expected_primaries || primaries == JXSV_CICP_UNSPECIFIED) &&
           (matrix_matches || matrix == JXSV_CICP_UNSPECIFIED);
}

static int tcs_matches_metadata(jxsv_media_tcs tcs, const jxsv_picture_segment_metadata *metadata)
{
    const uint16_t transfer = metadata->transfer_characteristics;

    if (transfer == JXSV_CICP_UNSPECIFIED)
    {
        return 1;
    }
    switch (tcs)
    {
    case JXSV_MEDIA_TCS_SDR:
        return transfer == 1u || transfer == 6u || transfer == 14u || transfer == 15u;
    case JXSV_MEDIA_TCS_PQ:
        return transfer == 16u;
    case JXSV_MEDIA_TCS_HLG:
        return transfer == 18u;
    default: /* An unspecified TCS agrees with any payload; a value past the enum with none. */
        return tcs == JXSV_MEDIA_TCS_UNSPECIFIED;
    }
}

/* SDP text is ASCII. These helpers do not depend on the C locale. */
static unsigned char ascii_lower(unsigned char byte)
{
    return byte >= 'A' && byte <= 'Z' ? (unsigned char)(byte - 'A' + 'a') : byte;
}

static int ascii_space(unsigned char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\v' || byte == '\f' ||
           byte == '\r';
}

static int name_equal(const char *left, size_t left_size, const char *right)
{
    size_t index;
    const size_t right_size = strlen(right);

    if (left_size != right_size)
    {
        return 0;
    }
    for (index = 0u; index < left_size; ++index)
    {
        if (ascii_lower((unsigned char)left[index]) != ascii_lower((unsigned char)right[index]))
        {
            return 0;
        }
    }
    return 1;
}

static int value_equal(const char *left, size_t left_size, const char *right)
{
    return left_size == strlen(right) && memcmp(left, right, left_size) == 0;
}

/* Records why a value is refused; the parser adds where. `fault` may be NULL. */
static jxsv_status refuse(jxsv_media_fault *fault, jxsv_status status,
                          jxsv_media_fault_reason reason, uint32_t parameter)
{
    if (fault != NULL)
    {
        fault->reason = reason;
        fault->parameter = parameter;
    }
    return status;
}

static jxsv_status parse_unsigned(const char *text, size_t size, uint32_t minimum, uint32_t maximum,
                                  uint32_t *value, jxsv_media_fault *fault, uint32_t parameter)
{
    uint32_t parsed = 0u;
    int too_large = 0;
    size_t index;

    if (size == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE,
                      parameter);
    }
    for (index = 0u; index < size; ++index)
    {
        uint32_t digit;

        if (text[index] < '0' || text[index] > '9')
        {
            return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_NOT_A_NUMBER,
                          parameter);
        }
        digit = (uint32_t)(text[index] - '0');
        if (digit > maximum || parsed > (maximum - digit) / 10u)
        {
            too_large = 1; /* Unless a later byte is no digit. */
        }
        parsed = too_large ? 0u : parsed * 10u + digit;
    }
    if (too_large || parsed < minimum)
    {
        return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                      parameter);
    }
    *value = parsed;
    return JXSV_STATUS_OK;
}

static uint32_t gcd_u32(uint32_t left, uint32_t right)
{
    while (right != 0u)
    {
        const uint32_t remainder = left % right;
        left = right;
        right = remainder;
    }
    return left;
}

/* RFC 9134 7.1 writes an integer rate as one number and any other as a reduced ratio. */
static jxsv_status parse_rational(const char *text, size_t size, uint32_t *numerator,
                                  uint32_t *denominator, jxsv_media_fault *fault)
{
    const uint32_t bit = JXSV_MEDIA_EXACTFRAMERATE;
    size_t slash = SIZE_MAX;
    size_t index;
    uint32_t top;
    uint32_t bottom = 1u;
    jxsv_status status;

    if (size == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE, bit);
    }
    for (index = 0u; index < size; ++index)
    {
        if (text[index] == '/')
        {
            if (slash != SIZE_MAX)
            {
                return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_NOT_A_NUMBER,
                              bit);
            }
            slash = index;
        }
    }
    if (slash == 0u || slash == size - 1u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_NOT_A_NUMBER, bit);
    }
    status =
        parse_unsigned(text, slash == SIZE_MAX ? size : slash, 1u, UINT32_MAX, &top, fault, bit);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (slash != SIZE_MAX)
    {
        status = parse_unsigned(text + slash + 1u, size - slash - 1u, 1u, UINT32_MAX, &bottom,
                                fault, bit);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (top % bottom == 0u || gcd_u32(top, bottom) != 1u)
        {
            return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_UNREDUCED_RATIO,
                          bit);
        }
    }
    *numerator = top;
    *denominator = bottom;
    return JXSV_STATUS_OK;
}

/* Checks a parsed or constructed parameter set against RFC 9134 section 7.1. `fault` may be
 * NULL. */
static jxsv_status check_parameters(const jxsv_media_parameters *parameters,
                                    jxsv_media_fault *fault)
{
    const uint32_t top = parameters->frame_rate_numerator;
    const uint32_t bottom = parameters->frame_rate_denominator;
    size_t index;

    if ((parameters->present & ~PRESENT_BITS) != 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                      parameters->present & ~PRESENT_BITS);
    }
    /* Section 7.1 requires rate too, but section 8.1 carries it in a=rtpmap rather than in
     * a=fmtp, so only packetmode is required in the parameter list. */
    if (!is_present(parameters, JXSV_MEDIA_PACKETMODE))
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_PACKETMODE,
                      JXSV_MEDIA_PACKETMODE);
    }
    for (index = 0u; index < PARAMETER_COUNT; ++index)
    {
        const struct parameter *entry = &table[index];
        const uint32_t value = get_value(parameters, BIT(index));

        if (!is_present(parameters, BIT(index)))
        {
            continue;
        }
        if ((entry->kind == KIND_NUMBER && (value < entry->minimum || value > entry->maximum)) ||
            (entry->kind == KIND_RATIO && (top == 0u || bottom == 0u)))
        {
            return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                          BIT(index));
        }
        if (entry->kind == KIND_RATIO && bottom != 1u && gcd_u32(top, bottom) != 1u)
        {
            return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_UNREDUCED_RATIO,
                          BIT(index));
        }
        if (entry->kind == KIND_NAME && name_of(entry, value) == NULL)
        {
            /* A profile, level, or sublevel code without a name cannot be written; an enumerator
             * past its table is not a value at all. */
            return BIT(index) <= JXSV_MEDIA_SUBLEVEL ? JXSV_STATUS_RESERVED_VALUE
                                                     : JXSV_STATUS_FIELD_OUT_OF_RANGE;
        }
    }
    if (is_present(parameters, JXSV_MEDIA_SEGMENTED) &&
        !is_present(parameters, JXSV_MEDIA_INTERLACE))
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                      JXSV_MEDIA_FAULT_SEGMENTED_NEEDS_INTERLACE, JXSV_MEDIA_SEGMENTED);
    }
    if (transmode_in_effect(parameters) == 0u && parameters->packetmode == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                      JXSV_MEDIA_FAULT_OUT_OF_ORDER_NEEDS_SLICE, JXSV_MEDIA_TRANSMODE);
    }
    if (is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
        parameters->colorimetry == JXSV_MEDIA_COLORIMETRY_BT2100 &&
        range_in_effect(parameters) == JXSV_MEDIA_RANGE_FULLPROTECT)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                      JXSV_MEDIA_FAULT_RANGE_NOT_WITH_COLORIMETRY, JXSV_MEDIA_RANGE);
    }
    return JXSV_STATUS_OK;
}

static jxsv_status parse_parameter(jxsv_media_parameters *parameters, size_t index,
                                   const char *value, size_t value_size, int has_value,
                                   jxsv_media_fault *fault)
{
    const struct parameter *entry = &table[index];
    const uint32_t bit = BIT(index);
    uint32_t number = 0u;
    size_t name;
    jxsv_status status;

    /* RFC 6838 4.3: a parameter given twice is an error. */
    if (((parameters->present | parameters->unrecognized) & bit) != 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_REPEATED, bit);
    }
    parameters->present |= bit;
    if (entry->kind == KIND_FLAG)
    {
        return has_value ? refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                                  JXSV_MEDIA_FAULT_UNEXPECTED_VALUE, bit)
                         : JXSV_STATUS_OK;
    }
    if (value_size == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE, bit);
    }
    if (entry->kind == KIND_RATIO)
    {
        return parse_rational(value, value_size, &parameters->frame_rate_numerator,
                              &parameters->frame_rate_denominator, fault);
    }
    if (entry->kind == KIND_NUMBER)
    {
        status =
            parse_unsigned(value, value_size, entry->minimum, entry->maximum, &number, fault, bit);
        set_value(parameters, bit, number);
        return status;
    }
    for (name = 0u; name < entry->name_count; ++name)
    {
        if (value_equal(value, value_size, entry->names[name].name))
        {
            set_value(parameters, bit, entry->names[name].value);
            return JXSV_STATUS_OK;
        }
    }
    /* A name defined after this release. The caller decides whether it can do without (section
     * 8.2). */
    parameters->present &= ~bit;
    parameters->unrecognized |= bit;
    return JXSV_STATUS_OK;
}

/* The table index of a parameter name; PARAMETER_COUNT for a name section 7.1 does not define. */
static size_t find_parameter(const char *name, size_t name_size)
{
    size_t index = 0u;

    while (index < PARAMETER_COUNT && !name_equal(name, name_size, table[index].name))
    {
        ++index;
    }
    return index;
}

static void trim(const char *input, size_t *start, size_t *end)
{
    while (*start < *end && ascii_space((unsigned char)input[*start]))
    {
        ++*start;
    }
    while (*end > *start && ascii_space((unsigned char)input[*end - 1u]))
    {
        --*end;
    }
}

jxsv_status jxsv_media_parameters_parse(const char *input, size_t input_size,
                                        jxsv_media_parameters *parameters, jxsv_media_fault *fault)
{
    jxsv_media_parameters parsed = {0};
    jxsv_media_fault found = {JXSV_MEDIA_FAULT_NONE, 0u, 0u, 0u};
    /* Where each defined parameter's entry was, to place a fault of a combination. */
    size_t entry_offset[PARAMETER_COUNT] = {0};
    size_t entry_size[PARAMETER_COUNT] = {0};
    size_t start = 0u;
    size_t index;
    jxsv_status status = JXSV_STATUS_OK;

    if (input == NULL || parameters == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    while (start < input_size)
    {
        size_t end = start;
        size_t equal = SIZE_MAX;
        size_t name_start = start;
        size_t name_end;
        size_t value_start;
        size_t value_end;
        size_t entry_end;

        while (end < input_size && input[end] != ';')
        {
            if (input[end] == '=' && equal == SIZE_MAX)
            {
                equal = end;
            }
            ++end;
        }
        name_end = equal == SIZE_MAX ? end : equal;
        value_start = equal == SIZE_MAX ? end : equal + 1u;
        value_end = end;
        trim(input, &name_start, &name_end);
        trim(input, &value_start, &value_end);
        entry_end =
            equal == SIZE_MAX ? name_end : (value_end > value_start ? value_end : equal + 1u);
        if (name_start == name_end)
        {
            /* RFC 9134 8.1 shows a trailing semicolon; an empty final entry is not an error. */
            if (equal == SIZE_MAX && end == input_size)
            {
                break;
            }
            /* An entry of spaces alone is marked by the semicolon that closes it. */
            found.offset = equal == SIZE_MAX ? end : equal;
            found.size = equal == SIZE_MAX ? 1u : entry_end - equal;
            status =
                refuse(&found, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_UNNAMED_ENTRY, 0u);
            break;
        }
        index = find_parameter(input + name_start, name_end - name_start);
        if (index < PARAMETER_COUNT) /* Section 7.1 requires unknown parameters to be ignored. */
        {
            entry_offset[index] = name_start;
            entry_size[index] = entry_end - name_start;
            status = parse_parameter(&parsed, index, input + value_start, value_end - value_start,
                                     equal != SIZE_MAX, &found);
            if (status != JXSV_STATUS_OK)
            {
                break;
            }
        }
        start = end + 1u;
    }
    if (status == JXSV_STATUS_OK)
    {
        /* rate is read only to check it is 90000 and given once; it adds nothing to a=rtpmap. */
        parsed.present &= ~(uint32_t)JXSV_MEDIA_RATE;
        status = check_parameters(&parsed, &found);
    }
    for (index = 0u; index < PARAMETER_COUNT; ++index)
    {
        if (found.parameter == BIT(index))
        {
            found.offset = entry_offset[index];
            found.size = entry_size[index];
        }
    }
    if (fault != NULL)
    {
        *fault = found;
    }
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    parsed.transmode = transmode_in_effect(&parsed);
    parsed.range = range_in_effect(&parsed);
    *parameters = parsed;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_media_parameter_name(size_t index, const char **name, uint32_t *parameter)
{
    if (name == NULL || parameter == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (index >= PARAMETER_COUNT)
    {
        return JXSV_STATUS_DONE;
    }
    *name = table[index].name;
    *parameter = BIT(index);
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_media_parameter_value(uint32_t parameter, size_t index, const char **name,
                                       uint32_t *code)
{
    size_t entry = 0u;

    while (entry < PARAMETER_COUNT && BIT(entry) != parameter)
    {
        ++entry;
    }
    if (name == NULL || code == NULL || entry == PARAMETER_COUNT || table[entry].kind != KIND_NAME)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (index >= table[entry].name_count)
    {
        return JXSV_STATUS_DONE;
    }
    *name = table[entry].names[index].name;
    *code = table[entry].names[index].value;
    return JXSV_STATUS_OK;
}

/* Counts the text when text is NULL, and writes it otherwise: the serializer counts first, so
 * it writes only into a buffer it knows to be large enough. */
typedef struct text_writer
{
    char *text;
    size_t used;
} text_writer;

static void write_text(text_writer *writer, const char *text)
{
    const size_t size = strlen(text);

    if (writer->text != NULL)
    {
        memcpy(writer->text + writer->used, text, size);
    }
    writer->used += size;
}

static void write_unsigned(text_writer *writer, uint32_t value)
{
    char digits[11];
    size_t start = sizeof(digits) - 1u;

    digits[start] = '\0';
    do
    {
        --start;
        digits[start] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    write_text(writer, digits + start);
}

/* Writes, or with writer->text NULL counts, the parameter list of a checked parameter set. The
 * required packetmode comes first in the table, after rate, which check_parameters refuses. */
static void write_parameters(text_writer *writer, const jxsv_media_parameters *parameters)
{
    size_t index;

    for (index = 0u; index < PARAMETER_COUNT; ++index)
    {
        const struct parameter *entry = &table[index];
        const uint32_t value = get_value(parameters, BIT(index));

        if (!is_present(parameters, BIT(index)))
        {
            continue;
        }
        write_text(writer, writer->used == 0u ? "" : ";");
        write_text(writer, entry->name);
        write_text(writer, entry->kind == KIND_FLAG ? "" : "=");
        if (entry->kind == KIND_NUMBER)
        {
            write_unsigned(writer, value);
        }
        else if (entry->kind == KIND_NAME)
        {
            write_text(writer, name_of(entry, value));
        }
        else if (entry->kind == KIND_RATIO)
        {
            /* RFC 9134 section 7.1 writes an integer rate as one number. */
            write_unsigned(writer, parameters->frame_rate_numerator);
            if (parameters->frame_rate_denominator != 1u)
            {
                write_text(writer, "/");
                write_unsigned(writer, parameters->frame_rate_denominator);
            }
        }
    }
}

jxsv_status jxsv_media_parameters_serialize(const jxsv_media_parameters *parameters, char *output,
                                            size_t output_capacity, size_t *written)
{
    text_writer counter = {NULL, 0u};
    text_writer writer = {output, 0u};
    jxsv_status status;

    if (parameters == NULL || output == NULL || written == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (parameters->unrecognized != 0u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    status = check_parameters(parameters, NULL);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    write_parameters(&counter, parameters);
    if (counter.used > output_capacity)
    {
        return JXSV_STATUS_BUFFER_TOO_SMALL;
    }
    write_parameters(&writer, parameters);
    *written = writer.used;
    return JXSV_STATUS_OK;
}

/* Gives the parameters with a default the value in effect. */
static jxsv_media_parameters with_defaults(const jxsv_media_parameters *parameters)
{
    jxsv_media_parameters completed = *parameters;

    completed.transmode = transmode_in_effect(parameters);
    completed.range = range_in_effect(parameters);
    completed.present |= JXSV_MEDIA_TRANSMODE | JXSV_MEDIA_RANGE;
    return completed;
}

int jxsv_media_parameters_equal(const jxsv_media_parameters *left,
                                const jxsv_media_parameters *right)
{
    jxsv_media_parameters a;
    jxsv_media_parameters b;
    size_t index;

    if (left == NULL || right == NULL || left->unrecognized != 0u || right->unrecognized != 0u ||
        check_parameters(left, NULL) != JXSV_STATUS_OK ||
        check_parameters(right, NULL) != JXSV_STATUS_OK)
    {
        return 0;
    }
    a = with_defaults(left);
    b = with_defaults(right);
    if (a.present != b.present)
    {
        return 0;
    }
    for (index = 0u; index < PARAMETER_COUNT; ++index)
    {
        if (is_present(&a, BIT(index)) && get_value(&a, BIT(index)) != get_value(&b, BIT(index)))
        {
            return 0;
        }
    }
    return !is_present(&a, JXSV_MEDIA_EXACTFRAMERATE) ||
           (a.frame_rate_numerator == b.frame_rate_numerator &&
            a.frame_rate_denominator == b.frame_rate_denominator);
}

jxsv_status jxsv_media_parameters_compare(const jxsv_media_parameters *parameters,
                                          const jxsv_stream_config *config,
                                          const jxsv_picture_segment_metadata *metadata,
                                          uint32_t *mismatches)
{
    jxsv_media_range range;
    uint32_t mismatch = 0u;
    jxsv_status status;

    if (parameters == NULL || config == NULL || mismatches == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = check_parameters(parameters, NULL);
    if (status == JXSV_STATUS_OK)
    {
        status = jxsv_validate_stream_config(config);
    }
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    range = range_in_effect(parameters);
    if (parameters->packetmode != (uint8_t)config->packetization_mode)
    {
        mismatch |= JXSV_MEDIA_PACKETMODE;
    }
    if (transmode_in_effect(parameters) != (uint8_t)config->transmission_mode)
    {
        mismatch |= JXSV_MEDIA_TRANSMODE;
    }
    if (is_present(parameters, JXSV_MEDIA_WIDTH) && config->width != 0u &&
        parameters->width != config->width)
    {
        mismatch |= JXSV_MEDIA_WIDTH;
    }
    if (is_present(parameters, JXSV_MEDIA_HEIGHT) && config->height != 0u &&
        parameters->height != config->height)
    {
        mismatch |= JXSV_MEDIA_HEIGHT;
    }
    if (is_present(parameters, JXSV_MEDIA_INTERLACE) !=
        (config->scan_mode != JXSV_SCAN_PROGRESSIVE))
    {
        mismatch |= JXSV_MEDIA_INTERLACE;
    }
    if (is_present(parameters, JXSV_MEDIA_SEGMENTED) != (config->scan_mode == JXSV_SCAN_PSF))
    {
        mismatch |= JXSV_MEDIA_SEGMENTED;
    }
    if (metadata != NULL)
    {
        if (payload_gives_frame_rate(metadata) &&
            is_present(parameters, JXSV_MEDIA_INTERLACE) != (metadata->interlaced != 0u))
        {
            mismatch |= JXSV_MEDIA_INTERLACE;
        }
        if (is_present(parameters, JXSV_MEDIA_PROFILE) && parameters->profile != metadata->ppih)
        {
            mismatch |= JXSV_MEDIA_PROFILE;
        }
        if (is_present(parameters, JXSV_MEDIA_LEVEL) &&
            parameters->level != (uint8_t)(metadata->plev >> 8u))
        {
            mismatch |= JXSV_MEDIA_LEVEL;
        }
        if (is_present(parameters, JXSV_MEDIA_SUBLEVEL) &&
            parameters->sublevel != (uint8_t)metadata->plev)
        {
            mismatch |= JXSV_MEDIA_SUBLEVEL;
        }
        if (is_present(parameters, JXSV_MEDIA_DEPTH) &&
            payload_gives_sample_characteristics(metadata) &&
            parameters->depth != metadata->sample_bit_depth)
        {
            mismatch |= JXSV_MEDIA_DEPTH;
        }
        if (is_present(parameters, JXSV_MEDIA_SAMPLING) &&
            (!sampling_matches_matrix(parameters->sampling, metadata->matrix_coefficients) ||
             (payload_gives_sample_characteristics(metadata) &&
              !sampling_matches_structure(parameters->sampling, metadata->sampling_structure))))
        {
            mismatch |= JXSV_MEDIA_SAMPLING;
        }
        if (is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
            !colorimetry_matches_metadata(parameters->colorimetry, metadata))
        {
            mismatch |= JXSV_MEDIA_COLORIMETRY;
        }
        if (is_present(parameters, JXSV_MEDIA_TCS) &&
            !tcs_matches_metadata(parameters->tcs, metadata))
        {
            mismatch |= JXSV_MEDIA_TCS;
        }
        if (is_present(parameters, JXSV_MEDIA_EXACTFRAMERATE) &&
            payload_gives_frame_rate(metadata) &&
            (uint64_t)parameters->frame_rate_numerator * metadata->frame_rate_denominator !=
                (uint64_t)metadata->frame_rate_numerator * parameters->frame_rate_denominator)
        {
            mismatch |= JXSV_MEDIA_EXACTFRAMERATE;
        }
        if ((parameters->unrecognized & JXSV_MEDIA_RANGE) == 0u &&
            ((range == JXSV_MEDIA_RANGE_FULL && metadata->full_range == 0u) ||
             (range == JXSV_MEDIA_RANGE_NARROW && metadata->full_range != 0u)))
        {
            mismatch |= JXSV_MEDIA_RANGE;
        }
    }
    *mismatches = mismatch;
    return mismatch == 0u ? JXSV_STATUS_OK : JXSV_STATUS_METADATA_MISMATCH;
}
