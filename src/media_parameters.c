// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include <jxsv/jxsv.h>

#include <string.h>

typedef struct name_u16
{
    const char *name;
    uint16_t value;
} name_u16;

typedef struct name_u8
{
    const char *name;
    uint8_t value;
} name_u8;

static const name_u16 profiles[] = {
    {"Unrestricted", 0x0000u},        {"Light422.10", 0x1500u}, {"Light444.12", 0x1a00u},
    {"Light-Subline422.10", 0x2500u}, {"Main420.12", 0x3240u},  {"Main422.10", 0x3540u},
    {"Main444.12", 0x3a40u},          {"Main4444.12", 0x3e40u}, {"High420.12", 0x4240u},
    {"High444.12", 0x4a40u},          {"High4444.12", 0x4e40u},
};

static const name_u8 levels[] = {
    {"Unrestricted", 0x00u}, {"1k-1", 0x04u}, {"2k-1", 0x10u},  {"4k-1", 0x20u},
    {"4k-2", 0x24u},         {"4k-3", 0x28u}, {"5k-1", 0x2cu},  {"8k-1", 0x30u},
    {"8k-2", 0x34u},         {"8k-3", 0x38u}, {"10k-1", 0x40u},
};

static const name_u8 sublevels[] = {
    {"Unrestricted", 0x00u}, {"Full", 0x80u},       {"Sublev12bpp", 0x10u}, {"Sublev9bpp", 0x0cu},
    {"Sublev6bpp", 0x08u},   {"Sublev4bpp", 0x06u}, {"Sublev3bpp", 0x04u},  {"Sublev2bpp", 0x03u},
};

static const char *const sampling_names[] = {
    "YCbCr-4:4:4",   "YCbCr-4:2:2", "YCbCr-4:2:0", "CLYCbCr-4:4:4", "CLYCbCr-4:2:2",
    "CLYCbCr-4:2:0", "ICtCp-4:4:4", "ICtCp-4:2:2", "ICtCp-4:2:0",   "RGB",
    "XYZ",           "KEY",         "UNSPECIFIED",
};

static const char *const color_names[] = {
    "BT601-5", "BT709-2",  "SMPTE240M", "BT601", "BT709",       "BT2020",
    "BT2100",  "ST2065-1", "ST2065-3",  "XYZ",   "UNSPECIFIED",
};

static const char *const tcs_names[] = {"SDR", "PQ", "HLG", "UNSPECIFIED"};
static const char *const range_names[] = {"NARROW", "FULLPROTECT", "FULL"};

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

/* RFC 9134 section 7.1: the RTP timestamp clock rate. */
#define JXSV_RTP_CLOCK_RATE 90000u
/* RFC 9134 section 7.1: width and height are 1 to 32767. */
#define JXSV_MAXIMUM_DIMENSION 32767u
/* The JXSV_MEDIA_* bits `present` may hold: every parameter section 7.1 defines but rate, which
 * has one legal value and belongs in a=rtpmap (section 8.1). */
#define JXSV_MEDIA_PRESENT_BITS (UINT32_C(0xffff) & ~(uint32_t)JXSV_MEDIA_RATE)

