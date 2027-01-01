// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "test_check.h"

#include <jxsv/jxsv.h>

#include <stdio.h>
#include <string.h>

/* The presence flags are unsigned so that masks on `present` stay unsigned. */
_Static_assert(_Generic(JXSV_MEDIA_RATE, unsigned int: 1, default: 0) &&
                   _Generic(JXSV_MEDIA_RANGE, unsigned int: 1, default: 0),
               "JXSV_MEDIA_* flags must be unsigned int");

static int test_parse_and_serialize(void)
{
    static const char source[] =
        "rate=90000;packetmode=1;transmode=0;profile=Light422.10;level=2k-1;"
        "sublevel=Sublev3bpp;depth=10;width=16;height=16;exactframerate=25;interlace;"
        "segmented;sampling=YCbCr-4:2:2;colorimetry=BT709;TCS=SDR;RANGE=FULL;"
        "fbblevel=Fbblev3bpp;ignored=x";
    /* rate belongs in a=rtpmap (RFC 9134 section 8.1): it is checked, not kept or written. */
    static const char canonical[] =
        "packetmode=1;transmode=0;profile=Light422.10;level=2k-1;"
        "sublevel=Sublev3bpp;depth=10;width=16;height=16;exactframerate=25;interlace;"
        "segmented;sampling=YCbCr-4:2:2;colorimetry=BT709;TCS=SDR;RANGE=FULL";
    jxsv_media_parameters parameters = {0};
    jxsv_media_parameters reparsed = {0};
    char output[512] = {0};
    size_t written = 0u;

    CHECK(jxsv_media_parameters_parse(source, sizeof(source) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK((parameters.present & JXSV_MEDIA_RATE) == 0u && parameters.packetmode == 1u &&
          parameters.transmode == 0u && parameters.profile == 0x1500u &&
          parameters.level == 0x10u && parameters.sublevel == 0x04u &&
          parameters.sampling == JXSV_MEDIA_SAMPLING_YCBCR_422 &&
          parameters.colorimetry == JXSV_MEDIA_COLORIMETRY_BT709 &&
          parameters.range == JXSV_MEDIA_RANGE_FULL);
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_OK);
    CHECK(written == sizeof(canonical) - 1u && memcmp(output, canonical, written) == 0);
    CHECK(jxsv_media_parameters_parse(output, written, &reparsed, NULL) == JXSV_STATUS_OK &&
          jxsv_media_parameters_equal(&parameters, &reparsed));
    return 0;
}

static int test_defaults_and_errors(void)
{
    static const char minimal[] = "RATE=90000;packetmode=0;unknown";
    jxsv_media_parameters parameters = {0};

    CHECK(jxsv_media_parameters_parse(minimal, sizeof(minimal) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(parameters.transmode == 1u && parameters.range == JXSV_MEDIA_RANGE_NARROW &&
          (parameters.present & (JXSV_MEDIA_TRANSMODE | JXSV_MEDIA_RANGE)) == 0u);
    /* A digit above a small maximum is out of range, not a later combination error. */
    CHECK(jxsv_media_parameters_parse("packetmode=0;transmode=7", 24u, &parameters, NULL) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* RFC 9134 8.1 carries rate in a=rtpmap, so its example a=fmtp value has none. */
static int test_rfc9134_sdp_example(void)
{
    static const char example[] =
        "packetmode=0;sampling=YCbCr-4:2:2;width=1920;height=1080;depth=10;colorimetry=BT709;"
        "TCS=SDR;RANGE=FULL;TP=2110TPNL";
    static const char canonical[] =
        "packetmode=0;transmode=1;depth=10;width=1920;height=1080;sampling=YCbCr-4:2:2;"
        "colorimetry=BT709;TCS=SDR;RANGE=FULL";
    jxsv_media_parameters parameters;
    char output[256];
    size_t written = 0u;

    CHECK(jxsv_media_parameters_parse(example, sizeof(example) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK((parameters.present & JXSV_MEDIA_RATE) == 0u && parameters.packetmode == 0u &&
          parameters.width == 1920u && parameters.range == JXSV_MEDIA_RANGE_FULL);
    parameters.present |= JXSV_MEDIA_TRANSMODE;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
              JXSV_STATUS_OK &&
          written == sizeof(canonical) - 1u && memcmp(output, canonical, written) == 0);
    return 0;
}

/* ISO/IEC 21122-3:2024 (VSF TR-08:2026 Table 1) assigns 4:2:0 YCbCr to Sampling_Structure 3. */
static int test_420_sampling_structure(void)
{
    static const char declared[] = "packetmode=0;sampling=YCbCr-4:2:0";
    jxsv_media_parameters parameters;
    jxsv_stream_config config = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
        .width = 16u,
        .height = 16u,
    };
    jxsv_picture_segment_metadata metadata = {.sample_bit_depth = 10u,
                                              .sampling_structure = JXSV_SAMPLING_YCBCR_420,
                                              .matrix_coefficients = 1u};
    uint32_t mismatches = 0u;

    CHECK(jxsv_media_parameters_parse(declared, sizeof(declared) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    metadata.sampling_structure = (jxsv_sampling_structure)7;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches == JXSV_MEDIA_SAMPLING);
    return 0;
}

/* RFC 9134 7.1 declares a single key component as sampling=KEY, which VSF TR-08:2026 Table 1
 * sends with Sampling_Structure 0. */
static int test_key_sampling_structure(void)
{
    static const char declared[] = "packetmode=0;sampling=KEY";
    jxsv_media_parameters parameters;
    jxsv_stream_config config = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
        .width = 16u,
        .height = 16u,
    };
    jxsv_picture_segment_metadata metadata = {.sample_bit_depth = 8u,
                                              .sampling_structure = JXSV_SAMPLING_YCBCR_422};
    uint32_t mismatches = 0u;

    CHECK(jxsv_media_parameters_parse(declared, sizeof(declared) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    metadata.sampling_structure = JXSV_SAMPLING_YCBCR_444;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches == JXSV_MEDIA_SAMPLING);
    return 0;
}

static int test_validation(void)
{
    static const char source[] =
        "rate=90000;packetmode=1;transmode=0;profile=Light422.10;level=2k-1;"
        "sublevel=Sublev3bpp;depth=10;width=16;height=16;exactframerate=25;interlace;"
        "segmented;sampling=YCbCr-4:2:2;colorimetry=BT709;TCS=SDR;RANGE=NARROW";
    jxsv_media_parameters parameters;
    jxsv_stream_config config = {
        JXSV_TRANSMISSION_ARBITRARY, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PSF, 16u, 16u,
    };
    jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .frame_rate_numerator = 25u,
        .frame_rate_denominator = 1u,
        .interlaced = 1u,
        .sample_bit_depth = 10u,
        .ppih = 0x1500u,
        .plev = 0x1004u,
        .colour_primaries = 1u,
        .transfer_characteristics = 1u,
        .matrix_coefficients = 1u,
    };
    uint32_t mismatches = UINT32_MAX;

    CHECK(jxsv_media_parameters_parse(source, sizeof(source) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    config.width = 17u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          (mismatches & JXSV_MEDIA_WIDTH) != 0u);
    config.width = 16u;
    metadata.sampling_structure = JXSV_SAMPLING_YCBCR_444;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          (mismatches & JXSV_MEDIA_SAMPLING) != 0u);
    metadata.sampling_structure = JXSV_SAMPLING_YCBCR_422;
    config.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          (mismatches & JXSV_MEDIA_TRANSMODE) != 0u);
    config.packetization_mode = JXSV_PACKETIZATION_CODESTREAM;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          (mismatches & JXSV_MEDIA_PACKETMODE) != 0u);
    config.packetization_mode = JXSV_PACKETIZATION_SLICE;
    config.transmission_mode = JXSV_TRANSMISSION_ARBITRARY;
    parameters.present &= ~(uint32_t)JXSV_MEDIA_RANGE;
    metadata.full_range = 1u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches == JXSV_MEDIA_RANGE);
    parameters.colorimetry = JXSV_MEDIA_COLORIMETRY_UNSPECIFIED;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    metadata.full_range = 0u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches == JXSV_MEDIA_RANGE);
    return 0;
}

static int expect_colour(const char *source, uint16_t primaries, uint16_t transfer, uint16_t matrix,
                         unsigned int sampling, uint32_t expected_mismatches)
{
    jxsv_media_parameters parameters;
    const jxsv_stream_config config = {
        JXSV_TRANSMISSION_SEQUENTIAL,
        JXSV_PACKETIZATION_CODESTREAM,
        JXSV_SCAN_PROGRESSIVE,
        16u,
        16u,
    };
    jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .frame_rate_numerator = 25u,
        .frame_rate_denominator = 1u,
        .sample_bit_depth = 10u,
        .sampling_structure = (jxsv_sampling_structure)sampling,
        .ppih = 0x1500u,
        .plev = 0x1004u,
        .colour_primaries = primaries,
        .transfer_characteristics = transfer,
        .matrix_coefficients = matrix,
    };
    uint32_t mismatches = UINT32_MAX;

    CHECK(jxsv_media_parameters_parse(source, strlen(source), &parameters, NULL) == JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              (expected_mismatches == 0u ? JXSV_STATUS_OK : JXSV_STATUS_METADATA_MISMATCH) &&
          mismatches == expected_mismatches);
    return 0;
}

