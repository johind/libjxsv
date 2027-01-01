// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#ifndef JXSV_JXSV_H
#define JXSV_JXSV_H

#include <stddef.h>
#include <stdint.h>

/* CMake sets JXSV_SHARED for a shared libjxsv and its users. A static libjxsv marks nothing for
 * export, so a shared library that links it does not offer these functions as its own. */
#if !defined(JXSV_SHARED)
#define JXSV_API
#elif !defined(_WIN32)
#define JXSV_API __attribute__((visibility("default")))
#elif defined(JXSV_BUILDING_LIBRARY)
#define JXSV_API __declspec(dllexport)
#else
#define JXSV_API __declspec(dllimport)
#endif

/* GCC, Clang, and Swift warn about an ignored status, because outputs are only set when a function
 * succeeds. */
#if defined(__GNUC__) || defined(__clang__)
#define JXSV_NODISCARD __attribute__((warn_unused_result))
#else
#define JXSV_NODISCARD
#endif

#ifdef __cplusplus
extern "C"
{
#endif

#define JXSV_VERSION_MAJOR 0
#define JXSV_VERSION_MINOR 3
#define JXSV_VERSION_PATCH 0

#define JXSV_PAYLOAD_HEADER_SIZE 4u
/* The smallest box prefix of a picture segment: jpvs holding only jpvi and jxpl, then colr.
 * Optional jpvs children make the prefix longer. */
#define JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE 60u
/* The most components a codestream has (ISO/IEC 21122-1 Table A.7). */
#define JXSV_MAXIMUM_COMPONENTS 8u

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
    /* More packets, slices, or bytes than the storage given or the payload format holds. */
    JXSV_STATUS_LIMIT_EXCEEDED,
    /* Not an error: the depacketizer took the packet, and the field is incomplete. */
    JXSV_STATUS_IN_PROGRESS,
    /* Not an error: the packet completed a field. */
    JXSV_STATUS_COMPLETE,
    /* A coding tool libjxsv does not know: the slices of temporal differential coding (TDC). */
    JXSV_STATUS_UNSUPPORTED_PROFILE,
    /* A sequence number gap. Only as an incident. */
    JXSV_STATUS_PACKET_LOSS,
    /* Not an error: a packet the field in progress already holds. */
    JXSV_STATUS_DUPLICATE_PACKET,
    /* A frame that ended early or does not follow the one before it, without a sequence number gap,
     * or a large backward jump. A gap of 32768 packets or more looks like one. Only as an
     * incident. */
    JXSV_STATUS_DISCONTINUITY,
    /* Values that contradict declared or earlier ones. */
    JXSV_STATUS_METADATA_MISMATCH,
    /* Not an error: a late or empty packet, or one of a frame already dropped. */
    JXSV_STATUS_IGNORED_PACKET
} jxsv_status;

/* Bytes that belong to someone else. */
typedef struct jxsv_span
{
    const uint8_t *data;
    size_t size;
} jxsv_span;

/* The fields of RFC 9134 section 4.3, in order: T, K, L, I, F, SEP, and P. */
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

JXSV_API JXSV_NODISCARD jxsv_status jxsv_payload_header_parse(const uint8_t *input,
                                                              size_t input_size,
                                                              jxsv_payload_header *header);
JXSV_API JXSV_NODISCARD jxsv_status jxsv_payload_header_serialize(const jxsv_payload_header *header,
                                                                  uint8_t *output,
                                                                  size_t output_capacity);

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

/* What a codestream says about itself (ISO/IEC 21122-1 A.4). */
typedef struct jxsv_codestream_header
{
    uint16_t ppih;
    uint16_t plev;
    uint16_t width;
    uint16_t height; /* One field's height in a two-field stream. */
    uint8_t component_count;
    /* B[i], sx[i], and sy[i] of each component: its bit depth, and how many grid points one of its
     * samples spans. 4:2:2 has sampling_x 1, 2, 2 and sampling_y 1, 1, 1. */
    uint8_t bit_depth[JXSV_MAXIMUM_COMPONENTS];
    uint8_t sampling_x[JXSV_MAXIMUM_COMPONENTS];
    uint8_t sampling_y[JXSV_MAXIMUM_COMPONENTS];
    uint32_t slice_count;
} jxsv_codestream_header;