static int is_present(const jxsv_media_parameters *parameters, uint32_t bit)
{
    return (parameters->present & bit) != 0u;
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

static const char *find_u16_name(const name_u16 *names, size_t count, uint16_t value)
{
    size_t index;

    for (index = 0u; index < count; ++index)
    {
        if (names[index].value == value)
        {
            return names[index].name;
        }
    }
    return NULL;
}

static const char *find_u8_name(const name_u8 *names, size_t count, uint8_t value)
{
    size_t index;

    for (index = 0u; index < count; ++index)
    {
        if (names[index].value == value)
        {
            return names[index].name;
        }
    }
    return NULL;
}

static const char *profile_name(uint16_t code)
{
    return find_u16_name(profiles, COUNT_OF(profiles), code);
}

static const char *level_name(uint8_t code) { return find_u8_name(levels, COUNT_OF(levels), code); }

static const char *sublevel_name(uint8_t code)
{
    return find_u8_name(sublevels, COUNT_OF(sublevels), code);
}

/* A copy that keeps the values `present` names and sets every other field to zero. */
static jxsv_media_parameters given_values(const jxsv_media_parameters *parameters)
{
    jxsv_media_parameters given = {0};

    given.present = parameters->present;
    if (is_present(parameters, JXSV_MEDIA_PACKETMODE))
    {
        given.packetmode = parameters->packetmode;
    }
    if (is_present(parameters, JXSV_MEDIA_TRANSMODE))
    {
        given.transmode = parameters->transmode;
    }
    if (is_present(parameters, JXSV_MEDIA_PROFILE))
    {
        given.profile = parameters->profile;
    }
    if (is_present(parameters, JXSV_MEDIA_LEVEL))
    {
        given.level = parameters->level;
    }
    if (is_present(parameters, JXSV_MEDIA_SUBLEVEL))
    {
        given.sublevel = parameters->sublevel;
    }
    if (is_present(parameters, JXSV_MEDIA_DEPTH))
    {
        given.depth = parameters->depth;
    }
    if (is_present(parameters, JXSV_MEDIA_WIDTH))
    {
        given.width = parameters->width;
    }
    if (is_present(parameters, JXSV_MEDIA_HEIGHT))
    {
        given.height = parameters->height;
    }
    if (is_present(parameters, JXSV_MEDIA_EXACTFRAMERATE))
    {
        given.frame_rate_numerator = parameters->frame_rate_numerator;
        given.frame_rate_denominator = parameters->frame_rate_denominator;
    }
    if (is_present(parameters, JXSV_MEDIA_SAMPLING))
    {
        given.sampling = parameters->sampling;
    }
    if (is_present(parameters, JXSV_MEDIA_COLORIMETRY))
    {
        given.colorimetry = parameters->colorimetry;
    }
    if (is_present(parameters, JXSV_MEDIA_TCS))
    {
        given.tcs = parameters->tcs;
    }
    if (is_present(parameters, JXSV_MEDIA_RANGE))
    {
        given.range = parameters->range;
    }
    return given;
}

/* The given values plus the ones RFC 9134 section 7.1 assumes when a parameter is left out:
 * transmode 1, and RANGE NARROW, or FULL with colorimetry=UNSPECIFIED. */
static jxsv_media_parameters with_assumed_values(const jxsv_media_parameters *parameters)
{
    jxsv_media_parameters assumed = given_values(parameters);

    if (!is_present(parameters, JXSV_MEDIA_TRANSMODE))
    {
        assumed.transmode = 1u;
    }
    if (!is_present(parameters, JXSV_MEDIA_RANGE))
    {
        assumed.range = is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
                                parameters->colorimetry == JXSV_MEDIA_COLOR_UNSPECIFIED
                            ? JXSV_MEDIA_RANGE_FULL
                            : JXSV_MEDIA_RANGE_NARROW;
    }
    return assumed;
}

static int sampling_matches_metadata(jxsv_media_sampling sampling, uint8_t structure)
{
    switch (sampling)
    {
    case JXSV_MEDIA_SAMPLING_YCBCR_444:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_444:
    case JXSV_MEDIA_SAMPLING_ICTCP_444:
        return structure == 1u || structure == 5u;
    case JXSV_MEDIA_SAMPLING_YCBCR_422:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_422:
    case JXSV_MEDIA_SAMPLING_ICTCP_422:
        return structure == 0u || structure == 4u;
    case JXSV_MEDIA_SAMPLING_YCBCR_420:
    case JXSV_MEDIA_SAMPLING_CLYCBCR_420:
    case JXSV_MEDIA_SAMPLING_ICTCP_420:
        return structure == 3u;
    case JXSV_MEDIA_SAMPLING_RGB:
    case JXSV_MEDIA_SAMPLING_XYZ:
        return structure == 2u || structure == 6u;
    case JXSV_MEDIA_SAMPLING_KEY:
        /* VSF TR-08:2026 Table 1 sends a single key component with code 0, the code of 4:2:2,
         * so the boxes cannot tell KEY from YCbCr-4:2:2. */
        return structure == 0u;
    default: /* An unspecified sampling agrees with any payload; a value past the enum with none. */
        return sampling == JXSV_MEDIA_SAMPLING_UNSPECIFIED;
    }
}

/* Rec. ITU-T H.273 (07/2024) code 2 is "Unspecified" in Tables 2, 3, and 4: the payload leaves
 * the value to the application, so it agrees with any declaration. */
#define JXSV_CICP_UNSPECIFIED 2u
/* H.273 Table 4 code 0, the identity matrix, which R'G'B' samples carry. */
#define JXSV_CICP_IDENTITY_MATRIX 0u

static int colorimetry_matches_metadata(jxsv_media_colorimetry colorimetry,
                                        const jxsv_picture_segment_metadata *metadata)
{
    const uint16_t primaries = metadata->colour_primaries;
    const uint16_t matrix = metadata->matrix_coefficients;
    /* schar Sampling_Structure 2 and 6 carry R'G'B' samples, which no matrix converts. A payload
     * that does not signal its sampling may carry either. */
    const int unknown_sampling = !payload_gives_sample_characteristics(metadata);
    const int rgb = metadata->sampling_structure == 2u || metadata->sampling_structure == 6u;
    uint16_t expected_primaries;
    int matrix_matches;

    switch (colorimetry)
    {
    case JXSV_MEDIA_COLOR_BT601_5:
        expected_primaries = 5u;
        matrix_matches = matrix == 5u;
        break;
    case JXSV_MEDIA_COLOR_BT709_2:
    case JXSV_MEDIA_COLOR_BT709:
        expected_primaries = 1u;
        matrix_matches = matrix == 1u;
        break;
    case JXSV_MEDIA_COLOR_SMPTE240M:
        expected_primaries = 7u;
        matrix_matches = matrix == 7u;
        break;
    case JXSV_MEDIA_COLOR_BT601:
        expected_primaries = 6u;
        matrix_matches = matrix == 6u;
        break;
    case JXSV_MEDIA_COLOR_BT2020:
        expected_primaries = 9u;
        matrix_matches = matrix == 9u || matrix == 10u;
        break;
    case JXSV_MEDIA_COLOR_BT2100:
        expected_primaries = 9u;
        matrix_matches = matrix == 9u || matrix == 10u || matrix == 14u;
        break;
    case JXSV_MEDIA_COLOR_XYZ:
        expected_primaries = 10u;
        matrix_matches = matrix == JXSV_CICP_IDENTITY_MATRIX;
        break;
    default:
        /* No exact H.273 tuple is imposed for ACES/ADX here. A value past the enum agrees with
         * no payload. */
        return colorimetry == JXSV_MEDIA_COLOR_UNSPECIFIED ||
               colorimetry == JXSV_MEDIA_COLOR_ST2065_1 || colorimetry == JXSV_MEDIA_COLOR_ST2065_3;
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

/* The a=fmtp parameters RFC 9134 7.1 defines, each with its presence bit. */
static const struct
{
    const char *name;
    uint32_t bit;
} parameter_names[] = {
    {"rate", JXSV_MEDIA_RATE},
    {"packetmode", JXSV_MEDIA_PACKETMODE},
    {"transmode", JXSV_MEDIA_TRANSMODE},
    {"profile", JXSV_MEDIA_PROFILE},
    {"level", JXSV_MEDIA_LEVEL},
    {"sublevel", JXSV_MEDIA_SUBLEVEL},
    {"depth", JXSV_MEDIA_DEPTH},
    {"width", JXSV_MEDIA_WIDTH},
    {"height", JXSV_MEDIA_HEIGHT},
    {"exactframerate", JXSV_MEDIA_EXACTFRAMERATE},
    {"interlace", JXSV_MEDIA_INTERLACE},
    {"segmented", JXSV_MEDIA_SEGMENTED},
    {"sampling", JXSV_MEDIA_SAMPLING},
    {"colorimetry", JXSV_MEDIA_COLORIMETRY},
    {"TCS", JXSV_MEDIA_TCS},
    {"RANGE", JXSV_MEDIA_RANGE},
};

#define PARAMETER_COUNT COUNT_OF(parameter_names)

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

static jxsv_status parse_unsigned(const char *text, size_t size, uint32_t maximum, uint32_t *value,
                                  jxsv_media_fault *fault, uint32_t parameter)
{
    uint32_t parsed = 0u;
    size_t index;

    if (size == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE,
                      parameter);
    }
    for (index = 0u; index < size; ++index)
    {
        const unsigned char byte = (unsigned char)text[index];
        uint32_t digit;

        if (byte < '0' || byte > '9')
        {
            return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_NOT_A_NUMBER,
                          parameter);
        }
        digit = (uint32_t)(byte - '0');
        if (digit > maximum || parsed > (maximum - digit) / 10u)
        {
            return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                          parameter);
        }
        parsed = parsed * 10u + digit;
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
    status = parse_unsigned(text, slash == SIZE_MAX ? size : slash, UINT32_MAX, &top, fault, bit);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    if (top == 0u)
    {
        return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE, bit);
    }
    if (slash != SIZE_MAX)
    {
        status =
            parse_unsigned(text + slash + 1u, size - slash - 1u, UINT32_MAX, &bottom, fault, bit);
        if (status != JXSV_STATUS_OK)
        {
            return status;
        }
        if (bottom == 0u)
        {
            return refuse(fault, JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                          bit);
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

/* The first parameter given with a value outside its RFC 9134 section 7.1 range, or 0. */
static uint32_t first_value_out_of_range(const jxsv_media_parameters *parameters)
{
    if (is_present(parameters, JXSV_MEDIA_PACKETMODE) && parameters->packetmode > 1u)
    {
        return JXSV_MEDIA_PACKETMODE;
    }
    if (is_present(parameters, JXSV_MEDIA_TRANSMODE) && parameters->transmode > 1u)
    {
        return JXSV_MEDIA_TRANSMODE;
    }
    if (is_present(parameters, JXSV_MEDIA_DEPTH) && parameters->depth == 0u)
    {
        return JXSV_MEDIA_DEPTH;
    }
    if (is_present(parameters, JXSV_MEDIA_WIDTH) &&
        (parameters->width == 0u || parameters->width > JXSV_MAXIMUM_DIMENSION))
    {
        return JXSV_MEDIA_WIDTH;
    }
    if (is_present(parameters, JXSV_MEDIA_HEIGHT) &&
        (parameters->height == 0u || parameters->height > JXSV_MAXIMUM_DIMENSION))
    {
        return JXSV_MEDIA_HEIGHT;
    }
    if (is_present(parameters, JXSV_MEDIA_EXACTFRAMERATE) &&
        (parameters->frame_rate_numerator == 0u || parameters->frame_rate_denominator == 0u))
    {
        return JXSV_MEDIA_EXACTFRAMERATE;
    }
    return 0u;
}

/* The first parameter given with a code that has no name, or 0. */
static uint32_t first_unnamed_value(const jxsv_media_parameters *parameters)
{
    if (is_present(parameters, JXSV_MEDIA_PROFILE) && profile_name(parameters->profile) == NULL)
    {
        return JXSV_MEDIA_PROFILE;
    }
    if (is_present(parameters, JXSV_MEDIA_LEVEL) && level_name(parameters->level) == NULL)
    {
        return JXSV_MEDIA_LEVEL;
    }
    if (is_present(parameters, JXSV_MEDIA_SUBLEVEL) && sublevel_name(parameters->sublevel) == NULL)
    {
        return JXSV_MEDIA_SUBLEVEL;
    }
    if (is_present(parameters, JXSV_MEDIA_SAMPLING) &&
        (size_t)parameters->sampling >= COUNT_OF(sampling_names))
    {
        return JXSV_MEDIA_SAMPLING;
    }
    if (is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
        (size_t)parameters->colorimetry >= COUNT_OF(color_names))
    {
        return JXSV_MEDIA_COLORIMETRY;
    }
    if (is_present(parameters, JXSV_MEDIA_TCS) && (size_t)parameters->tcs >= COUNT_OF(tcs_names))
    {
        return JXSV_MEDIA_TCS;
    }
    if (is_present(parameters, JXSV_MEDIA_RANGE) &&
        (size_t)parameters->range >= COUNT_OF(range_names))
    {
        return JXSV_MEDIA_RANGE;
    }
    return 0u;
}

/* Checks a parsed or constructed parameter set against RFC 9134 section 7.1. `fault` may be
 * NULL. */
static jxsv_status check_parameters(const jxsv_media_parameters *parameters,
                                    jxsv_media_fault *fault)
{
    jxsv_media_parameters assumed;
    uint32_t bit;

    if ((parameters->present & ~JXSV_MEDIA_PRESENT_BITS) != 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                      parameters->present & ~JXSV_MEDIA_PRESENT_BITS);
    }
    /* Section 7.1 requires rate too, but section 8.1 carries it in a=rtpmap rather than in
     * a=fmtp, so only packetmode is required in the parameter list. */
    if (!is_present(parameters, JXSV_MEDIA_PACKETMODE))
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_PACKETMODE,
                      JXSV_MEDIA_PACKETMODE);
    }
    bit = first_value_out_of_range(parameters);
    if (bit != 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_OUT_OF_RANGE, bit);
    }
    if (is_present(parameters, JXSV_MEDIA_SEGMENTED) &&
        !is_present(parameters, JXSV_MEDIA_INTERLACE))
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                      JXSV_MEDIA_FAULT_SEGMENTED_NEEDS_INTERLACE, JXSV_MEDIA_SEGMENTED);
    }
    bit = first_unnamed_value(parameters);
    if (bit != 0u)
    {
        /* A profile, level, or sublevel code without a name is reserved in ISO/IEC 21122-2; an
         * enumerator past its table is not a value at all. */
        const jxsv_status status =
            (bit & (JXSV_MEDIA_PROFILE | JXSV_MEDIA_LEVEL | JXSV_MEDIA_SUBLEVEL)) != 0u
                ? JXSV_STATUS_RESERVED_VALUE
                : JXSV_STATUS_FIELD_OUT_OF_RANGE;
        return refuse(fault, status, JXSV_MEDIA_FAULT_UNDEFINED_NAME, bit);
    }
    if (is_present(parameters, JXSV_MEDIA_EXACTFRAMERATE) &&
        parameters->frame_rate_denominator != 1u &&
        (parameters->frame_rate_numerator % parameters->frame_rate_denominator == 0u ||
         gcd_u32(parameters->frame_rate_numerator, parameters->frame_rate_denominator) != 1u))
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_UNREDUCED_RATIO,
                      JXSV_MEDIA_EXACTFRAMERATE);
    }
    assumed = with_assumed_values(parameters);
    if (assumed.transmode == 0u && assumed.packetmode == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                      JXSV_MEDIA_FAULT_OUT_OF_ORDER_NEEDS_SLICE, JXSV_MEDIA_TRANSMODE);
    }
    /* Only an explicit RANGE is FULLPROTECT, so the fault is that entry's. */
    if (is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
        parameters->colorimetry == JXSV_MEDIA_COLOR_BT2100 &&
        assumed.range == JXSV_MEDIA_RANGE_FULLPROTECT)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                      JXSV_MEDIA_FAULT_RANGE_NOT_WITH_COLORIMETRY, JXSV_MEDIA_RANGE);
    }
    return JXSV_STATUS_OK;
}