/* Rec. ITU-T H.273 Tables 2 to 4: code 2 is unspecified and agrees with any declaration, and
 * R'G'B' samples carry the identity matrix, code 0, whatever the colorimetry. */
static int test_colour_validation(void)
{
    static const char bt709[] = "rate=90000;packetmode=0;colorimetry=BT709;TCS=SDR";
    static const char pq[] = "rate=90000;packetmode=0;colorimetry=BT2100;TCS=PQ";
    static const char hlg[] = "rate=90000;packetmode=0;colorimetry=BT2020;TCS=HLG";

    return expect_colour(bt709, 1u, 1u, 1u, 0u, 0u) || expect_colour(bt709, 2u, 2u, 2u, 0u, 0u) ||
           expect_colour(bt709, 1u, 14u, 2u, 0u, 0u) ||
           expect_colour(bt709, 9u, 1u, 1u, 0u, JXSV_MEDIA_COLORIMETRY) ||
           expect_colour(bt709, 1u, 16u, 1u, 0u, JXSV_MEDIA_TCS) ||
           expect_colour(bt709, 1u, 1u, 0u, 2u, 0u) ||
           expect_colour(bt709, 1u, 1u, 1u, 2u, JXSV_MEDIA_COLORIMETRY) ||
           expect_colour(bt709, 1u, 1u, 0u, 0u, JXSV_MEDIA_COLORIMETRY) ||
           expect_colour(pq, 9u, 16u, 9u, 0u, 0u) || expect_colour(pq, 9u, 16u, 14u, 0u, 0u) ||
           expect_colour(pq, 9u, 18u, 9u, 0u, JXSV_MEDIA_TCS) ||
           expect_colour(pq, 9u, 2u, 9u, 0u, 0u) || expect_colour(pq, 9u, 16u, 0u, 6u, 0u) ||
           expect_colour(hlg, 9u, 18u, 9u, 0u, 0u) ||
           expect_colour(hlg, 9u, 18u, 14u, 0u, JXSV_MEDIA_COLORIMETRY);
}

/* VSF TR-08:2026 Table 2: BT.2020 SDR signals carry primaries 9, transfer 14 (10 bit) or 15
 * (12 bit), and matrix 9 (non-constant luminance) or 10 (constant luminance). */
static int test_bt2020_matrices(void)
{
    static const char bt2020[] = "rate=90000;packetmode=0;colorimetry=BT2020;TCS=SDR";

    return expect_colour(bt2020, 9u, 14u, 9u, 0u, 0u) ||
           expect_colour(bt2020, 9u, 15u, 9u, 0u, 0u) ||
           expect_colour(bt2020, 9u, 14u, 10u, 0u, 0u) ||
           expect_colour(bt2020, 9u, 15u, 10u, 0u, 0u) ||
           expect_colour(bt2020, 9u, 14u, 1u, 0u, JXSV_MEDIA_COLORIMETRY);
}

/* A payload that leaves frat or schar unknown (ISO/IEC 21122-3 A.5.3.2) cannot disagree with the
 * declared depth, sampling, or frame rate, and may carry RGB samples with the identity matrix. */
static int test_unknown_payload_values(void)
{
    static const char declared[] = "rate=90000;packetmode=0;depth=10;sampling=RGB;"
                                   "exactframerate=50;colorimetry=BT709";
    jxsv_media_parameters parameters;
    const jxsv_stream_config config = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
        .width = 16u,
        .height = 16u,
    };
    jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .ppih = 0x1500u,
        .plev = 0x1004u,
        .colour_primaries = 1u,
        .transfer_characteristics = 1u,
        .matrix_coefficients = 0u,
    };
    uint32_t mismatches = UINT32_MAX;

    CHECK(jxsv_media_parameters_parse(declared, sizeof(declared) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    /* A sampling structure left over beside an unknown bit depth says nothing either. */
    metadata.sampling_structure = JXSV_SAMPLING_RGB_444;
    metadata.matrix_coefficients = 1u;
    parameters.present &= ~(uint32_t)JXSV_MEDIA_SAMPLING;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    parameters.present |= JXSV_MEDIA_SAMPLING;
    metadata.sampling_structure = JXSV_SAMPLING_YCBCR_422;
    metadata.matrix_coefficients = 0u;
    metadata.sample_bit_depth = 10u;
    metadata.frame_rate_numerator = 25u;
    metadata.frame_rate_denominator = 1u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches == (JXSV_MEDIA_SAMPLING | JXSV_MEDIA_COLORIMETRY | JXSV_MEDIA_EXACTFRAMERATE));
    return 0;
}