/* Reads the header of a codestream. The input may end at the first slice header or anywhere after
 * it. One that ends between two earlier marker segments cannot be told from a whole header once it
 * has what libjxsv needs. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_codestream_header_parse(const uint8_t *input,
                                                                 size_t input_size,
                                                                 jxsv_codestream_header *header);

/* schar Sampling_Structure, ISO/IEC 21122-3 Table A.10. 4:2:0 is from the 2024 edition. */
typedef enum jxsv_sampling_structure
{
    /* Also one component (4:0:0), as VSF TR-08:2026 Table 1 signals it. */
    JXSV_SAMPLING_YCBCR_422 = 0,
    JXSV_SAMPLING_YCBCR_444 = 1,
    JXSV_SAMPLING_RGB_444 = 2,
    JXSV_SAMPLING_YCBCR_420 = 3,
    JXSV_SAMPLING_YCBCR_AUX_4224 = 4,
    JXSV_SAMPLING_YCBCR_AUX_4444 = 5,
    JXSV_SAMPLING_RGB_AUX_4444 = 6
} jxsv_sampling_structure;

/* ISO/IEC 21122-3 Annex A metadata of the jpvs and colr boxes. */
typedef struct jxsv_picture_segment_metadata
{
    uint32_t maximum_bitrate_mbps;
    /* 0/0, with interlaced 0, when frat is 0: the sender does not know the frame rate
     * (ISO/IEC 21122-3:2019 A.5.3.2). Parsing only; the builder requires a frame rate. */
    uint32_t frame_rate_numerator;
    uint32_t frame_rate_denominator;
    /* 1 in both field segments of a two-field stream (RFC 9134 section 3.4). Written as frat
     * Interlace_Mode 1, as VSF TR-08:2026 8.1.2.2 requires, and read from 1 or 2. The standards
     * disagree on the field order those mean; the payload header's I bits number the fields. */
    uint8_t interlaced;
    /* 0, with sampling_structure 0, when schar's Valid_Flag is clear: the sender does not
     * signal the sample characteristics, and the codestream's own are the only ones. Parsing
     * only; the builder requires them, and that the codestream agrees. */
    uint8_t sample_bit_depth;
    jxsv_sampling_structure sampling_structure;
    /* ISO/IEC 21122-3 ranges: 0-23, 0-59, 0-59, and frames 1-60. 00:00:00:00 means no time
     * code (VSF TR-08:2026 8.1.2.5). Parsing also accepts frame 0 with any time. */
    uint8_t timecode_hours;
    uint8_t timecode_minutes;
    uint8_t timecode_seconds;
    uint8_t timecode_frames;
    /* jxpl, which repeats the codestream's profile and level. The builder ignores them and takes
     * both from the codestream. jxsv_media_parameters_compare reads them, and 0 is the code for
     * unrestricted there, so a sender that compares its SDP with its metadata sets them too. */
    uint16_t ppih;
    uint16_t plev;
    uint16_t colour_primaries;
    uint16_t transfer_characteristics;
    uint16_t matrix_coefficients;
    uint8_t full_range;
    /* 1 when jpvs holds the optional box. */
    uint8_t has_buffer_model;
    jxsv_buffer_model buffer_model;
    uint8_t has_mastering_display;
    jxsv_mastering_display mastering_display;
    uint8_t has_transport_parameters;
    jxsv_transport_parameters transport_parameters;
} jxsv_picture_segment_metadata;

JXSV_API JXSV_NODISCARD jxsv_status
jxsv_picture_segment_size(const jxsv_picture_segment_metadata *metadata, size_t codestream_size,
                          size_t *picture_segment_size);