static jxsv_status parse_named_u16(const char *text, size_t size, const name_u16 *names,
                                   size_t count, uint16_t *value)
{
    size_t index;

    for (index = 0u; index < count; ++index)
    {
        if (value_equal(text, size, names[index].name))
        {
            *value = names[index].value;
            return JXSV_STATUS_OK;
        }
    }
    return JXSV_STATUS_RESERVED_VALUE;
}

static jxsv_status parse_named_u8(const char *text, size_t size, const name_u8 *names, size_t count,
                                  uint8_t *value)
{
    size_t index;

    for (index = 0u; index < count; ++index)
    {
        if (value_equal(text, size, names[index].name))
        {
            *value = names[index].value;
            return JXSV_STATUS_OK;
        }
    }
    return JXSV_STATUS_RESERVED_VALUE;
}

static jxsv_status parse_enum(const char *text, size_t size, const char *const *names, size_t count,
                              uint32_t *value)
{
    size_t index;

    for (index = 0u; index < count; ++index)
    {
        if (value_equal(text, size, names[index]))
        {
            *value = (uint32_t)index;
            return JXSV_STATUS_OK;
        }
    }
    return JXSV_STATUS_RESERVED_VALUE;
}

/* The presence bit of a parameter name; 0 for a name RFC 9134 7.1 does not define. */
static uint32_t parameter_bit(const char *name, size_t name_size)
{
    size_t index;

    for (index = 0u; index < PARAMETER_COUNT; ++index)
    {
        if (name_equal(name, name_size, parameter_names[index].name))
        {
            return parameter_names[index].bit;
        }
    }
    return 0u;
}

