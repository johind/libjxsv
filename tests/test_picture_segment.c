// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_check.h"

#include <jxsv/jxsv.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CODESTREAM_CAPACITY 192u
#define PIH_LCOD_OFFSET 10u
#define PIH_PPIH_OFFSET 14u
#define PIH_PLEV_OFFSET 16u
#define PIH_WIDTH_OFFSET 18u
#define PIH_HEIGHT_OFFSET 20u
#define PIH_NC_OFFSET 26u
#define PIH_NG_OFFSET 27u
#define PIH_SS_OFFSET 28u
#define PIH_BW_OFFSET 29u
#define PIH_FQ_BR_OFFSET 30u
#define PIH_FLAGS_OFFSET 31u
#define PIH_WAVELET_OFFSET 32u
#define PIH_CODING_OFFSET 33u
#define CDT_OFFSET 34u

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

static jxsv_picture_segment_metadata default_metadata(void)
{
    jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .frame_rate_numerator = 30000u,
        .frame_rate_denominator = 1001u,
        .interlace_mode = 0u,
        .sample_bit_depth = 10u,
        .sampling_structure = 0u,
        .timecode_hours = 1u,
        .timecode_minutes = 2u,
        .timecode_seconds = 3u,
        .timecode_frames = 4u,
        .ppih = UINT16_C(0x1500),
        .plev = UINT16_C(0x1004),
        .colour_primaries = 1u,
        .transfer_characteristics = 1u,
        .matrix_coefficients = 1u,
        .full_range = 1u,
    };
    return metadata;
}

static int metadata_equal(const jxsv_picture_segment_metadata *left,
                          const jxsv_picture_segment_metadata *right)
{
    return left->maximum_bitrate_mbps == right->maximum_bitrate_mbps &&
           left->frame_rate_numerator == right->frame_rate_numerator &&
           left->frame_rate_denominator == right->frame_rate_denominator &&
           left->interlace_mode == right->interlace_mode &&
           left->sample_bit_depth == right->sample_bit_depth &&
           left->sampling_structure == right->sampling_structure &&
           left->timecode_hours == right->timecode_hours &&
           left->timecode_minutes == right->timecode_minutes &&
           left->timecode_seconds == right->timecode_seconds &&
           left->timecode_frames == right->timecode_frames && left->ppih == right->ppih &&
           left->plev == right->plev && left->colour_primaries == right->colour_primaries &&
           left->transfer_characteristics == right->transfer_characteristics &&
           left->matrix_coefficients == right->matrix_coefficients &&
           left->full_range == right->full_range &&
           left->has_buffer_model == right->has_buffer_model &&
           left->buffer_model.type == right->buffer_model.type &&
           left->buffer_model.horizontal_blanking_coefficient_groups ==
               right->buffer_model.horizontal_blanking_coefficient_groups &&
           left->buffer_model.vertical_blanking_coefficient_groups ==
               right->buffer_model.vertical_blanking_coefficient_groups &&
           left->has_mastering_display == right->has_mastering_display &&
           memcmp(&left->mastering_display, &right->mastering_display,
                  sizeof(left->mastering_display)) == 0 &&
           left->has_transport_parameters == right->has_transport_parameters &&
           left->transport_parameters.slices_per_processing_unit ==
               right->transport_parameters.slices_per_processing_unit &&
           left->transport_parameters.parallel_processing_units ==
               right->transport_parameters.parallel_processing_units;
}

static size_t make_codestream(uint8_t *output, size_t capacity,
                              const jxsv_picture_segment_metadata *metadata, uint16_t width,
                              uint16_t height)
{
    static const uint8_t slice_data[] = {0xdeu, 0xadu, 0xffu, 0x10u, 0xffu,
                                         0x50u, 0xffu, 0x20u, 0xffu, 0x11u};
    uint8_t factors[4];
    size_t component_count;
    size_t band_count;
    size_t offset = 0u;
    size_t pih_offset;
    size_t index;
    int vertical_subsampling = 0;

    switch (metadata->sampling_structure)
    {
    case 0u:
        component_count = 3u;
        factors[0] = 0x11u;
        factors[1] = 0x21u;
        factors[2] = 0x21u;
        break;
    case 1u:
    case 2u:
        component_count = 3u;
        memset(factors, 0x11, 3u);
        break;
    case 4u:
        component_count = 4u;
        factors[0] = 0x11u;
        factors[1] = 0x21u;
        factors[2] = 0x21u;
        factors[3] = 0x11u;
        break;
    case 5u:
    case 6u:
        component_count = 4u;
        memset(factors, 0x11, 4u);
        break;
    case 3u:
        component_count = 3u;
        factors[0] = 0x11u;
        factors[1] = 0x22u;
        factors[2] = 0x22u;
        vertical_subsampling = 1;
        break;
    default:
        return 0u;
    }
    /* NL,x=1 and NL,y=0 give two bands per component. 4:2:0 needs NL,y=1, which gives four,
     * minus the two filter types each subsampled chroma component lacks (Part 1 B.3 NOTE 3). */
    band_count = vertical_subsampling ? component_count * 4u - 4u : component_count * 2u;
    if (capacity < 54u + component_count * 4u + band_count * 2u + sizeof(slice_data))
    {
        return 0u;
    }

    write_u16(output + offset, UINT16_C(0xff10));
    offset += 2u;
    write_u16(output + offset, UINT16_C(0xff50));
    write_u16(output + offset + 2u, vertical_subsampling ? 3u : 2u);
    offset += 4u;
    if (vertical_subsampling)
    {
        output[offset++] = 0x08u; /* cap[4]: a component with sy > 1 is present. */
    }
    pih_offset = offset;
    write_u16(output + offset, UINT16_C(0xff12));
    write_u16(output + offset + 2u, 26u);
    write_u32(output + offset + 4u, 0u);
    write_u16(output + offset + 8u, metadata->ppih);
    write_u16(output + offset + 10u, metadata->plev);
    write_u16(output + offset + 12u, width);
    write_u16(output + offset + 14u, height);
    write_u16(output + offset + 16u, 0u);
    write_u16(output + offset + 18u, 16u);
    output[offset + 20u] = (uint8_t)component_count;
    output[offset + 21u] = 4u;
    output[offset + 22u] = 8u;
    output[offset + 23u] = 20u;
    output[offset + 24u] = 0x84u;
    output[offset + 25u] = 0u;
    output[offset + 26u] = vertical_subsampling ? 0x11u : 0x10u;
    output[offset + 27u] = 0u;
    offset += 28u;

    write_u16(output + offset, UINT16_C(0xff13));
    write_u16(output + offset + 2u, (uint16_t)(2u + component_count * 2u));
    offset += 4u;
    for (index = 0u; index < component_count; ++index)
    {
        output[offset++] = metadata->sample_bit_depth;
        output[offset++] = factors[index];
    }

    write_u16(output + offset, UINT16_C(0xff14));
    write_u16(output + offset + 2u, (uint16_t)(2u + band_count * 2u));
    offset += 4u;
    memset(output + offset, 0, band_count * 2u);
    offset += band_count * 2u;
    write_u16(output + offset, UINT16_C(0xff20));
    write_u16(output + offset + 2u, 4u);
    write_u16(output + offset + 4u, 0u);
    offset += 6u;
    memcpy(output + offset, slice_data, sizeof(slice_data));
    offset += sizeof(slice_data);
    write_u16(output + offset, UINT16_C(0xff11));
    offset += 2u;
    write_u32(output + pih_offset + 4u, (uint32_t)offset);
    return offset;
}

static int hex_value(char value)
{
    if (value >= '0' && value <= '9')
    {
        return value - '0';
    }
    value = (char)tolower((unsigned char)value);
    return value >= 'a' && value <= 'f' ? value - 'a' + 10 : -1;
}

static int parse_hex(const char *text, uint8_t *bytes, size_t capacity, size_t *size)
{
    size_t length = strlen(text);
    size_t index;

    if ((length & 1u) != 0u || length / 2u > capacity)
    {
        return 1;
    }
    for (index = 0u; index < length / 2u; ++index)
    {
        int high = hex_value(text[index * 2u]);
        int low = hex_value(text[index * 2u + 1u]);
        if (high < 0 || low < 0)
        {
            return 1;
        }
        bytes[index] = (uint8_t)((high << 4) | low);
    }
    *size = length / 2u;
    return 0;
}

static int test_vectors(void)
{
    FILE *file = fopen(JXSV_PICTURE_SEGMENT_VECTORS, "r");
    char line[1024];
    unsigned int line_number = 0u;
    unsigned int vector_count = 0u;

    CHECK(file != NULL);
    while (fgets(line, sizeof(line), file) != NULL)
    {
        char name[64];
        char prefix_text[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE * 2u + 1u];
        char codestream_text[CODESTREAM_CAPACITY * 2u + 1u];
        unsigned long bitrate;
        unsigned long rate_numerator;
        unsigned long rate_denominator;
        unsigned int interlace_mode;
        unsigned int bit_depth;
        unsigned int sampling;
        unsigned int hours;
        unsigned int minutes;
        unsigned int seconds;
        unsigned int frames;
        unsigned int ppih;
        unsigned int plev;
        unsigned int primaries;
        unsigned int transfer;
        unsigned int matrix;
        unsigned int full_range;
        uint8_t expected[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE];
        uint8_t codestream[CODESTREAM_CAPACITY];
        uint8_t output[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
        size_t expected_size = 0u;
        size_t codestream_size = 0u;
        size_t written = 0u;
        jxsv_picture_segment_metadata metadata;
        jxsv_picture_segment_metadata parsed = {0};
        jxsv_codestream_view view = {0};

        line[strcspn(line, "\r\n")] = '\0';
        ++line_number;
        if (line_number == 1u)
        {
            CHECK(
                strcmp(line,
                       "id,brat,rate_numerator,rate_denominator,interlace_mode,bit_depth,sampling,"
                       "hours,minutes,seconds,frames,ppih,plev,primaries,transfer,matrix,"
                       "full_range,prefix,codestream") == 0);
            continue;
        }
        CHECK(sscanf(
                  line, "%63[^,],%lu,%lu,%lu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%120[^,],%384s",
                  name, &bitrate, &rate_numerator, &rate_denominator, &interlace_mode, &bit_depth,
                  &sampling, &hours, &minutes, &seconds, &frames, &ppih, &plev, &primaries,
                  &transfer, &matrix, &full_range, prefix_text, codestream_text) == 19);
        CHECK(bitrate <= UINT32_MAX && rate_numerator <= UINT32_MAX &&
              rate_denominator <= UINT32_MAX &&
              parse_hex(prefix_text, expected, sizeof(expected), &expected_size) == 0 &&
              expected_size == sizeof(expected) &&
              parse_hex(codestream_text, codestream, sizeof(codestream), &codestream_size) == 0);
        metadata = (jxsv_picture_segment_metadata){
            (uint32_t)bitrate,
            (uint32_t)rate_numerator,
            (uint32_t)rate_denominator,
            (uint8_t)interlace_mode,
            (uint8_t)bit_depth,
            (uint8_t)sampling,
            (uint8_t)hours,
            (uint8_t)minutes,
            (uint8_t)seconds,
            (uint8_t)frames,
            (uint16_t)ppih,
            (uint16_t)plev,
            (uint16_t)primaries,
            (uint16_t)transfer,
            (uint16_t)matrix,
            (uint8_t)full_range,
            0u,
            {0},
            0u,
            {0},
            0u,
            {0},
        };
        CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, output,
                                         sizeof(output), &written) == JXSV_STATUS_OK);
        CHECK(written == JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + codestream_size &&
              memcmp(output, expected, sizeof(expected)) == 0 &&
              memcmp(output + sizeof(expected), codestream, codestream_size) == 0);
        CHECK(jxsv_picture_segment_parse(output, written, &parsed, &view) == JXSV_STATUS_OK);
        CHECK(metadata_equal(&metadata, &parsed) && view.data == output + sizeof(expected) &&
              view.size == codestream_size && memcmp(view.data, codestream, codestream_size) == 0);
        ++vector_count;
    }
    CHECK(ferror(file) == 0 && fclose(file) == 0 && vector_count == 6u);
    return 0;
}

static int build_and_parse_rate(uint32_t numerator, uint32_t denominator,
                                uint32_t expected_numerator, uint32_t expected_denominator)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed = {0};
    jxsv_codestream_view view = {0};
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t codestream_size;
    size_t written = 0u;

    metadata.frame_rate_numerator = numerator;
    metadata.frame_rate_denominator = denominator;
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1280u, 720u);
    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK);
    CHECK(parsed.frame_rate_numerator == expected_numerator &&
          parsed.frame_rate_denominator == expected_denominator);
    return 0;
}

static int expect_build_error(const jxsv_picture_segment_metadata *metadata,
                              const uint8_t *codestream, size_t codestream_size,
                              jxsv_status expected);