/* Writes the boxes and then the codestream. The codestream may lie in the output, which then
 * overwrites it; at the end of the picture segment, whose size jxsv_picture_segment_size gives, it
 * need not move. Like the parser, the packetizer, and the depacketizer, this checks the boxes and
 * the codestream structure that payload mapping reads, not whether the codestream conforms. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_picture_segment_build(
    const jxsv_picture_segment_metadata *metadata, const uint8_t *codestream,
    size_t codestream_size, uint8_t *output, size_t output_capacity, size_t *written);
JXSV_API JXSV_NODISCARD jxsv_status
jxsv_picture_segment_parse(const uint8_t *input, size_t input_size,
                           jxsv_picture_segment_metadata *metadata, jxsv_span *codestream);
/* Reads and checks the jpvs and colr boxes at the start of input, which may continue past them,
 * and returns their size: the offset of the codestream. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_picture_segment_prefix_size(const uint8_t *input,
                                                                     size_t input_size,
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

/* What the sender and the receiver of a stream agree on, usually from its SDP. */
typedef struct jxsv_stream_config
{
    jxsv_transmission_mode transmission_mode;
    jxsv_packetization_mode packetization_mode;
    jxsv_scan_mode scan_mode;
    /* The size of a whole frame, both fields included, or 0 when it is not declared. */
    uint16_t width;
    uint16_t height;
} jxsv_stream_config;

typedef struct jxsv_packetizer_config
{
    jxsv_stream_config stream;
    size_t maximum_payload_size;   /* Includes the four-byte JPEG XS header. */
    uint8_t initial_frame_counter; /* F of the first frame, 0 to 31. */
} jxsv_packetizer_config;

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
    jxsv_packetizer_config config;
    jxsv_span *slices;
    size_t slice_capacity;
    size_t field_slice_offset[2];
    size_t field_slice_count[2];
    jxsv_span segment[2];
    size_t header_size[2];
    size_t frame_packets;
    size_t unit_index;
    size_t unit_offset;
    uint8_t field_index;
    uint8_t field_count;
    uint8_t f_counter;
    uint8_t initialized;
    uint8_t active;
    uint8_t sent;
} jxsv_packetizer;

/* Slice storage holds the slices of one whole frame, both fields included. Only slice mode needs
 * it; pass NULL and 0 otherwise. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_packetizer_init(jxsv_packetizer *packetizer,
                                                         const jxsv_packetizer_config *config,
                                                         jxsv_span *slice_storage,
                                                         size_t slice_capacity);
/* Takes one picture segment for a progressive frame, and the first and the second field's for any
 * other. Their bytes must stay unchanged until the frame's last packet is sent. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_packetizer_begin_frame(jxsv_packetizer *packetizer,
                                                                const jxsv_span *picture_segments,
                                                                size_t picture_segment_count);
JXSV_API JXSV_NODISCARD jxsv_status jxsv_packetizer_next(jxsv_packetizer *packetizer,
                                                         jxsv_packetizer_packet *packet);
/* Drops the rest of the frame begun, so that another can begin. F advances only if a packet of the
 * frame was returned. Does nothing between frames. */
JXSV_API jxsv_status jxsv_packetizer_cancel_frame(jxsv_packetizer *packetizer);
/* The packets of the whole frame begun, both fields included. Available from begin_frame until
 * next returns the frame's last packet. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_packetizer_frame_packets(const jxsv_packetizer *packetizer,
                                                                  size_t *count);

typedef struct jxsv_depacketizer_packet
{
    const uint8_t *payload;
    size_t payload_size;
    uint16_t sequence_number;
    uint32_t timestamp;
    uint8_t marker;
} jxsv_depacketizer_packet;

/* Where a packet's data belongs in its field. Private, public only so that you can allocate it. */
typedef struct jxsv_fragment
{
    size_t data_offset;
    size_t data_size;
    uint32_t ordinal;
    uint16_t sequence_number;
    uint8_t last;
} jxsv_fragment;