/* Reads the value of rate, packetmode, transmode, depth, width, or height. rate is only
 * checked: section 8.1 carries it in a=rtpmap, and it has one legal value. */
static jxsv_status parse_number_value(jxsv_media_parameters *parameters, uint32_t bit,
                                      const char *value, size_t value_size, jxsv_media_fault *fault)
{
    uint32_t maximum = 1u;
    uint32_t number = 0u;
    jxsv_status status;

    if (bit == JXSV_MEDIA_RATE)
    {
        maximum = UINT32_MAX;
    }
    else if (bit == JXSV_MEDIA_DEPTH)
    {
        maximum = UINT8_MAX;
    }
    else if (bit == JXSV_MEDIA_WIDTH || bit == JXSV_MEDIA_HEIGHT)
    {
        maximum = JXSV_MAXIMUM_DIMENSION;
    }
    status = parse_unsigned(value, value_size, maximum, &number, fault, bit);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    switch (bit)
    {
    case JXSV_MEDIA_RATE:
        if (number != JXSV_RTP_CLOCK_RATE)
        {
            return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
                          bit);
        }
        break;
    case JXSV_MEDIA_PACKETMODE:
        parameters->packetmode = (uint8_t)number;
        break;
    case JXSV_MEDIA_TRANSMODE:
        parameters->transmode = (uint8_t)number;
        break;
    case JXSV_MEDIA_DEPTH:
        parameters->depth = (uint8_t)number;
        break;
    case JXSV_MEDIA_WIDTH:
        parameters->width = (uint16_t)number;
        break;
    default:
        parameters->height = (uint16_t)number;
        break;
    }
    return JXSV_STATUS_OK;
}

