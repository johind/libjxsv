// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "fuzz_common.h"

#include <jxsv/jxsv.h>

#include <stdlib.h>
#include <string.h>

static void select_modes(uint8_t selector, jxsv_stream_config *config)
{
    static const jxsv_transmission_mode transmissions[] = {
        JXSV_TRANSMISSION_SEQUENTIAL,
        JXSV_TRANSMISSION_SEQUENTIAL,
        JXSV_TRANSMISSION_ARBITRARY,
    };
    static const jxsv_packetization_mode packetizations[] = {
        JXSV_PACKETIZATION_CODESTREAM,
        JXSV_PACKETIZATION_SLICE,
        JXSV_PACKETIZATION_SLICE,
    };
    const uint8_t selected = (uint8_t)(selector % 9u);
    const uint8_t mode = (uint8_t)(selected % 3u);

    config->transmission_mode = transmissions[mode];
    config->packetization_mode = packetizations[mode];
    config->scan_mode = (jxsv_scan_mode)(selected / 3u);
}

void jxsv_fuzz_payload_header_input(const uint8_t *data, size_t size)
{
    jxsv_payload_header header;
    uint8_t written[JXSV_PAYLOAD_HEADER_SIZE];

    /* The seven fields fill the 32 bits, so a header that parses serializes to the same bytes. */
    if (jxsv_payload_header_parse(data, size, &header) == JXSV_STATUS_OK &&
        (jxsv_payload_header_serialize(&header, written, sizeof(written)) != JXSV_STATUS_OK ||
         memcmp(written, data, sizeof(written)) != 0))
    {
        abort();
    }
}

void jxsv_fuzz_picture_segment_input(const uint8_t *data, size_t size)
{
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_view codestream;
    const jxsv_status parsed = jxsv_picture_segment_parse(data, size, &metadata, &codestream);

    /* The codestream ends the segment, and what the opt-in check accepts the parser accepts. */
    if (parsed == JXSV_STATUS_OK &&
        (codestream.data <= data || codestream.data + codestream.size != data + size))
    {
        abort();
    }
    if (jxsv_picture_segment_check(data, size) == JXSV_STATUS_OK && parsed != JXSV_STATUS_OK)
    {
        abort();
    }
}

void jxsv_fuzz_depacketizer_input(const uint8_t *data, size_t size)
{
    uint8_t fragment_bytes[256];
    uint8_t output[256];
    jxsv_fragment fragments[64];
    jxsv_depacketizer state;
    jxsv_depacketizer_result result;
    jxsv_stream_config config = {
        JXSV_TRANSMISSION_SEQUENTIAL,
        JXSV_PACKETIZATION_CODESTREAM,
        JXSV_SCAN_PROGRESSIVE,
        20u,
        256u,
        64u,
        16u,
        2u,
        2u,
        0u,
    };
    size_t offset = 0u;

    if (size != 0u)
    {
        /* Record-control bits 5-7 select a mode and preserve existing record framing. */
        uint8_t selector = (uint8_t)(data[0] >> 5u);
        if (selector == 7u)
            selector = 8u;
        select_modes(selector, &config);
    }
    (void)jxsv_depacketizer_init(&state, &config, fragments, 64u, fragment_bytes,
                                 sizeof(fragment_bytes), output, sizeof(output));
    while (size - offset >= 7u)
    {
        const uint8_t control = data[offset];
        const size_t payload_size = (size_t)(control & 15u);
        const size_t record_size = 7u + payload_size;
        jxsv_depacketizer_packet packet;

        if (record_size > size - offset)
        {
            break;
        }
        packet = (jxsv_depacketizer_packet){
            data + offset + 7u,
            payload_size,
            (uint16_t)(((uint16_t)data[offset + 1u] << 8u) | data[offset + 2u]),
            ((uint32_t)data[offset + 3u] << 24u) | ((uint32_t)data[offset + 4u] << 16u) |
                ((uint32_t)data[offset + 5u] << 8u) | data[offset + 6u],
            (uint8_t)((control >> 4u) & 1u),
        };
        /* A completed field's codestream view ends where its picture segment ends. */
        if (jxsv_depacketizer_push(&state, &packet, &result) == JXSV_STATUS_COMPLETE &&
            (result.codestream.data < result.picture_segment ||
             result.codestream.size > result.picture_segment_size ||
             result.codestream.data + result.codestream.size !=
                 result.picture_segment + result.picture_segment_size))
        {
            abort();
        }
        offset += record_size;
    }
}