typedef struct jxsv_depacketizer_result
{
    /* Written by every push. JXSV_STATUS_OK, or what this packet revealed about the packets before
     * it: JXSV_STATUS_PACKET_LOSS or JXSV_STATUS_DISCONTINUITY. A frame in progress was dropped. */
    jxsv_status incident;
    /* Everything below is written only when push returns JXSV_STATUS_COMPLETE.
     *
     * The field's picture segment, and the codestream after its boxes. Both point into the storage
     * given to init, and hold until the next push, reset, or init. */
    jxsv_span picture_segment;
    jxsv_span codestream;
    /* The boxes as read. A frat or schar that box_status refuses reads as unknown, and a bmdm,
     * dmon, or jptp box whose values fail as absent; other fields hold what the boxes carry. */
    jxsv_picture_segment_metadata metadata;
    /* JXSV_STATUS_OK, or the first value in the boxes that fails ISO/IEC 21122-3.
     * JXSV_STATUS_METADATA_MISMATCH says that jxpl differs from the codestream, or the second
     * field's boxes from the first's. Only a layout that fails (a box's size, type, or order, or a
     * colr method other than CICP) fails the push instead. */
    jxsv_status box_status;
    /* JXSV_STATUS_OK, or why the codestream header could not be read, for a decoder to judge.
     * codestream_header is then zero. */
    jxsv_status codestream_status;
    jxsv_codestream_header codestream_header;
    /* What the payload says that the stream config does not: JXSV_MEDIA_WIDTH and HEIGHT from the
     * codestream header, and JXSV_MEDIA_INTERLACE from frat. What either side leaves unknown is not
     * compared. */
    uint32_t metadata_mismatches;
    uint32_t timestamp;
    uint8_t f_counter;
    uint8_t field_index;
    /* 1 when every field of this frame has been returned. A second field whose first was lost
     * has 0. */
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
    size_t fragment_count;
    size_t fragment_bytes_used;
    size_t ended_units;
    size_t ended_unit_packets;
    uint64_t first_field_boxes;
    uint32_t marker_unit;
    /* Of the field in progress, or of the last one completed. */
    uint32_t timestamp;
    uint8_t f_counter;
    uint8_t field_index;
    uint32_t discarded_timestamp;
    uint8_t discarded_field_index;
    uint8_t expected_field_index;
    uint16_t expected_sequence_number;
    uint8_t initialized;
    uint8_t in_field;
    uint8_t have_marker;
    uint8_t have_sequence;
    uint8_t have_discarded;
    uint8_t resynchronizing;
    uint8_t after_gap; /* The packets before the next one are not all known. */
    uint8_t uncertain_start;
} jxsv_depacketizer;

/* The storage bounds what the depacketizer accepts: fragment_capacity is the most packets of one
 * field, and fragment_bytes_capacity its largest picture segment. Only T=0 needs reassembly
 * storage, as large as fragment_bytes; pass NULL and 0 for T=1. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_depacketizer_init(
    jxsv_depacketizer *depacketizer, const jxsv_stream_config *config,
    jxsv_fragment *fragment_storage, size_t fragment_capacity, uint8_t *fragment_bytes,
    size_t fragment_bytes_capacity, uint8_t *reassembly, size_t reassembly_capacity);
/* Forgets the field in progress and the sequence, for a new SSRC or a seek. The configuration and
 * the storage stay. */
JXSV_API jxsv_status jxsv_depacketizer_reset(jxsv_depacketizer *depacketizer);
/* Takes one RTP payload and returns what became of it: JXSV_STATUS_IN_PROGRESS, COMPLETE,
 * DUPLICATE_PACKET, or IGNORED_PACKET. Any other status refuses the packet, or the field it
 * completes, and drops the frame in progress, except that JXSV_STATUS_INVALID_ARGUMENT changes
 * nothing. Every push also writes result->incident. A frame was lost when that is not
 * JXSV_STATUS_OK or the push fails. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_depacketizer_push(jxsv_depacketizer *depacketizer,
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
    JXSV_MEDIA_COLORIMETRY_BT601_5,
    JXSV_MEDIA_COLORIMETRY_BT709_2,
    JXSV_MEDIA_COLORIMETRY_SMPTE240M,
    JXSV_MEDIA_COLORIMETRY_BT601,
    JXSV_MEDIA_COLORIMETRY_BT709,
    JXSV_MEDIA_COLORIMETRY_BT2020,
    JXSV_MEDIA_COLORIMETRY_BT2100,
    JXSV_MEDIA_COLORIMETRY_ST2065_1,
    JXSV_MEDIA_COLORIMETRY_ST2065_3,
    JXSV_MEDIA_COLORIMETRY_XYZ,
    JXSV_MEDIA_COLORIMETRY_UNSPECIFIED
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
 * parameter given; a field whose bit is clear is ignored. `unrecognized` holds the bit of each
 * parameter given with a name libjxsv does not know, such as a profile defined later, and is set
 * only by parsing. Section 8.2 has an answerer reject a value it does not support. After parsing,
 * transmode and range hold the value in effect, which section 7.1 assumes when the parameter is
 * left out: transmode 1, and RANGE NARROW, or FULL with colorimetry=UNSPECIFIED. The field of an
 * unrecognized parameter means nothing. rate has neither a
 * field nor a bit in `present`: section 8.1 carries it in a=rtpmap, and its one legal value is
 * 90000. The parser still refuses another value in a=fmtp, and JXSV_MEDIA_RATE then names it in the
 * fault. */