/* Reads the value of profile, level, sublevel, sampling, colorimetry, TCS, or RANGE. */
static jxsv_status parse_name_value(jxsv_media_parameters *parameters, uint32_t bit,
                                    const char *value, size_t value_size, jxsv_media_fault *fault)
{
    uint32_t index = 0u;
    jxsv_status status;

    switch (bit)
    {
    case JXSV_MEDIA_PROFILE:
        status =
            parse_named_u16(value, value_size, profiles, COUNT_OF(profiles), &parameters->profile);
        break;
    case JXSV_MEDIA_LEVEL:
        status = parse_named_u8(value, value_size, levels, COUNT_OF(levels), &parameters->level);
        break;
    case JXSV_MEDIA_SUBLEVEL:
        status = parse_named_u8(value, value_size, sublevels, COUNT_OF(sublevels),
                                &parameters->sublevel);
        break;
    case JXSV_MEDIA_SAMPLING:
        status = parse_enum(value, value_size, sampling_names, COUNT_OF(sampling_names), &index);
        parameters->sampling = (jxsv_media_sampling)index;
        break;
    case JXSV_MEDIA_COLORIMETRY:
        status = parse_enum(value, value_size, color_names, COUNT_OF(color_names), &index);
        parameters->colorimetry = (jxsv_media_colorimetry)index;
        break;
    case JXSV_MEDIA_TCS:
        status = parse_enum(value, value_size, tcs_names, COUNT_OF(tcs_names), &index);
        parameters->tcs = (jxsv_media_tcs)index;
        break;
    case JXSV_MEDIA_RANGE:
        status = parse_enum(value, value_size, range_names, COUNT_OF(range_names), &index);
        parameters->range = (jxsv_media_range)index;
        break;
    default: /* parse_value passes only these seven; any other bit names no value. */
        status = JXSV_STATUS_RESERVED_VALUE;
        break;
    }
    if (status == JXSV_STATUS_OK)
    {
        return JXSV_STATUS_OK;
    }
    if (value_size == 0u)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE, bit);
    }
    return refuse(fault, status, JXSV_MEDIA_FAULT_UNDEFINED_NAME, bit);
}