static int test_frame_rates(void)
{
    CHECK(build_and_parse_rate(24u, 1u, 24u, 1u) == 0);
    CHECK(build_and_parse_rate(24000u, 1001u, 24000u, 1001u) == 0);
    CHECK(build_and_parse_rate(30000u, 1001u, 30000u, 1001u) == 0);
    CHECK(build_and_parse_rate(60000u, 1001u, 60000u, 1001u) == 0);
    CHECK(build_and_parse_rate(48u, 2u, 24u, 1u) == 0);
    CHECK(build_and_parse_rate(48000u, 2002u, 24000u, 1001u) == 0);
    CHECK(build_and_parse_rate(2000u, 143u, 14000u, 1001u) == 0);
    /* frat holds the rate, or the rate times 1.001, in 16 bits (ISO/IEC 21122-3 A.5.3.2). */
    CHECK(build_and_parse_rate(1u, 1u, 1u, 1u) == 0);
    CHECK(build_and_parse_rate(1000u, 1001u, 1000u, 1001u) == 0);
    CHECK(build_and_parse_rate(65535u, 1u, 65535u, 1u) == 0);
    CHECK(build_and_parse_rate(65535000u, 1001u, 65535000u, 1001u) == 0);
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        uint8_t codestream[CODESTREAM_CAPACITY];
        const size_t size = make_codestream(codestream, sizeof(codestream), &metadata, 1280u, 720u);

        CHECK(size != 0u);
        metadata.frame_rate_numerator = 65536u;
        metadata.frame_rate_denominator = 1u;
        CHECK(expect_build_error(&metadata, codestream, size, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
        metadata.frame_rate_numerator = 65536000u;
        metadata.frame_rate_denominator = 1001u;
        CHECK(expect_build_error(&metadata, codestream, size, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    }
    return 0;
}

static int test_interlace_modes(void)
{
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    size_t codestream_size;
    size_t written;
    uint8_t mode;

    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 540u);
    CHECK(codestream_size != 0u);
    for (mode = 1u; mode <= 2u; ++mode)
    {
        metadata.interlace_mode = mode;
        CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                         sizeof(segment), &written) == JXSV_STATUS_OK);
        CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
              parsed.interlace_mode == mode);
    }
    return 0;
}

