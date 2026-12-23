// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "internal.h"

static jxsv_status validate_header(const jxsv_payload_header *header)
{
    if (header->transmission_mode > 1u || header->packetization_mode > 1u ||
        header->last_packet_in_unit > 1u || header->interlaced_information > 3u ||
        header->f_counter >= JXSV_F_COUNTER_MODULUS ||
        header->sep_counter >= JXSV_SEP_COUNTER_MODULUS ||
        header->p_counter >= JXSV_P_COUNTER_MODULUS)
    {
        return JXSV_STATUS_FIELD_OUT_OF_RANGE;
    }
    if (header->interlaced_information == 1u)
    {
        return JXSV_STATUS_RESERVED_VALUE;
    }
    if (header->transmission_mode == 0u && header->packetization_mode == 0u)
    {
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_payload_header_parse(const uint8_t *input, size_t input_size,
                                      jxsv_payload_header *header)
{
    jxsv_payload_header parsed;
    jxsv_status status;

    if (input == NULL || header == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (input_size < JXSV_PAYLOAD_HEADER_SIZE)
    {
        return JXSV_STATUS_TRUNCATED_INPUT;
    }

    parsed.transmission_mode = (uint8_t)(input[0] >> 7u);
    parsed.packetization_mode = (uint8_t)(((uint32_t)input[0] >> 6u) & 1u);
    parsed.last_packet_in_unit = (uint8_t)(((uint32_t)input[0] >> 5u) & 1u);
    parsed.interlaced_information = (uint8_t)(((uint32_t)input[0] >> 3u) & 3u);
    parsed.f_counter = (uint8_t)(((uint32_t)(input[0] & 7u) << 2u) | ((uint32_t)input[1] >> 6u));
    parsed.sep_counter =
        (uint16_t)(((uint32_t)(input[1] & 0x3fu) << 5u) | ((uint32_t)input[2] >> 3u));
    parsed.p_counter = (uint16_t)(((uint32_t)(input[2] & 7u) << 8u) | input[3]);

    status = validate_header(&parsed);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }
    *header = parsed;
    return JXSV_STATUS_OK;
}

jxsv_status jxsv_payload_header_serialize(const jxsv_payload_header *header, uint8_t *output,
                                          size_t output_capacity)
{
    jxsv_payload_header value;
    jxsv_status status;

    if (header == NULL || output == NULL)
    {
        return JXSV_STATUS_INVALID_ARGUMENT;
    }
    if (output_capacity < JXSV_PAYLOAD_HEADER_SIZE)
    {
        return JXSV_STATUS_BUFFER_TOO_SMALL;
    }

    value = *header;
    status = validate_header(&value);
    if (status != JXSV_STATUS_OK)
    {
        return status;
    }

    output[0] = (uint8_t)(((uint32_t)value.transmission_mode << 7u) |
                          ((uint32_t)value.packetization_mode << 6u) |
                          ((uint32_t)value.last_packet_in_unit << 5u) |
                          ((uint32_t)value.interlaced_information << 3u) |
                          ((uint32_t)value.f_counter >> 2u));
    output[1] = (uint8_t)(((uint32_t)value.f_counter << 6u) | ((uint32_t)value.sep_counter >> 5u));
    output[2] = (uint8_t)(((uint32_t)value.sep_counter << 3u) | ((uint32_t)value.p_counter >> 8u));
    output[3] = (uint8_t)value.p_counter;
    return JXSV_STATUS_OK;
}
