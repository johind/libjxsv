// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_common.h"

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
        .sample_bit_depth = 10u,
        .sampling_structure = JXSV_SAMPLING_YCBCR_422,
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
           left->interlaced == right->interlaced &&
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
    case JXSV_SAMPLING_YCBCR_422:
        component_count = 3u;
        factors[0] = 0x11u;
        factors[1] = 0x21u;
        factors[2] = 0x21u;
        break;
    case JXSV_SAMPLING_YCBCR_444:
    case JXSV_SAMPLING_RGB_444:
        component_count = 3u;
        memset(factors, 0x11, 3u);
        break;
    case JXSV_SAMPLING_YCBCR_AUX_4224:
        component_count = 4u;
        factors[0] = 0x11u;
        factors[1] = 0x21u;
        factors[2] = 0x21u;
        factors[3] = 0x11u;
        break;
    case JXSV_SAMPLING_YCBCR_AUX_4444:
    case JXSV_SAMPLING_RGB_AUX_4444:
        component_count = 4u;
        memset(factors, 0x11, 4u);
        break;
    case JXSV_SAMPLING_YCBCR_420:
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
        unsigned int interlaced;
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
        jxsv_span view = {0};

        line[strcspn(line, "\r\n")] = '\0';
        ++line_number;
        if (line_number == 1u)
        {
            CHECK(strcmp(line,
                         "id,brat,rate_numerator,rate_denominator,interlaced,bit_depth,sampling,"
                         "hours,minutes,seconds,frames,ppih,plev,primaries,transfer,matrix,"
                         "full_range,prefix,codestream") == 0);
            continue;
        }
        CHECK(sscanf(line,
                     "%63[^,],%lu,%lu,%lu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%120[^,],%384s",
                     name, &bitrate, &rate_numerator, &rate_denominator, &interlaced, &bit_depth,
                     &sampling, &hours, &minutes, &seconds, &frames, &ppih, &plev, &primaries,
                     &transfer, &matrix, &full_range, prefix_text, codestream_text) == 19);
        CHECK(bitrate <= UINT32_MAX && rate_numerator <= UINT32_MAX &&
              rate_denominator <= UINT32_MAX &&
              parse_hex(prefix_text, expected, sizeof(expected), &expected_size) == 0 &&
              expected_size == sizeof(expected) &&
              parse_hex(codestream_text, codestream, sizeof(codestream), &codestream_size) == 0);
        metadata = (jxsv_picture_segment_metadata){
            .maximum_bitrate_mbps = (uint32_t)bitrate,
            .frame_rate_numerator = (uint32_t)rate_numerator,
            .frame_rate_denominator = (uint32_t)rate_denominator,
            .interlaced = (uint8_t)interlaced,
            .sample_bit_depth = (uint8_t)bit_depth,
            .sampling_structure = (jxsv_sampling_structure)sampling,
            .timecode_hours = (uint8_t)hours,
            .timecode_minutes = (uint8_t)minutes,
            .timecode_seconds = (uint8_t)seconds,
            .timecode_frames = (uint8_t)frames,
            .ppih = (uint16_t)ppih,
            .plev = (uint16_t)plev,
            .colour_primaries = (uint16_t)primaries,
            .transfer_characteristics = (uint16_t)transfer,
            .matrix_coefficients = (uint16_t)matrix,
            .full_range = (uint8_t)full_range,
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
    jxsv_span view = {0};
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

/* RFC 9134 section 3.4 has both field segments say interlaced. VSF TR-08:2026 8.1.2.2 writes that
 * as Interlace_Mode 1, and the parser reads 2 as well. */
static int test_interlaced_flag(void)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t codestream[CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_span view;
    const size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 540u);
    size_t written;

    CHECK(codestream_size != 0u);
    metadata.interlaced = 1u;
    CHECK(jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(segment[20] == 0x42u); /* Interlace_Mode 1, denominator code 2 */
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
          parsed.interlaced == 1u);
    segment[20] = 0x82u;
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
          parsed.interlaced == 1u);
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