static jxsv_status parse_value(jxsv_media_parameters *parameters, uint32_t bit, const char *value,
                               size_t value_size, jxsv_media_fault *fault)
{
    switch (bit)
    {
    case JXSV_MEDIA_RATE:
    case JXSV_MEDIA_PACKETMODE:
    case JXSV_MEDIA_TRANSMODE:
    case JXSV_MEDIA_DEPTH:
    case JXSV_MEDIA_WIDTH:
    case JXSV_MEDIA_HEIGHT:
        return parse_number_value(parameters, bit, value, value_size, fault);
    case JXSV_MEDIA_EXACTFRAMERATE:
        return parse_rational(value, value_size, &parameters->frame_rate_numerator,
                              &parameters->frame_rate_denominator, fault);
    default:
        return parse_name_value(parameters, bit, value, value_size, fault);
    }
}

static jxsv_status parse_parameter(jxsv_media_parameters *parameters, uint32_t bit,
                                   const char *value, size_t value_size, int has_value,
                                   jxsv_media_fault *fault)
{
    if (bit == 0u)
    {
        return JXSV_STATUS_OK; /* RFC 9134 requires unknown parameters to be ignored. */
    }
    /* RFC 6838 4.3: a parameter given twice is an error. */
    if (is_present(parameters, bit))
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_REPEATED, bit);
    }
    parameters->present |= bit;
    if (bit == JXSV_MEDIA_INTERLACE || bit == JXSV_MEDIA_SEGMENTED)
    {
        return has_value ? refuse(fault, JXSV_STATUS_INVALID_COMBINATION,
                                  JXSV_MEDIA_FAULT_UNEXPECTED_VALUE, bit)
                         : JXSV_STATUS_OK;
    }
    if (!has_value)
    {
        return refuse(fault, JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE, bit);
    }
    return parse_value(parameters, bit, value, value_size, fault);
}