static int test_constructed_states(void)
{
    jxsv_media_parameters clean = {
        .present = JXSV_MEDIA_PACKETMODE,
        .packetmode = 0u,
    };
    jxsv_media_parameters parameters = clean;
    char output[64] = {0};
    size_t written = 0u;

    parameters.sampling = (jxsv_media_sampling)UINT32_MAX;
    parameters.colorimetry = (jxsv_media_colorimetry)UINT32_MAX;
    parameters.tcs = (jxsv_media_tcs)UINT32_MAX;
    parameters.range = (jxsv_media_range)UINT32_MAX;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
              JXSV_STATUS_OK &&
          written == strlen("packetmode=0") && memcmp(output, "packetmode=0", written) == 0);
    CHECK(jxsv_media_parameters_equal(&parameters, &clean));

    parameters = clean;
    parameters.present |= JXSV_MEDIA_WIDTH;
    parameters.width = 0u;
    written = 17u;
    output[0] = 'x';
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
              JXSV_STATUS_FIELD_OUT_OF_RANGE &&
          written == 17u && output[0] == 'x');

    parameters = clean;
    parameters.present |= JXSV_MEDIA_EXACTFRAMERATE;
    parameters.frame_rate_numerator = 25u;
    parameters.frame_rate_denominator = 0u;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);

    parameters = clean;
    parameters.present |= JXSV_MEDIA_COLORIMETRY | JXSV_MEDIA_RANGE;
    parameters.colorimetry = JXSV_MEDIA_COLORIMETRY_BT2100;
    parameters.range = JXSV_MEDIA_RANGE_FULLPROTECT;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_COMBINATION);

    /* rate has no field to write; a=rtpmap carries it (RFC 9134 section 8.1). */
    parameters = clean;
    parameters.present |= JXSV_MEDIA_RATE;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_COMBINATION);

    /* RFC 9134 section 7.1 bounds width and height at 32767. */
    parameters = clean;
    parameters.present |= JXSV_MEDIA_HEIGHT;
    parameters.height = 32768u;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    parameters = clean;
    parameters.present |= JXSV_MEDIA_WIDTH;
    parameters.width = 32768u;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);

    parameters = clean;
    parameters.present &= ~(uint32_t)JXSV_MEDIA_PACKETMODE;
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_COMBINATION);
    return 0;
}