/* The codestream has the structure payload mapping reads: the builder and the parser accept it. */
static int expect_accepted(const uint8_t *codestream, size_t codestream_size,
                           const jxsv_picture_segment_metadata *metadata)
{
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata parsed;
    jxsv_span view;
    size_t written = 0u;

    CHECK(jxsv_picture_segment_build(metadata, codestream, codestream_size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
          view.size == codestream_size && memcmp(view.data, codestream, codestream_size) == 0);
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
    CHECK_METADATA_ERROR(interlaced, 2u, JXSV_STATUS_FIELD_OUT_OF_RANGE);

    CHECK_METADATA_ERROR(sample_bit_depth, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(sample_bit_depth, 17u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(sample_bit_depth, 16u, JXSV_STATUS_METADATA_MISMATCH);
    CHECK_METADATA_ERROR(sample_bit_depth, 8u, JXSV_STATUS_METADATA_MISMATCH);
    CHECK_METADATA_ERROR(sampling_structure, (jxsv_sampling_structure)7,
                         JXSV_STATUS_RESERVED_VALUE);
    CHECK_METADATA_ERROR(sampling_structure, (jxsv_sampling_structure)8,
                         JXSV_STATUS_RESERVED_VALUE);
    CHECK_METADATA_ERROR(timecode_hours, 24u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_minutes, 60u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_seconds, 60u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_frames, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(timecode_frames, 61u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_METADATA_ERROR(full_range, 2u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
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
    jxsv_span view = {(const uint8_t *)(uintptr_t)1u, 99u};
    const jxsv_span unchanged_view = view;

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
    jxsv_span view = {(const uint8_t *)(uintptr_t)1u, 99u};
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
    /* schar's 4:2:0 contradicts this 4:2:2 codestream, which a receiver may ignore. */
    memcpy(malformed, segment, segment_size);
    malformed[25] = (uint8_t)((segment[25] & 0xf0u) | 3u);
    CHECK(jxsv_picture_segment_parse(malformed, segment_size, &metadata, &view) == JXSV_STATUS_OK &&
          metadata.sampling_structure == JXSV_SAMPLING_YCBCR_420);
    /* jxpl repeats the codestream's Ppih and Plev (ISO/IEC 21122-3 A.5.3.3). */
    for (index = 38u; index < 42u; ++index)
    {
        memcpy(malformed, segment, segment_size);
        malformed[index] ^= 1u;
        CHECK(expect_parse_error(malformed, segment_size, JXSV_STATUS_METADATA_MISMATCH) == 0);
    }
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
    jxsv_span view;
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
    jxsv_span view;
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
    jxsv_span view;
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
    metadata.timecode_hours = 0u;
    metadata.timecode_minutes = 10u;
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

/* The codestream breaks the structure payload mapping reads, so the builder and the parser refuse
 * it for the same reason. */
static int expect_codestream_error(const uint8_t *codestream, size_t codestream_size,
                                   const jxsv_picture_segment_metadata *metadata,
                                   jxsv_status expected)
{
    uint8_t valid_codestream[CODESTREAM_CAPACITY];
    uint8_t valid_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t malformed_segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    size_t valid_codestream_size;
    size_t valid_segment_size = 0u;

    CHECK(expect_build_error(metadata, codestream, codestream_size, expected) == 0);
    valid_codestream_size =
        make_codestream(valid_codestream, sizeof(valid_codestream), metadata, 1u, 1u);
    CHECK(valid_codestream_size != 0u);
    CHECK(jxsv_picture_segment_build(metadata, valid_codestream, valid_codestream_size,
                                     valid_segment, sizeof(valid_segment),
                                     &valid_segment_size) == JXSV_STATUS_OK);
    CHECK(codestream_size <= CODESTREAM_CAPACITY);
    memcpy(malformed_segment, valid_segment, JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE);
    memcpy(malformed_segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE, codestream,
           codestream_size);
    CHECK(expect_parse_error(malformed_segment,
                             JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + codestream_size,
                             expected) == 0);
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
    CHECK_STREAM_MUTATION(CDT_OFFSET + 5u, 0x10u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_STREAM_MUTATION(CDT_OFFSET + 4u, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK_STREAM_MUTATION(PIH_NC_OFFSET, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE);
    /* Table A.7: NL,x is 1 to 8, and NL,y at most min(NL,x, 6). */
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0x90u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0x87u, JXSV_STATUS_RESERVED_VALUE);
    CHECK_STREAM_MUTATION(PIH_WAVELET_OFFSET, 0x12u, JXSV_STATUS_RESERVED_VALUE);
#undef CHECK_STREAM_MUTATION

    /* Payload mapping does not judge fields that do not shape the slices: a reserved profile and
     * level, and Ng, Ss, Fq and Br, Fslc and Ppoc, and Rl, Qpih, Fs and Rm beyond their ranges. */
#define CHECK_CONFORMANCE_MUTATION(byte_offset, value)                                             \
    do                                                                                             \
    {                                                                                              \
        memcpy(malformed, valid, valid_size);                                                      \
        malformed[(byte_offset)] = (value);                                                        \
        CHECK(expect_accepted(malformed, valid_size, &metadata) == 0);                             \
    } while (0)
    CHECK_CONFORMANCE_MUTATION(PIH_PPIH_OFFSET, 0x12u);
    CHECK_CONFORMANCE_MUTATION(PIH_PLEV_OFFSET, 0xffu);
    CHECK_CONFORMANCE_MUTATION(PIH_NG_OFFSET, 3u);
    CHECK_CONFORMANCE_MUTATION(PIH_SS_OFFSET, 7u);
    CHECK_CONFORMANCE_MUTATION(PIH_FQ_BR_OFFSET, 0x85u);
    CHECK_CONFORMANCE_MUTATION(PIH_FLAGS_OFFSET, 0x13u);
    CHECK_CONFORMANCE_MUTATION(PIH_CODING_OFFSET, 0x60u);
#undef CHECK_CONFORMANCE_MUTATION

    memcpy(malformed, valid, valid_size);
    offset = wgt_offset(valid);
    write_u16(malformed + offset + 2u, UINT16_MAX);
    CHECK(expect_codestream_error(malformed, valid_size, &metadata, JXSV_STATUS_TRUNCATED_INPUT) ==
          0);
    /* One byte past the end of the codestream. */
    write_u16(malformed + offset + 2u, (uint16_t)(valid_size - offset - 1u));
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
    write_u32(malformed + PIH_LCOD_OFFSET, (uint32_t)valid_size - 1u);
    CHECK(expect_codestream_error(malformed, valid_size, &metadata,
                                  JXSV_STATUS_INVALID_COMBINATION) == 0);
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

    /* A.4.3: capability bits are for the decoder. */
    for (index = 0u; index < 8u; ++index)
    {
        const uint8_t capabilities = (uint8_t)(1u << index);

        memcpy(malformed, valid, valid_size);
        malformed_size = valid_size;
        CHECK(insert_bytes(malformed, sizeof(malformed), &malformed_size, 6u, &capabilities, 1u) ==
              0);
        write_u16(malformed + 4u, 3u);
        write_u16(malformed + 9u, 26u);
        write_u32(malformed + PIH_LCOD_OFFSET + 1u, (uint32_t)malformed_size);
        CHECK(expect_accepted(malformed, malformed_size, &metadata) == 0);
    }
    return 0;
}

static int test_sli_marker_refused(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    jxsv_picture_segment_metadata parsed;
    jxsv_span view;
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
    jxsv_span slices[16];
    const jxsv_stream_config config = {
        .transmission_mode = transmission,
        .packetization_mode = packetization,
        .scan_mode = JXSV_SCAN_PROGRESSIVE,
        .width = width,
        .height = height,
    };
    const jxsv_packetizer_config packetizer_config = {
        .stream = config,
        .maximum_payload_size = sizeof(payloads[0]),
    };
    const jxsv_span frame = {segment, segment_size};
    jxsv_packetizer packetizer;
    jxsv_depacketizer depacketizer;
    jxsv_depacketizer_result result = {0};
    jxsv_status status = JXSV_STATUS_IN_PROGRESS;
    size_t count = 0u;
    size_t sent;

    CHECK(jxsv_packetizer_init(&packetizer, &packetizer_config, slices, 16u) == JXSV_STATUS_OK);
    CHECK(jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) == JXSV_STATUS_OK);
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
    CHECK(result.picture_segment.size == segment_size &&
          memcmp(result.picture_segment.data, segment, segment_size) == 0 &&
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
        jxsv_sampling_structure sampling_structure;
    } encoded[] = {
        {"main420-nly1.jxs", 12u, JXSV_SAMPLING_YCBCR_420},
        {"high420-nly2.jxs", 12u, JXSV_SAMPLING_YCBCR_420},
        {"main422-nly0.jxs", 10u, JXSV_SAMPLING_YCBCR_422},
        {"main422-nly1.jxs", 10u, JXSV_SAMPLING_YCBCR_422},
        {"main444-nly1.jxs", 8u, JXSV_SAMPLING_YCBCR_444},
    };
    static uint8_t codestream[8192];
    static uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + sizeof(codestream)];
    size_t index;

    for (index = 0u; index < sizeof(encoded) / sizeof(encoded[0]); ++index)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        jxsv_picture_segment_metadata parsed;
        jxsv_span view;
        const size_t size =
            read_encoder_codestream(encoded[index].name, codestream, sizeof(codestream));
        jxsv_codestream_header header;
        size_t written = 0u;
        size_t mode;

        CHECK(size != 0u);
        CHECK(jxsv_codestream_header_parse(codestream, size, &header) == JXSV_STATUS_OK);
        metadata.maximum_bitrate_mbps = 10u;
        metadata.sample_bit_depth = encoded[index].bit_depth;
        metadata.sampling_structure = encoded[index].sampling_structure;
        metadata.ppih = header.ppih;
        metadata.plev = header.plev;
        CHECK(jxsv_picture_segment_build(&metadata, codestream, size, segment, sizeof(segment),
                                         &written) == JXSV_STATUS_OK);
        CHECK(jxsv_picture_segment_parse(segment, written, &parsed, &view) == JXSV_STATUS_OK &&
              metadata_equal(&parsed, &metadata) && view.size == size);
        for (mode = 0u; mode < 3u; ++mode)
        {
            CHECK(round_trip_segment(
                      segment, written, header.width, header.height,
                      mode == 2u ? JXSV_TRANSMISSION_ARBITRARY : JXSV_TRANSMISSION_SEQUENTIAL,
                      mode == 0u ? JXSV_PACKETIZATION_CODESTREAM : JXSV_PACKETIZATION_SLICE) == 0);
        }
    }
    return 0;
}

/* ISO/IEC 21122-3 A.5.3.2: schar names the bit depth, the components, and their subsampling, so the
 * builder refuses a schar the codestream contradicts. */
static int test_builder_sample_characteristics(void)
{
    static const jxsv_sampling_structure structures[] = {
        JXSV_SAMPLING_YCBCR_422,   JXSV_SAMPLING_YCBCR_444,      JXSV_SAMPLING_RGB_444,
        JXSV_SAMPLING_YCBCR_420,   JXSV_SAMPLING_YCBCR_AUX_4224, JXSV_SAMPLING_YCBCR_AUX_4444,
        JXSV_SAMPLING_RGB_AUX_4444};
    /* The codestream does not say whether its components are YCbCr or R'G'B'. */
    static const unsigned int same_components[] = {0u, 1u, 1u, 3u, 4u, 5u, 5u};
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t of_codestream;
    size_t declared;
    size_t component;

    for (of_codestream = 0u; of_codestream < 7u; ++of_codestream)
    {
        jxsv_picture_segment_metadata metadata = default_metadata();
        size_t size;

        metadata.sampling_structure = structures[of_codestream];
        size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
        CHECK(size != 0u);
        for (declared = 0u; declared < 7u; ++declared)
        {
            metadata.sampling_structure = structures[declared];
            if (same_components[declared] == same_components[of_codestream])
                CHECK(expect_accepted(codestream, size, &metadata) == 0);
            else
                CHECK(expect_build_error(&metadata, codestream, size,
                                         JXSV_STATUS_METADATA_MISMATCH) == 0);
        }
    }
    /* Every component counts, in its depth and in its factors. */
    for (component = 0u; component < 3u; ++component)
    {
        const jxsv_picture_segment_metadata metadata = default_metadata();
        const size_t size =
            make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);

        CHECK(size != 0u);
        codestream[CDT_OFFSET + 4u + 2u * component] = 12u;
        CHECK(expect_build_error(&metadata, codestream, size, JXSV_STATUS_METADATA_MISMATCH) == 0);
        codestream[CDT_OFFSET + 4u + 2u * component] = 10u;
        codestream[CDT_OFFSET + 5u + 2u * component] = component == 0u ? 0x21u : 0x11u;
        CHECK(expect_build_error(&metadata, codestream, size, JXSV_STATUS_METADATA_MISMATCH) == 0);
    }
    return 0;
}

/* jxsv_codestream_header_parse needs no more than the first slice header. */
static int test_codestream_header_parse(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    jxsv_codestream_header header;
    jxsv_codestream_header unchanged;
    size_t size;
    size_t header_end;
    size_t end;
    size_t index;

    metadata.sampling_structure = JXSV_SAMPLING_YCBCR_AUX_4224;
    size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    CHECK(size != 0u);
    header_end = slh_offset(codestream);
    CHECK(jxsv_codestream_header_parse(NULL, size, &header) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_codestream_header_parse(codestream, size, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    for (end = 0u; end <= size; ++end)
    {
        const int whole = end == header_end || end >= header_end + 6u;

        memset(&header, 0xa5, sizeof(header));
        unchanged = header;
        if (!whole)
        {
            const jxsv_status status = jxsv_codestream_header_parse(codestream, end, &header);

            /* A cut between two marker segments looks like a header without the rest. */
            CHECK(status == JXSV_STATUS_TRUNCATED_INPUT ||
                  status == JXSV_STATUS_INVALID_COMBINATION);
            CHECK(memcmp(&header, &unchanged, sizeof(header)) == 0);
            continue;
        }
        CHECK(jxsv_codestream_header_parse(codestream, end, &header) == JXSV_STATUS_OK);
        /* 1080 lines in one-line precincts, 16 a slice. */
        CHECK(header.ppih == UINT16_C(0x1500) && header.plev == UINT16_C(0x1004) &&
              header.width == 1920u && header.height == 1080u && header.component_count == 4u &&
              header.slice_count == 68u);
        for (index = 0u; index < JXSV_MAXIMUM_COMPONENTS; ++index)
        {
            const int chroma = index == 1u || index == 2u;

            CHECK(header.bit_depth[index] == (index < 4u ? 10u : 0u));
            CHECK(header.sampling_x[index] == (index < 4u ? (chroma ? 2u : 1u) : 0u));
            CHECK(header.sampling_y[index] == (index < 4u ? 1u : 0u));
        }
    }
    /* Eight components fit, which the CDT segment then contradicts. Nine do not. */
    codestream[PIH_NC_OFFSET] = 8u;
    CHECK(jxsv_codestream_header_parse(codestream, size, &header) ==
          JXSV_STATUS_INVALID_COMBINATION);
    codestream[PIH_NC_OFFSET] = 9u;
    CHECK(jxsv_codestream_header_parse(codestream, size, &header) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    codestream[PIH_NC_OFFSET] = 4u;
    /* Table A.7 allows NL,x up to 8 with NL,y up to 6. */
    codestream[PIH_WAVELET_OFFSET] = 0x86u;
    CHECK(jxsv_codestream_header_parse(codestream, size, &header) == JXSV_STATUS_OK);
    /* Wf, Hf, and Hsl, each alone, must not be 0. */
    for (index = 4u; index <= 10u; index += index == 4u ? 2u : 4u)
    {
        uint8_t *const field = codestream + PIH_PPIH_OFFSET + index;
        const uint8_t saved[2] = {field[0], field[1]};

        memset(field, 0, 2u);
        CHECK(jxsv_codestream_header_parse(codestream, size, &header) ==
              JXSV_STATUS_FIELD_OUT_OF_RANGE);
        memcpy(field, saved, 2u);
    }
    return 0;
}

/* The builder writes the boxes before a codestream that already lies in the output. */
static int test_build_in_place(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t expected[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + 36u + CODESTREAM_CAPACITY];
    uint8_t segment[sizeof(expected)];
    uint8_t codestream[CODESTREAM_CAPACITY];
    const size_t size = make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);
    size_t required = 0u;
    size_t written = 0u;
    size_t offset;

    CHECK(size != 0u);
    metadata.has_mastering_display = 1u;
    metadata.mastering_display = test_mastering_display();
    CHECK(jxsv_picture_segment_build(&metadata, codestream, size, expected, sizeof(expected),
                                     &required) == JXSV_STATUS_OK);
    memset(segment, 0x5a, sizeof(segment));
    CHECK(jxsv_picture_segment_size(&metadata, size, &written) == JXSV_STATUS_OK &&
          written == required);
    memcpy(segment + written - size, codestream, size);
    written = 0u;
    CHECK(jxsv_picture_segment_build(&metadata, segment + required - size, size, segment,
                                     sizeof(segment), &written) == JXSV_STATUS_OK);
    CHECK(written == required && memcmp(segment, expected, required) == 0);
    /* A codestream elsewhere in the output moves to its place. */
    for (offset = 0u; offset <= required - size; offset += 7u)
    {
        memset(segment, 0x5a, sizeof(segment));
        memcpy(segment + offset, codestream, size);
        CHECK(jxsv_picture_segment_build(&metadata, segment + offset, size, segment,
                                         sizeof(segment), &written) == JXSV_STATUS_OK);
        CHECK(written == required && memcmp(segment, expected, required) == 0);
    }
    return 0;
}

#define BMDM_BOX_SIZE 14u
#define DMON_BOX_SIZE 36u
#define JPTP_BOX_SIZE 14u
#define CHILD_CAPACITY 64u

/* Offsets in a segment that the builder wrote without optional jpvs children. */
#define SEGMENT_FRAT_OFFSET 20u
#define SEGMENT_SCHAR_OFFSET 24u
#define SEGMENT_COLR_OFFSET 42u

/* ISO/IEC 21122-3 A.5.3.2: frat is 0 when the frame rate is unknown. */
static int test_unknown_frame_rate(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t rebuilt[sizeof(segment)];
    jxsv_span view;
    size_t segment_size = 0u;
    size_t written = 0u;

    CHECK(build_default(segment, sizeof(segment), &segment_size) == 0);
    memset(segment + SEGMENT_FRAT_OFFSET, 0, 4u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    CHECK(metadata.frame_rate_numerator == 0u && metadata.frame_rate_denominator == 0u &&
          metadata.interlaced == 0u && metadata.sample_bit_depth == 10u);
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

    write_u32(segment + SEGMENT_FRAT_OFFSET, 0u);
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);
    /* The builder writes a known frame rate. */
    CHECK(jxsv_picture_segment_build(&metadata, view.data, view.size, rebuilt, sizeof(rebuilt),
                                     &written) == JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* ISO/IEC 21122-3 A.5.3.2: with Valid_Flag clear, the other schar subfields are 0 and the sample
 * characteristics are not signalled. */
static int test_unknown_sample_characteristics(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY];
    uint8_t rebuilt[sizeof(segment)];
    uint8_t *const cdt = segment + JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CDT_OFFSET;
    jxsv_span view;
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
    /* A codestream that fits no Sampling_Structure, here with components of different depths, is
     * read all the same. */
    write_u16(segment + SEGMENT_SCHAR_OFFSET, 0u);
    cdt[4] = 12u;
    CHECK(jxsv_picture_segment_parse(segment, segment_size, &metadata, &view) == JXSV_STATUS_OK);

    /* The builder writes signalled sample characteristics. */
    metadata = default_metadata();
    metadata.sample_bit_depth = 0u;
    CHECK(jxsv_picture_segment_build(&metadata, view.data, view.size, rebuilt, sizeof(rebuilt),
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

    colour.sampling_structure = JXSV_SAMPLING_YCBCR_444;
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

/* One component, 4:0:0. VSF TR-08:2026 Table 1 signals it with schar Sampling_Structure 0. */
static int test_single_component(void)
{
    uint8_t codestream[CODESTREAM_CAPACITY];
    jxsv_picture_segment_metadata metadata = default_metadata();
    const size_t size = make_gray_codestream(codestream, sizeof(codestream), &metadata);

    CHECK(size != 0u);
    CHECK(expect_accepted(codestream, size, &metadata) == 0);
    metadata.sampling_structure = JXSV_SAMPLING_YCBCR_444; /* needs three components */
    CHECK(expect_build_error(&metadata, codestream, size, JXSV_STATUS_METADATA_MISMATCH) == 0);
    return 0;
}

/* ISO/IEC 21122-3 A.5.4.3, Table A.18: METH 5 is the only method; others are reserved and may
 * carry more fields, so the method is reported before the box size. */
static int test_colour_specification_method(void)
{
    static const uint8_t extra[2] = {0u, 0u};
    jxsv_picture_segment_metadata metadata;
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + CODESTREAM_CAPACITY + sizeof(extra)];
    jxsv_span view;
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
static int test_dmon_box(void)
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
    jxsv_span view = {0};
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
    metadata.mastering_display = test_mastering_display();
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
    jxsv_span view = {0};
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
    jxsv_span view;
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
    jxsv_span view = {0};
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
    metadata.mastering_display = test_mastering_display();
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
    jxsv_span view = {(const uint8_t *)(uintptr_t)1u, 99u};
    size_t size = 0u;

    CHECK(build_default(segment, sizeof(segment), &size) == 0);
    CHECK(insert_video_support_child(segment, sizeof(segment), &size, box, box_size) == 0);
    CHECK(jxsv_picture_segment_parse(segment, size, &metadata, &view) == expected);
    if (expected == JXSV_STATUS_OK)
    {
        /* The boxes change none of the other values. */
        CHECK(metadata.maximum_bitrate_mbps == unchanged.maximum_bitrate_mbps &&
              metadata.sample_bit_depth == unchanged.sample_bit_depth &&
              metadata.colour_primaries == unchanged.colour_primaries &&
              view.data == segment + size - view.size &&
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
    metadata.mastering_display = test_mastering_display();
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

/* Each optional child comes at most once. A.5.3.1 fixes the places of jpvi and jxpl only, so the
 * others are read in any order. Rd, Tseq, and MTU are 0 and Tbmd at most 2; other values are
 * reserved (Tables A.12, A.14, and A.15). */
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

#define CHECK_PAIR(first, second, expected)                                                        \
    memcpy(boxes, first, sizeof(first));                                                           \
    memcpy(boxes + sizeof(first), second, sizeof(second));                                         \
    CHECK(expect_child_status(boxes, sizeof(first) + sizeof(second), (expected)) == 0)
    CHECK_PAIR(bmdm, bmdm, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_PAIR(dmon, dmon, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_PAIR(jptp, jptp, JXSV_STATUS_INVALID_COMBINATION);
    CHECK_PAIR(dmon, bmdm, JXSV_STATUS_OK);
    CHECK_PAIR(jptp, bmdm, JXSV_STATUS_OK);
    CHECK_PAIR(jptp, dmon, JXSV_STATUS_OK);
#undef CHECK_PAIR
    return 0;
}

static int test_optional_child_builder_errors(void)
{
    jxsv_picture_segment_metadata metadata = default_metadata();
    uint8_t codestream[CODESTREAM_CAPACITY];
    size_t codestream_size =
        make_codestream(codestream, sizeof(codestream), &metadata, 1920u, 1080u);

    CHECK(codestream_size != 0u);
    metadata.mastering_display = test_mastering_display();
    metadata.has_mastering_display = 2u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    metadata.has_mastering_display = 1u;
    metadata.mastering_display.white_point_y = 50001u;
    CHECK(expect_build_error(&metadata, codestream, codestream_size,
                             JXSV_STATUS_FIELD_OUT_OF_RANGE) == 0);
    metadata.mastering_display = test_mastering_display();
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
    return test_vectors() || test_frame_rates() || test_interlaced_flag() ||
           test_builder_errors() || test_parser_errors() || test_parser_ignores_reserved_fields() ||
           test_unavailable_timecode() || test_build_timecode() ||
           test_codestream_header_errors() || test_codestream_header_parse() ||
           test_builder_sample_characteristics() || test_build_in_place() ||
           test_sli_marker_refused() || test_encoder_codestreams() || test_dmon_box() ||
           test_mastering_display_example() || test_video_support_children() ||
           test_video_support_errors() || test_all_optional_children() ||
           test_optional_child_errors() || test_optional_child_builder_errors() ||
           test_prefix_size() || test_unknown_frame_rate() ||
           test_unknown_sample_characteristics() || test_colour_specification_method() ||
           test_single_component();
}