static size_t bit_index(uint32_t bit)
{
    size_t index = 0u;

    while (index < 32u && (bit & (UINT32_C(1) << index)) == 0u)
    {
        ++index;
    }
    return index;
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
    jxsv_status status = JXSV_STATUS_OK;

    if (input == NULL || parameters == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    while (start < input_size)
    {
        size_t end = start;
        size_t equal = SIZE_MAX;
        size_t name_start;
        size_t name_end;
        size_t value_start;
        size_t value_end;
        size_t entry_end;
        uint32_t bit;

        while (end < input_size && input[end] != ';')
        {
            if (input[end] == '=' && equal == SIZE_MAX)
            {
                equal = end;
            }
            ++end;
        }
        name_start = start;
        name_end = equal == SIZE_MAX ? end : equal;
        while (name_start < name_end && ascii_space((unsigned char)input[name_start]))
        {
            ++name_start;
        }
        while (name_end > name_start && ascii_space((unsigned char)input[name_end - 1u]))
        {
            --name_end;
        }
        value_start = equal == SIZE_MAX ? end : equal + 1u;
        value_end = end;
        while (value_start < value_end && ascii_space((unsigned char)input[value_start]))
        {
            ++value_start;
        }
        while (value_end > value_start && ascii_space((unsigned char)input[value_end - 1u]))
        {
            --value_end;
        }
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
        bit = parameter_bit(input + name_start, name_end - name_start);
        status = parse_parameter(&parsed, bit, input + value_start, value_end - value_start,
                                 equal != SIZE_MAX, &found);
        if (status != JXSV_STATUS_OK)
        {
            found.offset = name_start;
            found.size = entry_end - name_start;
            break;
        }
        if (bit != 0u)
        {
            entry_offset[bit_index(bit)] = name_start;
            entry_size[bit_index(bit)] = entry_end - name_start;
        }
        start = end + 1u;
    }
    if (status == JXSV_STATUS_OK)
    {
        /* rate is read only to check it is 90000 and given once; it adds nothing to a=rtpmap. */
        parsed.present &= ~(uint32_t)JXSV_MEDIA_RATE;
        status = check_parameters(&parsed, &found);
        if (status != JXSV_STATUS_OK && found.parameter != 0u &&
            bit_index(found.parameter) < PARAMETER_COUNT)
        {
            found.offset = entry_offset[bit_index(found.parameter)];
            found.size = entry_size[bit_index(found.parameter)];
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
    *parameters = with_assumed_values(&parsed);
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
    *name = parameter_names[index].name;
    *parameter = parameter_names[index].bit;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_media_parameter_value(uint32_t parameter, size_t index, const char **name,
                                       uint32_t *code)
{
    const char *const *names = NULL;
    size_t count = 0u;

    if (name == NULL || code == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    switch (parameter)
    {
    case JXSV_MEDIA_PROFILE:
        if (index >= COUNT_OF(profiles))
        {
            return JXSV_STATUS_DONE;
        }
        *name = profiles[index].name;
        *code = profiles[index].value;
        return JXSV_STATUS_OK;
    case JXSV_MEDIA_LEVEL:
        if (index >= COUNT_OF(levels))
        {
            return JXSV_STATUS_DONE;
        }
        *name = levels[index].name;
        *code = levels[index].value;
        return JXSV_STATUS_OK;
    case JXSV_MEDIA_SUBLEVEL:
        if (index >= COUNT_OF(sublevels))
        {
            return JXSV_STATUS_DONE;
        }
        *name = sublevels[index].name;
        *code = sublevels[index].value;
        return JXSV_STATUS_OK;
    case JXSV_MEDIA_SAMPLING:
        names = sampling_names;
        count = COUNT_OF(sampling_names);
        break;
    case JXSV_MEDIA_COLORIMETRY:
        names = color_names;
        count = COUNT_OF(color_names);
        break;
    case JXSV_MEDIA_TCS:
        names = tcs_names;
        count = COUNT_OF(tcs_names);
        break;
    case JXSV_MEDIA_RANGE:
        names = range_names;
        count = COUNT_OF(range_names);
        break;
    default:
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (index >= count)
    {
        return JXSV_STATUS_DONE;
    }
    *name = names[index];
    *code = (uint32_t)index;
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

/* Appends `;name=value`, or `;name` for a flag, whose value is NULL. */
static void write_named_parameter(text_writer *writer, const char *name, const char *value)
{
    write_text(writer, ";");
    write_text(writer, name);
    if (value != NULL)
    {
        write_text(writer, "=");
        write_text(writer, value);
    }
}

static void write_numeric_parameter(text_writer *writer, const char *name, uint32_t value)
{
    write_named_parameter(writer, name, "");
    write_unsigned(writer, value);
}

/* Writes, or with writer->text NULL counts, the parameter list of a checked parameter set. */
static void write_parameters(text_writer *writer, const jxsv_media_parameters *parameters)
{
    /* packetmode is required, so it opens the list. rate is not written: RFC 9134 section 8.1
     * carries it in a=rtpmap. */
    write_text(writer, "packetmode=");
    write_unsigned(writer, parameters->packetmode);
    if (is_present(parameters, JXSV_MEDIA_TRANSMODE))
    {
        write_numeric_parameter(writer, "transmode", parameters->transmode);
    }
    if (is_present(parameters, JXSV_MEDIA_PROFILE))
    {
        write_named_parameter(writer, "profile", profile_name(parameters->profile));
    }
    if (is_present(parameters, JXSV_MEDIA_LEVEL))
    {
        write_named_parameter(writer, "level", level_name(parameters->level));
    }
    if (is_present(parameters, JXSV_MEDIA_SUBLEVEL))
    {
        write_named_parameter(writer, "sublevel", sublevel_name(parameters->sublevel));
    }
    if (is_present(parameters, JXSV_MEDIA_DEPTH))
    {
        write_numeric_parameter(writer, "depth", parameters->depth);
    }
    if (is_present(parameters, JXSV_MEDIA_WIDTH))
    {
        write_numeric_parameter(writer, "width", parameters->width);
    }
    if (is_present(parameters, JXSV_MEDIA_HEIGHT))
    {
        write_numeric_parameter(writer, "height", parameters->height);
    }
    if (is_present(parameters, JXSV_MEDIA_EXACTFRAMERATE))
    {
        /* RFC 9134 section 7.1 writes an integer rate as one number. */
        write_numeric_parameter(writer, "exactframerate", parameters->frame_rate_numerator);
        if (parameters->frame_rate_denominator != 1u)
        {
            write_text(writer, "/");
            write_unsigned(writer, parameters->frame_rate_denominator);
        }
    }
    if (is_present(parameters, JXSV_MEDIA_INTERLACE))
    {
        write_named_parameter(writer, "interlace", NULL);
    }
    if (is_present(parameters, JXSV_MEDIA_SEGMENTED))
    {
        write_named_parameter(writer, "segmented", NULL);
    }
    if (is_present(parameters, JXSV_MEDIA_SAMPLING))
    {
        write_named_parameter(writer, "sampling", sampling_names[parameters->sampling]);
    }
    if (is_present(parameters, JXSV_MEDIA_COLORIMETRY))
    {
        write_named_parameter(writer, "colorimetry", color_names[parameters->colorimetry]);
    }
    if (is_present(parameters, JXSV_MEDIA_TCS))
    {
        write_named_parameter(writer, "TCS", tcs_names[parameters->tcs]);
    }
    if (is_present(parameters, JXSV_MEDIA_RANGE))
    {
        write_named_parameter(writer, "RANGE", range_names[parameters->range]);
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

int jxsv_media_parameters_equal(const jxsv_media_parameters *left,
                                const jxsv_media_parameters *right)
{
    jxsv_media_parameters given_left;
    jxsv_media_parameters given_right;

    if (left == NULL || right == NULL || left->present != right->present ||
        check_parameters(left, NULL) != JXSV_STATUS_OK ||
        check_parameters(right, NULL) != JXSV_STATUS_OK)
    {
        return 0;
    }
    given_left = given_values(left);
    given_right = given_values(right);
    return given_left.packetmode == given_right.packetmode &&
           given_left.transmode == given_right.transmode &&
           given_left.profile == given_right.profile && given_left.level == given_right.level &&
           given_left.sublevel == given_right.sublevel && given_left.depth == given_right.depth &&
           given_left.width == given_right.width && given_left.height == given_right.height &&
           given_left.frame_rate_numerator == given_right.frame_rate_numerator &&
           given_left.frame_rate_denominator == given_right.frame_rate_denominator &&
           given_left.sampling == given_right.sampling &&
           given_left.colorimetry == given_right.colorimetry && given_left.tcs == given_right.tcs &&
           given_left.range == given_right.range;
}

jxsv_status jxsv_media_parameters_validate(const jxsv_media_parameters *parameters,
                                           const jxsv_stream_config *config,
                                           const jxsv_picture_segment_metadata *metadata,
                                           uint32_t *mismatches)
{
    jxsv_media_parameters assumed;
    uint32_t mismatch = 0u;
    jxsv_status status;

    if (parameters == NULL || config == NULL || mismatches == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    status = check_parameters(parameters, NULL);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    assumed = with_assumed_values(parameters);
    if (assumed.packetmode != (uint8_t)config->packetization_mode)
    {
        mismatch |= JXSV_MEDIA_PACKETMODE;
    }
    if (assumed.transmode != (uint8_t)config->transmission_mode)
    {
        mismatch |= JXSV_MEDIA_TRANSMODE;
    }
    if (is_present(parameters, JXSV_MEDIA_WIDTH) && assumed.width != config->width)
    {
        mismatch |= JXSV_MEDIA_WIDTH;
    }
    if (is_present(parameters, JXSV_MEDIA_HEIGHT) && assumed.height != config->height)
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
        if (is_present(parameters, JXSV_MEDIA_PROFILE) && assumed.profile != metadata->ppih)
        {
            mismatch |= JXSV_MEDIA_PROFILE;
        }
        if (is_present(parameters, JXSV_MEDIA_LEVEL) &&
            assumed.level != (uint8_t)(metadata->plev >> 8u))
        {
            mismatch |= JXSV_MEDIA_LEVEL;
        }
        if (is_present(parameters, JXSV_MEDIA_SUBLEVEL) &&
            assumed.sublevel != (uint8_t)metadata->plev)
        {
            mismatch |= JXSV_MEDIA_SUBLEVEL;
        }
        if (is_present(parameters, JXSV_MEDIA_DEPTH) &&
            payload_gives_sample_characteristics(metadata) &&
            assumed.depth != metadata->sample_bit_depth)
        {
            mismatch |= JXSV_MEDIA_DEPTH;
        }
        if (is_present(parameters, JXSV_MEDIA_SAMPLING) &&
            payload_gives_sample_characteristics(metadata) &&
            !sampling_matches_metadata(assumed.sampling, metadata->sampling_structure))
        {
            mismatch |= JXSV_MEDIA_SAMPLING;
        }
        if (is_present(parameters, JXSV_MEDIA_COLORIMETRY) &&
            !colorimetry_matches_metadata(assumed.colorimetry, metadata))
        {
            mismatch |= JXSV_MEDIA_COLORIMETRY;
        }
        if (is_present(parameters, JXSV_MEDIA_TCS) && !tcs_matches_metadata(assumed.tcs, metadata))
        {
            mismatch |= JXSV_MEDIA_TCS;
        }
        if (is_present(parameters, JXSV_MEDIA_EXACTFRAMERATE) &&
            payload_gives_frame_rate(metadata) &&
            (uint64_t)assumed.frame_rate_numerator * metadata->frame_rate_denominator !=
                (uint64_t)metadata->frame_rate_numerator * assumed.frame_rate_denominator)
        {
            mismatch |= JXSV_MEDIA_EXACTFRAMERATE;
        }
        if ((assumed.range == JXSV_MEDIA_RANGE_FULL && metadata->full_range == 0u) ||
            (assumed.range == JXSV_MEDIA_RANGE_NARROW && metadata->full_range != 0u))
        {
            mismatch |= JXSV_MEDIA_RANGE;
        }
    }
    *mismatches = mismatch;
    return mismatch == 0u ? JXSV_STATUS_OK : JXSV_STATUS_METADATA_MISMATCH;
}