static int expect_build_error(const jxsv_picture_segment_metadata *metadata,
                              const uint8_t *codestream, size_t codestream_size,
                              jxsv_status expected)
{
    uint8_t output[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t unchanged[sizeof(output)];
    size_t written = 123u;

    memset(output, 0xa5, sizeof(output));
    memcpy(unchanged, output, sizeof(output));
    CHECK(jxsv_picture_segment_build(metadata, codestream, codestream_size, output, sizeof(output),
                                     &written) == expected);
    CHECK(written == 123u && memcmp(output, unchanged, sizeof(output)) == 0);
    return 0;
}

/* The codestream has the structure payload mapping reads: the builder and the parser accept it,
 * and jxsv_picture_segment_check, which checks what a decoder relies on, reports expected. */
static int expect_check(const uint8_t *codestream, size_t codestream_size,
                        const jxsv_picture_segment_metadata *metadata, jxsv_status expected)
{
    const size_t capacity = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + codestream_size;
    uint8_t *segment = malloc(capacity);
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    size_t written = 0u;
    int built;

    CHECK(segment != NULL);
    built = jxsv_picture_segment_build(metadata, codestream, codestream_size, segment, capacity,
                                       &written) == JXSV_STATUS_OK &&
            jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
            jxsv_picture_segment_check(segment, written) == expected;
    free(segment);
    CHECK(built);
    return 0;
}

static int test_builder_errors(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t output[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t unchanged[sizeof(output)];
    size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    size_t written = 123u;
    size_t required = 456u;

    CHECK(codestream_size != 0u);
    memset(output, 0xa5, sizeof(output));
    memcpy(unchanged, output, sizeof(output));
    CHECK(jxsv_picture_segment_size(&metadata, codestream_size, &required) == JXSV_STATUS_OK &&
          required == JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + codestream_size);
    CHECK(jxsv_picture_segment_size(&metadata, SIZE_MAX - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE,
                                    &required) == JXSV_STATUS_OK &&
          required == SIZE_MAX);
    CHECK(jxsv_picture_segment_size(&metadata, 0u, &required) == JXSV_STATUS_INVALID_ARGUMENT &&
          required == SIZE_MAX);
    CHECK(jxsv_picture_segment_size(&metadata,
                                    SIZE_MAX - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 1u,
                                    &required) == JXSV_STATUS_LIMIT_EXCEEDED &&
          required == SIZE_MAX);
    CHECK(jxsv_picture_segment_size(&metadata, 1u, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_size(NULL, 1u, &required) == JXSV_STATUS_INVALID_ARGUMENT &&
          required == SIZE_MAX);

    CHECK(jxsv_picture_segment_build(NULL, codestream, codestream_size, output, sizeof(output),
                                     &written) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_build(&metadata, NULL, codestream_size, output, sizeof(output),
                                     &written) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, 0u, output, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, NULL, sizeof(output),
                                     &written) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, output, sizeof(output),
                                     NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(
        jxsv_picture_segment_build(&metadata, codestream, codestream_size, output,
                                   JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + codestream_size - 1u,
                                   &written) == JXSV_STATUS_BUFFER_TOO_SMALL);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, SIZE_MAX, output, sizeof(output),
                                     &written) == JXSV_STATUS_LIMIT_EXCEEDED);
    CHECK(written == 123u && memcmp(output, unchanged, sizeof(output)) == 0);

#define CHECK_METADATA_ERROR(member, value, expected)                                              \
    do                                                                                             \
    {                                                                                              \
        metadata = default_metadata();                                                             \
        metadata.member = (value);                                                                 \
        CHECK(expect_build_error(&metadata, codestream, codestream_size, (expected)) == 0);        \
    } while (0)
    CHECK_METADATA_ERROR(maximum_bitrate_mbps, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(frame_rate_numerator, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(frame_rate_denominator, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    metadata = default_metadata();
    metadata.frame_rate_numerator = 25u;
    metadata.frame_rate_denominator = 2u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_INVALID_COMBINATION) == 0);
    metadata = default_metadata();
    metadata.frame_rate_numerator = 65536u;
    metadata.frame_rate_denominator = 1u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    /* frat's 16-bit rate field holds the rate times 1001/1000 as well (ISO/IEC 21122-3 A.5.3.2). */
    metadata.frame_rate_numerator = 65536000u;
    metadata.frame_rate_denominator = 1001u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    CHECK_METADATA_ERROR(interlace_mode, 3u, JXSV_STATUS_FIELD_OUT_OF_RANGE);

    CHECK_METADATA_ERROR(sample_bit_depth, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(sample_bit_depth, 17u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    metadata = default_metadata();
    metadata.sampling_structure = 3u;
    CHECK(expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_UNSUPPORTED_PROFILE) ==
          0);
    CHECK_METADATA_ERROR(sampling_structure, 7u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_METADATA_ERROR(sampling_structure, 8u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_METADATA_ERROR(timecode_hours, 24u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_minutes, 60u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_seconds, 60u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_frames, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_frames, 61u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(full_range, 2u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    /* The builder writes jxpl from the metadata, so it must repeat the codestream's PIH. */
    CHECK_METADATA_ERROR(ppih, UINT16_C(0x3540), JXSV_STATUS_INVALID_COMBINATION);
    CHECK_METADATA_ERROR(plev, UINT16_C(0x2004), JXSV_STATUS_INVALID_COMBINATION);
#undef CHECK_METADATA_ERROR
    return 0;
}

static int build_default(uint8_t *segment, size_t capacity, size_t *size)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);

    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment, capacity,
                                     size) == JXSV_STATUS_OK);
    return 0;
}

static int expect_parse_error(const uint8_t *input, size_t input_size, jxsv_status expected)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    const jxsv_picture_segment_metadata unchanged = metadata;
    jxsv_codestream_view view = {(const uint8_t *)(uintptr_t)1u, 99u};
    const jxsv_codestream_view unchanged_view = view;

    CHECK(expected != JXSV_STATUS_OK &&
          jxsv_picture_segment_parse(input, input_size, &metadata, &view) == expected);
    CHECK(metadata_equal(&metadata, &unchanged) && view.data == unchanged_view.data &&
          view.size == unchanged_view.size);
    return 0;
}

static int test_parser_errors(void)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t malformed[sizeof(segment)];
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_codestream_view view = {(const uint8_t *)(uintptr_t)1u, 99u};
    size_t segment_size = 0u;
    size_t size;
    static const size_t length_offsets[] = {0u, 8u, 30u, 42u};
    static const size_t type_offsets[] = {4u, 12u, 34u, 46u};
    size_t index;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    CHECK(jxsv_picture_segment_parse(NULL, segment_size, &metadata, &view) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, NULL, &view) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, NULL) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    for (size = 0u; size <= JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE; ++size)
    {
        CHECK(expect_parse_error(segment, size, JXSV_STATUS_TRUNCATED_INPUT) == 0);
    }
    for (index = 0u; index < sizeof(length_offsets) / sizeof(length_offsets[0]); ++index)
    {
        memcpy(malformed, segment, segment_size);
        malformed[length_offsets[index] + 3u] ^= 1u;
        CHECK(expect_parse_error(malformed, segment_size, JXSV_STATUS_INVALID_COMBINATION) == 0);
    }
    for (index = 0u; index < sizeof(type_offsets) / sizeof(type_offsets[0]); ++index)
    {
        memcpy(malformed, segment, segment_size);
        malformed[type_offsets[index]] ^= 1u;
        CHECK(expect_parse_error(malformed, segment_size, JXSV_STATUS_INVALID_COMBINATION) == 0);
    }
    /* LBox 1 announces XLBox (ISO/IEC 21122-3 A.3.2), which would overrun jpvs after the 12-byte
     * jxpl box. */
    memcpy(malformed, segment, segment_size);
    write_u32(malformed + 30u, 1u);
    CHECK(jxsv_picture_segment_parse(malformed, segment_size, &metadata, &view) ==
          JXSV_STATUS_INVALID_COMBINATION);
    /* schar Sampling_Structure 7 is reserved (A.5.3.2). */
    memcpy(malformed, segment, segment_size);
    write_u16(malformed + 24u, UINT16_C(0x8097));
    CHECK(jxsv_picture_segment_parse(malformed, segment_size, &metadata, &view) ==
          JXSV_STATUS_RESERVED_VALUE);

#define CHECK_MUTATION(offset, value, expected)                                                    \
    do                                                                                             \
    {                                                                                              \
        memcpy(malformed, segment, segment_size);                                                  \
        malformed[(offset)] = (value);                                                             \
        CHECK(expect_parse_error(malformed, segment_size, (expected)) == 0);                       \
    } while (0)
    CHECK_MUTATION(20u, 0xc2u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_MUTATION(24u, (uint8_t)(segment[24] & 0x7fu), JXSV_STATUS_INVALID_COMBINATION);
    CHECK_MUTATION(26u, 24u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_MUTATION(27u, 60u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_MUTATION(28u, 60u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_MUTATION(29u, 61u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_MUTATION(50u, 4u, JXSV_STATUS_RESERVED_VALUE);
#undef CHECK_MUTATION
    /* schar's 4:2:0 is a valid value that this 4:2:2 codestream contradicts: only the
     * opt-in check compares the two. */
    memcpy(malformed, segment, segment_size);
    malformed[25] = (uint8_t)((segment[25] & 0xf0u) | 3u);
    CHECK(jxsv_picture_segment_parse(malformed, segment_size, &metadata, &view) == JXSV_STATUS_OK &&
          metadata.sampling_structure == 3u);
    CHECK(jxsv_picture_segment_check(malformed, segment_size) == JXSV_STATUS_UNSUPPORTED_PROFILE);
    memcpy(malformed, segment, segment_size);
    memset(malformed + 16u, 0, 4u);
    CHECK(expect_parse_error(malformed, segment_size, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    memcpy(malformed, segment, segment_size);
    memset(malformed + 22u, 0, 2u);
    CHECK(expect_parse_error(malformed, segment_size, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    memcpy(malformed, segment, segment_size);
    malformed[20] = 2u;
    malformed[22] = 3u;
    malformed[23] = 0xe9u;
    CHECK(expect_parse_error(malformed, segment_size, JXSV_STATUS_INVALID_COMBINATION) == 0);
    return 0;
}

/* ISO/IEC 21122-3 A.5.3.2 and A.5.4.3: readers ignore PREC and APPROX, and fields that
 * "should be 0" or are reserved for future use are not grounds for rejection. */
static int test_parser_ignores_reserved_fields(void)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata expected;
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_view view;
    size_t segment_size = 0u;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &expected, &view) == JXSV_STATUS_OK);
    segment[21] = 0x5au;                          /* frat Framerate_Reserved */
    segment[24] = (uint8_t)(segment[24] | 0x7fu); /* schar Sample_Reserved */
    segment[51] = 0x80u;                          /* colr PREC */
    segment[52] = 3u;                             /* colr APPROX */
    segment[59] = (uint8_t)(segment[59] | 0x7fu); /* CICP_RESERVED */
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(metadata_equal(&metadata, &expected));
    return 0;
}

static int test_unavailable_timecode(void)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_view view;
    size_t segment_size = 0u;
    size_t index;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    memset(segment + 26u, 0, 4u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(metadata.timecode_hours == 0u && metadata.timecode_minutes == 0u &&
          metadata.timecode_seconds == 0u && metadata.timecode_frames == 0u);

    /* ISO/IEC 21122-3:2019 A.5.3.2 counts frames from 1, but VSF TR-08:2026 8.1.2.5 says a
     * receiver need not use tcod, so parsing accepts frame count 0 with any time. */
    for (index = 0u; index < 3u; ++index)
    {
        memset(segment + 26u, 0, 4u);
        segment[26u + index] = 10u;
        CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
              JXSV_STATUS_OK);
        CHECK(metadata.timecode_hours == (index == 0u ? 10u : 0u) &&
              metadata.timecode_minutes == (index == 1u ? 10u : 0u) &&
              metadata.timecode_seconds == (index == 2u ? 10u : 0u) &&
              metadata.timecode_frames == 0u);
    }
    memset(segment + 26u, 0, 4u);
    segment[26] = 24u;
    CHECK(expect_parse_error(segment, segment_size, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    memset(segment + 26u, 0, 4u);
    segment[29] = 61u;
    CHECK(expect_parse_error(segment, segment_size, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    memset(segment + 26u, 0, 4u);
    segment[29] = 1u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    return 0;
}

/* VSF TR-08:2026 8.1.2.5 lets a sender set tcod to all zeros. Any other time with frame count 0
 * stays outside ISO/IEC 21122-3:2019 A.5.3.2, so the builder refuses it. */
static int test_build_timecode(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    const size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    size_t written = 0u;

    CHECK(codestream_size != 0u);
    metadata.timecode_hours = 0u;
    metadata.timecode_minutes = 0u;
    metadata.timecode_seconds = 0u;
    metadata.timecode_frames = 0u;
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(segment[26] == 0u && segment[27] == 0u && segment[28] == 0u && segment[29] == 0u);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
          metadata_equal(&parsed, &metadata));
    metadata.timecode_hours = 10u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    return 0;
}

static size_t wgt_offset(const uint8_t *codestream)
{
    return CDT_OFFSET + 2u +
           (size_t)((uint16_t)((uint16_t)codestream[CDT_OFFSET + 2u] << 8u) |
                    codestream[CDT_OFFSET + 3u]);
}

static size_t slh_offset(const uint8_t *codestream)
{
    size_t offset = wgt_offset(codestream);
    return offset + 2u +
           (size_t)((uint16_t)((uint16_t)codestream[offset + 2u] << 8u) | codestream[offset + 3u]);
}

static int insert_bytes(uint8_t *bytes, size_t capacity, size_t *size, size_t offset,
                        const uint8_t *inserted, size_t inserted_size)
{
    if (offset > *size || inserted_size > capacity - *size)
    {
        return 1;
    }
    memmove(bytes + offset + inserted_size, bytes + offset, *size - offset);
    memcpy(bytes + offset, inserted, inserted_size);
    *size += inserted_size;
    write_u32(bytes + PIH_LCOD_OFFSET, (uint32_t)*size);
    return 0;
}

/* The codestream breaks the structure payload mapping reads, so the builder, the parser, and
 * jxsv_picture_segment_check all refuse it for the same reason. */
static int expect_codestream_error(const uint8_t *codestream, size_t codestream_size,
                                   const jxsv_picture_segment_metadata *metadata,
                                   jxsv_status expected)
{
    jxsv_picture_segment_metadata safe_metadata = *metadata;
    uint8_t valid_codestream[CODESTREAM_CAPACITY];
    uint8_t valid_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t malformed_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t valid_codestream_size;
    size_t valid_segment_size = 0u;

    CHECK(expect_build_error(metadata, codestream, codestream_size, expected) == 0);
    safe_metadata.ppih = 0u;
    safe_metadata.plev = 0u;
    valid_codestream_size =
        make_codestream(valid_codestream, sizeof(valid_codestream), &safe_metadata, 1u, 1u);
    CHECK(valid_codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&safe_metadata, valid_codestream, valid_codestream_size,
                                     valid_segment, sizeof(valid_segment),
                                     &valid_segment_size) == JXSV_STATUS_OK);
    write_u16(valid_segment + 38u, metadata->ppih);
    write_u16(valid_segment + 40u, metadata->plev);
    CHECK(codestream_size <= CODESTREAM_CAPACITY);
    memcpy(malformed_segment, valid_segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE);
    memcpy(malformed_segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE, codestream,
           codestream_size);
    CHECK(expect_parse_error(malformed_segment,
                             JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + codestream_size,
                             expected) == 0);
    CHECK(jxsv_picture_segment_check(malformed_segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE +
                                                            codestream_size) == expected);
    return 0;
}

static int test_codestream_header_errors(void)
{
    static const uint8_t optional_com[] = {0xffu, 0x15u, 0u, 4u, 0u, 0u};
    static const uint8_t optional_reserved[] = {0xffu, 0x70u, 0u, 2u};
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t valid[CODESTREAM_CAPACITY];
    uint8_t malformed[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t valid_size = make_codestream(valid, sizeof(valid), &metadata, 1920u, 1080u);
    size_t malformed_size;
    size_t written;
    size_t offset;
    size_t index;

    CHECK(valid_size != 0u);

#define CHECK_STREAM_MUTATION(byte_offset, value, expected)                                        \
    do                                                                                             \
    {                                                                                              \
        memcpy(malformed, valid, valid_size);                                                      \
        malformed[(byte_offset)] = (value);                                                        \
        CHECK(expect_codestream_error(malformed, valid_size, &metadata, (expected)) == 0);         \
    } while (0)
    CHECK_STREAM_MUTATION(0u, 0xfeu, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_STREAM_MUTATION(3u, 0x12u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_STREAM_MUTATION(7u, 0x13u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_STREAM_MUTATION(9u, 25u, JXSV_STATUS_INVALID_COMBINATION);
    /* A.3: a marker segment's length counts its own two bytes. */
    CHECK_STREAM_MUTATION(CDT_OFFSET + 3u, 1u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_STREAM_MUTATION(CDT_OFFSET + 3u, 7u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_STREAM_MUTATION(CDT_OFFSET + 5u, 0x31u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_STREAM_MUTATION(PIH_NC_OFFSET, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    /* Table A.7: NL,x is 1 to 8, and NL,y at most min(NL,x, 6). */
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0x90u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0x87u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0x12u, JXSV_STATUS_RESERVED_VALUE);
    /* jxpl repeats PIH's Ppih and Plev (ISO/IEC 21122-3 A.5.3.3). */
    CHECK_STREAM_MUTATION(PIH_PPIH_OFFSET + 1u, 1u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_STREAM_MUTATION(PIH_PLEV_OFFSET + 1u, 8u, JXSV_STATUS_INVALID_COMBINATION);
#undef CHECK_STREAM_MUTATION

    /* Fields that do not shape the slices, and the codestream's agreement with jpvs, are left to
     * jxsv_picture_segment_check. */
#define CHECK_CONFORMANCE_MUTATION(byte_offset, value, expected)                                   \
    do                                                                                             \
    {                                                                                              \
        memcpy(malformed, valid, valid_size);                                                      \
        malformed[(byte_offset)] = (value);                                                        \
        CHECK(expect_check(malformed, valid_size, &metadata, (expected)) == 0);                    \
    } while (0)
    CHECK_CONFORMANCE_MUTATION(PIH_NG_OFFSET, 3u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_CONFORMANCE_MUTATION(PIH_SS_OFFSET, 7u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_CONFORMANCE_MUTATION(PIH_FQ_BR_OFFSET, 0x85u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_CONFORMANCE_MUTATION(PIH_FLAGS_OFFSET, 0x10u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_CONFORMANCE_MUTATION(PIH_CODING_OFFSET, 0x20u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_CONFORMANCE_MUTATION(CDT_OFFSET + 4u, 12u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_CONFORMANCE_MUTATION(CDT_OFFSET + 7u, 0x11u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_CONFORMANCE_MUTATION(PIH_FLAGS_OFFSET, 3u, JXSV_STATUS_UNSUPPORTED_PROFILE);
    CHECK_CONFORMANCE_MUTATION(PIH_FLAGS_OFFSET, 2u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_CONFORMANCE_MUTATION(CDT_OFFSET + 4u, 7u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    /* Rl without cap[8] (A.4.3 Table A.5, A.4.4 Table A.7). */
    CHECK_CONFORMANCE_MUTATION(PIH_CODING_OFFSET, 0x40u, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_CONFORMANCE_MUTATION(CDT_OFFSET + 7u, 0x22u, JXSV_STATUS_UNSUPPORTED_PROFILE);
#undef CHECK_CONFORMANCE_MUTATION

    memcpy(malformed, valid, valid_size);
    offset = wgt_offset(valid);
    write_u16(malformed + offset + 2u, UINT16_MAX);
    CHECK(expect_codestream_error(malformed, valid_size, &metadata, JXSV_STATUS_TRUNCATED_INPUT) ==
          0);
    /* A WGT length one pair short leaves the next marker misaligned. */
    memcpy(malformed, valid, valid_size);
    offset = wgt_offset(valid);
    write_u16(malformed + offset + 2u, 12u);
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);

    memcpy(malformed, valid, valid_size);
    malformed[CDT_OFFSET] = 0xffu;
    malformed[CDT_OFFSET + 1u] = 0x15u;
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    memcpy(malformed, valid, valid_size);
    offset = wgt_offset(valid);
    malformed[offset + 1u] = 0x15u;
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    memcpy(malformed, valid, valid_size);
    offset = slh_offset(valid);
    malformed[offset + 1u] = 0x70u;
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    memcpy(malformed, valid, valid_size);
    malformed[valid_size - 1u] = 0u;
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    memcpy(malformed, valid, valid_size);
    write_u16(malformed + slh_offset(valid) + 2u, 5u);
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    /* CAP, like SOC and PIH, appears once and before PIH. */
    memcpy(malformed, valid, valid_size);
    malformed_size = valid_size;
    CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, slh_offset(valid), valid + 2u,
                       4u) == 0);
    CHECK(expect_codestream_error(malformed, malformed_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    /* Codestreams that end before CAP or PIH. */
    {
        static const uint8_t soc_eoc[] = {0xffu, 0x10u, 0xffu, 0x11u};
        static const uint8_t soc_cap_eoc[] = {0xffu, 0x10u, 0xffu, 0x50u, 0u, 2u, 0xffu, 0x11u};

        CHECK(expect_build_error(&metadata, valid, 1u, JXSV_STATUS_TRUNCATED_INPUT) == 0);
        CHECK(expect_build_error(&metadata, soc_eoc, sizeof(soc_eoc),
                                 JXSV_STATUS_TRUNCATED_INPUT) == 0);
        CHECK(expect_build_error(&metadata, soc_cap_eoc, sizeof(soc_cap_eoc),
                                 JXSV_STATUS_TRUNCATED_INPUT) == 0);
    }
    memcpy(malformed, valid, valid_size);
    write_u32(malformed + PIH_LCOD_OFFSET, (uint32_t)valid_size + 1u);
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);

    memcpy(malformed, valid, valid_size);
    write_u32(malformed + PIH_LCOD_OFFSET, 0u);
    CHECK(jxsv_picture_segment_build(&metadata, malformed, valid_size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_OK);

    memcpy(malformed, valid, valid_size);
    malformed_size = valid_size;
    offset = wgt_offset(valid);
    CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, offset, optional_com,
                       sizeof(optional_com)) == 0);
    CHECK(jxsv_picture_segment_build(&metadata, malformed, malformed_size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_OK);
    CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, offset, optional_reserved,
                       sizeof(optional_reserved)) == 0);
    CHECK(jxsv_picture_segment_build(&metadata, malformed, malformed_size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_OK);

    memcpy(malformed, valid, valid_size);
    malformed_size = valid_size;
    offset = wgt_offset(valid);
    CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, offset, valid + CDT_OFFSET,
                       wgt_offset(valid) - CDT_OFFSET) == 0);
    CHECK(expect_codestream_error(malformed, malformed_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
    memcpy(malformed, valid, valid_size);
    malformed_size = valid_size;
    offset = slh_offset(valid);
    CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, offset,
                       valid + wgt_offset(valid), slh_offset(valid) - wgt_offset(valid)) == 0);
    CHECK(expect_codestream_error(malformed, malformed_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);

    memcpy(malformed, valid, valid_size);
    malformed_size = valid_size;
    /* A.4.1: a second SOC, here followed by bytes that read as a marker segment length. */
    {
        static const uint8_t second_soc[] = {0xffu, 0x10u, 0u, 2u};

        CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, CDT_OFFSET, second_soc,
                           sizeof(second_soc)) == 0);
        CHECK(expect_codestream_error(malformed, malformed_size, &metadata,
                                      JXSV_STATUS_INVALID_COMBINATION) == 0);
    }

    for (index = 0u; index < 3u; ++index)
    {
        static const uint8_t feature_bits[] = {0x40u, 0x08u, 0x02u};
        static const jxsv_status expected[] = {JXSV_STATUS_UNSUPPORTED_PROFILE,
                                               JXSV_STATUS_INVALID_COMBINATION,
                                               JXSV_STATUS_UNSUPPORTED_PROFILE};
        memcpy(malformed, valid, valid_size);
        malformed_size = valid_size;
        CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, 6u, &feature_bits[index],
                           1u) == 0);
        write_u16(malformed + 4u, 3u);
        write_u16(malformed + 9u, 26u);
        write_u32(malformed + PIH_LCOD_OFFSET + 1u, (uint32_t)malformed_size);
        CHECK(expect_check(malformed, malformed_size, &metadata, expected[index]) == 0);
    }
    memcpy(malformed, valid, valid_size);
    malformed[PIH_BW_OFFSET] = metadata.sample_bit_depth;
    malformed[PIH_FQ_BR_OFFSET] = 4u;
    CHECK(expect_check(malformed, valid_size, &metadata, JXSV_STATUS_UNSUPPORTED_PROFILE) == 0);
    return 0;
}

/* A make_codestream codestream with cap as the CAP payload, band_count WGT entries, and markers
 * before SLH. Sets *pih to the offset of PIH, whose fields the caller may change. */
static size_t make_marked_codestream(uint8_t *output, size_t capacity,
                                     const jxsv_picture_segment_metadata *metadata,
                                     const uint8_t *cap, size_t cap_size, size_t band_count,
                                     const uint8_t *markers, size_t markers_size, size_t *pih)
{
    uint8_t base[CODESTREAM_CAPACITY];
    const size_t base_size = make_codestream(base, sizeof(base), metadata, 1920u, 1080u);
    size_t wgt;
    size_t slh;
    size_t offset;

    if (base_size == 0u || capacity < base_size + cap_size + band_count * 2u + markers_size)
    {
        return 0u;
    }
    wgt = wgt_offset(base);
    slh = slh_offset(base);
    write_u16(output, UINT16_C(0xff10));
    write_u16(output + 2u, UINT16_C(0xff50));
    write_u16(output + 4u, (uint16_t)(2u + cap_size));
    memcpy(output + 6u, cap, cap_size);
    offset = 6u + cap_size;
    *pih = offset;
    memcpy(output + offset, base + 6u, wgt - 6u);
    offset += wgt - 6u;
    write_u16(output + offset, UINT16_C(0xff14));
    write_u16(output + offset + 2u, (uint16_t)(2u + band_count * 2u));
    memset(output + offset + 4u, 0, band_count * 2u);
    offset += 4u + band_count * 2u;
    memcpy(output + offset, markers, markers_size);
    offset += markers_size;
    memcpy(output + offset, base + slh, base_size - slh);
    offset += base_size - slh;
    write_u32(output + *pih + 4u, (uint32_t)offset);
    return offset;
}

/* ISO/IEC 21122-1:2022 A.4.3 and A.4.6 to A.4.10: the capability bits, the optional marker
 * segments payload mapping skips, and their agreement with PIH and WGT. Each codestream has the
 * structure payload mapping reads, so only jxsv_picture_segment_check tells them apart. */
static int test_capabilities_and_optional_markers(void)
{
#define NLT_QUADRATIC 0xffu, 0x16u, 0u, 5u, 1u, 0u, 0u
#define CWD(sd) 0xffu, 0x17u, 0u, 3u, (sd)
#define CRG_3 0xffu, 0x19u, 0u, 14u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u
    static const struct
    {
        const char *what;
        uint8_t sampling_structure;
        uint8_t cap[3];
        uint8_t cap_size;
        uint8_t band_count;
        uint8_t markers[32];
        uint8_t markers_size;
        uint8_t nlt_precision; /* Bw 18 and Fq 6, as NLT requires (A.4.4 Table A.7). */
        uint8_t raw_mode;      /* PIH Rl */
        jxsv_status expected;
    } cases[] = {
        {"plain", 1u, {0}, 0u, 6u, {0}, 0u, 0u, 0u, JXSV_STATUS_OK},
        /* A.4.10 Table A.22: Lcom is at least 4, Tcom with no Dcom. */
        {"COM with Tcom only",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x15u, 0u, 4u, 0u, 0u},
         6u,
         0u,
         0u,
         JXSV_STATUS_OK},
        {"COM shorter than Tcom",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x15u, 0u, 3u, 0u},
         5u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        /* Vendor data may end in 0xff: only the two bytes at a marker's place are a marker. */
        {"vendor COM whose data ends in 0xff",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x15u, 0u, 6u, 0x80u, 0u, 0x12u, 0xffu},
         8u,
         0u,
         0u,
         JXSV_STATUS_OK},
        {"WGT lists a band NL,x and NL,y do not give",
         1u,
         {0},
         0u,
         7u,
         {0},
         0u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"cap[0] reserved bit", 1u, {0x80u}, 1u, 6u, {0}, 0u, 0u, 0u, JXSV_STATUS_RESERVED_VALUE},
        {"cap[9] reserved bit",
         1u,
         {0u, 0x40u},
         2u,
         6u,
         {0},
         0u,
         0u,
         0u,
         JXSV_STATUS_RESERVED_VALUE},
        {"cap[16], which Table A.5 does not assign",
         1u,
         {0u, 0u, 1u},
         3u,
         6u,
         {0},
         0u,
         0u,
         0u,
         JXSV_STATUS_UNSUPPORTED_PROFILE},
        {"raw mode per packet", 1u, {0u, 0x80u}, 2u, 6u, {0}, 0u, 0u, 1u, JXSV_STATUS_OK},
        {"cap[8] without Rl",
         1u,
         {0u, 0x80u},
         2u,
         6u,
         {0},
         0u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"quadratic NLT", 1u, {0x20u}, 1u, 6u, {NLT_QUADRATIC}, 7u, 1u, 0u, JXSV_STATUS_OK},
        {"NLT twice",
         1u,
         {0x20u},
         1u,
         6u,
         {NLT_QUADRATIC, NLT_QUADRATIC},
         14u,
         1u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"quadratic NLT with the extended length",
         1u,
         {0x20u},
         1u,
         6u,
         {0xffu, 0x16u, 0u, 12u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
         14u,
         1u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"reserved Tnlt",
         1u,
         {0x20u},
         1u,
         6u,
         {0xffu, 0x16u, 0u, 5u, 3u, 0u, 0u},
         7u,
         1u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"NLT without cap[2]",
         1u,
         {0},
         0u,
         6u,
         {NLT_QUADRATIC},
         7u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"cap[2] with Bw 20",
         1u,
         {0x20u},
         1u,
         6u,
         {NLT_QUADRATIC},
         7u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"Bw 18 without NLT", 1u, {0}, 0u, 6u, {0}, 0u, 1u, 0u, JXSV_STATUS_INVALID_COMBINATION},
        /* Sd components skip the decomposition: one band each (B.3). */
        {"CWD", 5u, {0x04u}, 1u, 7u, {CWD(1u)}, 5u, 0u, 0u, JXSV_STATUS_OK},
        {"CWD with Sd 0",
         5u,
         {0x04u},
         1u,
         8u,
         {CWD(0u)},
         5u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CWD with Sd = Nc",
         5u,
         {0x04u},
         1u,
         4u,
         {CWD(4u)},
         5u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CWD with Lcwd 4",
         5u,
         {0x04u},
         1u,
         7u,
         {0xffu, 0x17u, 0u, 4u, 1u, 0u},
         6u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CWD twice",
         5u,
         {0x04u},
         1u,
         7u,
         {CWD(1u), CWD(1u)},
         10u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CWD with three components",
         1u,
         {0x04u},
         1u,
         5u,
         {CWD(1u)},
         5u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CWD suppressing a subsampled component",
         4u,
         {0x04u},
         1u,
         6u,
         {CWD(2u)},
         5u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"cap[5] without CWD",
         5u,
         {0x04u},
         1u,
         8u,
         {0},
         0u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CTS",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x18u, 0u, 4u, 0u, 0u},
         6u,
         0u,
         0u,
         JXSV_STATUS_UNSUPPORTED_PROFILE},
        {"CTS with Lcts 5",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x18u, 0u, 5u, 0u, 0u, 0u},
         7u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CRG", 1u, {0}, 0u, 6u, {CRG_3}, 16u, 0u, 0u, JXSV_STATUS_OK},
        {"CRG with Lcrg 10",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x19u, 0u, 10u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
         12u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"CRG twice",
         1u,
         {0},
         0u,
         6u,
         {CRG_3, CRG_3},
         32u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
        {"COM without Tcom",
         1u,
         {0},
         0u,
         6u,
         {0xffu, 0x15u, 0u, 2u},
         4u,
         0u,
         0u,
         JXSV_STATUS_INVALID_COMBINATION},
    };
#undef NLT_QUADRATIC
#undef CWD
#undef CRG_3
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        size_t pih = 0u;
        size_t size;

        metadata.ppih = 0u;
        metadata.plev = 0u;
        metadata.sampling_structure = cases[index].sampling_structure;
        size = make_marked_codestream(codestream, sizeof(codestream), &metadata, cases[index].cap,
                                      cases[index].cap_size, cases[index].band_count,
                                      cases[index].markers, cases[index].markers_size, &pih);
        CHECK(size != 0u);
        if (cases[index].nlt_precision != 0u)
        {
            codestream[pih + 23u] = 18u;
            codestream[pih + 24u] = 0x64u;
        }
        if (cases[index].raw_mode != 0u)
        {
            codestream[pih + 27u] |= 0x40u;
        }
        if (expect_check(codestream, size, &metadata, cases[index].expected) != 0)
        {
            fprintf(stderr, "case: %s\n", cases[index].what);
            return 1;
        }
    }

    /* The deepest decomposition Table A.7 allows, NL,x 8 and NL,y 6: B.3 gives each 4:4:4
     * component 2 x 6 + 8 + 1 = 21 bands. */
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        uint8_t deep[CODESTREAM_CAPACITY + 128u];
        size_t pih = 0u;
        size_t size;

        metadata.ppih = 0u;
        metadata.plev = 0u;
        metadata.sampling_structure = 1u;
        size = make_marked_codestream(deep, sizeof(deep), &metadata, NULL, 0u, 3u * 21u, NULL, 0u,
                                      &pih);
        CHECK(size != 0u);
        deep[pih + 26u] = 0x86u;
        CHECK(expect_check(deep, size, &metadata, JXSV_STATUS_OK) == 0);
    }
    return 0;
}

static void select_profile_metadata(jxsv_picture_segment_metadata *metadata, uint16_t ppih)
{
    metadata->ppih = ppih;
    metadata->sample_bit_depth = 10u;
    metadata->sampling_structure = 0u;
    if (ppih == UINT16_C(0x1a00) || ppih == UINT16_C(0x3a40) || ppih == UINT16_C(0x4a40))
    {
        metadata->sample_bit_depth = 12u;
        metadata->sampling_structure = 1u;
    }
    else if (ppih == UINT16_C(0x3240) || ppih == UINT16_C(0x4240))
    {
        metadata->sample_bit_depth = 12u;
        metadata->sampling_structure = 3u;
    }
    else if (ppih == UINT16_C(0x3e40) || ppih == UINT16_C(0x4e40))
    {
        metadata->sample_bit_depth = 12u;
        metadata->sampling_structure = 5u;
    }
}

static int build_registered(const jxsv_picture_segment_metadata *metadata, uint16_t width,
                            uint16_t height, jxsv_status expected)
{
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), metadata, width, height);

    CHECK(codestream_size != 0u);
    return expect_check(codestream, codestream_size, metadata, expected);
}

/* Registered and reserved Ppih and Plev codes. Each profile, level, and sublevel's limits are in
 * test_profile_limits, test_level_limits, and test_sublevel_rates. */
static int test_registered_values_and_resources(void)
{
    jxsv_picture_segment_metadata metadata;
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t codestream_size;

    metadata = default_metadata();
    metadata.ppih = 0u;
    metadata.plev = 0u;
    CHECK(build_registered(&metadata, UINT16_MAX, UINT16_MAX, JXSV_STATUS_OK) == 0);
    /* Part 1 A.4.5 Table A.15: B[c] is 8 to 16. */
    metadata.sample_bit_depth = 16u;
    CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_OK) == 0);
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u);
    codestream[CDT_OFFSET + 4u] = 17u;
    CHECK(expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_FIELD_OUT_OF_RANGE) ==
          0);
    metadata.sample_bit_depth = 17u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    /* Part 2 A.4.2: the Full sublevel needs a profile. */
    metadata = default_metadata();
    metadata.ppih = 0u;
    metadata.plev = UINT16_C(0x1080);
    CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_INVALID_COMBINATION) == 0);

    metadata = default_metadata();
    metadata.ppih = UINT16_C(0x1234);
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u &&
          expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_RESERVED_VALUE) == 0);
    metadata = default_metadata();
    metadata.plev = UINT16_C(0x1404);
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u &&
          expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_RESERVED_VALUE) == 0);
    metadata = default_metadata();
    metadata.plev = UINT16_C(0x1001);
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u &&
          expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_RESERVED_VALUE) == 0);
    metadata = default_metadata();
    metadata.plev = UINT16_C(0x1002);
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u &&
          expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_RESERVED_VALUE) == 0);
    metadata = default_metadata();
    metadata.plev = UINT16_C(0x0804);
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u &&
          expect_check(codestream, codestream_size, &metadata, JXSV_STATUS_RESERVED_VALUE) == 0);
    return 0;
}