static int test_iso2024_parameters(void)
{
    static const char source[] = "rate=90000;packetmode=0;profile=Main420.12;level=1k-1;sublevel="
                                 "Sublev2bpp;sampling=YCbCr-4:2:0";
    static const char canonical[] = "packetmode=0;profile=Main420.12;level=1k-1;"
                                    "sublevel=Sublev2bpp;sampling=YCbCr-4:2:0";
    jxsv_media_parameters parameters = {0};
    jxsv_media_parameters reparsed = {0};
    static const char *const sampling_420[] = {
        "YCbCr-4:2:0",
        "CLYCbCr-4:2:0",
        "ICtCp-4:2:0",
    };
    static const jxsv_media_sampling expected_sampling_420[] = {
        JXSV_MEDIA_SAMPLING_YCBCR_420,
        JXSV_MEDIA_SAMPLING_CLYCBCR_420,
        JXSV_MEDIA_SAMPLING_ICTCP_420,
    };
    char output[512] = {0};
    char sampling_source[64];
    size_t index;
    size_t written = 0u;

    CHECK(jxsv_media_parameters_parse(source, sizeof(source) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(parameters.packetmode == 0u && parameters.profile == 0x3240u &&
          parameters.level == 0x04u && parameters.sublevel == 0x03u &&
          parameters.sampling == JXSV_MEDIA_SAMPLING_YCBCR_420);
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
          JXSV_STATUS_OK);
    CHECK(written == sizeof(canonical) - 1u && memcmp(output, canonical, written) == 0);
    CHECK(jxsv_media_parameters_parse(output, written, &reparsed, NULL) == JXSV_STATUS_OK &&
          jxsv_media_parameters_equal(&parameters, &reparsed));

    /* Test 5k-1 and High420.12 */
    memset(&parameters, 0, sizeof(parameters));
    static const char source2[] = "rate=90000;packetmode=0;profile=High420.12;level=5k-1";
    CHECK(jxsv_media_parameters_parse(source2, sizeof(source2) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(parameters.profile == 0x4240u && parameters.level == 0x2cu);

    for (index = 0u; index < sizeof(sampling_420) / sizeof(sampling_420[0]); ++index)
    {
        int length = snprintf(sampling_source, sizeof(sampling_source),
                              "rate=90000;packetmode=0;sampling=%s", sampling_420[index]);

        CHECK(length > 0 && (size_t)length < sizeof(sampling_source));
        CHECK(jxsv_media_parameters_parse(sampling_source, (size_t)length, &parameters, NULL) ==
              JXSV_STATUS_OK);
        CHECK(parameters.sampling == expected_sampling_420[index]);
    }
    return 0;
}

/* Each refusal names its reason, its parameter, and the entry it is in, in input order;
 * a combination is placed at the entry RFC 9134 forbids beside the others. */
static int test_faults(void)
{
    static const struct
    {
        const char *input;
        jxsv_status status;
        jxsv_media_fault_reason reason;
        uint32_t parameter;
        const char *entry;
    } cases[] = {
        {"packetmode=0;;width=16", JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_UNNAMED_ENTRY,
         0u, ";"},
        {"packetmode=0; =16", JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_UNNAMED_ENTRY, 0u,
         "=16"},
        {"packetmode=0;width=16;WIDTH=32", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_REPEATED, JXSV_MEDIA_WIDTH, "WIDTH=32"},
        {"packetmode=0; depth= ;width=16", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_MISSING_VALUE, JXSV_MEDIA_DEPTH, "depth="},
        {"packetmode=0;width", JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_VALUE,
         JXSV_MEDIA_WIDTH, "width"},
        {"packetmode=0;interlace=1", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_UNEXPECTED_VALUE, JXSV_MEDIA_INTERLACE, "interlace=1"},
        {"packetmode=0;exactframerate=59.94", JXSV_STATUS_FIELD_OUT_OF_RANGE,
         JXSV_MEDIA_FAULT_NOT_A_NUMBER, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=59.94"},
        {"packetmode=0;exactframerate=50/", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_NOT_A_NUMBER, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=50/"},
        {"packetmode=0;exactframerate=30000/1001/1", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_NOT_A_NUMBER, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=30000/1001/1"},
        {"packetmode=0;exactframerate=30000/x", JXSV_STATUS_FIELD_OUT_OF_RANGE,
         JXSV_MEDIA_FAULT_NOT_A_NUMBER, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=30000/x"},
        {"packetmode=0;exactframerate=0", JXSV_STATUS_FIELD_OUT_OF_RANGE,
         JXSV_MEDIA_FAULT_OUT_OF_RANGE, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=0"},
        {"packetmode=0;exactframerate=25/0", JXSV_STATUS_FIELD_OUT_OF_RANGE,
         JXSV_MEDIA_FAULT_OUT_OF_RANGE, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=25/0"},
        {"packetmode=0;depth=+10", JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_NOT_A_NUMBER,
         JXSV_MEDIA_DEPTH, "depth=+10"},
        {"packetmode=0;width=40000", JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
         JXSV_MEDIA_WIDTH, "width=40000"},
        {"packetmode=2", JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
         JXSV_MEDIA_PACKETMODE, "packetmode=2"},
        {"rate=48000;packetmode=0", JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
         JXSV_MEDIA_RATE, "rate=48000"},
        {"packetmode=0;height=0", JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_OUT_OF_RANGE,
         JXSV_MEDIA_HEIGHT, "height=0"},
        {"packetmode=0;exactframerate=50/1", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_UNREDUCED_RATIO, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=50/1"},
        {"packetmode=0;exactframerate=120000/2002", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_UNREDUCED_RATIO, JXSV_MEDIA_EXACTFRAMERATE, "exactframerate=120000/2002"},
        {"width=16;height=16", JXSV_STATUS_INVALID_COMBINATION, JXSV_MEDIA_FAULT_MISSING_PACKETMODE,
         JXSV_MEDIA_PACKETMODE, ""},
        {"packetmode=0;width=16;transmode=0", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_OUT_OF_ORDER_NEEDS_SLICE, JXSV_MEDIA_TRANSMODE, "transmode=0"},
        {"packetmode=0;segmented", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_SEGMENTED_NEEDS_INTERLACE, JXSV_MEDIA_SEGMENTED, "segmented"},
        {"packetmode=0;RANGE=FULLPROTECT;colorimetry=BT2100", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_RANGE_NOT_WITH_COLORIMETRY, JXSV_MEDIA_RANGE, "RANGE=FULLPROTECT"},
        /* A zero is refused where it stands, before the entry after it. */
        {"packetmode=0;width=0;height=x", JXSV_STATUS_FIELD_OUT_OF_RANGE,
         JXSV_MEDIA_FAULT_OUT_OF_RANGE, JXSV_MEDIA_WIDTH, "width=0"},
        {"packetmode=0;width=99999999999", JXSV_STATUS_FIELD_OUT_OF_RANGE,
         JXSV_MEDIA_FAULT_OUT_OF_RANGE, JXSV_MEDIA_WIDTH, "width=99999999999"},
        {"packetmode=0;width=99999x", JXSV_STATUS_FIELD_OUT_OF_RANGE, JXSV_MEDIA_FAULT_NOT_A_NUMBER,
         JXSV_MEDIA_WIDTH, "width=99999x"},
        /* A name libjxsv does not know is still the parameter's one value. */
        {"packetmode=0;profile=Main999.1;profile=Light422.10", JXSV_STATUS_INVALID_COMBINATION,
         JXSV_MEDIA_FAULT_REPEATED, JXSV_MEDIA_PROFILE, "profile=Light422.10"},
    };
    /* RFC 9134 section 8.1 ends its example with a semicolon; spaces may follow it. */
    static const char accepted[] = " packetmode=0 ; width = 16 ; ";
    jxsv_media_parameters parameters;
    jxsv_media_fault fault;
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        const size_t size = strlen(cases[index].input);
        const size_t entry = strlen(cases[index].entry);
        jxsv_media_parameters unchanged;

        /* A refusal publishes no parameters. */
        memset(&parameters, 0x5a, sizeof(parameters));
        unchanged = parameters;
        memset(&fault, 0xff, sizeof(fault));
        if (jxsv_media_parameters_parse(cases[index].input, size, &parameters, &fault) !=
                cases[index].status ||
            memcmp(&parameters, &unchanged, sizeof(parameters)) != 0 ||
            fault.reason != cases[index].reason || fault.parameter != cases[index].parameter ||
            fault.size != entry || fault.offset + fault.size > size ||
            memcmp(cases[index].input + fault.offset, cases[index].entry, entry) != 0)
        {
            fprintf(stderr, "fault case %zu: %s\n", index, cases[index].input);
            return 1;
        }
    }
    memset(&fault, 0xff, sizeof(fault));
    CHECK(jxsv_media_parameters_parse(accepted, sizeof(accepted) - 1u, &parameters, &fault) ==
              JXSV_STATUS_OK &&
          fault.reason == JXSV_MEDIA_FAULT_NONE && fault.parameter == 0u && fault.size == 0u);
    return 0;
}

/* Every listed value is one the parser reads and the serializer writes back. */
static int test_parameter_values(void)
{
    static const uint32_t enumerated[] = {
        JXSV_MEDIA_PROFILE,     JXSV_MEDIA_LEVEL, JXSV_MEDIA_SUBLEVEL, JXSV_MEDIA_SAMPLING,
        JXSV_MEDIA_COLORIMETRY, JXSV_MEDIA_TCS,   JXSV_MEDIA_RANGE,
    };
    static const char *const labels[] = {"profile",     "level", "sublevel", "sampling",
                                         "colorimetry", "TCS",   "RANGE"};
    static const size_t counts[] = {12u, 11u, 8u, 13u, 11u, 4u, 3u};
    const char *name = NULL;
    uint32_t code = 0u;
    size_t parameter;

    for (parameter = 0u; parameter < sizeof(enumerated) / sizeof(enumerated[0]); ++parameter)
    {
        size_t index = 0u;
        while (jxsv_media_parameter_value(enumerated[parameter], index, &name, &code) ==
               JXSV_STATUS_OK)
        {
            char source[96];
            char output[256];
            size_t written = 0u;
            jxsv_media_parameters parameters;
            const int length =
                snprintf(source, sizeof(source), "packetmode=0;%s=%s", labels[parameter], name);

            CHECK(length > 0 && (size_t)length < sizeof(source));
            CHECK(jxsv_media_parameters_parse(source, (size_t)length, &parameters, NULL) ==
                  JXSV_STATUS_OK);
            CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
                  JXSV_STATUS_OK);
            CHECK(written >= (size_t)length - 13u &&
                  memcmp(output + written - ((size_t)length - 13u), source + 13u,
                         (size_t)length - 13u) == 0);
            ++index;
        }
        CHECK(index == counts[parameter]);
        CHECK(jxsv_media_parameter_value(enumerated[parameter], index, &name, &code) ==
              JXSV_STATUS_DONE);
    }
    CHECK(jxsv_media_parameter_value(JXSV_MEDIA_PROFILE, 1u, &name, &code) == JXSV_STATUS_OK &&
          strcmp(name, "Light422.10") == 0 && code == 0x1500u);
    CHECK(jxsv_media_parameter_value(JXSV_MEDIA_WIDTH, 0u, &name, &code) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameter_value(JXSV_MEDIA_TCS, 0u, NULL, &code) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    return 0;
}

static int test_parameter_names(void)
{
    const char *name = NULL;
    uint32_t parameter = 0u;
    uint32_t covered = 0u;
    size_t index = 0u;

    while (jxsv_media_parameter_name(index, &name, &parameter) == JXSV_STATUS_OK)
    {
        jxsv_media_parameters parameters;
        jxsv_media_fault fault;
        char source[64];
        const int length = snprintf(source, sizeof(source), "packetmode=0;%s=", name);

        /* The table runs in bit order, and the parser knows each name: `name=` is refused
         * for that parameter, as repeated, without a value, or as a flag given one. */
        CHECK(parameter == UINT32_C(1) << index);
        CHECK(length > 0 && (size_t)length < sizeof(source));
        CHECK(jxsv_media_parameters_parse(source, (size_t)length, &parameters, &fault) !=
              JXSV_STATUS_OK);
        CHECK(fault.parameter == parameter);
        covered |= parameter;
        ++index;
    }
    CHECK(index == 16u && covered == UINT32_C(0xffff));
    CHECK(jxsv_media_parameter_name(14u, &name, &parameter) == JXSV_STATUS_OK &&
          strcmp(name, "TCS") == 0 && parameter == JXSV_MEDIA_TCS);
    CHECK(jxsv_media_parameter_name(index, &name, &parameter) == JXSV_STATUS_DONE);
    CHECK(jxsv_media_parameter_name(0u, NULL, &parameter) == JXSV_STATUS_INVALID_ARGUMENT);
    return 0;
}

/* A parameter set built in code is checked against RFC 9134 section 7.1 as a parsed one is: a
 * value outside its range, a code without a name, and an unreduced ratio fail, and the
 * serializer writes nothing. */
static int test_constructed_values(void)
{
    static const struct
    {
        uint32_t bit;
        uint32_t value;
        jxsv_status status;
    } cases[] = {
        {JXSV_MEDIA_PACKETMODE, 2u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_TRANSMODE, 2u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_DEPTH, 0u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_PROFILE, 0x1234u, JXSV_STATUS_RESERVED_VALUE},
        {JXSV_MEDIA_LEVEL, 0xeeu, JXSV_STATUS_RESERVED_VALUE},
        {JXSV_MEDIA_SUBLEVEL, 0xeeu, JXSV_STATUS_RESERVED_VALUE},
        /* Each enumerator one past its last name. */
        {JXSV_MEDIA_SAMPLING, 13u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_COLORIMETRY, 11u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_TCS, 4u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_RANGE, 3u, JXSV_STATUS_FIELD_OUT_OF_RANGE},
        {JXSV_MEDIA_EXACTFRAMERATE, 60u, JXSV_STATUS_INVALID_COMBINATION},
    };
    const jxsv_media_parameters clean = {.present = JXSV_MEDIA_PACKETMODE, .packetmode = 1u};
    char output[64];
    size_t written;
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        jxsv_media_parameters parameters = clean;

        parameters.present |= cases[index].bit;
        switch (cases[index].bit)
        {
        case JXSV_MEDIA_PACKETMODE:
            parameters.packetmode = (uint8_t)cases[index].value;
            break;
        case JXSV_MEDIA_TRANSMODE:
            parameters.transmode = (uint8_t)cases[index].value;
            break;
        case JXSV_MEDIA_DEPTH:
            parameters.depth = (uint8_t)cases[index].value;
            break;
        case JXSV_MEDIA_PROFILE:
            parameters.profile = (uint16_t)cases[index].value;
            break;
        case JXSV_MEDIA_LEVEL:
            parameters.level = (uint8_t)cases[index].value;
            break;
        case JXSV_MEDIA_SUBLEVEL:
            parameters.sublevel = (uint8_t)cases[index].value;
            break;
        case JXSV_MEDIA_SAMPLING:
            parameters.sampling = (jxsv_media_sampling)cases[index].value;
            break;
        case JXSV_MEDIA_COLORIMETRY:
            parameters.colorimetry = (jxsv_media_colorimetry)cases[index].value;
            break;
        case JXSV_MEDIA_TCS:
            parameters.tcs = (jxsv_media_tcs)cases[index].value;
            break;
        case JXSV_MEDIA_RANGE:
            parameters.range = (jxsv_media_range)cases[index].value;
            break;
        default: /* 60/2 is 30 written as a ratio. */
            parameters.frame_rate_numerator = cases[index].value;
            parameters.frame_rate_denominator = 2u;
            break;
        }
        written = 17u;
        output[0] = 'x';
        if (jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) !=
                cases[index].status ||
            written != 17u || output[0] != 'x' || jxsv_media_parameters_equal(&parameters, &clean))
        {
            fprintf(stderr, "constructed case %zu\n", index);
            return 1;
        }
    }
    return 0;
}

/* Every function refuses a NULL argument, and the serializer refuses a buffer too small for the
 * whole list without writing into it. */
static int test_arguments_and_capacity(void)
{
    const jxsv_media_parameters parameters = {
        .present = JXSV_MEDIA_PACKETMODE | JXSV_MEDIA_WIDTH, .packetmode = 1u, .width = 1920u};
    const jxsv_stream_config config = {
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PROGRESSIVE, 1920u, 1080u,
    };
    jxsv_media_parameters parsed;
    jxsv_media_parameters invalid = parameters;
    char output[32];
    size_t written = 0u;
    uint32_t mismatches = 0u;

    CHECK(jxsv_media_parameters_parse(NULL, 0u, &parsed, NULL) == JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_parse("packetmode=1", 12u, NULL, NULL) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_serialize(NULL, output, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_serialize(&parameters, NULL, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), NULL) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_compare(NULL, &config, NULL, &mismatches) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_compare(&parameters, NULL, NULL, &mismatches) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, NULL, NULL) ==
          JXSV_STATUS_INVALID_ARGUMENT);
    CHECK(!jxsv_media_parameters_equal(NULL, &parameters) &&
          !jxsv_media_parameters_equal(&parameters, NULL));

    /* White space around an entry is skipped, and parameter names ignore case. */
    static const char spaced[] = " \t\n\v\f\rPACKETMODE=1; \t\n\v\f\rrange=FULL \t\n\v\f\r";
    CHECK(jxsv_media_parameters_parse(spaced, sizeof(spaced) - 1u, &parsed, NULL) ==
              JXSV_STATUS_OK &&
          parsed.present == (JXSV_MEDIA_PACKETMODE | JXSV_MEDIA_RANGE) &&
          parsed.range == JXSV_MEDIA_RANGE_FULL);

    /* "packetmode=1;width=1920" is 23 characters. */
    memset(output, 'x', sizeof(output));
    CHECK(jxsv_media_parameters_serialize(&parameters, output, 22u, &written) ==
              JXSV_STATUS_BUFFER_TOO_SMALL &&
          written == 0u && output[0] == 'x');
    CHECK(jxsv_media_parameters_serialize(&parameters, output, 23u, &written) == JXSV_STATUS_OK &&
          written == 23u && memcmp(output, "packetmode=1;width=1920", 23u) == 0 &&
          output[23] == 'x');

    invalid.packetmode = 2u;
    CHECK(jxsv_media_parameters_compare(&invalid, &config, NULL, &mismatches) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* jxsv_media_parameters_compare names each declaration the stream or the payload contradicts:
 * the scan mode against interlace and segmented, and Ppih, Plev, and the bit depth against
 * profile, level, sublevel, and depth (RFC 9134 sections 7 and 7.1). */
static int test_validation_mismatches(void)
{
    static const char source[] = "packetmode=1;profile=Main422.10;level=2k-1;sublevel=Sublev3bpp;"
                                 "depth=10;width=1920;height=1080;interlace;segmented";
    jxsv_media_parameters parameters;
    jxsv_stream_config config = {
        JXSV_TRANSMISSION_SEQUENTIAL, JXSV_PACKETIZATION_SLICE, JXSV_SCAN_PSF, 1920u, 1080u,
    };
    jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .frame_rate_numerator = 25u,
        .frame_rate_denominator = 1u,
        .interlaced = 1u,
        .sample_bit_depth = 10u,
        .ppih = 0x3540u,
        .plev = 0x1004u,
        .colour_primaries = 2u,
        .transfer_characteristics = 2u,
        .matrix_coefficients = 2u,
    };
    uint32_t mismatches = 0u;

    CHECK(jxsv_media_parameters_parse(source, sizeof(source) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    config.height = 720u;
    config.scan_mode = JXSV_SCAN_PROGRESSIVE;
    metadata.ppih = 0x2500u;
    metadata.plev = 0x2010u;
    metadata.sample_bit_depth = 12u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches ==
              (JXSV_MEDIA_HEIGHT | JXSV_MEDIA_INTERLACE | JXSV_MEDIA_SEGMENTED |
               JXSV_MEDIA_PROFILE | JXSV_MEDIA_LEVEL | JXSV_MEDIA_SUBLEVEL | JXSV_MEDIA_DEPTH));
    return 0;
}

/* The colorimetry values that name H.273 codes (RFC 9134 section 7.1): primaries and matrix 1 and
 * 7, BT.601's 5 for 625 lines and 6 for 525, and XYZ with primaries 10 and the identity matrix. RGB
 * and XYZ sampling take schar codes 2 and 6, and an unspecified sampling or TCS agrees with any
 * payload.
 */
static int test_named_colour_tuples(void)
{
    return expect_colour("packetmode=0;colorimetry=BT601-5", 5u, 1u, 5u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=BT601-5", 6u, 1u, 6u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=BT709-2", 1u, 1u, 1u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=SMPTE240M", 7u, 1u, 7u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=BT601", 6u, 1u, 6u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=BT601", 5u, 1u, 5u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=XYZ;sampling=XYZ", 10u, 1u, 0u, 2u, 0u) ||
           expect_colour("packetmode=0;colorimetry=XYZ", 10u, 1u, 1u, 0u, JXSV_MEDIA_COLORIMETRY) ||
           expect_colour("packetmode=0;sampling=RGB", 1u, 1u, 0u, 6u, 0u) ||
           expect_colour("packetmode=0;sampling=RGB", 1u, 1u, 1u, 0u, JXSV_MEDIA_SAMPLING) ||
           expect_colour("packetmode=0;sampling=UNSPECIFIED", 1u, 1u, 1u, 4u, 0u) ||
           expect_colour("packetmode=0;TCS=UNSPECIFIED", 1u, 16u, 1u, 0u, 0u) ||
           /* ACES and ADX (SMPTE ST 2065-1 and -3) name no H.273 tuple, so any payload agrees. */
           expect_colour("packetmode=0;colorimetry=ST2065-1", 1u, 1u, 1u, 0u, 0u) ||
           expect_colour("packetmode=0;colorimetry=ST2065-3", 9u, 16u, 0u, 6u, 0u) ||
           /* The matrix alone decides these: the primaries and transfer agree. */
           expect_colour("packetmode=0;colorimetry=BT601-5", 5u, 1u, 1u, 0u,
                         JXSV_MEDIA_COLORIMETRY) ||
           expect_colour("packetmode=0;colorimetry=BT601", 6u, 1u, 1u, 0u,
                         JXSV_MEDIA_COLORIMETRY) ||
           expect_colour("packetmode=0;colorimetry=BT601", 1u, 1u, 6u, 0u,
                         JXSV_MEDIA_COLORIMETRY) ||
           /* BT.2100 has no constant luminance. */
           expect_colour("packetmode=0;colorimetry=BT2100", 9u, 16u, 10u, 0u,
                         JXSV_MEDIA_COLORIMETRY) ||
           expect_colour("packetmode=0;colorimetry=BT2100", 9u, 16u, 1u, 0u,
                         JXSV_MEDIA_COLORIMETRY) ||
           /* H.273 Table 3 code 6 is BT.601's SDR transfer. */
           expect_colour("packetmode=0;colorimetry=BT601;TCS=SDR", 6u, 6u, 6u, 0u, 0u) ||
           /* ISO/IEC 21122-3 Table A.10: 4:4:4 is code 1 or, with an auxiliary component, 5;
            * 4:2:2 is code 0 or 4. */
           expect_colour("packetmode=0;sampling=YCbCr-4:4:4", 1u, 1u, 1u, 5u, 0u) ||
           expect_colour("packetmode=0;sampling=YCbCr-4:4:4", 1u, 1u, 0u, 6u,
                         JXSV_MEDIA_SAMPLING) ||
           expect_colour("packetmode=0;sampling=YCbCr-4:2:2", 1u, 1u, 1u, 4u, 0u) ||
           expect_colour("packetmode=0;sampling=YCbCr-4:2:2", 1u, 1u, 1u, 3u, JXSV_MEDIA_SAMPLING);
}

/* RFC 9134 section 7.1: a non-integer rate is a ratio with the smallest numerator possible, and
 * width and height run from 1 to 32767. */
static int test_frame_rate_ratios(void)
{
    static const char ntsc[] = "packetmode=0;exactframerate=60000/1001";
    static const char short_ratio[] = "packetmode=0;exactframerate=5/2";
    static const char largest[] = "packetmode=1;transmode=1;width=32767;height=32767";
    jxsv_media_parameters parameters;
    jxsv_media_parameters constructed = {.present = JXSV_MEDIA_PACKETMODE};
    jxsv_media_fault fault;
    char output[64];
    size_t written = 0u;

    CHECK(jxsv_media_parameters_parse(ntsc, sizeof(ntsc) - 1u, &parameters, NULL) ==
              JXSV_STATUS_OK &&
          (parameters.present & JXSV_MEDIA_EXACTFRAMERATE) != 0u &&
          parameters.frame_rate_numerator == 60000u && parameters.frame_rate_denominator == 1001u);
    CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
              JXSV_STATUS_OK &&
          written == sizeof(ntsc) - 1u && memcmp(output, ntsc, written) == 0);
    /* A one-digit numerator puts the slash at offset 1. */
    CHECK(jxsv_media_parameters_parse(short_ratio, sizeof(short_ratio) - 1u, &parameters, NULL) ==
              JXSV_STATUS_OK &&
          parameters.frame_rate_numerator == 5u && parameters.frame_rate_denominator == 2u);

    memset(&fault, 0xff, sizeof(fault));
    CHECK(jxsv_media_parameters_parse(largest, sizeof(largest) - 1u, &parameters, &fault) ==
              JXSV_STATUS_OK &&
          parameters.width == 32767u && parameters.height == 32767u &&
          (parameters.present & JXSV_MEDIA_TRANSMODE) != 0u && parameters.transmode == 1u &&
          fault.reason == JXSV_MEDIA_FAULT_NONE && fault.parameter == 0u && fault.offset == 0u &&
          fault.size == 0u);
    CHECK(jxsv_media_parameters_parse("packetmode=0;width=32768", 24u, &parameters, NULL) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    CHECK(jxsv_media_parameters_parse("packetmode=0;height=32768", 25u, &parameters, NULL) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);

    /* The serializer holds constructed rates to the same rule. */
    constructed.present |= JXSV_MEDIA_EXACTFRAMERATE;
    constructed.frame_rate_numerator = 25u;
    constructed.frame_rate_denominator = 2u;
    CHECK(jxsv_media_parameters_serialize(&constructed, output, sizeof(output), &written) ==
              JXSV_STATUS_OK &&
          written == strlen("packetmode=0;exactframerate=25/2") &&
          memcmp(output, "packetmode=0;exactframerate=25/2", written) == 0);
    /* 60000/1002 divides by 2 though 1002 does not divide 60000. */
    constructed.frame_rate_numerator = 60000u;
    constructed.frame_rate_denominator = 1002u;
    CHECK(jxsv_media_parameters_serialize(&constructed, output, sizeof(output), &written) ==
          JXSV_STATUS_INVALID_COMBINATION);
    constructed.frame_rate_numerator = 0u;
    constructed.frame_rate_denominator = 1u;
    CHECK(jxsv_media_parameters_serialize(&constructed, output, sizeof(output), &written) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* RFC 9134 section 7.1 has a sampling name for non-constant luminance (YCbCr), constant luminance
 * (CLYCbCr), and constant intensity (ICtCp), which the matrix of H.273 Table 4 also tells: 10 and
 * 13 are constant luminance, 14 is ICtCp, and 2 is unspecified. */
static int test_sampling_matrices(void)
{
    static const struct
    {
        const char *name;
        unsigned int structure;
    } formats[] = {{"4:4:4", 1u}, {"4:2:2", 0u}, {"4:2:0", 3u}};
    static const struct
    {
        const char *name;
        uint16_t matrix;
        int agrees;
    } cases[] = {
        {"YCbCr", 9u, 1},    {"YCbCr", 10u, 0},   {"YCbCr", 12u, 1},  {"YCbCr", 13u, 0},
        {"YCbCr", 14u, 0},   {"YCbCr", 2u, 1},    {"CLYCbCr", 9u, 0}, {"CLYCbCr", 10u, 1},
        {"CLYCbCr", 13u, 1}, {"CLYCbCr", 14u, 0}, {"CLYCbCr", 2u, 1}, {"ICtCp", 9u, 0},
        {"ICtCp", 10u, 0},   {"ICtCp", 14u, 1},   {"ICtCp", 2u, 1},   {"YCbCr", 0u, 0},
        {"CLYCbCr", 0u, 0},  {"ICtCp", 0u, 0},
    };
    size_t format;
    size_t index;

    for (format = 0u; format < sizeof(formats) / sizeof(formats[0]); ++format)
    {
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
        {
            char source[64];
            const int length = snprintf(source, sizeof(source), "packetmode=0;sampling=%s-%s",
                                        cases[index].name, formats[format].name);

            CHECK(length > 0 && (size_t)length < sizeof(source));
            CHECK(expect_colour(source, 9u, 16u, cases[index].matrix, formats[format].structure,
                                cases[index].agrees ? 0u : JXSV_MEDIA_SAMPLING) == 0);
        }
    }
    /* No matrix converts R'G'B' samples. */
    CHECK(expect_colour("packetmode=0;sampling=RGB", 1u, 1u, 0u, 2u, 0u) == 0);
    CHECK(expect_colour("packetmode=0;sampling=RGB", 1u, 1u, 2u, 2u, 0u) == 0);
    CHECK(expect_colour("packetmode=0;sampling=RGB", 1u, 1u, 1u, 2u, JXSV_MEDIA_SAMPLING) == 0);
    return 0;
}

/* The config says what the receiver was set up for, and frat what the payload carries. A config
 * that no stream can have is refused, and an unknown frame rate says nothing about the scan. */
static int test_compared_scan(void)
{
    static const char source[] = "packetmode=0;interlace";
    jxsv_stream_config config = {.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
                                 .scan_mode = JXSV_SCAN_INTERLACED};
    jxsv_picture_segment_metadata metadata = {
        .frame_rate_numerator = 25u,
        .frame_rate_denominator = 1u,
        .interlaced = 1u,
    };
    jxsv_media_parameters parameters;
    uint32_t mismatches = 0u;

    CHECK(jxsv_media_parameters_parse(source, sizeof(source) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
          JXSV_STATUS_OK);
    metadata.interlaced = 0u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
              JXSV_STATUS_METADATA_MISMATCH &&
          mismatches == JXSV_MEDIA_INTERLACE);
    metadata.frame_rate_numerator = 0u;
    metadata.frame_rate_denominator = 0u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
          JXSV_STATUS_OK);

    mismatches = 7u;
    config.height = 1081u;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, NULL, &mismatches) ==
              JXSV_STATUS_INVALID_COMBINATION &&
          mismatches == 7u);
    config.height = 0u;
    config.scan_mode = (jxsv_scan_mode)3;
    CHECK(jxsv_media_parameters_compare(&parameters, &config, NULL, &mismatches) ==
          JXSV_STATUS_FIELD_OUT_OF_RANGE);
    return 0;
}

/* RFC 9134 section 8.2 has an answerer reject a value it does not support, so a caller must see
 * that there was one. Every enumerated parameter may carry a name from a later edition. */
static int test_unrecognized_names(void)
{
    static const struct
    {
        const char *source;
        uint32_t parameter;
    } cases[] = {
        {"packetmode=0;profile=Main999.1", JXSV_MEDIA_PROFILE},
        {"packetmode=0;level=16k-1", JXSV_MEDIA_LEVEL},
        {"packetmode=0;sublevel=Sublev99bpp", JXSV_MEDIA_SUBLEVEL},
        {"packetmode=0;sampling=ycbcr-4:2:2", JXSV_MEDIA_SAMPLING},
        {"packetmode=0;colorimetry=bt2100", JXSV_MEDIA_COLORIMETRY},
        {"packetmode=0;TCS=LINEAR", JXSV_MEDIA_TCS},
        {"packetmode=0;RANGE=WIDE", JXSV_MEDIA_RANGE},
    };
    const jxsv_stream_config config = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
        .scan_mode = JXSV_SCAN_PROGRESSIVE,
    };
    const jxsv_picture_segment_metadata metadata = {
        .sample_bit_depth = 10u,
        .ppih = 0x1500u,
        .plev = 0x1004u,
        .colour_primaries = 9u,
        .transfer_characteristics = 16u,
        .matrix_coefficients = 9u,
        .full_range = 1u,
    };
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        jxsv_media_parameters parameters;
        jxsv_media_fault fault;
        char output[64];
        size_t written = 17u;
        uint32_t mismatches = UINT32_MAX;
        const uint32_t default_range =
            cases[index].parameter == JXSV_MEDIA_RANGE ? 0u : JXSV_MEDIA_RANGE;

        CHECK(jxsv_media_parameters_parse(cases[index].source, strlen(cases[index].source),
                                          &parameters, &fault) == JXSV_STATUS_OK &&
              fault.reason == JXSV_MEDIA_FAULT_NONE);
        CHECK(parameters.present == JXSV_MEDIA_PACKETMODE &&
              parameters.unrecognized == cases[index].parameter);
        CHECK(jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) ==
                  JXSV_STATUS_RESERVED_VALUE &&
              written == 17u);
        CHECK(!jxsv_media_parameters_equal(&parameters, &parameters));
        /* The payload is full range, which only the default RANGE=NARROW contradicts. */
        CHECK(jxsv_media_parameters_compare(&parameters, &config, &metadata, &mismatches) ==
                  (default_range == 0u ? JXSV_STATUS_OK : JXSV_STATUS_METADATA_MISMATCH) &&
              mismatches == default_range);
    }
    return 0;
}

/* Two sets are equal when they declare the same, whether or not they spell out a default (RFC 9134
 * section 7.1). */
static int test_equality(void)
{
    static const struct
    {
        const char *left;
        const char *right;
        int equal;
    } cases[] = {
        {"packetmode=1", "packetmode=1;transmode=1;RANGE=NARROW", 1},
        {"packetmode=1;colorimetry=UNSPECIFIED", "packetmode=1;colorimetry=UNSPECIFIED;RANGE=FULL",
         1},
        {"packetmode=1", "packetmode=1;RANGE=FULL", 0},
        {"packetmode=1", "packetmode=1;transmode=0", 0},
        {"packetmode=1;sampling=RGB", "packetmode=1;sampling=XYZ", 0},
        {"packetmode=1;sampling=RGB", "packetmode=1", 0},
        {"packetmode=1;sampling=YCbCr-4:4:4", "packetmode=1", 0},
        {"packetmode=1;interlace", "packetmode=1", 0},
        {"packetmode=1;exactframerate=60000/1001", "packetmode=1;exactframerate=60000/1001", 1},
        {"packetmode=1;exactframerate=60000/1001", "packetmode=1;exactframerate=30000/1001", 0},
        {"packetmode=1;exactframerate=7/2", "packetmode=1;exactframerate=7/3", 0},
        {"packetmode=0", "packetmode=1", 0},
    };
    size_t index;

    for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        jxsv_media_parameters left;
        jxsv_media_parameters right;

        CHECK(jxsv_media_parameters_parse(cases[index].left, strlen(cases[index].left), &left,
                                          NULL) == JXSV_STATUS_OK);
        CHECK(jxsv_media_parameters_parse(cases[index].right, strlen(cases[index].right), &right,
                                          NULL) == JXSV_STATUS_OK);
        CHECK(jxsv_media_parameters_equal(&left, &right) == cases[index].equal &&
              jxsv_media_parameters_equal(&right, &left) == cases[index].equal);
    }
    return 0;
}

/* A stream config that does not declare the size contradicts no declared one. */
static int test_undeclared_size(void)
{
    static const char source[] = "packetmode=0;width=1920;height=1080";
    const jxsv_stream_config config = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
        .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
    };
    jxsv_media_parameters parameters;
    uint32_t mismatches = UINT32_MAX;

    CHECK(jxsv_media_parameters_parse(source, sizeof(source) - 1u, &parameters, NULL) ==
          JXSV_STATUS_OK);
    CHECK(jxsv_media_parameters_compare(&parameters, &config, NULL, &mismatches) ==
              JXSV_STATUS_OK &&
          mismatches == 0u);
    return 0;
}

int main(void)
{
    return test_parse_and_serialize() || test_defaults_and_errors() || test_validation() ||
           test_constructed_states() || test_iso2024_parameters() || test_rfc9134_sdp_example() ||
           test_420_sampling_structure() || test_key_sampling_structure() ||
           test_colour_validation() || test_bt2020_matrices() || test_unknown_payload_values() ||
           test_faults() || test_parameter_names() || test_parameter_values() ||
           test_constructed_values() || test_arguments_and_capacity() ||
           test_validation_mismatches() || test_named_colour_tuples() || test_frame_rate_ratios() ||
           test_sampling_matrices() || test_compared_scan() || test_unrecognized_names() ||
           test_equality() || test_undeclared_size();
}
