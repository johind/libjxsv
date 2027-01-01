// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

/* Sends a progressive picture segment over and over as a JPEG XS RTP stream, with librtp for the
 * RTP header and UDP for the network. Prints the SDP that a receiver needs. */

#define _POSIX_C_SOURCE 200809L

#include <jxsv/jxsv.h>
#include <rtp/rtp.h>

#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum
{
    PAYLOAD_TYPE = 96,
    CLOCK_RATE = 90000,
    /* Fits a 1500-byte MTU with IPv6, UDP, and RTP headers. */
    MAXIMUM_PAYLOAD_SIZE = 1436,
    MAXIMUM_SEGMENT_SIZE = 64 * 1024 * 1024
};

static uint8_t *read_segment(const char *path, size_t *size)
{
    FILE *const file = fopen(path, "rb");
    uint8_t *const segment = malloc(MAXIMUM_SEGMENT_SIZE);

    if (file == NULL || segment == NULL)
    {
        perror(path);
        exit(EXIT_FAILURE);
    }
    *size = fread(segment, 1u, MAXIMUM_SEGMENT_SIZE, file);
    (void)fclose(file);
    return segment;
}

/* Declares what the picture segment says about itself. */
static jxsv_status describe(const jxsv_packetizer_config *config,
                            const jxsv_picture_segment_metadata *metadata,
                            jxsv_media_parameters *parameters)
{
    const int hdr =
        metadata->transfer_characteristics == 16u || metadata->transfer_characteristics == 18u;
    uint32_t mismatches;

    *parameters = (jxsv_media_parameters){
        .present = JXSV_MEDIA_PACKETMODE | JXSV_MEDIA_TRANSMODE | JXSV_MEDIA_PROFILE |
                   JXSV_MEDIA_LEVEL | JXSV_MEDIA_SUBLEVEL | JXSV_MEDIA_DEPTH | JXSV_MEDIA_WIDTH |
                   JXSV_MEDIA_HEIGHT | JXSV_MEDIA_EXACTFRAMERATE | JXSV_MEDIA_SAMPLING |
                   JXSV_MEDIA_COLORIMETRY | JXSV_MEDIA_TCS | JXSV_MEDIA_RANGE,
        .packetmode = (uint8_t)config->stream.packetization_mode,
        .transmode = (uint8_t)config->stream.transmission_mode,
        .profile = metadata->ppih,
        .level = (uint8_t)(metadata->plev >> 8u),
        .sublevel = (uint8_t)(metadata->plev & 0xffu),
        .depth = metadata->sample_bit_depth,
        .width = config->stream.width,
        .height = config->stream.height,
        .frame_rate_numerator = metadata->frame_rate_numerator,
        .frame_rate_denominator = metadata->frame_rate_denominator,
        .colorimetry = metadata->colour_primaries == 1u ? JXSV_MEDIA_COLORIMETRY_BT709
                       : hdr                            ? JXSV_MEDIA_COLORIMETRY_BT2100
                                                        : JXSV_MEDIA_COLORIMETRY_BT2020,
        .tcs = metadata->transfer_characteristics == 16u   ? JXSV_MEDIA_TCS_PQ
               : metadata->transfer_characteristics == 18u ? JXSV_MEDIA_TCS_HLG
                                                           : JXSV_MEDIA_TCS_SDR,
        .range = metadata->full_range != 0u ? JXSV_MEDIA_RANGE_FULL : JXSV_MEDIA_RANGE_NARROW,
    };
    switch (metadata->sampling_structure)
    {
    case JXSV_SAMPLING_YCBCR_422:
        parameters->sampling = JXSV_MEDIA_SAMPLING_YCBCR_422;
        break;
    case JXSV_SAMPLING_YCBCR_444:
        parameters->sampling = JXSV_MEDIA_SAMPLING_YCBCR_444;
        break;
    case JXSV_SAMPLING_YCBCR_420:
        parameters->sampling = JXSV_MEDIA_SAMPLING_YCBCR_420;
        break;
    case JXSV_SAMPLING_RGB_444:
        parameters->sampling = JXSV_MEDIA_SAMPLING_RGB;
        break;
    default:
        return JXSV_STATUS_INVALID_COMBINATION;
    }
    /* Finds the formats that the choices above describe wrongly. */
    return jxsv_media_parameters_compare(parameters, &config->stream, metadata, &mismatches);
}

static int print_sdp(const jxsv_media_parameters *parameters, const char *host, const char *port)
{
    char fmtp[512];
    size_t size;

    if (jxsv_media_parameters_serialize(parameters, fmtp, sizeof(fmtp), &size) != JXSV_STATUS_OK)
    {
        return 0;
    }
    printf("v=0\r\n"
           "o=- 0 0 IN IP4 127.0.0.1\r\n"
           "s=JPEG XS\r\n"
           "c=IN IP4 %s\r\n"
           "t=0 0\r\n"
           "m=video %s RTP/AVP %d\r\n"
           "a=rtpmap:%d jxsv/%d\r\n"
           "a=fmtp:%d %.*s\r\n",
           host, port, PAYLOAD_TYPE, PAYLOAD_TYPE, CLOCK_RATE, PAYLOAD_TYPE, (int)size, fmtp);
    return fflush(stdout) == 0;
}

static void sleep_until(uint64_t nanoseconds)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
    {
        const uint64_t current =
            (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;

        if (current < nanoseconds)
        {
            const struct timespec wait = {
                .tv_sec = (time_t)((nanoseconds - current) / UINT64_C(1000000000)),
                .tv_nsec = (long)((nanoseconds - current) % UINT64_C(1000000000)),
            };
            (void)nanosleep(&wait, NULL);
        }
    }
}