/* schar Sampling_Structure codes (ISO/IEC 21122-3:2019 A.5.3.2 Table A.10; 3 is 4:2:0 from the
 * 2024 edition), grouped by the chroma formats of ISO/IEC 21122-2 Table A.4. */
#define FORMAT_422 (1u << 0u)
#define FORMAT_444 ((1u << 1u) | (1u << 2u))
#define FORMAT_420 (1u << 3u)
#define FORMAT_4224 (1u << 4u)
#define FORMAT_4444 ((1u << 5u) | (1u << 6u))

/* ISO/IEC 21122-2:2019 Tables A.1 to A.5, and the 4:2:0 profiles of the 2024 registry
 * (docs/capabilities.md). The values are written out here, so a wrong entry in the library's
 * table fails: each chroma format, the 12-bit depth, and the Full sublevel's bpp. */
static int test_profile_limits(void)
{
    static const struct
    {
        uint16_t ppih;
        int twelve_bits;
        unsigned int formats;
        unsigned int full_bpp; /* Table A.4, maximum decoded bpp */
    } profiles[] = {
        {UINT16_C(0x1500), 0, FORMAT_422, 20u},              /* Light422.10 */
        {UINT16_C(0x1a00), 1, FORMAT_422 | FORMAT_444, 36u}, /* Light444.12 */
        {UINT16_C(0x2500), 0, FORMAT_422, 20u},              /* Light-Subline */
        {UINT16_C(0x3540), 0, FORMAT_422, 20u},              /* Main422.10 */
        {UINT16_C(0x3a40), 1, FORMAT_422 | FORMAT_444, 36u}, /* Main444.12 */
        {UINT16_C(0x3e40), 1, FORMAT_422 | FORMAT_444 | FORMAT_4224 | FORMAT_4444, 48u},
        {UINT16_C(0x4a40), 1, FORMAT_422 | FORMAT_444, 36u}, /* High444.12 */
        {UINT16_C(0x4e40), 1, FORMAT_422 | FORMAT_444 | FORMAT_4224 | FORMAT_4444, 48u},
        {UINT16_C(0x3240), 1, FORMAT_420, 18u}, /* Main420.12 */
        {UINT16_C(0x4240), 1, FORMAT_420, 18u}, /* High420.12 */
    };
    /* Level 2k-1 (Table A.6): Rs,max = 133,693,440 grid points per second. */
    const uint64_t sample_rate = UINT64_C(133693440);
    size_t index;

    for (index = 0u; index < sizeof(profiles) / sizeof(profiles[0]); ++index)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        uint8_t first_format = 0u;
        uint8_t structure;
        uint32_t limit;

        metadata.ppih = profiles[index].ppih;
        metadata.plev = UINT16_C(0x1000);
        metadata.sample_bit_depth = 8u;
        for (structure = 0u; structure <= 6u; ++structure)
        {
            const int allowed = (profiles[index].formats & (1u << structure)) != 0u;

            metadata.sampling_structure = structure;
            CHECK(build_registered(&metadata, 1920u, 1080u,
                                   allowed ? JXSV_STATUS_OK : JXSV_STATUS_UNSUPPORTED_PROFILE) ==
                  0);
            if (allowed && first_format == 0u)
            {
                first_format = (uint8_t)(structure + 1u);
            }
        }
        metadata.sampling_structure = (uint8_t)(first_format - 1u);
        metadata.sample_bit_depth = 10u;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_OK) == 0);
        metadata.sample_bit_depth = 12u;
        CHECK(build_registered(&metadata, 1920u, 1080u,
                               profiles[index].twelve_bits ? JXSV_STATUS_OK
                                                           : JXSV_STATUS_UNSUPPORTED_PROFILE) == 0);
        metadata.sample_bit_depth = 14u;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_UNSUPPORTED_PROFILE) == 0);

        /* A.4.1: Rt,max = Rs,max x Nbpp bounds the declared bitrate. */
        metadata.sample_bit_depth = 10u;
        metadata.plev = UINT16_C(0x1080);
        limit = (uint32_t)(sample_rate * profiles[index].full_bpp / UINT64_C(1000000));
        metadata.maximum_bitrate_mbps = limit;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_OK) == 0);
        metadata.maximum_bitrate_mbps = limit + 1u;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_LIMIT_EXCEEDED) == 0);
    }
    return 0;
}

