// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#ifndef JXSV_INTERNAL_H
#define JXSV_INTERNAL_H

#include <jxsv/jxsv.h>

/* ISO/IEC 21122-1:2022 Table A.2 marker codes. */
#define JXSV_SOC UINT16_C(0xff10)
#define JXSV_EOC UINT16_C(0xff11)
#define JXSV_PIH UINT16_C(0xff12)
#define JXSV_CDT UINT16_C(0xff13)
#define JXSV_WGT UINT16_C(0xff14)
#define JXSV_COM UINT16_C(0xff15)
#define JXSV_NLT UINT16_C(0xff16)
#define JXSV_CWD UINT16_C(0xff17)
#define JXSV_CTS UINT16_C(0xff18)
#define JXSV_CRG UINT16_C(0xff19)
#define JXSV_SLH UINT16_C(0xff20)
#define JXSV_CAP UINT16_C(0xff50)
/* Reserved in ISO/IEC 21122-1:2022 Table A.2. Later editions use it for the TDC slice header
 * (SLI), which libjxsv does not support. */
#define JXSV_SLI UINT16_C(0xff21)

/* RFC 9134 section 4.3 payload header counters: F has 5 bits, SEP and P 11 each. In slice mode
 * SEP's largest value marks the header unit. */
#define JXSV_F_COUNTER_MODULUS 32u
#define JXSV_SEP_COUNTER_MODULUS 2048u
#define JXSV_P_COUNTER_MODULUS 2048u
#define JXSV_SEP_HEADER_UNIT (JXSV_SEP_COUNTER_MODULUS - 1u)

/* The largest frames libjxsv sends and receives. Section 4.3 lets SEP and P wrap; these limits
 * keep them from wrapping (docs/capabilities.md, Limits). Slice mode numbers a field's slices
 * 0 to 2046 in SEP, and gives a unit at most 2048 packets. Codestream mode counts a picture
 * segment's packets in SEP and P together. */
#define JXSV_MAXIMUM_FIELD_SLICES JXSV_SEP_HEADER_UNIT
#define JXSV_MAXIMUM_UNIT_PACKETS JXSV_P_COUNTER_MODULUS
#define JXSV_MAXIMUM_SEGMENT_PACKETS ((size_t)JXSV_SEP_COUNTER_MODULUS * JXSV_P_COUNTER_MODULUS)

typedef struct jxsv_segment_info
{
    jxsv_picture_segment_metadata metadata;
    uint16_t ppih; /* The codestream's PIH values, which jxpl must repeat. */
    uint16_t plev;
    uint16_t width;
    uint16_t height;
    uint16_t slice_height;
    size_t precinct_rows;
    size_t precincts_per_row;
    size_t band_count;
    size_t prefix_size; /* The jpvs and colr boxes before the codestream. */
    size_t header_size; /* The prefix and the codestream header up to the first slice. */
    size_t slice_count;
    uint8_t frame_rate_failed; /* frat held a value that fails, so it reads as unknown. */
} jxsv_segment_info;

/* These take valid pointers: the public functions that call them check their arguments. */
jxsv_status jxsv_picture_segment_inspect(const uint8_t *input, size_t input_size,
                                         jxsv_segment_info *info, jxsv_codestream_view *codestream);
/* Inspects the boxes and then the codestream header. Fails only when the boxes' layout fails.
 * A value that fails in the boxes, including a jxpl Ppih or Plev that differs from the
 * codestream's, is reported in box_status, with the metadata as read in info, and a codestream
 * header whose structure cannot be read in codestream_status, with info's other fields zero. */
jxsv_status jxsv_picture_segment_inspect_layers(const uint8_t *input, size_t input_size,
                                                jxsv_segment_info *info,
                                                jxsv_codestream_view *codestream,
                                                jxsv_status *box_status,
                                                jxsv_status *codestream_status);
jxsv_status jxsv_validate_stream_config(const jxsv_stream_config *config);
/* Which of the stream's width, height, and scan mode a segment disagrees with, as
 * JXSV_MEDIA_WIDTH, HEIGHT, and INTERLACE bits. A field segment of a two-field stream is half
 * the frame's height. What the segment does not give cannot disagree: the size when its
 * codestream header failed (info->width is then 0), and the scan mode when frat failed. */
uint32_t jxsv_segment_config_mismatches(const jxsv_stream_config *config,
                                        const jxsv_segment_info *info);
/* Inspects a segment and lists its slices, each from its slice header through its last
 * precinct; the last also holds EOC (RFC 9134 section 4.1). */
jxsv_status jxsv_index_segment(const uint8_t *segment, size_t segment_size, jxsv_slice *slices,
                               size_t slice_capacity, jxsv_segment_info *info);
jxsv_status jxsv_slice_header_unit_slice_count(const uint8_t *header_unit, size_t header_unit_size,
                                               size_t *slice_count);

#endif
