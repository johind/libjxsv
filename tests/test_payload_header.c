// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include <jxsv/jxsv.h>

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int headers_equal(const jxsv_payload_header *left, const jxsv_payload_header *right)
{
    return left->transmission_mode == right->transmission_mode &&
           left->packetization_mode == right->packetization_mode &&
           left->last_packet_in_unit == right->last_packet_in_unit &&
           left->interlaced_information == right->interlaced_information &&
           left->f_counter == right->f_counter && left->sep_counter == right->sep_counter &&
           left->p_counter == right->p_counter;
}

static jxsv_status parse_status(const char *name)
{
    static const char *const names[] = {
        "JXSV_STATUS_OK",
        "JXSV_STATUS_INVALID_ARGUMENT",
        "JXSV_STATUS_TRUNCATED_INPUT",
        "JXSV_STATUS_BUFFER_TOO_SMALL",
        "JXSV_STATUS_FIELD_OUT_OF_RANGE",
        "JXSV_STATUS_RESERVED_VALUE",
        "JXSV_STATUS_INVALID_COMBINATION",
    };
    size_t index;
    for (index = 0; index < sizeof(names) / sizeof(names[0]); ++index)
    {
        if (strcmp(name, names[index]) == 0)
        {
            return (jxsv_status)index;
        }
    }
    return (jxsv_status)-1;
}

static int parse_hex(const char *text, uint8_t bytes[JXSV_PAYLOAD_HEADER_SIZE])
{
    unsigned int values[JXSV_PAYLOAD_HEADER_SIZE];
    size_t index;
    if (strlen(text) != JXSV_PAYLOAD_HEADER_SIZE * 2u)
    {
        return 1;
    }
    for (index = 0; index < JXSV_PAYLOAD_HEADER_SIZE * 2u; ++index)
    {
        if (isxdigit((unsigned char)text[index]) == 0)
        {
            return 1;
        }
    }
    if (sscanf(text, "%2x%2x%2x%2x", &values[0], &values[1], &values[2], &values[3]) != 4)
    {
        return 1;
    }
    for (index = 0; index < JXSV_PAYLOAD_HEADER_SIZE; ++index)
    {
        bytes[index] = (uint8_t)values[index];
    }
    return 0;
}