#undef FORMAT_422
#undef FORMAT_444
#undef FORMAT_420
#undef FORMAT_4224
#undef FORMAT_4444

/* ISO/IEC 21122-2:2019 Tables A.6 and A.12, and levels 1k-1 and 5k-1 of the 2024 registry
 * (docs/capabilities.md), each limit probed at its value and one past it. */
static int test_level_limits(void)
{
    static const struct
    {
        uint8_t code;
        uint16_t maximum_width;
        uint16_t maximum_height;
        uint32_t maximum_grid_points;
        uint32_t maximum_sample_rate;
    } levels[] = {
        {0x04u, 1280u, 5120u, UINT32_C(2621440), UINT32_C(83558400)},       /* 1k-1 */
        {0x10u, 2048u, 8192u, UINT32_C(4194304), UINT32_C(133693440)},      /* 2k-1 */
        {0x20u, 4096u, 16384u, UINT32_C(8912896), UINT32_C(267386880)},     /* 4k-1 */
        {0x24u, 4096u, 16384u, UINT32_C(16777216), UINT32_C(534773760)},    /* 4k-2 */
        {0x28u, 4096u, 16384u, UINT32_C(16777216), UINT32_C(1069547520)},   /* 4k-3 */
        {0x2cu, 5120u, 16384u, UINT32_C(16777216), UINT32_C(534773760)},    /* 5k-1 */
        {0x30u, 8192u, 32768u, UINT32_C(35651584), UINT32_C(1069547520)},   /* 8k-1 */
        {0x34u, 8192u, 32768u, UINT32_C(67108864), UINT32_C(2139095040)},   /* 8k-2 */
        {0x38u, 8192u, 32768u, UINT32_C(67108864), UINT32_C(4278190080)},   /* 8k-3 */
        {0x40u, 10240u, 40960u, UINT32_C(104857600), UINT32_C(3342336000)}, /* 10k-1 */
    };
    size_t index;

    for (index = 0u; index < sizeof(levels) / sizeof(levels[0]); ++index)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        const uint32_t grid_points = levels[index].maximum_grid_points;
        uint32_t width = levels[index].maximum_width;
        uint32_t height;
        uint32_t rate;
        uint32_t rate_height;

        metadata.plev = (uint16_t)(levels[index].code << 8u);
        /* At one frame per second only the size limits apply. */
        metadata.frame_rate_numerator = 1u;
        metadata.frame_rate_denominator = 1u;
        CHECK(build_registered(&metadata, levels[index].maximum_width, 1u, JXSV_STATUS_OK) == 0);
        CHECK(build_registered(&metadata, (uint16_t)(levels[index].maximum_width + 1u), 1u,
                               JXSV_STATUS_LIMIT_EXCEEDED) == 0);
        CHECK(build_registered(&metadata, 1u, levels[index].maximum_height, JXSV_STATUS_OK) == 0);
        CHECK(build_registered(&metadata, 1u, (uint16_t)(levels[index].maximum_height + 1u),
                               JXSV_STATUS_LIMIT_EXCEEDED) == 0);

        /* A picture of exactly Lmax grid points within Wmax and Hmax, then one row more. */
        while (grid_points % width != 0u || grid_points / width >= levels[index].maximum_height)
        {
            --width;
        }
        height = grid_points / width;
        CHECK(build_registered(&metadata, (uint16_t)width, (uint16_t)height, JXSV_STATUS_OK) == 0);
        CHECK(build_registered(&metadata, (uint16_t)width, (uint16_t)(height + 1u),
                               JXSV_STATUS_LIMIT_EXCEEDED) == 0);

        /* The sample rate: the tallest picture of that width within Rs,max at an integer frame
         * rate, then one row more, which stays within Lmax. */
        rate = (uint32_t)(((uint64_t)levels[index].maximum_sample_rate + grid_points - 1u) /
                          grid_points);
        rate_height = levels[index].maximum_sample_rate / rate / width;
        while ((rate_height + 1u) * width > grid_points)
        {
            ++rate;
            rate_height = levels[index].maximum_sample_rate / rate / width;
        }
        metadata.frame_rate_numerator = rate;
        CHECK(build_registered(&metadata, (uint16_t)width, (uint16_t)rate_height, JXSV_STATUS_OK) ==
              0);
        CHECK(build_registered(&metadata, (uint16_t)width, (uint16_t)(rate_height + 1u),
                               JXSV_STATUS_LIMIT_EXCEEDED) == 0);
        metadata.frame_rate_numerator = 1u;
        CHECK(build_registered(&metadata, (uint16_t)width, (uint16_t)(rate_height + 1u),
                               JXSV_STATUS_OK) == 0);
    }
    /* Rs,max counts exact rational rates: 59.94 frames/s fits 2k-1 at 1920x1080, 64.94 does
     * not. */
    {
        jxsv_picture_segment_metadata metadata = default_metadata();

        metadata.plev = UINT16_C(0x1000);
        metadata.frame_rate_numerator = 60000u;
        metadata.frame_rate_denominator = 1001u;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_OK) == 0);
        metadata.frame_rate_numerator = 65000u;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_LIMIT_EXCEEDED) == 0);
    }
    return 0;
}

/* ISO/IEC 21122-2:2019 Tables A.8 to A.11 give Rt,max at level 2k-1 for Sublev3bpp to
 * Sublev12bpp; Sublev4bpp and Sublev2bpp (2024 registry) follow A.4.1's Rs,max x Nbpp. */
static int test_sublevel_rates(void)
{
    static const struct
    {
        uint8_t code;
        uint32_t maximum_mbps;
    } sublevels[] = {
        {0x10u, 1604u}, {0x0cu, 1203u}, {0x08u, 802u}, {0x06u, 534u}, {0x04u, 401u}, {0x03u, 267u},
    };
    size_t index;

    for (index = 0u; index < sizeof(sublevels) / sizeof(sublevels[0]); ++index)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();

        metadata.plev = (uint16_t)(UINT16_C(0x1000) | sublevels[index].code);
        metadata.maximum_bitrate_mbps = sublevels[index].maximum_mbps;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_OK) == 0);
        metadata.maximum_bitrate_mbps = sublevels[index].maximum_mbps + 1u;
        CHECK(build_registered(&metadata, 1920u, 1080u, JXSV_STATUS_LIMIT_EXCEEDED) == 0);
    }
    return 0;
}

static int expect_oversized_codestream(const jxsv_picture_segment_metadata *metadata,
                                       size_t maximum)
{
    const size_t size = maximum + 1u;
    uint8_t small[CODESTREAM_CAPACITY];
    uint8_t output[1] = {0xa5u};
    uint8_t *large = malloc(size);
    size_t small_size;
    size_t written = 7u;

    CHECK(large != NULL);
    small_size = make_codestream(small, sizeof(small), metadata, 1920u, 1080u);
    CHECK(small_size != 0u);
    memcpy(large, small, small_size - 2u);
    memset(large + small_size - 2u, 0, size - small_size);
    write_u16(large + maximum - 2u, UINT16_C(0xff11));
    write_u32(large + PIH_LCOD_OFFSET, (uint32_t)maximum);
    CHECK(jxsv_picture_segment_build(metadata, large, maximum, output, sizeof(output), &written) ==
          JXSV_STATUS_BUFFER_TOO_SMALL);
    CHECK(output[0] == 0xa5u && written == 7u);
    CHECK(expect_check(large, maximum, metadata, JXSV_STATUS_OK) == 0);
    write_u16(large + maximum - 2u, 0u);
    write_u16(large + size - 2u, UINT16_C(0xff11));
    write_u32(large + PIH_LCOD_OFFSET, (uint32_t)size);
    CHECK(expect_check(large, size, metadata, JXSV_STATUS_LIMIT_EXCEEDED) == 0);
    free(large);
    return 0;
}

static int test_sublevel_codestream_size(void)
{
    const jxsv_picture_segment_metadata metadata = default_metadata();

    return expect_oversized_codestream(&metadata, 1572864u);
}

static int test_sublev4bpp_limits(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();

    metadata.plev = UINT16_C(0x1006);
    return expect_oversized_codestream(&metadata, 2097152u);
}

static int test_sublev2bpp_limits(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();

    metadata.plev = UINT16_C(0x1003);
    return expect_oversized_codestream(&metadata, 1048576u);
}

/* jxsv_picture_segment_check reads the boxes first, and reports what fails in them as the
 * parser does. */
static int test_check_arguments_and_boxes(void)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t segment_size = 0u;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(NULL, segment_size) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_check(segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE) ==
          JXSV_STATUS_TRUNCATED_INPUT);
    CHECK(jxsv_picture_segment_check(segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE - 1u) ==
          JXSV_STATUS_TRUNCATED_INPUT);
    /* tcod minutes 60. */
    segment[27] = 60u;
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

static int test_sli_marker_refused(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    size_t written;

    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK);
    /* 0xff21 is reserved in ISO/IEC 21122-1:2022 Table A.2; later editions use it for the TDC
     * slice header, which this baseline does not support. It does not start a slice. */
    write_u16(segment + (written - codestream_size) + slh_offset(codestream), UINT16_C(0xff21));
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) ==
          JXSV_STATUS_UNSUPPORTED_PROFILE);
    CHECK(jxsv_picture_segment_check(segment, written) == JXSV_STATUS_UNSUPPORTED_PROFILE);
    write_u16(codestream + slh_offset(codestream), UINT16_C(0xff21));
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_UNSUPPORTED_PROFILE) == 0);
    return 0;
}

static size_t read_encoder_codestream(const char *name, uint8_t *output, size_t capacity)
{
    char path[1024];
    FILE *file;
    size_t size;

    if (snprintf(path, sizeof(path), "%s/%s", JXSV_ENCODER_CODESTREAMS, name) >= (int)sizeof(path))
    {
        return 0u;
    }
    file = fopen(path, "rb");
    if (file == NULL)
    {
        return 0u;
    }
    size = fread(output, 1u, capacity, file);
    if (ferror(file) || !feof(file))
    {
        size = 0u;
    }
    fclose(file);
    return size;
}

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)((uint16_t)bytes[0] << 8u) | bytes[1]);
}