typedef struct jxsv_media_parameters
{
    uint32_t present;
    uint32_t unrecognized;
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
    JXSV_MEDIA_FAULT_UNNAMED_ENTRY,             /* an entry between semicolons with no name */
    JXSV_MEDIA_FAULT_REPEATED,                  /* a parameter given a second time */
    JXSV_MEDIA_FAULT_MISSING_VALUE,             /* `depth=`, or `width` without `=` */
    JXSV_MEDIA_FAULT_UNEXPECTED_VALUE,          /* `interlace=1`: a flag takes no value */
    JXSV_MEDIA_FAULT_NOT_A_NUMBER,              /* `59.94`, `+64`, `ten` */
    JXSV_MEDIA_FAULT_OUT_OF_RANGE,              /* `width=40000`, `rate=48000`, `packetmode=2` */
    JXSV_MEDIA_FAULT_UNREDUCED_RATIO,           /* `exactframerate=50/1` or `100/2` */
    JXSV_MEDIA_FAULT_MISSING_PACKETMODE,        /* no packetmode, which RFC 9134 7.1 requires */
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
JXSV_API JXSV_NODISCARD jxsv_status jxsv_media_parameters_parse(const char *input,
                                                                size_t input_size,
                                                                jxsv_media_parameters *parameters,
                                                                jxsv_media_fault *fault);
/* The parameters RFC 9134 7.1 defines, in the order of their JXSV_MEDIA_* bits. `index`
 * counts from zero; `name` is the parameter as an a=fmtp line writes it and lives as long as
 * the library, and `parameter` is its JXSV_MEDIA_* bit. Index 0 is "rate" (JXSV_MEDIA_RATE)
 * for section 7.1 completeness, even though `present` cannot hold it. Returns JXSV_STATUS_DONE
 * past the last parameter. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_media_parameter_name(size_t index, const char **name,
                                                              uint32_t *parameter);
/* The values an enumerated parameter takes, in table order. `parameter` is one of
 * JXSV_MEDIA_PROFILE, LEVEL, SUBLEVEL, SAMPLING, COLORIMETRY, TCS, or RANGE, and `index`
 * counts from zero. `name` is the value as an a=fmtp line writes it and lives as long as
 * the library; `code` is the profile, level, or sublevel code, or the enumerator. Returns
 * JXSV_STATUS_DONE past the last value. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_media_parameter_value(uint32_t parameter, size_t index,
                                                               const char **name, uint32_t *code);
/* Writes the a=fmtp value: packetmode first, then the other parameters present, in the order of
 * their JXSV_MEDIA_* bits. Does not write a NUL terminator, and never writes rate (which belongs
 * in a=rtpmap, section 8.1). Refuses a set with an unrecognized value, which it cannot repeat. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_media_parameters_serialize(
    const jxsv_media_parameters *parameters, char *output, size_t output_capacity, size_t *written);
/* Returns 1 when both parameter sets are valid and say the same, 0 otherwise. A parameter left out
 * equals its default: transmode=1 equals no transmode. An unrecognized value equals nothing. */
JXSV_API JXSV_NODISCARD int jxsv_media_parameters_equal(const jxsv_media_parameters *left,
                                                        const jxsv_media_parameters *right);
/* Compares `parameters` with `config` and, when non-NULL, `metadata`. Sets one JXSV_MEDIA_* bit in
 * `mismatches` per disagreement, and returns JXSV_STATUS_METADATA_MISMATCH when there is one. What
 * either side leaves unknown, an unrecognized value included, is not compared. */
JXSV_API JXSV_NODISCARD jxsv_status jxsv_media_parameters_compare(
    const jxsv_media_parameters *parameters, const jxsv_stream_config *config,
    const jxsv_picture_segment_metadata *metadata, uint32_t *mismatches);

#ifdef __cplusplus
}
#endif

#endif