static int test_vectors(void)
{
    FILE *file = fopen(JXSV_PAYLOAD_HEADER_VECTORS, "r");
    char line[256];
    unsigned int line_number = 0;
    unsigned int vector_count = 0;
    if (file == NULL)
    {
        perror(JXSV_PAYLOAD_HEADER_VECTORS);
        return 1;
    }
    while (fgets(line, sizeof(line), file) != NULL)
    {
        char kind[24];
        char name[64];
        char hex[9];
        char status_name[48];
        unsigned int t;
        unsigned int k;
        unsigned int l;
        unsigned int i;
        unsigned int f;
        unsigned int sep;
        unsigned int p;
        uint8_t bytes[JXSV_PAYLOAD_HEADER_SIZE];
        jxsv_payload_header expected;
        jxsv_status expected_status;

        line[strcspn(line, "\r\n")] = '\0';
        ++line_number;
        if (line_number == 1u)
        {
            if (strcmp(line, "kind,id,bytes,T,K,L,I,F,SEP,P,status") != 0)
            {
                fprintf(stderr, "invalid vector header\n");
                fclose(file);
                return 1;
            }
            continue;
        }
        if (sscanf(line, "%23[^,],%63[^,],%8[^,],%u,%u,%u,%u,%u,%u,%u,%47[^\n]", kind, name, hex,
                   &t, &k, &l, &i, &f, &sep, &p, status_name) != 11 ||
            parse_hex(hex, bytes) != 0)
        {
            fprintf(stderr, "invalid vector line %u\n", line_number);
            fclose(file);
            return 1;
        }
        expected = (jxsv_payload_header){(uint8_t)t, (uint8_t)k,    (uint8_t)l, (uint8_t)i,
                                         (uint8_t)f, (uint16_t)sep, (uint16_t)p};
        expected_status = parse_status(status_name);
        ++vector_count;

        if (strcmp(kind, "valid") == 0)
        {
            jxsv_payload_header parsed = {0};
            uint8_t serialized[JXSV_PAYLOAD_HEADER_SIZE] = {0};
            if (expected_status != JXSV_STATUS_OK ||
                jxsv_payload_header_parse(bytes, sizeof(bytes), &parsed) != JXSV_STATUS_OK ||
                !headers_equal(&parsed, &expected) ||
                jxsv_payload_header_serialize(&expected, serialized, sizeof(serialized)) !=
                    JXSV_STATUS_OK ||
                memcmp(serialized, bytes, sizeof(bytes)) != 0)
            {
                fprintf(stderr, "valid vector failed: %s\n", name);
                fclose(file);
                return 1;
            }
        }
        else if (strcmp(kind, "invalid_wire") == 0)
        {
            jxsv_payload_header parsed = {1, 1, 1, 3, 31, 2047, 2047};
            const jxsv_payload_header unchanged = parsed;
            if (jxsv_payload_header_parse(bytes, sizeof(bytes), &parsed) != expected_status ||
                !headers_equal(&parsed, &unchanged))
            {
                fprintf(stderr, "invalid wire vector failed: %s\n", name);
                fclose(file);
                return 1;
            }
        }
        else if (strcmp(kind, "invalid_fields") == 0)
        {
            uint8_t output[JXSV_PAYLOAD_HEADER_SIZE] = {1, 2, 3, 4};
            const uint8_t unchanged[JXSV_PAYLOAD_HEADER_SIZE] = {1, 2, 3, 4};
            if (jxsv_payload_header_serialize(&expected, output, sizeof(output)) !=
                    expected_status ||
                memcmp(output, unchanged, sizeof(output)) != 0)
            {
                fprintf(stderr, "invalid field vector failed: %s\n", name);
                fclose(file);
                return 1;
            }
        }
        else
        {
            fprintf(stderr, "unknown vector kind: %s\n", kind);
            fclose(file);
            return 1;
        }
    }
    if (ferror(file) != 0 || vector_count == 0u)
    {
        fclose(file);
        return 1;
    }
    return fclose(file) != 0;
}

static int test_buffer_errors(void)
{
    static const uint8_t input[JXSV_PAYLOAD_HEADER_SIZE] = {0x80, 0x00, 0x00, 0x00};
    const jxsv_payload_header header = {1, 0, 0, 0, 0, 0, 0};
    jxsv_payload_header parsed = {1, 1, 1, 3, 31, 2047, 2047};
    const jxsv_payload_header parsed_unchanged = parsed;
    uint8_t output[JXSV_PAYLOAD_HEADER_SIZE] = {1, 2, 3, 4};
    const uint8_t output_unchanged[JXSV_PAYLOAD_HEADER_SIZE] = {1, 2, 3, 4};
    size_t size;

    if (jxsv_payload_header_parse(NULL, sizeof(input), &parsed) != JXSV_STATUS_INVALID_ARGUMENT ||
        jxsv_payload_header_parse(input, sizeof(input), NULL) != JXSV_STATUS_INVALID_ARGUMENT ||
        jxsv_payload_header_serialize(NULL, output, sizeof(output)) !=
            JXSV_STATUS_INVALID_ARGUMENT ||
        jxsv_payload_header_serialize(&header, NULL, sizeof(output)) !=
            JXSV_STATUS_INVALID_ARGUMENT ||
        !headers_equal(&parsed, &parsed_unchanged) ||
        memcmp(output, output_unchanged, sizeof(output)) != 0)
    {
        return 1;
    }
    for (size = 0; size < JXSV_PAYLOAD_HEADER_SIZE; ++size)
    {
        if (jxsv_payload_header_parse(input, size, &parsed) != JXSV_STATUS_TRUNCATED_INPUT ||
            jxsv_payload_header_serialize(&header, output, size) != JXSV_STATUS_BUFFER_TOO_SMALL ||
            !headers_equal(&parsed, &parsed_unchanged) ||
            memcmp(output, output_unchanged, sizeof(output)) != 0)
        {
            return 1;
        }
    }
    return 0;
}

int main(void) { return test_vectors() || test_buffer_errors(); }