/* Sends one picture segment through a packetizer and depacketizer and expects it back. */
static int round_trip_segment(const uint8_t *segment, size_t segment_size, uint16_t width,
                              uint16_t height, jxsv_transmission_mode transmission,
                              jxsv_packetization_mode packetization)
{
    static jxsv_packetizer_packet packets[512];
    static uint8_t payloads[512][JXSV_PAYLOAD_HEADER_SIZE + 96u];
    static uint8_t fragment_bytes[8192];
    static uint8_t reassembly[8192];
    static jxsv_fragment fragments[512];
    jxsv_slice slices[16];
    const jxsv_stream_config config = {
        .transmission_mode = transmission,
        .packetization_mode = packetization,
        .scan_mode = JXSV_SCAN_PROGRESSIVE,
        .maximum_payload_size = sizeof(payloads[0]),
        .maximum_picture_size = sizeof(fragment_bytes),
        .maximum_packets = 512u,
        .maximum_slices = 16u,
        .width = width,
        .height = height,
    };
    jxsv_packetizer packetizer;
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    jxsv_frame frame = {0};
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;
    size_t count = 0u;
    size_t sent;

    frame.picture_segment[0] = segment;
    frame.picture_segment_size[0] = segment_size;
    CHECK(jxsv_packetizer_init(&packetizer, &config, slices, 16u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK);
    while (jxsv_packetizer_next(&packetizer, &packets[count]) == JXSV_STATUS_OK)
    {
        memcpy(payloads[count], packets[count].payload_header, JXSV_PAYLOAD_HEADER_SIZE);
        memcpy(payloads[count] + JXSV_PAYLOAD_HEADER_SIZE, packets[count].data,
               packets[count].data_size);
        CHECK(++count < 512u);
    }
    CHECK(count > 1u);
    CHECK(jxsv_depacketizer_init(&depacketizer, &config, fragments, 512u, fragment_bytes,
                                 sizeof(fragment_bytes), reassembly,
                                 sizeof(reassembly)) == JXSV_STATUS_OK);
    for (sent = 0u; sent < count; ++sent)
    {
        /* T=0 sends every packet but the marker packet in reverse order. */
        const size_t index = transmission == JXSV_TRANSMISSION_ARBITRARY && sent + 1u < count
                                 ? count - sent - 2u
                                 : sent;
        const jxsv_depacketizer_packet packet = {
            .payload = payloads[index],
            .payload_size = JXSV_PAYLOAD_HEADER_SIZE + packets[index].data_size,
            .sequence_number = (uint16_t)sent,
            .timestamp = 90000u,
            .marker = packets[index].marker,
        };
        status = jxsv_depacketizer_push(&depacketizer, &packet, &result);
        CHECK(status == (sent + 1u == count ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS));
    }
    CHECK(result.picture_segment_size == segment_size &&
          memcmp(result.picture_segment, segment, segment_size) == 0 &&
          result.metadata_mismatches == 0u);
    return 0;
}

/* Codestreams from SVT-JPEG-XS; see tests/vectors/svt/README.md. */
static int test_encoder_codestreams(void)
{
    static const struct
    {
        const char *name;
        uint8_t bit_depth;
        uint8_t sampling_structure;
    } encoded[] = {
        {"main420-nly1.jxs", 12u, 3u}, {"high420-nly2.jxs", 12u, 3u}, {"main422-nly0.jxs", 10u, 0u},
        {"main422-nly1.jxs", 10u, 0u}, {"main444-nly1.jxs", 8u, 1u},
    };
    static uint8_t codestream[8192];
    static uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + sizeof(codestream)];
    size_t index;

    for (index = 0u; index < sizeof(encoded) / sizeof(encoded[0]); ++index)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        jxsv_picture_segment_metadata parsed;
        jxsv_codestream_view view;
        const size_t size =
            read_encoder_codestream(encoded[index].name, codestream, sizeof(codestream));
        size_t pih;
        size_t written = 0u;

        CHECK(size > 8u);
        pih = 4u + read_u16(codestream + 4u);
        metadata.maximum_bitrate_mbps = 10u;
        metadata.sample_bit_depth = encoded[index].bit_depth;
        metadata.sampling_structure = encoded[index].sampling_structure;
        metadata.ppih = read_u16(codestream + pih + 8u);
        metadata.plev = read_u16(codestream + pih + 10u);
        CHECK(jxsv_picture_segment_build(&metadata, codestream, size, segment, sizeof(segment),
                                         &written) == JXSV_STATUS_OK);
        CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
              metadata_equal(&parsed, &metadata) && view.size == size);
        CHECK(jxsv_picture_segment_check(segment, written) == JXSV_STATUS_OK);
        CHECK(round_trip_segment(segment, written, read_u16(codestream + pih + 12u),
                                 read_u16(codestream + pih + 14u), JXSV_TRANSMISSION_SEQUENTIAL,
                                 JXSV_PACKETIZATION_CODESTREAM) == 0);
        CHECK(round_trip_segment(segment, written, read_u16(codestream + pih + 12u),
                                 read_u16(codestream + pih + 14u), JXSV_TRANSMISSION_SEQUENTIAL,
                                 JXSV_PACKETIZATION_SLICE) == 0);
        CHECK(round_trip_segment(segment, written, read_u16(codestream + pih + 12u),
                                 read_u16(codestream + pih + 14u), JXSV_TRANSMISSION_ARBITRARY,
                                 JXSV_PACKETIZATION_SLICE) == 0);
    }
    return 0;
}

/* ISO/IEC 21122-1:2022 A.4.3 Table A.5 cap[4] and Table A.7 NL,y for 4:2:0 codestreams. */
static int test_vertical_subsampling_signalling(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t mutated[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t size;
    size_t written;

    select_profile_metadata(&metadata, UINT16_C(0x3240));
    size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_OK);
    memcpy(mutated, codestream, size);
    mutated[6] = 0u; /* cap[4] cleared although sy = 2 */
    CHECK(expect_check(mutated, size, &metadata, JXSV_STATUS_INVALID_COMBINATION) == 0);
    memcpy(mutated, codestream, size);
    mutated[7u + 26u] = 0x10u; /* NL,y = 0 with a vertically subsampled component */
    CHECK(expect_check(mutated, size, &metadata, JXSV_STATUS_INVALID_COMBINATION) == 0);
    return 0;
}

/* Rs,max counts grid points per second; an interlaced segment is one field at twice the frame
 * rate. 1920x540 fields exceed 2k-1 (133,693,440/s) at 100 frames/s but not at 60. */
static int test_interlaced_level_sample_rate(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t size;

    metadata.plev = UINT16_C(0x1000);
    metadata.frame_rate_numerator = 100u;
    metadata.frame_rate_denominator = 1u;
    size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 540u);
    CHECK(size != 0u);
    CHECK(expect_check(codestream, size, &metadata, JXSV_STATUS_OK) == 0);
    metadata.interlace_mode = 1u;
    CHECK(expect_check(codestream, size, &metadata, JXSV_STATUS_LIMIT_EXCEEDED) == 0);
    metadata.frame_rate_numerator = 60u;
    CHECK(expect_check(codestream, size, &metadata, JXSV_STATUS_OK) == 0);
    return 0;
}

#define BMDM_BOX_SIZE 14u
#define DMON_BOX_SIZE 36u
#define JPTP_BOX_SIZE 14u
#define CHILD_CAPACITY 64u

/* A mastering display of the kind BT.2100 programmes are graded on: P3 primaries, a D65 white
 * point, 0.005 to 1,000 cd/m2, MaxCLL 1,000 cd/m2, and MaxFALL 400 cd/m2. */
/* Offsets in a segment that the builder wrote without optional jpvs children. */
#define SEGMENT_FRAT_OFFSET 20u
#define SEGMENT_SCHAR_OFFSET 24u
#define SEGMENT_COLR_OFFSET 42u

/* ISO/IEC 21122-3 A.5.3.2: frat is 0 when the frame rate is unknown. */
static int test_unknown_frame_rate(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    jxsv_codestream_view view;
    size_t codestream_size;
    size_t segment_size = 0u;
    size_t written = 0u;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    memset(segment + SEGMENT_FRAT_OFFSET, 0, 4u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(metadata.frame_rate_numerator == 0u && metadata.frame_rate_denominator == 0u &&
          metadata.interlace_mode == 0u && metadata.sample_bit_depth == 10u);
    /* Framerate_Reserved stays ignored. */
    segment[SEGMENT_FRAT_OFFSET + 1u] = 0x5au;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK &&
          metadata.frame_rate_denominator == 0u);
    /* Only the whole field being 0 means unknown: denominator code 0 is otherwise reserved. */
    segment[SEGMENT_FRAT_OFFSET] = 0x40u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_RESERVED_VALUE);
    write_u32(segment + SEGMENT_FRAT_OFFSET, UINT32_C(0x00000019));
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_RESERVED_VALUE);

    /* 1920x1080 at 100 frames/s exceeds level 2k-1's sample rate; at an unknown rate the
     * limit cannot be checked. */
    metadata = default_metadata();
    metadata.frame_rate_numerator = 60u;
    metadata.frame_rate_denominator = 1u;
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &segment_size) == JXSV_STATUS_OK);
    write_u32(segment + SEGMENT_FRAT_OFFSET, UINT32_C(0x01000064));
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_LIMIT_EXCEEDED);
    memset(segment + SEGMENT_FRAT_OFFSET, 0, 4u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_OK);

    /* The builder writes a known frame rate. */
    CHECK(jxsv_picture_segment_build(&metadata, view.data, view.size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* ISO/IEC 21122-3 A.5.3.2: with Valid_Flag clear, the other schar subfields are 0 and the sample
 * characteristics are not signalled. The codestream's own still meet the profile. */
static int test_unknown_sample_characteristics(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t *const cdt = segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CDT_OFFSET;
    jxsv_codestream_view view;
    size_t codestream_size;
    size_t segment_size = 0u;
    size_t written = 0u;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    write_u16(segment + SEGMENT_SCHAR_OFFSET, 0u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(metadata.sample_bit_depth == 0u && metadata.sampling_structure == 0u &&
          metadata.frame_rate_numerator == 30000u);
    /* Sample_Reserved stays ignored. */
    segment[SEGMENT_SCHAR_OFFSET] = 0x7fu;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    /* A clear Valid_Flag with a bit depth or sampling structure is malformed. */
    write_u16(segment + SEGMENT_SCHAR_OFFSET, UINT16_C(0x0090));
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_INVALID_COMBINATION);
    write_u16(segment + SEGMENT_SCHAR_OFFSET, UINT16_C(0x0001));
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_INVALID_COMBINATION);
    /* Light422.10 allows at most 10 bits: a 12-bit codestream fails the profile either way. */
    write_u16(segment + SEGMENT_SCHAR_OFFSET, 0u);
    cdt[4] = 12u;
    cdt[6] = 12u;
    cdt[8] = 12u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_UNSUPPORTED_PROFILE);
    /* Components of different depths match no Sampling_Structure. */
    cdt[4] = 10u;
    cdt[6] = 10u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_INVALID_COMBINATION);
    /* Nor do sampling factors 1x1, 2x1, 1x1. */
    cdt[8] = 10u;
    cdt[9] = 0x11u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_INVALID_COMBINATION);
    cdt[9] = 0x21u;

    /* A vertically subsampled 4:2:0 codestream is read without schar saying 4:2:0. */
    metadata = default_metadata();
    select_profile_metadata(&metadata, UINT16_C(0x3240));
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &segment_size) == JXSV_STATUS_OK);
    write_u16(segment + SEGMENT_SCHAR_OFFSET, 0u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK &&
          metadata.sample_bit_depth == 0u);
    CHECK(jxsv_picture_segment_check(segment, segment_size) == JXSV_STATUS_OK);

    /* The builder writes signalled sample characteristics. */
    metadata = default_metadata();
    metadata.sample_bit_depth = 0u;
    CHECK(jxsv_picture_segment_build(&metadata, view.data, view.size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* A 4:4:4 codestream cut down to its first component: CDT keeps one entry and WGT two bands. */
static size_t make_gray_codestream(uint8_t *output, size_t capacity,
                                   const jxsv_picture_segment_metadata *metadata)
{
    /* SOC, then CAP with no capability bytes: PIH starts at 6. */
    const size_t pih = 6u;
    const size_t cdt = pih + 28u;
    const size_t wgt = cdt + 6u;
    const size_t slices = wgt + 8u;
    jxsv_picture_segment_metadata colour = *metadata;
    size_t size;

    colour.sampling_structure = 1u;
    size = make_codestream(output, capacity, &colour, 128u, 64u);
    if (size == 0u)
        return 0u;
    memmove(output + wgt, output + wgt + 4u, size - wgt - 4u);
    size -= 4u;
    memmove(output + slices, output + slices + 8u, size - slices - 8u);
    size -= 8u;
    output[pih + 20u] = 1u; /* Nc */
    write_u16(output + cdt + 2u, 4u);
    write_u16(output + wgt + 2u, 6u);
    write_u32(output + pih + 4u, (uint32_t)size);
    return size;
}

/* One component, 4:0:0. VSF TR-08:2026 Table 1 signals it with schar
 * Sampling_Structure 0; ISO/IEC 21122-2:2019 A.2.1 admits 4:0:0 in every profile it defines. */
static int test_single_component(void)
{
    static uint8_t codestream[CODESTREAM_CAPACITY];
    static uint8_t mutated[CODESTREAM_CAPACITY];
    static uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + sizeof(codestream)];
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    const size_t pih = 6u;
    size_t size;
    size_t written = 0u;

    metadata.maximum_bitrate_mbps = 10u;
    metadata.sample_bit_depth = 8u;
    metadata.ppih = UINT16_C(0x4a40); /* High444.12 */
    size = make_gray_codestream(codestream, sizeof(codestream), &metadata);
    CHECK(size != 0u);
    metadata.sampling_structure = 1u; /* 4:4:4 needs three components */
    CHECK(expect_check(codestream, size, &metadata, JXSV_STATUS_INVALID_COMBINATION) == 0);
    metadata.sampling_structure = 0u;
    CHECK(expect_check(codestream, size, &metadata, JXSV_STATUS_OK) == 0);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_OK);
    /* Without schar, the codestream's one component reads as code 0 as well. */
    write_u16(segment + SEGMENT_SCHAR_OFFSET, 0u);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
          parsed.sample_bit_depth == 0u);

    /* ISO/IEC 21122-1:2022 F.2: no colour transformation with fewer than three components. */
    memcpy(mutated, codestream, size);
    mutated[pih + 25u] = (uint8_t)((mutated[pih + 25u] & 0xf0u) | 1u);
    CHECK(expect_check(mutated, size, &metadata, JXSV_STATUS_INVALID_COMBINATION) == 0);
    /* The 4:2:0 profiles postdate ISO/IEC 21122-2:2019; nothing here admits 4:0:0 in them. */
    memcpy(mutated, codestream, size);
    write_u16(mutated + pih + 8u, UINT16_C(0x3240));
    metadata.ppih = UINT16_C(0x3240);
    CHECK(expect_check(mutated, size, &metadata, JXSV_STATUS_UNSUPPORTED_PROFILE) == 0);
    return 0;
}

