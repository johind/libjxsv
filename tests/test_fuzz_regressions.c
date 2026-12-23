// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#include "../fuzz/fuzz_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int run_file(const char *path, void (*run)(const uint8_t *, size_t))
{
    FILE *file = fopen(path, "rb");
    uint8_t *data;
    long length;
    size_t size;

    if (file == NULL || fseek(file, 0L, SEEK_END) != 0 || (length = ftell(file)) < 0L ||
        fseek(file, 0L, SEEK_SET) != 0)
    {
        if (file != NULL)
        {
            fclose(file);
        }
        return 1;
    }
    size = (size_t)length;
    data = malloc(size != 0u ? size : 1u);
    if (data == NULL || fread(data, 1u, size, file) != size || ferror(file) != 0 ||
        fclose(file) != 0)
    {
        free(data);
        return 1;
    }
    run(data, size);
    free(data);
    return 0;
}

static void fuzz_packetizer_modes(const uint8_t *data, size_t size)
{
    uint8_t *selected;
    uint8_t selector;

    if (size <= 20u)
    {
        jxsv_fuzz_packetizer_input(data, size);
        return;
    }
    selected = malloc(size + 1u);
    if (selected == NULL)
        abort();
    memcpy(selected + 1u, data, size);
    for (selector = 0u; selector < 9u; ++selector)
    {
        const unsigned int scan = selector / 3u;

        selected[0] = (uint8_t)(0x80u | selector);
        selected[21] = (uint8_t)((selected[21] & 0x3fu) | (scan << 6u));
        jxsv_fuzz_packetizer_input(selected, size + 1u);
    }
    free(selected);
}

int main(void)
{
    return run_file(JXSV_FUZZ_CORPUS "/payload-header/valid-slice",
                    jxsv_fuzz_payload_header_input) ||
           run_file(JXSV_FUZZ_CORPUS "/picture-segment/truncated-prefix",
                    jxsv_fuzz_picture_segment_input) ||
           run_file(JXSV_FUZZ_CORPUS "/picture-segment/valid-structural-header.bin",
                    jxsv_fuzz_picture_segment_input) ||
           run_file(JXSV_FUZZ_CORPUS "/picture-segment/invalid-pih-length.bin",
                    jxsv_fuzz_picture_segment_input) ||
           run_file(JXSV_FUZZ_CORPUS "/depacketizer/unsupported-record",
                    jxsv_fuzz_depacketizer_input) ||
           run_file(JXSV_FUZZ_CORPUS "/picture-segment/valid-structural-header.bin",
                    fuzz_packetizer_modes) ||
           run_file(JXSV_FUZZ_CORPUS "/media-parameters/valid", jxsv_fuzz_media_parameters_input);
}