void jxsv_fuzz_packetizer_input(const uint8_t *data, size_t size)
{
    jxsv_slice slices[64];
    jxsv_packetizer packetizer;
    jxsv_frame frame;
    jxsv_stream_config config = {
        JXSV_TRANSMISSION_ARBITRARY,
        JXSV_PACKETIZATION_SLICE,
        JXSV_SCAN_PROGRESSIVE,
        64u,
        4096u,
        128u,
        64u,
        1920u,
        1080u,
        0u,
    };

    /* Legacy picture-segment corpora remain unprefixed. A high-bit prefix selects a mode. */
    if (size > 1u && (data[0] & 0x80u) != 0u)
    {
        select_modes((uint8_t)(data[0] & 0x7fu), &config);
        ++data;
        --size;
    }
    if (config.scan_mode == JXSV_SCAN_PROGRESSIVE)
    {
        frame = (jxsv_frame){{data, NULL}, {size, 0u}};
    }
    else
    {
        config.height = 2160u;
        frame = (jxsv_frame){{data, data}, {size, size}};
    }

    if (jxsv_packetizer_init(&packetizer, &config, slices, sizeof(slices) / sizeof(slices[0])) ==
        JXSV_STATUS_OK)
    {
        if (jxsv_packetizer_begin_frame(&packetizer, &frame) == JXSV_STATUS_OK)
        {
            static uint8_t fragment_bytes[4096];
            static uint8_t reassembly[4096];
            static jxsv_fragment fragments[128];
            jxsv_depacketizer depacketizer;
            jxsv_packetizer_packet packet;
            size_t announced = 0u;
            size_t emitted;
            size_t field = 0u;

            if (jxsv_packetizer_frame_packets(&packetizer, &announced) != JXSV_STATUS_OK ||
                jxsv_depacketizer_init(&depacketizer, &config, fragments, 128u, fragment_bytes,
                                       sizeof(fragment_bytes), reassembly,
                                       sizeof(reassembly)) != JXSV_STATUS_OK)
                abort();
            for (emitted = 0u; emitted <= config.maximum_packets; ++emitted)
            {
                const jxsv_status status = jxsv_packetizer_next(&packetizer, &packet);
                uint8_t payload[64];
                jxsv_depacketizer_packet received;
                jxsv_depacketizer_result result;
                jxsv_status pushed;

                /* Senders pace with the announced count, so it must match what is sent. */
                if (status == JXSV_STATUS_DONE &&
                    (emitted != announced ||
                     field != 2u - (config.scan_mode == JXSV_SCAN_PROGRESSIVE)))
                    abort();
                if (status != JXSV_STATUS_OK)
                    break;
                /* What the packetizer sends, in order and without loss, the depacketizer
                 * returns byte for byte, one field at a time. */
                memcpy(payload, packet.payload_header, JXSV_PAYLOAD_HEADER_SIZE);
                memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, packet.data, packet.data_size);
                received =
                    (jxsv_depacketizer_packet){payload, JXSV_PAYLOAD_HEADER_SIZE + packet.data_size,
                                               (uint16_t)emitted, 1000u, packet.marker};
                pushed = jxsv_depacketizer_push(&depacketizer, &received, &result);
                if (packet.marker == 0u
                        ? pushed != JXSV_STATUS_IN_PROGRESS
                        : pushed != JXSV_STATUS_COMPLETE || result.field_index != field ||
                              result.picture_segment_size != frame.picture_segment_size[field] ||
                              memcmp(result.picture_segment, frame.picture_segment[field],
                                     result.picture_segment_size) != 0)
                    abort();
                field += packet.marker;
            }
        }
    }
}

void jxsv_fuzz_media_parameters_input(const uint8_t *data, size_t size)
{
    char input[1024];
    char output[1024];
    jxsv_media_parameters parameters;
    jxsv_media_fault fault;
    size_t written;

    if (size > sizeof(input))
        size = sizeof(input);
    memcpy(input, data, size);
    if (jxsv_media_parameters_parse(input, size, &parameters, &fault) == JXSV_STATUS_OK)
    {
        jxsv_media_parameters reparsed;
        char again[1024];
        size_t rewritten;

        /* A parsed set serializes, and its canonical form parses back to the same set and
         * serializes to the same text. */
        if (fault.reason != JXSV_MEDIA_FAULT_NONE ||
            jxsv_media_parameters_serialize(&parameters, output, sizeof(output), &written) !=
                JXSV_STATUS_OK ||
            jxsv_media_parameters_parse(output, written, &reparsed, NULL) != JXSV_STATUS_OK ||
            !jxsv_media_parameters_equal(&parameters, &reparsed) ||
            jxsv_media_parameters_serialize(&reparsed, again, sizeof(again), &rewritten) !=
                JXSV_STATUS_OK ||
            rewritten != written || memcmp(again, output, written) != 0)
            abort();
    }
    else if (fault.reason == JXSV_MEDIA_FAULT_NONE || fault.offset > size ||
             fault.size > size - fault.offset)
    {
        abort(); /* A refusal names a reason and an entry inside the input. */
    }
}