/* ISO/IEC 21122-1:2022 F.2: a colour transformation (Cpih 1, RCT) needs three components
 * without subsampling, so 4:4:4 may carry one and 4:2:2 may not. */
static int test_colour_transform(void)
{
    static uint8_t codestream[CODESTREAM_CAPACITY];
    static uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    /* SOC, then CAP with no capability bytes: PIH starts at 6, and Cpih is its byte 25. */
    const size_t cpih = 6u + 25u;
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    size_t size;
    size_t written = 0u;

    select_profile_metadata(&metadata, UINT16_C(0x4a40));
    CHECK(metadata.sampling_structure == 1u);
    size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(size != 0u && codestream[6] == 0xffu && codestream[7] == 0x12u && codestream[cpih] == 0u);
    codestream[cpih] = 1u;
    CHECK(jxsv_picture_segment_build(&metadata, codestream, size, segment, sizeof(segment),
                                     &written) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_check(segment, written) == JXSV_STATUS_OK);

    metadata = default_metadata();
    size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(size != 0u && codestream[cpih] == 0u);
    codestream[cpih] = 1u;
    CHECK(expect_check(codestream, size, &metadata, JXSV_STATUS_INVALID_COMBINATION) == 0);
    return 0;
}

/* ISO/IEC 21122-3 A.5.4.3, Table A.18: METH 5 is the only method; others are reserved and may
 * carry more fields, so the method is reported before the box size. */
static int test_colour_specification_method(void)
{
    static const uint8_t extra[2] = {0u, 0u};
    jxsv_picture_segment_metadata metadata;
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY + sizeof(extra)];
    jxsv_codestream_view view;
    size_t segment_size = 0u;
    const size_t colr_end = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE;

    CHECK(build_default(segment, sizeof(segment) - sizeof(extra), &segment_size) == 0);
    segment[SEGMENT_COLR_OFFSET + 8u] = 1u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_RESERVED_VALUE);
    memmove(segment + colr_end + sizeof(extra), segment + colr_end, segment_size - colr_end);
    memcpy(segment + colr_end, extra, sizeof(extra));
    segment_size += sizeof(extra);
    write_u32(segment + SEGMENT_COLR_OFFSET, 18u + sizeof(extra));
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_RESERVED_VALUE);
    segment[SEGMENT_COLR_OFFSET + 8u] = 5u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) ==
          JXSV_STATUS_INVALID_COMBINATION);
    return 0;
}

static jxsv_mastering_display p3_mastering_display(void)
{
    jxsv_mastering_display display = {
        .green_x = 13250u,
        .green_y = 34500u,
        .blue_x = 7500u,
        .blue_y = 3000u,
        .red_x = 34000u,
        .red_y = 16000u,
        .white_point_x = 15635u,
        .white_point_y = 16450u,
        .minimum_luminance = 50u,
        .maximum_luminance = 10000000u,
        .maximum_content_light_level = 1000u,
        .maximum_frame_average_light_level = 400u,
    };
    return display;
}

/* Appends a box to the jpvs superbox and grows the superbox's length. */
static int insert_video_support_child(uint8_t *segment, size_t capacity, size_t *size,
                                      const uint8_t *box, size_t box_size)
{
    const size_t jpvs_size = ((size_t)segment[0] << 24u) | ((size_t)segment[1] << 16u) |
                             ((size_t)segment[2] << 8u) | segment[3];

    if (box_size > capacity - *size || jpvs_size > *size)
    {
        return 1;
    }
    memmove(segment + jpvs_size + box_size, segment + jpvs_size, *size - jpvs_size);
    memcpy(segment + jpvs_size, box, box_size);
    *size += box_size;
    write_u32(segment, (uint32_t)(jpvs_size + box_size));
    return 0;
}

/* ISO/IEC 21122-3:2019 A.5.3.5 and Figure A.11: dmon follows jxpl inside jpvs, and stores the
 * primaries green, blue, red, then the white point, the minimum luminance before the maximum,
 * MaxCLL, and MaxFALL. */
static int test_mastering_display(void)
{
    static const uint8_t expected_dmon[DMON_BOX_SIZE] = {
        0x00u, 0x00u, 0x00u, 0x24u, 'd', 'm', 'o', 'n', /* box header */
        0x33u, 0xc2u, 0x86u, 0xc4u,                     /* green 0.265, 0.690 */
        0x1du, 0x4cu, 0x0bu, 0xb8u,                     /* blue 0.150, 0.060 */
        0x84u, 0xd0u, 0x3eu, 0x80u,                     /* red 0.680, 0.320 */
        0x3du, 0x13u, 0x40u, 0x42u,                     /* white 0.3127, 0.3290 */
        0x00u, 0x00u, 0x00u, 0x32u,                     /* 0.005 cd/m2 */
        0x00u, 0x98u, 0x96u, 0x80u,                     /* 1,000 cd/m2 */
        0x03u, 0xe8u, 0x01u, 0x90u,                     /* MaxCLL, MaxFALL */
    };
    const size_t prefix_size = JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + DMON_BOX_SIZE;
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed = {0};
    jxsv_codestream_view view = {0};
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + DMON_BOX_SIZE + CODESTREAM_CAPACITY];
    size_t codestream_size;
    size_t required = 0u;
    size_t written = 0u;
    size_t size;

    metadata.colour_primaries = 9u;
    metadata.transfer_characteristics = 16u;
    metadata.matrix_coefficients = 9u;
    metadata.full_range = 0u;
    metadata.has_mastering_display = 1u;
    metadata.mastering_display = p3_mastering_display();
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_size(&metadata, codestream_size, &required) == JXSV_STATUS_OK &&
          required == prefix_size + codestream_size);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK &&
          written == required);
    CHECK(segment[0] == 0u && segment[1] == 0u && segment[2] == 0u && segment[3] == 78u &&
          memcmp(segment + 4u, "jpvs", 4u) == 0);
    CHECK(memcmp(segment + 42u, expected_dmon, sizeof(expected_dmon)) == 0);
    CHECK(segment[81] == 18u && memcmp(segment + 82u, "colr", 4u) == 0);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK);
    CHECK(metadata_equal(&metadata, &parsed) && view.data == segment + prefix_size &&
          view.size == codestream_size);
    for (size = 0u; size <= prefix_size; ++size)
    {
        CHECK(expect_parse_error(segment, size, JXSV_STATUS_TRUNCATED_INPUT) == 0);
    }
    /* A.5.3.5: chromaticity coordinates are 0 to 50,000 inclusive. */
    metadata.mastering_display.green_x = 50000u;
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
          parsed.mastering_display.green_x == 50000u);
    metadata.mastering_display.green_x = 50001u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    return 0;
}

/* Table A.13 gives the box for a BT.709 mastering display: green (0.30, 0.60), blue (0.15,
 * 0.06), red (0.64, 0.33), D65, 0.01 to 100 cd/m2, and unknown content light levels. */
static int test_mastering_display_example(void)
{
    static const uint8_t dmon[DMON_BOX_SIZE] = {
        0x00u, 0x00u, 0x00u, 0x24u, 'd',   'm',   'o',   'n',   0x3au, 0x98u, 0x75u, 0x30u,
        0x1du, 0x4cu, 0x0bu, 0xb8u, 0x7du, 0x00u, 0x40u, 0x74u, 0x3du, 0x13u, 0x40u, 0x42u,
        0x00u, 0x00u, 0x00u, 0x64u, 0x00u, 0x0fu, 0x42u, 0x40u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + DMON_BOX_SIZE + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata parsed = {0};
    const jxsv_mastering_display *display = &parsed.mastering_display;
    jxsv_codestream_view view = {0};
    size_t size = 0u;

    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    CHECK(insert_video_support_child(segment, sizeof(segment), &size, dmon, sizeof(dmon)) == 0);
    CHECK(jxsv_picture_segment_parse(segment, size, &parsed, &view) == JXSV_STATUS_OK);
    CHECK(parsed.has_mastering_display == 1u && display->green_x == 15000u &&
          display->green_y == 30000u && display->blue_x == 7500u && display->blue_y == 3000u &&
          display->red_x == 32000u && display->red_y == 16500u &&
          display->white_point_x == 15635u && display->white_point_y == 16450u &&
          display->minimum_luminance == 100u && display->maximum_luminance == 1000000u &&
          display->maximum_content_light_level == 0u &&
          display->maximum_frame_average_light_level == 0u);
    CHECK(view.data == segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + DMON_BOX_SIZE);
    return 0;
}

/* bmdm (A.5.3.4) and jptp (A.5.3.6) after jxpl, with boxes of another type around them, which
 * A.5.3.1 lets other standards define and A.6 has readers skip. jptp uses LBox = 1 and an XLBox
 * of 22 (A.3.2, Table A.1). */
static int test_video_support_children(void)
{
    static const uint8_t unknown[] = {0u, 0u, 0u, 10u, 'x', 'b', 'o', 'x', 0xabu, 0xcdu};
    static const uint8_t buffer_model[BMDM_BOX_SIZE] = {0u,  0u, 0u, 14u,   'b',   'm',   'd',
                                                        'm', 2u, 0u, 0x01u, 0x18u, 0x00u, 0x2du};
    static const uint8_t transport[] = {0u, 0u, 0u, 1u, 'j', 'p', 't', 'p', 0u, 0u, 0u,
                                        0u, 0u, 0u, 0u, 22u, 0u,  16u, 4u,  0u, 0u, 0u};
    uint8_t
        segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CHILD_CAPACITY + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata expected;
    jxsv_picture_segment_metadata parsed;
    jxsv_codestream_view view;
    size_t codestream_size;
    size_t prefix_size = 0u;
    size_t size = 0u;

    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    CHECK(jxsv_picture_segment_parse(segment, size, &expected, &view) == JXSV_STATUS_OK);
    codestream_size = view.size;
    CHECK(insert_video_support_child(segment, sizeof(segment), &size, unknown, sizeof(unknown)) ==
              0 &&
          insert_video_support_child(segment, sizeof(segment), &size, buffer_model,
                                     sizeof(buffer_model)) == 0 &&
          insert_video_support_child(segment, sizeof(segment), &size, unknown, sizeof(unknown)) ==
              0 &&
          insert_video_support_child(segment, sizeof(segment), &size, transport,
                                     sizeof(transport)) == 0);
    expected.has_buffer_model = 1u;
    expected.buffer_model.type = 2u;
    expected.buffer_model.horizontal_blanking_coefficient_groups = 280u;
    expected.buffer_model.vertical_blanking_coefficient_groups = 45u;
    expected.has_transport_parameters = 1u;
    expected.transport_parameters.slices_per_processing_unit = 16u;
    expected.transport_parameters.parallel_processing_units = 4u;
    CHECK(jxsv_picture_segment_parse(segment, size, &parsed, &view) == JXSV_STATUS_OK);
    CHECK(metadata_equal(&parsed, &expected) && view.size == codestream_size &&
          view.data == segment + size - codestream_size);
    CHECK(jxsv_picture_segment_prefix_size(segment, size, &prefix_size) == JXSV_STATUS_OK &&
          prefix_size == size - codestream_size);
    return 0;
}

/* The builder writes bmdm, dmon, and jptp in the order of Figure A.7, with Rd, Tseq, and MTU 0. */
static int test_all_optional_children(void)
{
    static const uint8_t expected_bmdm[BMDM_BOX_SIZE] = {0u,  0u, 0u, 14u,   'b',   'm',   'd',
                                                         'm', 1u, 0u, 0x01u, 0x18u, 0x00u, 0x2du};
    static const uint8_t expected_jptp[JPTP_BOX_SIZE] = {0u,  0u, 0u, 14u, 'j', 'p', 't',
                                                         'p', 0u, 8u, 2u,  0u,  0u,  0u};
    const size_t prefix_size =
        JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + BMDM_BOX_SIZE + DMON_BOX_SIZE + JPTP_BOX_SIZE;
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed = {0};
    jxsv_codestream_view view = {0};
    uint8_t codestream[CODESTREAM_CAPACITY];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + BMDM_BOX_SIZE + DMON_BOX_SIZE +
                    JPTP_BOX_SIZE + CODESTREAM_CAPACITY];
    size_t codestream_size;
    size_t measured = 0u;
    size_t written = 0u;

    metadata.has_buffer_model = 1u;
    metadata.buffer_model.type = 1u;
    metadata.buffer_model.horizontal_blanking_coefficient_groups = 280u;
    metadata.buffer_model.vertical_blanking_coefficient_groups = 45u;
    metadata.has_mastering_display = 1u;
    metadata.mastering_display = p3_mastering_display();
    metadata.has_transport_parameters = 1u;
    metadata.transport_parameters.slices_per_processing_unit = 8u;
    metadata.transport_parameters.parallel_processing_units = 2u;
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u);
    /* Every byte comes from the builder, none from what the buffer held. */
    memset(segment, 0x5a, sizeof(segment));
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK &&
          written == prefix_size + codestream_size);
    CHECK(segment[3] == 106u && memcmp(segment + 4u, "jpvs", 4u) == 0);
    CHECK(memcmp(segment + 42u, expected_bmdm, sizeof(expected_bmdm)) == 0);
    CHECK(segment[59] == DMON_BOX_SIZE && memcmp(segment + 60u, "dmon", 4u) == 0);
    CHECK(memcmp(segment + 92u, expected_jptp, sizeof(expected_jptp)) == 0);
    CHECK(segment[109] == 18u && memcmp(segment + 110u, "colr", 4u) == 0);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK);
    CHECK(metadata_equal(&metadata, &parsed) && view.data == segment + prefix_size);
    CHECK(jxsv_picture_segment_prefix_size(segment, prefix_size, &measured) == JXSV_STATUS_OK &&
          measured == prefix_size);
    return 0;
}

