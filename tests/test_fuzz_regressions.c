// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

/* Replays the seeds and past findings of one fuzz target, without libFuzzer. */

#include "../fuzz/fuzz_common.h"

#include "test_check.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int run_file(const char *path, void (*run)(const uint8_t *, size_t))
{
    FILE *file = fopen(path, "rb");
    uint8_t *data;
    long length;
    size_t size;

    CHECK(file != NULL && fseek(file, 0L, SEEK_END) == 0);
    length = ftell(file);
    CHECK(length >= 0L && fseek(file, 0L, SEEK_SET) == 0);
    /* An exact allocation, so that a read past the input is one past the buffer. */
    size = (size_t)length;
    data = malloc(size != 0u ? size : 1u);
    CHECK(data != NULL && fread(data, 1u, size, file) == size && fclose(file) == 0);
    run(data, size);
    free(data);
    return 0;
}

int main(int argc, char **argv)
{
    static const struct
    {
        const char *name;
        void (*run)(const uint8_t *, size_t);
    } targets[] = {
        {"payload-header", jxsv_fuzz_payload_header_input},
        {"picture-segment", jxsv_fuzz_picture_segment_input},
        {"packetizer", jxsv_fuzz_packetizer_input},
        {"depacketizer", jxsv_fuzz_depacketizer_input},
        {"media-parameters", jxsv_fuzz_media_parameters_input},
    };
    size_t target = 0u;
    int index;

    CHECK(argc > 2);
    while (target < sizeof(targets) / sizeof(targets[0]) &&
           strcmp(argv[1], targets[target].name) != 0)
    {
        ++target;
    }
    CHECK(target < sizeof(targets) / sizeof(targets[0]));
    for (index = 2; index < argc; ++index)
    {
        CHECK(run_file(argv[index], targets[target].run) == 0);
    }
    return 0;
}
