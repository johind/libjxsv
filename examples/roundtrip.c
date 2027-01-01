// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

/* Sends one frame through libjxsv and back, without a network: wrap a codestream in a picture
 * segment, split it into RFC 9134 payloads, reassemble the payloads, and compare the result.
 * A real sender puts an RTP header in front of each payload, and a real receiver removes it; see
 * tests/test_rtp_integration.c for the same round trip with librtp. */

#include <jxsv/jxsv.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Tiny payloads, so the 78-byte codestream needs several packets. Real streams use about 1436. */
#define PAYLOAD_SIZE 19u
#define MAXIMUM_PACKETS 32u

int main(void)
{
    /* 1. The codestream comes from your encoder. This one has a valid header and one slice, but
     *    is not a decodable picture: libjxsv reads only the structure. */
    static const uint8_t codestream[] = {
        0xffu, 0x10u, 0xffu, 0x50u, 0x00u, 0x02u, 0xffu, 0x12u, 0x00u, 0x1au, 0x00u, 0x00u, 0x00u,
        0x4eu, 0x15u, 0x00u, 0x10u, 0x04u, 0x07u, 0x80u, 0x04u, 0x38u, 0x00u, 0x00u, 0x00u, 0x10u,
        0x03u, 0x04u, 0x08u, 0x14u, 0x84u, 0x00u, 0x10u, 0x00u, 0xffu, 0x13u, 0x00u, 0x08u, 0x0au,
        0x11u, 0x0au, 0x21u, 0x0au, 0x21u, 0xffu, 0x14u, 0x00u, 0x0eu, 0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xffu, 0x20u, 0x00u, 0x04u, 0x00u,
        0x00u, 0xdeu, 0xadu, 0xffu, 0x10u, 0xffu, 0x50u, 0xffu, 0x20u, 0xffu, 0x11u, 0xffu, 0x11u,
    };

    /* 2. RFC 9134 sends a picture segment: the codestream behind a Video Support box and a Colour
     *    Specification box. They carry what the codestream cannot say about itself. */
    const jxsv_picture_segment_metadata metadata = {
        .maximum_bitrate_mbps = 250u,
        .frame_rate_numerator = 30000u,
        .frame_rate_denominator = 1001u,
        .sample_bit_depth = 10u,
        .sampling_structure = JXSV_SAMPLING_YCBCR_422,
        .timecode_frames = 1u,
        .colour_primaries = 1u, /* BT.709 */
        .transfer_characteristics = 1u,
        .matrix_coefficients = 1u,
    };
    uint8_t segment[JXSV_PICTURE_SEGMENT_MINIMUM_PREFIX_SIZE + sizeof(codestream)];
    size_t segment_size;

    if (jxsv_picture_segment_build(&metadata, codestream, sizeof(codestream), segment,
                                   sizeof(segment), &segment_size) != JXSV_STATUS_OK)
        return EXIT_FAILURE;

    /* 3. Sender and receiver agree on one stream configuration, usually from the SDP. */
    const jxsv_stream_config config = {
        .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,   /* T=1 */
        .packetization_mode = JXSV_PACKETIZATION_CODESTREAM, /* K=0 */
        .scan_mode = JXSV_SCAN_PROGRESSIVE,
        .width = 1920u,
        .height = 1080u,
    };

    /* 4. The receiver owns its storage, which bounds what it accepts. A sequential stream needs no
     *    reassembly buffer, because its payloads arrive in order and are returned in place. */
    jxsv_fragment fragments[MAXIMUM_PACKETS];
    uint8_t fragment_bytes[sizeof(segment)];
    jxsv_depacketizer depacketizer;

    if (jxsv_depacketizer_init(&depacketizer, &config, fragments, MAXIMUM_PACKETS, fragment_bytes,
                               sizeof(fragment_bytes), NULL, 0u) != JXSV_STATUS_OK)
        return EXIT_FAILURE;

    /* 5. The sender asks for one payload at a time until the frame is done. */
    jxsv_packetizer packetizer;
    const jxsv_packetizer_config sender = {
        .stream = config,
        .maximum_payload_size = PAYLOAD_SIZE, /* includes the 4-byte JPEG XS header */
    };
    const jxsv_span frame = {segment, segment_size};

    if (jxsv_packetizer_init(&packetizer, &sender, NULL, 0u) != JXSV_STATUS_OK ||
        jxsv_packetizer_begin_frame(&packetizer, &frame, 1u) != JXSV_STATUS_OK)
        return EXIT_FAILURE;

    jxsv_depacketizer_result result = {0};
    uint16_t sequence_number = 100u;
    unsigned int packet_count = 0u;

    for (;;)
    {
        jxsv_packetizer_packet packet;
        jxsv_status status = jxsv_packetizer_next(&packetizer, &packet);

        if (status == JXSV_STATUS_DONE)
            break;
        if (status != JXSV_STATUS_OK)
            return EXIT_FAILURE;

        /* The payload is the 4-byte header followed by the data. In a real sender, an RTP header
         * with packet.marker as its marker bit goes in front, and the datagram goes out here. */
        uint8_t payload[PAYLOAD_SIZE];
        memcpy(payload, packet.payload_header, JXSV_PAYLOAD_HEADER_SIZE);
        memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, packet.data, packet.data_size);
        ++packet_count;

        /* 6. The receiver pushes each payload with the RTP fields it arrived with. */
        const jxsv_depacketizer_packet received = {
            .payload = payload,
            .payload_size = JXSV_PAYLOAD_HEADER_SIZE + packet.data_size,
            .sequence_number = sequence_number++,
            .timestamp = 90000u,
            .marker = packet.marker,
        };
        status = jxsv_depacketizer_push(&depacketizer, &received, &result);
        if (status != (packet.marker != 0u ? JXSV_STATUS_COMPLETE : JXSV_STATUS_IN_PROGRESS))
            return EXIT_FAILURE;
        /* After a lost packet, this would say so. */
        if (result.incident != JXSV_STATUS_OK)
            return EXIT_FAILURE;
    }

    /* 7. The result holds the segment's metadata and the codestream for the decoder. A value
     * that fails in either would be in box_status or codestream_status. */
    if (result.box_status != JXSV_STATUS_OK || result.codestream_status != JXSV_STATUS_OK ||
        result.metadata.frame_rate_numerator != metadata.frame_rate_numerator ||
        result.codestream.size != sizeof(codestream) ||
        memcmp(result.codestream.data, codestream, sizeof(codestream)) != 0)
        return EXIT_FAILURE;

    printf("%zu-byte picture segment, %u payloads, codestream recovered\n", segment_size,
           packet_count);
    return EXIT_SUCCESS;
}