static int expect_child_status(const uint8_t *box, size_t box_size, jxsv_status expected)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 2u * CHILD_CAPACITY +
                    CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata metadata = default_metadata();
    const jxsv_picture_segment_metadata unchanged = metadata;
    jxsv_codestream_view view = {(const uint8_t *)(uintptr_t)1u, 99u};
    size_t size = 0u;

    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    CHECK(insert_video_support_child(segment, sizeof(segment), &size, box, box_size) == 0);
    CHECK(jxsv_picture_segment_parse(segment, size, &metadata, &view) == expected);
    if (expected == JXSV_STATUS_OK)
    {
        /* The box changes nothing the parser reports. */
        CHECK(metadata_equal(&metadata, &unchanged) && view.data == segment + size - view.size &&
              view.size == size - JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE - box_size);
        return 0;
    }
    CHECK(metadata_equal(&metadata, &unchanged) && view.data == (const uint8_t *)(uintptr_t)1u &&
          view.size == 99u);
    return 0;
}

static int test_video_support_errors(void)
{
    static const uint8_t short_dmon[] = {0u, 0u, 0u, 8u, 'd', 'm', 'o', 'n'};
    static const uint8_t jpvi[22] = {0u, 0u, 0u, 22u, 'j', 'p', 'v', 'i'};
    static const uint8_t to_end_of_file[] = {0u, 0u, 0u, 0u, 'x', 'b', 'o', 'x'};
    static const uint8_t reserved_length[] = {0u, 0u, 0u, 7u, 'x', 'b', 'o', 'x'};
    static const uint8_t short_extended[] = {0u, 0u, 0u, 1u, 'x', 'b', 'o', 'x',
                                             0u, 0u, 0u, 0u, 0u,  0u,  0u,  8u};
    static const uint8_t empty_extended[] = {0u, 0u, 0u, 1u, 'x', 'b', 'o', 'x',
                                             0u, 0u, 0u, 0u, 0u,  0u,  0u,  16u};
    static const uint8_t overrun[] = {0u, 0u, 0u, 40u, 'x', 'b', 'o', 'x'};
    uint8_t dmon[2u * DMON_BOX_SIZE];
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + DMON_BOX_SIZE + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t codestream_size;
    size_t size = 0u;

    CHECK(expect_child_status(short_dmon, sizeof(short_dmon), JXSV_STATUS_INVALID_COMBINATION) ==
          0);
    CHECK(expect_child_status(jpvi, sizeof(jpvi), JXSV_STATUS_INVALID_COMBINATION) == 0);
    CHECK(expect_child_status(to_end_of_file, sizeof(to_end_of_file),
                              JXSV_STATUS_INVALID_COMBINATION) == 0);
    CHECK(expect_child_status(reserved_length, sizeof(reserved_length),
                              JXSV_STATUS_RESERVED_VALUE) == 0);
    CHECK(expect_child_status(short_extended, sizeof(short_extended),
                              JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    /* XLBox 16 is a box of its extended header only, which readers skip like any other. */
    CHECK(expect_child_status(empty_extended, sizeof(empty_extended), JXSV_STATUS_OK) == 0);
    CHECK(expect_child_status(overrun, sizeof(overrun), JXSV_STATUS_INVALID_COMBINATION) == 0);

    /* Take a valid dmon box from the builder, then repeat it and break its fields. */
    metadata.has_mastering_display = 1u;
    metadata.mastering_display = p3_mastering_display();
    codestream_size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &size) == JXSV_STATUS_OK);
    memcpy(dmon, segment + 42u, DMON_BOX_SIZE);
    memcpy(dmon + DMON_BOX_SIZE, segment + 42u, DMON_BOX_SIZE);
    CHECK(expect_child_status(dmon, sizeof(dmon), JXSV_STATUS_INVALID_COMBINATION) == 0);
    dmon[8] = 0xc3u; /* green x 50,002 */
    dmon[9] = 0x52u;
    CHECK(expect_child_status(dmon, DMON_BOX_SIZE, JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    memcpy(dmon, segment + 42u, DMON_BOX_SIZE);
    memcpy(dmon + 24u, dmon + 28u, 4u); /* minimum equal to maximum */
    CHECK(expect_child_status(dmon, DMON_BOX_SIZE, JXSV_STATUS_INVALID_COMBINATION) == 0);

    /* jpvs without jxpl, and jpvs sized to the end of the file. */
    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    memmove(segment + 30u, segment + 42u, size - 42u);
    size -= 12u;
    write_u32(segment, 30u);
    CHECK(expect_parse_error(segment, size, JXSV_STATUS_INVALID_COMBINATION) == 0);
    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    write_u32(segment, 0u);
    CHECK(expect_parse_error(segment, size, JXSV_STATUS_INVALID_COMBINATION) == 0);
    return 0;
}

/* Figure A.7 shows each optional child once, in the order bmdm, dmon, jptp. Rd, Tseq, and MTU
 * are 0 and Tbmd at most 2; other values are reserved (Tables A.12, A.14, and A.15). */
static int test_optional_child_errors(void)
{
    static const uint8_t bmdm[BMDM_BOX_SIZE] = {0u,  0u, 0u, 14u, 'b', 'm', 'd',
                                                'm', 1u, 0u, 0u,  1u,  0u,  2u};
    static const uint8_t jptp[JPTP_BOX_SIZE] = {0u,  0u, 0u, 14u, 'j', 'p', 't',
                                                'p', 0u, 8u, 2u,  0u,  0u,  0u};
    /* Table A.13. */
    static const uint8_t dmon[DMON_BOX_SIZE] = {
        0x00u, 0x00u, 0x00u, 0x24u, 'd',   'm',   'o',   'n',   0x3au, 0x98u, 0x75u, 0x30u,
        0x1du, 0x4cu, 0x0bu, 0xb8u, 0x7du, 0x00u, 0x40u, 0x74u, 0x3du, 0x13u, 0x40u, 0x42u,
        0x00u, 0x00u, 0x00u, 0x64u, 0x00u, 0x0fu, 0x42u, 0x40u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t short_bmdm[] = {0u, 0u, 0u, 12u, 'b', 'm', 'd', 'm', 1u, 0u, 0u, 1u};
    static const uint8_t short_jptp[] = {0u, 0u, 0u, 12u, 'j', 'p', 't', 'p', 0u, 8u, 2u, 0u};
    uint8_t boxes[2u * DMON_BOX_SIZE];

    CHECK(expect_child_status(short_bmdm, sizeof(short_bmdm), JXSV_STATUS_INVALID_COMBINATION) ==
          0);
    CHECK(expect_child_status(short_jptp, sizeof(short_jptp), JXSV_STATUS_INVALID_COMBINATION) ==
          0);
    memcpy(boxes, bmdm, sizeof(bmdm));
    boxes[8] = 3u; /* Tbmd */
    CHECK(expect_child_status(boxes, sizeof(bmdm), JXSV_STATUS_RESERVED_VALUE) == 0);
    memcpy(boxes, bmdm, sizeof(bmdm));
    boxes[9] = 1u; /* Rd */
    CHECK(expect_child_status(boxes, sizeof(bmdm), JXSV_STATUS_RESERVED_VALUE) == 0);
    memcpy(boxes, jptp, sizeof(jptp));
    boxes[11] = 1u; /* Tseq */
    CHECK(expect_child_status(boxes, sizeof(jptp), JXSV_STATUS_RESERVED_VALUE) == 0);
    memcpy(boxes, jptp, sizeof(jptp));
    boxes[13] = 1u; /* MTU */
    CHECK(expect_child_status(boxes, sizeof(jptp), JXSV_STATUS_RESERVED_VALUE) == 0);
    memcpy(boxes, jptp, sizeof(jptp));
    boxes[12] = 1u; /* MTU 256 */
    CHECK(expect_child_status(boxes, sizeof(jptp), JXSV_STATUS_RESERVED_VALUE) == 0);

#define CHECK_ORDER(first, second)                                                                 \
    memcpy(boxes, first, sizeof(first));                                                           \
    memcpy(boxes + sizeof(first), second, sizeof(second));                                         \
    CHECK(expect_child_status(boxes, sizeof(first) + sizeof(second),                               \
                              JXSV_STATUS_INVALID_COMBINATION) == 0)
    CHECK_ORDER(bmdm, bmdm);
    CHECK_ORDER(jptp, jptp);
    CHECK_ORDER(dmon, bmdm);
    CHECK_ORDER(jptp, bmdm);
    CHECK_ORDER(jptp, dmon);
#undef CHECK_ORDER
    return 0;
}

static int test_optional_child_builder_errors(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);

    CHECK(codestream_size != 0u);
    metadata.mastering_display = p3_mastering_display();
    metadata.has_mastering_display = 2u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    metadata.has_mastering_display = 1u;
    metadata.mastering_display.white_point_y = 50001u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    metadata.mastering_display = p3_mastering_display();
    metadata.mastering_display.minimum_luminance = metadata.mastering_display.maximum_luminance;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_INVALID_COMBINATION) == 0);
    metadata.has_mastering_display = 0u;
    metadata.has_buffer_model = 2u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    metadata.has_buffer_model = 1u;
    metadata.buffer_model.type = 3u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    metadata.has_buffer_model = 0u;
    metadata.has_transport_parameters = 2u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    return 0;
}

static int test_prefix_size(void)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t prefix_size = 0u;
    size_t size = 0u;

    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    CHECK(jxsv_picture_segment_prefix_size(NULL, size, &prefix_size) ==
              JXSV_STATUS_INVALID_ARGUMENT &&
          jxsv_picture_segment_prefix_size(segment, size, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_picture_segment_prefix_size(segment, size, &prefix_size) == JXSV_STATUS_OK &&
          prefix_size == JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE);
    prefix_size = 0u;
    CHECK(jxsv_picture_segment_prefix_size(segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE,
                                           &prefix_size) == JXSV_STATUS_OK &&
          prefix_size == JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE);
    prefix_size = 7u;
    CHECK(jxsv_picture_segment_prefix_size(segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE - 1u,
                                           &prefix_size) == JXSV_STATUS_TRUNCATED_INPUT &&
          prefix_size == 7u);
    /* A value that fails is refused too: tcod hour 24. */
    segment[26] = 24u;
    CHECK(jxsv_picture_segment_prefix_size(segment, size, &prefix_size) ==
              JXSV_STATUS_FIELD_OUT_OF_RANGE &&
          prefix_size == 7u);
    segment[26] = 0u;
    segment[50] = 1u; /* METH */
    CHECK(jxsv_picture_segment_prefix_size(segment, size, &prefix_size) ==
              JXSV_STATUS_RESERVED_VALUE &&
          prefix_size == 7u);
    return 0;
}

int main(void)
{
    return test_vectors() || test_frame_rates() || test_interlace_modes() ||
           test_builder_errors() || test_parser_errors() || test_parser_ignores_reserved_fields() ||
           test_unavailable_timecode() || test_build_timecode() ||
           test_codestream_header_errors() || test_registered_values_and_resources() ||
           test_profile_limits() || test_level_limits() || test_sublevel_rates() ||
           test_sublevel_codestream_size() || test_sublev4bpp_limits() ||
           test_sublev2bpp_limits() || test_check_arguments_and_boxes() ||
           test_sli_marker_refused() || test_encoder_codestreams() ||
           test_vertical_subsampling_signalling() || test_interlaced_level_sample_rate() ||
           test_mastering_display() || test_mastering_display_example() ||
           test_video_support_children() || test_video_support_errors() ||
           test_all_optional_children() || test_optional_child_errors() ||
           test_optional_child_builder_errors() || test_prefix_size() ||
           test_unknown_frame_rate() || test_unknown_sample_characteristics() ||
           test_colour_specification_method() || test_single_component() ||
           test_colour_transform() || test_capabilities_and_optional_markers();
}