int main(int argc, char **argv)
{
    jxsv_packetizer_config config = {
        .stream = {.transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
                   .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
                   .scan_mode = JXSV_SCAN_PROGRESSIVE},
        .maximum_payload_size = MAXIMUM_PAYLOAD_SIZE,
    };
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM};
    struct addrinfo *address = NULL;
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_header header;
    jxsv_media_parameters parameters;
    jxsv_packetizer packetizer;
    jxsv_span segment;
    jxsv_span codestream;
    FILE *random;
    uint32_t start[3]; /* SSRC, timestamp, sequence number: random, as RFC 3550 5.1 asks. */
    struct timespec now;
    uint64_t start_time;
    unsigned long frame;
    unsigned long frames;
    uint16_t sequence_number;
    int udp;

    if (argc != 5)
    {
        fprintf(stderr, "usage: %s PICTURE_SEGMENT IPV4_HOST PORT FRAMES\n", argv[0]);
        return EXIT_FAILURE;
    }
    frames = strtoul(argv[4], NULL, 10);
    segment.data = read_segment(argv[1], &segment.size);
    if (jxsv_picture_segment_parse(segment.data, segment.size, &metadata, &codestream) !=
            JXSV_STATUS_OK ||
        jxsv_codestream_header_parse(codestream.data, codestream.size, &header) != JXSV_STATUS_OK ||
        metadata.interlaced != 0u || metadata.frame_rate_numerator == 0u)
    {
        fprintf(stderr, "%s is not a progressive picture segment with a frame rate\n", argv[1]);
        return EXIT_FAILURE;
    }
    config.stream.width = header.width;
    config.stream.height = header.height;
    if (describe(&config, &metadata, &parameters) != JXSV_STATUS_OK ||
        !print_sdp(&parameters, argv[2], argv[3]))
    {
        fprintf(stderr, "this example has no SDP for the format of %s\n", argv[1]);
        return EXIT_FAILURE;
    }

    if (getaddrinfo(argv[2], argv[3], &hints, &address) != 0 ||
        (udp = socket(address->ai_family, address->ai_socktype, address->ai_protocol)) < 0)
    {
        fprintf(stderr, "cannot open %s:%s\n", argv[2], argv[3]);
        return EXIT_FAILURE;
    }
    random = fopen("/dev/urandom", "rb");
    if (random == NULL || fread(start, sizeof(start), 1u, random) != 1u || fclose(random) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
        jxsv_packetizer_init(&packetizer, &config, NULL, 0u) != JXSV_STATUS_OK)
    {
        return EXIT_FAILURE;
    }
    sequence_number = (uint16_t)start[2];
    start_time = (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;

    for (frame = 0u; frame < frames; ++frame)
    {
        /* Counted from the first frame, so that no rounding error grows. */
        const uint64_t scaled = (uint64_t)frame * metadata.frame_rate_denominator;
        const uint64_t frame_time =
            start_time + scaled * UINT64_C(1000000000) / metadata.frame_rate_numerator;
        const uint64_t period =
            UINT64_C(1000000000) * metadata.frame_rate_denominator / metadata.frame_rate_numerator;
        size_t packet_count;
        size_t index;

        if (jxsv_packetizer_begin_frame(&packetizer, &segment, 1u) != JXSV_STATUS_OK ||
            jxsv_packetizer_frame_packets(&packetizer, &packet_count) != JXSV_STATUS_OK)
        {
            fprintf(stderr, "cannot packetize %s\n", argv[1]);
            return EXIT_FAILURE;
        }
        for (index = 0u; index < packet_count; ++index)
        {
            uint8_t datagram[RTP_FIXED_HEADER_SIZE + MAXIMUM_PAYLOAD_SIZE];
            uint8_t *const payload = datagram + RTP_FIXED_HEADER_SIZE;
            jxsv_packetizer_packet packet;
            rtp_header rtp = {0};
            size_t size;

            if (jxsv_packetizer_next(&packetizer, &packet) != JXSV_STATUS_OK)
            {
                return EXIT_FAILURE;
            }
            /* Built where the datagram carries it, so that rtp_packet_write moves nothing. */
            memcpy(payload, packet.payload_header, JXSV_PAYLOAD_HEADER_SIZE);
            memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, packet.data, packet.data_size);
            rtp.payload_type = PAYLOAD_TYPE;
            rtp.marker = packet.marker;
            rtp.ssrc = start[0];
            rtp.sequence_number = sequence_number++;
            rtp.timestamp =
                start[1] + (uint32_t)(scaled * CLOCK_RATE / metadata.frame_rate_numerator);
            if (rtp_packet_write(&rtp, payload, JXSV_PAYLOAD_HEADER_SIZE + packet.data_size,
                                 datagram, sizeof(datagram), &size) != RTP_STATUS_OK)
            {
                return EXIT_FAILURE;
            }
            /* The packets are spread over the frame, not sent as one burst. */
            sleep_until(frame_time + period * index / packet_count);
            if (sendto(udp, datagram, size, 0, address->ai_addr, address->ai_addrlen) < 0)
            {
                perror("sendto");
                return EXIT_FAILURE;
            }
        }
    }
    (void)close(udp);
    freeaddrinfo(address);
    free((void *)(uintptr_t)segment.data);
    return EXIT_SUCCESS;
}
