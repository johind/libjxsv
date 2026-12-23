// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#ifndef JXSV_JXSV_H
#define JXSV_JXSV_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(JXSV_SHARED)
#if defined(JXSV_BUILDING_LIBRARY)
#define JXSV_API __declspec(dllexport)
#else
#define JXSV_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define JXSV_API __attribute__((visibility("default")))
#else
#define JXSV_API
#endif

#ifdef __cplusplus
extern "C"
{
#endif

#define JXSV_VERSION_MAJOR 0
#define JXSV_VERSION_MINOR 2
#define JXSV_VERSION_PATCH 0

#define JXSV_PAYLOAD_HEADER_SIZE 4u
/* The smallest box prefix of a picture segment: jpvs holding only jpvi and jxpl, then colr.
 * Optional jpvs children make the prefix longer. */
#define JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE 60u
/* The longest prefix the depacketizer keeps from the first field of a two-field frame, to
 * compare the second field's prefix with it byte for byte (RFC 9134 section 3.4). */
#define JXSV_FIELD_PREFIX_CAPACITY 256u

typedef enum jxsv_status
{
    JXSV_STATUS_OK = 0,
    /* A null pointer, a missing buffer, or a call out of order. */
    JXSV_STATUS_INVALID_ARGUMENT,
    JXSV_STATUS_TRUNCATED_INPUT,
    JXSV_STATUS_BUFFER_TOO_SMALL,
    JXSV_STATUS_FIELD_OUT_OF_RANGE,
    /* A value the standard reserves. */
    JXSV_STATUS_RESERVED_VALUE,
    /* Values that are legal alone but not together. */
    JXSV_STATUS_INVALID_COMBINATION,
    /* Not an error: the packetizer or an enumeration has no more items. */
    JXSV_STATUS_DONE,
    /* A limit of the stream config or of the payload format. */
    JXSV_STATUS_LIMIT_EXCEEDED,
    /* Not an error: the depacketizer took the packet, and the field is incomplete. */
    JXSV_STATUS_IN_PROGRESS,
    /* Not an error: the packet completed a field. */
    JXSV_STATUS_COMPLETE,
    /* A coding tool or profile libjxsv does not know. */
    JXSV_STATUS_UNSUPPORTED_PROFILE,
    /* A sequence number gap. */
    JXSV_STATUS_PACKET_LOSS,
    /* An exact copy of a packet of the field in progress. */
    JXSV_STATUS_DUPLICATE_PACKET,
    /* A packet that does not continue the stream: a large backward jump, a conflicting packet, a
     * mode change, a timestamp that does not advance, or a wrong F counter. */
    JXSV_STATUS_DISCONTINUITY,
    /* Values that contradict declared or earlier ones. */
    JXSV_STATUS_METADATA_MISMATCH,
    /* A late packet, or one of a frame already dropped. */
    JXSV_STATUS_IGNORED_PACKET
} jxsv_status;

typedef struct jxsv_payload_header
{
    uint8_t transmission_mode;
    uint8_t packetization_mode;
    uint8_t last_packet_in_unit;
    uint8_t interlaced_information;
    uint8_t f_counter;
    uint16_t sep_counter;
    uint16_t p_counter;
} jxsv_payload_header;

JXSV_API jxsv_status jxsv_payload_header_parse(const uint8_t *input, size_t input_size,
                                               jxsv_payload_header *header);
JXSV_API jxsv_status jxsv_payload_header_serialize(const jxsv_payload_header *header,
                                                   uint8_t *output, size_t output_capacity);

/* The bmdm box, ISO/IEC 21122-3:2019 A.5.3.4: the buffer model of ISO/IEC 21122-2 the
 * encoder used. type is Tbmd, from 0 to 2. The blanking periods count coefficient groups during
 * which the transmission channel keeps sending. */
typedef struct jxsv_buffer_model
{
    uint8_t type;
    uint16_t horizontal_blanking_coefficient_groups;
    uint16_t vertical_blanking_coefficient_groups;
} jxsv_buffer_model;

/* The dmon box, ISO/IEC 21122-3:2019 A.5.3.5. Chromaticities are CIE 1931 x and y in steps of
 * 0.00002, from 0 to 50000. Luminances are in steps of 0.0001 cd/m2, and the minimum is less
 * than the maximum. The content light levels are in cd/m2, and 0 means unknown. The box stores
 * the primaries green, blue, red, and the minimum luminance before the maximum. */
typedef struct jxsv_mastering_display
{
    uint16_t green_x;
    uint16_t green_y;
    uint16_t blue_x;
    uint16_t blue_y;
    uint16_t red_x;
    uint16_t red_y;
    uint16_t white_point_x;
    uint16_t white_point_y;
    uint32_t minimum_luminance;
    uint32_t maximum_luminance;
    uint16_t maximum_content_light_level;
    uint16_t maximum_frame_average_light_level;
} jxsv_mastering_display;

/* The jptp box, ISO/IEC 21122-3:2019 A.5.3.6: how many contiguous slices the encoder gave one
 * processing unit (Slgs), and how many parallel units decode with the least latency (Rsync).
 * 0 suggests nothing. Its Tseq and MTU fields have one legal value, 0, so they are not stored. */
typedef struct jxsv_transport_parameters
{
    uint16_t slices_per_processing_unit;
    uint8_t parallel_processing_units;
} jxsv_transport_parameters;

/* ISO/IEC 21122-3 Annex A metadata of the jpvs and colr boxes. */
typedef struct jxsv_picture_segment_metadata
{
    uint32_t maximum_bitrate_mbps;
    /* 0/0, with interlace_mode 0, when frat is 0: the sender does not know the frame rate
     * (ISO/IEC 21122-3:2019 A.5.3.2). Parsing only; the builder requires a frame rate. */
    uint32_t frame_rate_numerator;
    uint32_t frame_rate_denominator;
    /* frat Interlace_Mode: 0 progressive, nonzero for a two-field stream, and the same in both
     * field segments (RFC 9134 section 3.4). Write 1, as VSF TR-08:2026 8.1.2.2 requires. The
     * standards disagree on what 1 and 2 mean, so the depacketizer does not read field order
     * from it; the payload header's I bits number the fields. */
    uint8_t interlace_mode;
    /* 0, with sampling_structure 0, when schar's Valid_Flag is clear: the sender does not
     * signal the sample characteristics, and the codestream's own are the only ones. Parsing
     * only; the builder requires them. */
    uint8_t sample_bit_depth;
    /* schar Sampling_Structure: 0 4:2:2, or one component (4:0:0) as VSF TR-08:2026 Table 1
     * signals it, 1 4:4:4 YCbCr, 2 4:4:4 RGB, 3 4:2:0 (21122-3:2024), 4 4:2:2:4,
     * 5 4:4:4:4 YCbCrAux, 6 4:4:4:4 RGBAux. */
    uint8_t sampling_structure;
    /* ISO/IEC 21122-3 ranges: 0-23, 0-59, 0-59, and frames 1-60. 00:00:00:00 means no time
     * code (VSF TR-08:2026 8.1.2.5). Parsing also accepts frame 0 with any time. */
    uint8_t timecode_hours;
    uint8_t timecode_minutes;
    uint8_t timecode_seconds;
    uint8_t timecode_frames;
    uint16_t ppih;
    uint16_t plev;
    uint16_t colour_primaries;
    uint16_t transfer_characteristics;
    uint16_t matrix_coefficients;
    uint8_t full_range;
    /* 1 when jpvs holds the optional box. The builder writes the boxes present after jxpl, in
     * the order of ISO/IEC 21122-3:2019 Figure A.7: bmdm, dmon, jptp. */
    uint8_t has_buffer_model;
    jxsv_buffer_model buffer_model;
    uint8_t has_mastering_display;
    jxsv_mastering_display mastering_display;
    uint8_t has_transport_parameters;
    jxsv_transport_parameters transport_parameters;
} jxsv_picture_segment_metadata;

typedef struct jxsv_codestream_view
{
    const uint8_t *data;
    size_t size;
} jxsv_codestream_view;

JXSV_API jxsv_status jxsv_picture_segment_size(const jxsv_picture_segment_metadata *metadata,
                                               size_t codestream_size,
                                               size_t *picture_segment_size);
/* The builder, the parser, the packetizer, and the depacketizer check the boxes, that jxpl
 * repeats the codestream's Ppih and Plev, and the codestream structure that payload mapping
 * reads: the markers in order, the picture header fields that shape the slices, and EOC. Whether
 * the codestream conforms is left to jxsv_picture_segment_check. */
JXSV_API jxsv_status jxsv_picture_segment_build(const jxsv_picture_segment_metadata *metadata,
                                                const uint8_t *codestream, size_t codestream_size,
                                                uint8_t *output, size_t output_capacity,
                                                size_t *written);
JXSV_API jxsv_status jxsv_picture_segment_parse(const uint8_t *input, size_t input_size,
                                                jxsv_picture_segment_metadata *metadata,
                                                jxsv_codestream_view *codestream);
/* Opt-in: checks what jxsv_picture_segment_parse checks, then the codestream beyond what payload
 * mapping reads, as a decoder would (RFC 9134 section 3.3): the capability bits and other marker
 * segments of ISO/IEC 21122-1, the profile, level, and sublevel limits of ISO/IEC 21122-2, and
 * that the codestream agrees with the sample characteristics in schar. Returns JXSV_STATUS_OK or
 * the first failure; JXSV_STATUS_UNSUPPORTED_PROFILE names a coding tool or profile libjxsv does
 * not know. No other function calls it. */
JXSV_API jxsv_status jxsv_picture_segment_check(const uint8_t *input, size_t input_size);
/* Reads and checks the jpvs and colr boxes at the start of input, which may continue past them,
 * and returns their size: the offset of the codestream. */
JXSV_API jxsv_status jxsv_picture_segment_prefix_size(const uint8_t *input, size_t input_size,
                                                      size_t *prefix_size);

typedef enum jxsv_transmission_mode
{
    JXSV_TRANSMISSION_ARBITRARY = 0,
    JXSV_TRANSMISSION_SEQUENTIAL = 1
} jxsv_transmission_mode;

typedef enum jxsv_packetization_mode
{
    JXSV_PACKETIZATION_CODESTREAM = 0,
    JXSV_PACKETIZATION_SLICE = 1
} jxsv_packetization_mode;

typedef enum jxsv_scan_mode
{
    JXSV_SCAN_PROGRESSIVE = 0,
    JXSV_SCAN_INTERLACED = 1,
    JXSV_SCAN_PSF = 2
} jxsv_scan_mode;

typedef struct jxsv_stream_config
{
    jxsv_transmission_mode transmission_mode;
    jxsv_packetization_mode packetization_mode;
    jxsv_scan_mode scan_mode;
    size_t maximum_payload_size; /* Includes the four-byte JPEG XS header. */
    size_t maximum_picture_size; /* One picture segment, or one field segment. */
    size_t maximum_packets;      /* Complete frame bound; receiver field workspace. */
    size_t maximum_slices;       /* K=1 only: complete frame bound; sender workspace. */
    uint16_t width;
    uint16_t height;
    uint8_t initial_frame_counter;
} jxsv_stream_config;

typedef struct jxsv_frame
{
    const uint8_t *picture_segment[2];
    size_t picture_segment_size[2];
} jxsv_frame;

typedef struct jxsv_slice
{
    const uint8_t *data;
    size_t size;
} jxsv_slice;

typedef struct jxsv_packetizer_packet
{
    uint8_t payload_header[JXSV_PAYLOAD_HEADER_SIZE];
    const uint8_t *data; /* Borrows the unchanged source picture segment. */
    size_t data_size;
    uint8_t marker;
    uint8_t field_index;
} jxsv_packetizer_packet;

/* Private state, public only so that you can allocate it. */
typedef struct jxsv_packetizer
{
    jxsv_stream_config config;
    jxsv_slice *slices;
    size_t slice_capacity;
    size_t field_slice_offset[2];
    size_t field_slice_count[2];
    const uint8_t *segment[2];
    size_t segment_size[2];
    size_t header_size[2];
    size_t frame_packets;
    size_t unit_index;
    size_t unit_offset;
    uint8_t field_index;
    uint8_t field_count;
    uint8_t f_counter;
    uint8_t initialized;
    uint8_t active;
} jxsv_packetizer;

JXSV_API jxsv_status jxsv_packetizer_init(jxsv_packetizer *packetizer,
                                          const jxsv_stream_config *config,
                                          jxsv_slice *slice_storage, size_t slice_capacity);
JXSV_API jxsv_status jxsv_packetizer_begin_frame(jxsv_packetizer *packetizer,
                                                 const jxsv_frame *frame);
JXSV_API jxsv_status jxsv_packetizer_next(jxsv_packetizer *packetizer,
                                          jxsv_packetizer_packet *packet);
/* The packets of the whole frame begun, both fields included. Available from begin_frame until
 * next returns the frame's last packet. */
JXSV_API jxsv_status jxsv_packetizer_frame_packets(const jxsv_packetizer *packetizer,
                                                   size_t *count);

typedef struct jxsv_depacketizer_packet
{
    const uint8_t *payload;
    size_t payload_size;
    uint16_t sequence_number;
    uint32_t timestamp;
    uint8_t marker;
} jxsv_depacketizer_packet;

typedef struct jxsv_fragment
{
    size_t data_offset;
    size_t data_size;
    uint32_t ordinal;
    uint16_t sequence_number;
    uint8_t last;
    uint8_t marker;
} jxsv_fragment;

typedef struct jxsv_depacketizer_result
{
    /* Points into fragment storage, or into reassembly storage for a T=0 field that arrived
     * out of order. Valid until the next push or reinit, as is codestream. */
    const uint8_t *picture_segment;
    size_t picture_segment_size;
    /* The codestream after the boxes. */
    jxsv_codestream_view codestream;
    /* The boxes as read. A frat or schar that box_status refuses reads as unknown, and a bmdm,
     * dmon, or jptp box whose values fail as absent; other fields hold what the boxes carry. */
    jxsv_picture_segment_metadata metadata;
    /* JXSV_STATUS_OK, or the first value in the boxes that fails ISO/IEC 21122-3. Only a layout
     * that fails (a box's size, type, or order, a colr method other than CICP, or the two
     * fields' boxes differing) fails the push instead. */
    jxsv_status box_status;
    /* JXSV_STATUS_OK, or why the codestream header failed inspection, for a decoder to judge.
     * width and height are then zero. */
    jxsv_status codestream_status;
    uint32_t timestamp;
    /* What the payload says that the stream config does not: JXSV_MEDIA_WIDTH and HEIGHT from
     * the codestream header, left out when codestream_status is not OK, and JXSV_MEDIA_INTERLACE
     * from frat, left out when frat fails and reads as unknown. */
    uint32_t metadata_mismatches;
    /* The codestream header's Wf and Hf. Hf is one field's height in a two-field stream. */
    uint16_t width;
    uint16_t height;
    uint8_t f_counter;
    uint8_t field_index;
    uint8_t frame_complete;
} jxsv_depacketizer_result;

/* Private state, public only so that you can allocate it. */
typedef struct jxsv_depacketizer
{
    jxsv_stream_config config;
    jxsv_fragment *fragments;
    size_t fragment_capacity;
    uint8_t *fragment_bytes;
    size_t fragment_bytes_capacity;
    uint8_t *reassembly;
    size_t reassembly_capacity;
    size_t fragment_count;
    size_t fragment_bytes_used;
    uint32_t timestamp;
    uint32_t previous_timestamp;
    uint16_t expected_sequence_number;
    uint8_t f_counter;
    uint8_t previous_f_counter;
    uint8_t field_index;
    uint8_t expected_field_index;
    uint8_t have_sequence;
    uint8_t have_previous;
    uint8_t have_discarded;
    uint8_t resynchronizing;
    uint8_t initialized;
    uint32_t discarded_timestamp;
    /* The first field's boxes, which the second field must repeat byte for byte (RFC 9134
     * section 3.4). */
    uint8_t first_field_prefix[JXSV_FIELD_PREFIX_CAPACITY];
    size_t first_field_prefix_size;
} jxsv_depacketizer;

/* Reassembly storage is required only for T=0 streams; pass NULL and 0 for T=1. */
JXSV_API jxsv_status jxsv_depacketizer_init(jxsv_depacketizer *depacketizer,
                                            const jxsv_stream_config *config,
                                            jxsv_fragment *fragment_storage,
                                            size_t fragment_capacity, uint8_t *fragment_bytes,
                                            size_t fragment_bytes_capacity, uint8_t *reassembly,
                                            size_t reassembly_capacity);
JXSV_API jxsv_status jxsv_depacketizer_push(jxsv_depacketizer *depacketizer,
                                            const jxsv_depacketizer_packet *packet,
                                            jxsv_depacketizer_result *result);

#define JXSV_MEDIA_RATE (1u << 0u)
#define JXSV_MEDIA_PACKETMODE (1u << 1u)
#define JXSV_MEDIA_TRANSMODE (1u << 2u)
#define JXSV_MEDIA_PROFILE (1u << 3u)
#define JXSV_MEDIA_LEVEL (1u << 4u)
#define JXSV_MEDIA_SUBLEVEL (1u << 5u)
#define JXSV_MEDIA_DEPTH (1u << 6u)
#define JXSV_MEDIA_WIDTH (1u << 7u)
#define JXSV_MEDIA_HEIGHT (1u << 8u)
#define JXSV_MEDIA_EXACTFRAMERATE (1u << 9u)
#define JXSV_MEDIA_INTERLACE (1u << 10u)
#define JXSV_MEDIA_SEGMENTED (1u << 11u)
#define JXSV_MEDIA_SAMPLING (1u << 12u)
#define JXSV_MEDIA_COLORIMETRY (1u << 13u)
#define JXSV_MEDIA_TCS (1u << 14u)
#define JXSV_MEDIA_RANGE (1u << 15u)

typedef enum jxsv_media_sampling
{
    JXSV_MEDIA_SAMPLING_YCBCR_444,
    JXSV_MEDIA_SAMPLING_YCBCR_422,
    JXSV_MEDIA_SAMPLING_YCBCR_420,
    JXSV_MEDIA_SAMPLING_CLYCBCR_444,
    JXSV_MEDIA_SAMPLING_CLYCBCR_422,
    JXSV_MEDIA_SAMPLING_CLYCBCR_420,
    JXSV_MEDIA_SAMPLING_ICTCP_444,
    JXSV_MEDIA_SAMPLING_ICTCP_422,
    JXSV_MEDIA_SAMPLING_ICTCP_420,
    JXSV_MEDIA_SAMPLING_RGB,
    JXSV_MEDIA_SAMPLING_XYZ,
    JXSV_MEDIA_SAMPLING_KEY,
    JXSV_MEDIA_SAMPLING_UNSPECIFIED
} jxsv_media_sampling;

typedef enum jxsv_media_colorimetry
{
    JXSV_MEDIA_COLOR_BT601_5,
    JXSV_MEDIA_COLOR_BT709_2,
    JXSV_MEDIA_COLOR_SMPTE240M,
    JXSV_MEDIA_COLOR_BT601,
    JXSV_MEDIA_COLOR_BT709,
    JXSV_MEDIA_COLOR_BT2020,
    JXSV_MEDIA_COLOR_BT2100,
    JXSV_MEDIA_COLOR_ST2065_1,
    JXSV_MEDIA_COLOR_ST2065_3,
    JXSV_MEDIA_COLOR_XYZ,
    JXSV_MEDIA_COLOR_UNSPECIFIED
} jxsv_media_colorimetry;

typedef enum jxsv_media_tcs
{
    JXSV_MEDIA_TCS_SDR,
    JXSV_MEDIA_TCS_PQ,
    JXSV_MEDIA_TCS_HLG,
    JXSV_MEDIA_TCS_UNSPECIFIED
} jxsv_media_tcs;

typedef enum jxsv_media_range
{
    JXSV_MEDIA_RANGE_NARROW,
    JXSV_MEDIA_RANGE_FULLPROTECT,
    JXSV_MEDIA_RANGE_FULL
} jxsv_media_range;

/* The a=fmtp parameters of RFC 9134 section 7.1. `present` holds the JXSV_MEDIA_* bit of each
 * parameter given; a field whose bit is clear is ignored. After parsing, transmode and range hold
 * the value in effect, which section 7.1 assumes when the parameter is left out: transmode 1, and
 * RANGE NARROW, or FULL with colorimetry=UNSPECIFIED. rate has neither a field nor a bit in
 * `present`: section 8.1 carries it in a=rtpmap, and its one legal value is 90000. The parser
 * still refuses another value in a=fmtp, and JXSV_MEDIA_RATE then names it in the fault. */
typedef struct jxsv_media_parameters
{
    uint32_t present;
    uint32_t frame_rate_numerator;
    uint32_t frame_rate_denominator;
    uint16_t profile;
    uint8_t level;
    uint8_t sublevel;
    uint16_t width;
    uint16_t height;
    uint8_t packetmode;
    uint8_t transmode;
    uint8_t depth;
    jxsv_media_sampling sampling;
    jxsv_media_colorimetry colorimetry;
    jxsv_media_tcs tcs;
    jxsv_media_range range;
} jxsv_media_parameters;

/* Why jxsv_media_parameters_parse refused its input. */
typedef enum jxsv_media_fault_reason
{
    JXSV_MEDIA_FAULT_NONE,
    JXSV_MEDIA_FAULT_UNNAMED_ENTRY,      /* an entry between semicolons with no name */
    JXSV_MEDIA_FAULT_REPEATED,           /* a parameter given a second time */
    JXSV_MEDIA_FAULT_MISSING_VALUE,      /* `depth=`, or `width` without `=` */
    JXSV_MEDIA_FAULT_UNEXPECTED_VALUE,   /* `interlace=1`: a flag takes no value */
    JXSV_MEDIA_FAULT_NOT_A_NUMBER,       /* `59.94`, `+64`, `ten` */
    JXSV_MEDIA_FAULT_OUT_OF_RANGE,       /* `width=40000`, `rate=48000`, `packetmode=2` */
    JXSV_MEDIA_FAULT_UNREDUCED_RATIO,    /* `exactframerate=50/1` or `100/2` */
    JXSV_MEDIA_FAULT_UNDEFINED_NAME,     /* `sampling=ycbcr-4:2:2`; names are case-sensitive */
    JXSV_MEDIA_FAULT_MISSING_PACKETMODE, /* no packetmode, which RFC 9134 7.1 requires */
    JXSV_MEDIA_FAULT_OUT_OF_ORDER_NEEDS_SLICE,  /* transmode=0 with packetmode=0 (RFC 9134 4.3) */
    JXSV_MEDIA_FAULT_SEGMENTED_NEEDS_INTERLACE, /* segmented without interlace */
    JXSV_MEDIA_FAULT_RANGE_NOT_WITH_COLORIMETRY /* RANGE=FULLPROTECT with colorimetry=BT2100 */
} jxsv_media_fault_reason;

/* Where jxsv_media_parameters_parse refused its input, so that a caller can mark it. */
typedef struct jxsv_media_fault
{
    jxsv_media_fault_reason reason;
    uint32_t parameter; /* The JXSV_MEDIA_* bit at fault; 0 for an unnamed entry. */
    size_t offset;      /* The first byte of the entry at fault, without surrounding spaces. */
    size_t size;        /* The entry's bytes, its name through its value; 0 when no entry is. */
} jxsv_media_fault;

/* `fault` may be NULL. When it is not, it reports JXSV_MEDIA_FAULT_NONE on success and the
 * first fault otherwise: the first refused entry in input order, and only when every entry
 * reads, the combination that is refused. */
JXSV_API jxsv_status jxsv_media_parameters_parse(const char *input, size_t input_size,
                                                 jxsv_media_parameters *parameters,
                                                 jxsv_media_fault *fault);
/* The parameters RFC 9134 7.1 defines, in the order of their JXSV_MEDIA_* bits. `index`
 * counts from zero; `name` is the parameter as an a=fmtp line writes it and lives as long as
 * the library, and `parameter` is its JXSV_MEDIA_* bit. Index 0 is "rate" (JXSV_MEDIA_RATE)
 * for section 7.1 completeness, even though `present` cannot hold it. Returns JXSV_STATUS_DONE
 * past the last parameter. */
JXSV_API jxsv_status jxsv_media_parameter_name(size_t index, const char **name,
                                               uint32_t *parameter);
/* The values an enumerated parameter takes, in table order. `parameter` is one of
 * JXSV_MEDIA_PROFILE, LEVEL, SUBLEVEL, SAMPLING, COLORIMETRY, TCS, or RANGE, and `index`
 * counts from zero. `name` is the value as an a=fmtp line writes it and lives as long as
 * the library; `code` is the profile, level, or sublevel code, or the enumerator. Returns
 * JXSV_STATUS_DONE past the last value. */
JXSV_API jxsv_status jxsv_media_parameter_value(uint32_t parameter, size_t index, const char **name,
                                                uint32_t *code);
/* Writes the a=fmtp value: packetmode first, then the other parameters present, in the order of
 * their JXSV_MEDIA_* bits. Does not write a NUL terminator, and never writes rate (which belongs
 * in a=rtpmap, section 8.1). */
JXSV_API jxsv_status jxsv_media_parameters_serialize(const jxsv_media_parameters *parameters,
                                                     char *output, size_t output_capacity,
                                                     size_t *written);
/* Returns 1 when both parameter sets are valid and equal, 0 otherwise (including NULL or invalid
 * inputs). */
JXSV_API int jxsv_media_parameters_equal(const jxsv_media_parameters *left,
                                         const jxsv_media_parameters *right);
/* Compares `parameters` with `config` and, when non-NULL, `metadata`. Sets one JXSV_MEDIA_*
 * bit in `mismatches` per disagreement, returning JXSV_STATUS_METADATA_MISMATCH when nonzero. */
JXSV_API jxsv_status jxsv_media_parameters_validate(const jxsv_media_parameters *parameters,
                                                    const jxsv_stream_config *config,
                                                    const jxsv_picture_segment_metadata *metadata,
                                                    uint32_t *mismatches);

#ifdef __cplusplus
}
#endif

#endif
