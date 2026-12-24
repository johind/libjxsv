// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

#define _POSIX_C_SOURCE 200809L
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif

#include <jxsv/jxsv.h>
#include <rtp/rtp.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum
{
    DEFAULT_PAYLOAD_TYPE = 96u,
    DEFAULT_CLOCK_RATE = 90000u,
    DEFAULT_PATH_PAYLOAD_SIZE = 1436u,
    DEFAULT_SEQUENCE_NUMBER = 0u,
    DEFAULT_TIMESTAMP = 0u,
    DEFAULT_PORT = 5004u,
    DEFAULT_TTL = 1u,
    PACING_INTERVAL_NS = 250000u,
    SOC = 0xff10u,
    EOC = 0xff11u,
    PIH = 0xff12u,
    CDT = 0xff13u,
    SLH = 0xff20u,
    CAP = 0xff50u,
    MAXIMUM_SLICES = 2048u
};

typedef struct loaded_frame
{
    uint8_t *segment;
    size_t size;
    int owned;
} loaded_frame;

typedef struct sender_options
{
    const char *input_path;
    const char *host;
    const char *port;
    const char *sdp_path;
    uint32_t payload_type;
    uint32_t ssrc;
    uint32_t clock_rate;
    uint32_t frame_rate_numerator;
    uint32_t frame_rate_denominator;
    uint32_t bitrate_mbps;
    uint32_t timestamp;
    uint16_t sequence_number;
    uint8_t packetization_mode;
    uint8_t transmission_mode;
    uint8_t initial_frame_counter;
    uint8_t ttl;
    int ssrc_configured;
    int frame_rate_configured;
    int bitrate_configured;
    int dry_run;
    int unpaced;
    size_t path_payload_size;
    size_t frame_limit;
} sender_options;

static uint16_t read_be16(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8u) | bytes[1]);
}

static uint32_t read_be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24u) | ((uint32_t)bytes[1] << 16u) | ((uint32_t)bytes[2] << 8u) |
           bytes[3];
}

static void print_usage(const char *program)
{
    fprintf(stderr,
            "usage: %s INPUT [HOST PORT] [options]\n"
            "INPUT is a JPEG XS picture segment or a bare concatenated .jxs file.\n"
            "HOST and PORT default to 127.0.0.1 and 5004. SDP is written to stdout.\n"
            "options:\n"
            "  --sdp PATH             also write the session description to PATH\n"
            "  --dry                  load the input and print the send plan without UDP\n"
            "  --unpaced             send each frame as one burst for stress testing\n"
            "  --payload-type N       RTP payload type, 0-127 except 72-76 (default: 96)\n"
            "  --ssrc N               RTP SSRC (default: random per process)\n"
            "  --frame-rate N[/D]     media clock rate, overrides the picture segment\n"
            "  --clock-rate N         RTP clock rate (default: 90000)\n"
            "  --bitrate-mbps N       VS-box bitrate when wrapping a bare codestream\n"
            "  --path-payload-size N  JPEG XS RTP payload bytes (default: 1436)\n"
            "  --packetmode N         RFC 9134 K (default: 0, codestream)\n"
            "  --transmode N          RFC 9134 T (default: 1, sequential)\n"
            "  --sequence N           initial RTP sequence number (default: 0)\n"
            "  --timestamp N          initial RTP timestamp (default: 0)\n"
            "  --initial-frame-counter N  first RFC 9134 F value (default: 0)\n"
            "  --frames N             frames to send, or 0 for forever (default: 0)\n"
            "  --ttl N                multicast TTL / hop limit (default: 1)\n",
            program);
}

static int parse_unsigned(const char *text, unsigned long long maximum, unsigned long long *value)
{
    char *end;
    unsigned long long parsed;

    if (text == NULL || text[0] == '\0' || text[0] == '-')
        return 0;
    errno = 0;
    parsed = strtoull(text, &end, 0);
    if (errno != 0 || *end != '\0' || parsed > maximum)
        return 0;
    *value = parsed;
    return 1;
}

static int parse_rate(const char *text, uint32_t *numerator, uint32_t *denominator)
{
    unsigned long long value;
    const char *slash = strchr(text, '/');
    char copy[64];
    size_t length;

    if (slash == NULL)
    {
        if (!parse_unsigned(text, UINT32_MAX, &value) || value == 0u)
            return 0;
        *numerator = (uint32_t)value;
        *denominator = 1u;
        return 1;
    }
    length = (size_t)(slash - text);
    if (length == 0u || length >= sizeof(copy))
        return 0;
    memcpy(copy, text, length);
    copy[length] = '\0';
    if (!parse_unsigned(copy, UINT32_MAX, &value) || value == 0u)
        return 0;
    *numerator = (uint32_t)value;
    if (!parse_unsigned(slash + 1, UINT32_MAX, &value) || value == 0u)
        return 0;
    *denominator = (uint32_t)value;
    return 1;
}

static int generate_ssrc(uint32_t *ssrc)
{
    FILE *random = fopen("/dev/urandom", "rb");
    uint32_t value;

    if (random == NULL || fread(&value, sizeof(value), 1u, random) != 1u)
    {
        if (random != NULL)
            fclose(random);
        return 0;
    }
    fclose(random);
    *ssrc = value == 0u ? 1u : value;
    return 1;
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    long end;
    uint8_t *data;
    size_t length;

    if (file == NULL || fseek(file, 0L, SEEK_END) != 0)
    {
        if (file != NULL)
            fclose(file);
        return NULL;
    }
    end = ftell(file);
    if (end < 0L || (uintmax_t)end > (uintmax_t)SIZE_MAX || fseek(file, 0L, SEEK_SET) != 0)
    {
        fclose(file);
        return NULL;
    }
    length = (size_t)end;
    data = malloc(length);
    if (data == NULL)
    {
        fclose(file);
        return NULL;
    }
    if (fread(data, 1u, length, file) != length)
    {
        free(data);
        fclose(file);
        return NULL;
    }
    if (fclose(file) != 0)
    {
        free(data);
        return NULL;
    }
    *size = length;
    return data;
}

static int looks_like_segment(const uint8_t *data, size_t size)
{
    return size >= 8u && memcmp(data + 4u, "jpvs", 4u) == 0;
}

static int looks_like_codestream(const uint8_t *data, size_t size)
{
    return size >= 2u && read_be16(data) == SOC;
}

static int read_codestream_geometry(const uint8_t *codestream, size_t size, uint32_t *lcod,
                                    uint16_t *width, uint16_t *height, uint16_t *ppih,
                                    uint16_t *plev, uint8_t *depth)
{
    size_t offset = 2u;
    uint16_t marker;
    uint16_t length;

    if (size < 6u || read_be16(codestream) != SOC)
        return 0;
    marker = read_be16(codestream + offset);
    if (marker != CAP || offset + 4u > size)
        return 0;
    length = read_be16(codestream + offset + 2u);
    offset += 2u + (size_t)length;
    if (offset + 28u > size || read_be16(codestream + offset) != PIH ||
        read_be16(codestream + offset + 2u) != 26u)
        return 0;
    *lcod = read_be32(codestream + offset + 4u);
    *ppih = read_be16(codestream + offset + 8u);
    *plev = read_be16(codestream + offset + 10u);
    *width = read_be16(codestream + offset + 12u);
    *height = read_be16(codestream + offset + 14u);
    *depth = 10u;
    offset += 2u + 26u;
    while (offset + 4u <= size)
    {
        marker = read_be16(codestream + offset);
        length = read_be16(codestream + offset + 2u);
        if (marker == SLH || length < 2u || offset + 2u + (size_t)length > size)
            break;
        if (marker == CDT && length >= 4u)
        {
            *depth = codestream[offset + 4u];
            break;
        }
        offset += 2u + (size_t)length;
    }
    return *width != 0u && *height != 0u && *depth >= 8u && *depth <= 16u;
}

static jxsv_media_sampling sampling_from_structure(uint8_t structure)
{
    switch (structure)
    {
    case 1u:
    case 5u:
        return JXSV_MEDIA_SAMPLING_YCBCR_444;
    case 7u:
        return JXSV_MEDIA_SAMPLING_YCBCR_420;
    default:
        return JXSV_MEDIA_SAMPLING_YCBCR_422;
    }
}

static jxsv_media_colorimetry
colorimetry_from_metadata(const jxsv_picture_segment_metadata *metadata)
{
    if (metadata->colour_primaries == 1u && metadata->matrix_coefficients == 1u)
        return JXSV_MEDIA_COLOR_BT709;
    if (metadata->colour_primaries == 9u)
        return JXSV_MEDIA_COLOR_BT2020;
    return JXSV_MEDIA_COLOR_UNSPECIFIED;
}

static jxsv_media_tcs tcs_from_metadata(const jxsv_picture_segment_metadata *metadata)
{
    if (metadata->transfer_characteristics == 16u)
        return JXSV_MEDIA_TCS_PQ;
    if (metadata->transfer_characteristics == 18u)
        return JXSV_MEDIA_TCS_HLG;
    return JXSV_MEDIA_TCS_SDR;
}

static uint32_t estimated_bitrate_mbps(size_t bytes, uint32_t numerator, uint32_t denominator)
{
    const uint64_t bits_per_second =
        ((uint64_t)bytes * 8u * (uint64_t)numerator) / (uint64_t)denominator;
    uint32_t mbps = (uint32_t)(bits_per_second / 1000000u);
    return mbps == 0u ? 1u : mbps;
}

static int wrap_codestream(const uint8_t *codestream, size_t codestream_size,
                           const sender_options *options, const jxsv_picture_segment_metadata *hint,
                           loaded_frame *frame)
{
    jxsv_picture_segment_metadata metadata;
    uint32_t lcod = 0u;
    uint16_t width = 0u;
    uint16_t height = 0u;
    uint16_t ppih = 0u;
    uint16_t plev = 0u;
    uint8_t depth = 10u;
    size_t required = 0u;
    uint8_t *segment;
    size_t written = 0u;
    jxsv_status status;

    if (!read_codestream_geometry(codestream, codestream_size, &lcod, &width, &height, &ppih, &plev,
                                  &depth))
    {
        fprintf(stderr, "cannot read JPEG XS picture header\n");
        return 0;
    }
    (void)width;
    (void)height;
    if (lcod != 0u && lcod != (uint32_t)codestream_size)
    {
        fprintf(stderr, "codestream LCOD %u does not match %zu bytes\n", lcod, codestream_size);
        return 0;
    }
    metadata = hint != NULL ? *hint
                            : (jxsv_picture_segment_metadata){
                                  250u, 50u, 1u, 0u, depth, 0u, 0u,  0u, 0u,  1u, ppih,
                                  plev, 1u,  1u, 1u, 0u,    0u, {0}, 0u, {0}, 0u, {0},
                              };
    metadata.sample_bit_depth = depth;
    metadata.ppih = ppih;
    metadata.plev = plev;
    metadata.timecode_hours = 0u;
    metadata.timecode_minutes = 0u;
    metadata.timecode_seconds = 0u;
    metadata.timecode_frames = metadata.timecode_frames == 0u ? 1u : metadata.timecode_frames;
    metadata.frame_rate_numerator = options->frame_rate_numerator;
    metadata.frame_rate_denominator = options->frame_rate_denominator;
    metadata.maximum_bitrate_mbps =
        options->bitrate_configured
            ? options->bitrate_mbps
            : estimated_bitrate_mbps(codestream_size, options->frame_rate_numerator,
                                     options->frame_rate_denominator);
    if (jxsv_picture_segment_size(&metadata, codestream_size, &required) != JXSV_STATUS_OK)
        return 0;
    segment = malloc(required);
    if (segment == NULL)
        return 0;
    status = jxsv_picture_segment_build(&metadata, codestream, codestream_size, segment, required,
                                        &written);
    if (status != JXSV_STATUS_OK)
    {
        fprintf(stderr, "cannot wrap the codestream as an RFC 9134 picture segment (%d)\n",
                (int)status);
        free(segment);
        return 0;
    }
    frame->segment = segment;
    frame->size = written;
    frame->owned = 1;
    return 1;
}

static int append_frame(loaded_frame **frames, size_t *count, size_t *capacity, loaded_frame frame)
{
    if (*count == *capacity)
    {
        const size_t next = *capacity == 0u ? 4u : *capacity * 2u;
        loaded_frame *resized = realloc(*frames, next * sizeof(*resized));
        if (resized == NULL)
            return 0;
        *frames = resized;
        *capacity = next;
    }
    (*frames)[*count] = frame;
    *count += 1u;
    return 1;
}

static int load_input(uint8_t *data, size_t size, const sender_options *options,
                      loaded_frame **frames, size_t *count)
{
    size_t offset = 0u;
    size_t capacity = 0u;
    jxsv_picture_segment_metadata first_metadata;
    int have_metadata = 0;

    *frames = NULL;
    *count = 0u;
    while (offset < size)
    {
        loaded_frame frame = {0};
        const uint8_t *cursor = data + offset;
        const size_t remaining = size - offset;

        if (looks_like_segment(cursor, remaining))
        {
            jxsv_picture_segment_metadata metadata;
            jxsv_codestream_view view;
            uint32_t lcod = 0u;
            uint16_t width = 0u;
            uint16_t height = 0u;
            uint16_t ppih = 0u;
            uint16_t plev = 0u;
            uint8_t depth = 0u;
            size_t prefix_size = 0u;
            size_t segment_size;

            if (jxsv_picture_segment_prefix_size(cursor, remaining, &prefix_size) !=
                    JXSV_STATUS_OK ||
                remaining <= prefix_size ||
                !read_codestream_geometry(cursor + prefix_size, remaining - prefix_size, &lcod,
                                          &width, &height, &ppih, &plev, &depth))
            {
                fprintf(stderr, "truncated picture segment at offset %zu\n", offset);
                return 0;
            }
            (void)width;
            (void)height;
            (void)ppih;
            (void)plev;
            (void)depth;
            segment_size = prefix_size + (lcod != 0u ? (size_t)lcod : remaining - prefix_size);
            if (segment_size > remaining ||
                jxsv_picture_segment_parse(cursor, segment_size, &metadata, &view) !=
                    JXSV_STATUS_OK)
            {
                fprintf(stderr, "invalid picture segment at offset %zu\n", offset);
                return 0;
            }
            if (!have_metadata)
            {
                first_metadata = metadata;
                have_metadata = 1;
            }
            frame.segment = (uint8_t *)(uintptr_t)cursor;
            frame.size = segment_size;
            frame.owned = 0;
            offset += segment_size;
        }
        else if (looks_like_codestream(cursor, remaining))
        {
            uint32_t lcod = 0u;
            uint16_t width = 0u;
            uint16_t height = 0u;
            uint16_t ppih = 0u;
            uint16_t plev = 0u;
            uint8_t depth = 0u;
            size_t codestream_size;

            if (!read_codestream_geometry(cursor, remaining, &lcod, &width, &height, &ppih, &plev,
                                          &depth))
            {
                fprintf(stderr, "truncated JPEG XS codestream at offset %zu\n", offset);
                return 0;
            }
            (void)width;
            (void)height;
            (void)ppih;
            (void)plev;
            (void)depth;
            if (lcod != 0u)
                codestream_size = (size_t)lcod;
            else
            {
                size_t index;
                codestream_size = 0u;
                for (index = 2u; index + 1u < remaining; ++index)
                {
                    if (read_be16(cursor + index) == EOC)
                    {
                        codestream_size = index + 2u;
                        break;
                    }
                }
            }
            if (codestream_size < 4u || codestream_size > remaining ||
                read_be16(cursor + codestream_size - 2u) != EOC)
            {
                fprintf(stderr, "cannot bound JPEG XS codestream at offset %zu\n", offset);
                return 0;
            }
            if (!wrap_codestream(cursor, codestream_size, options,
                                 have_metadata ? &first_metadata : NULL, &frame))
                return 0;
            if (!have_metadata)
            {
                jxsv_codestream_view view;
                if (jxsv_picture_segment_parse(frame.segment, frame.size, &first_metadata, &view) !=
                    JXSV_STATUS_OK)
                    return 0;
                have_metadata = 1;
            }
            offset += codestream_size;
        }
        else
        {
            fprintf(stderr, "input is not a JPEG XS picture segment or codestream\n");
            return 0;
        }
        if (!append_frame(frames, count, &capacity, frame))
            return 0;
    }
    return *count != 0u;
}

static int timespec_before(const struct timespec *left, const struct timespec *right)
{
    return left->tv_sec < right->tv_sec ||
           (left->tv_sec == right->tv_sec && left->tv_nsec < right->tv_nsec);
}

static void timespec_add_nanoseconds(struct timespec *time, uint64_t nanoseconds)
{
    time->tv_sec += (time_t)(nanoseconds / UINT64_C(1000000000));
    time->tv_nsec += (long)(nanoseconds % UINT64_C(1000000000));
    if (time->tv_nsec >= 1000000000L)
    {
        ++time->tv_sec;
        time->tv_nsec -= 1000000000L;
    }
}

static int sleep_until(const struct timespec *deadline)
{
    struct timespec now;
    struct timespec remaining;

    for (;;)
    {
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            return -1;
        if (!timespec_before(&now, deadline))
            return 0;
        remaining.tv_sec = deadline->tv_sec - now.tv_sec;
        remaining.tv_nsec = deadline->tv_nsec - now.tv_nsec;
        if (remaining.tv_nsec < 0L)
        {
            --remaining.tv_sec;
            remaining.tv_nsec += 1000000000L;
        }
        if (nanosleep(&remaining, &remaining) == 0)
            return 0;
        if (errno != EINTR)
            return -1;
    }
}

static size_t pacing_burst_packets(size_t packets, uint64_t period_ns)
{
    const uint64_t scaled = (uint64_t)packets * PACING_INTERVAL_NS;
    const uint64_t burst = scaled / period_ns + (scaled % period_ns != 0u ? 1u : 0u);
    return burst == 0u ? 1u : (size_t)burst;
}

static int open_destination(const char *host, const char *port, uint8_t ttl,
                            struct addrinfo **address)
{
    struct addrinfo hints = {0};
    int socket_fd;
    int status;

    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    status = getaddrinfo(host, port, &hints, address);
    if (status != 0)
    {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(status));
        return -1;
    }
    socket_fd = socket((*address)->ai_family, (*address)->ai_socktype, (*address)->ai_protocol);
    if (socket_fd < 0)
    {
        perror("socket");
        freeaddrinfo(*address);
        *address = NULL;
        return -1;
    }
    if ((*address)->ai_family == AF_INET)
    {
        const struct sockaddr_in *ipv4 = (const struct sockaddr_in *)(*address)->ai_addr;
        const uint32_t addr = ntohl(ipv4->sin_addr.s_addr);
        if ((addr & 0xf0000000u) == 0xe0000000u)
        {
            const int hop = ttl;
            (void)setsockopt(socket_fd, IPPROTO_IP, IP_MULTICAST_TTL, &hop, sizeof(hop));
        }
    }
#if defined(IPPROTO_IPV6) && defined(IPV6_MULTICAST_HOPS)
    else if ((*address)->ai_family == AF_INET6)
    {
        const int hop = ttl;
        (void)setsockopt(socket_fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hop, sizeof(hop));
    }
#endif
    return socket_fd;
}

static int write_sdp(FILE *output, const sender_options *options,
                     const jxsv_media_parameters *parameters)
{
    char fmtp[768];
    size_t written = 0u;

    if (jxsv_media_parameters_serialize(parameters, fmtp, sizeof(fmtp), &written) != JXSV_STATUS_OK)
    {
        fprintf(stderr, "cannot serialize SDP fmtp parameters\n");
        return 0;
    }
    fmtp[written] = '\0';
    if (fprintf(output,
                "v=0\n"
                "o=- 0 0 IN IP4 %s\n"
                "s=JPEG XS\n"
                "c=IN IP4 %s\n"
                "t=0 0\n"
                "m=video %s RTP/AVP %u\n"
                "a=rtpmap:%u jxsv/90000\n"
                "a=fmtp:%u %s\n",
                options->host, options->host, options->port, options->payload_type,
                options->payload_type, options->payload_type, fmtp) < 0)
        return 0;
    return 1;
}

static int emit_sdp(const sender_options *options, const jxsv_media_parameters *parameters)
{
    if (!write_sdp(stdout, options, parameters))
        return 0;
    if (fflush(stdout) != 0)
        return 0;
    if (options->sdp_path != NULL)
    {
        FILE *file = fopen(options->sdp_path, "w");
        if (file == NULL)
        {
            perror(options->sdp_path);
            return 0;
        }
        if (!write_sdp(file, options, parameters) || fclose(file) != 0)
        {
            fprintf(stderr, "cannot write %s\n", options->sdp_path);
            return 0;
        }
    }
    return 1;
}

static int parse_options(int argc, char **argv, sender_options *options)
{
    const char *positionals[3];
    size_t positional_count = 0u;
    int index;

    *options = (sender_options){
        NULL,
        "127.0.0.1",
        "5004",
        NULL,
        DEFAULT_PAYLOAD_TYPE,
        0u,
        DEFAULT_CLOCK_RATE,
        50u,
        1u,
        0u,
        DEFAULT_TIMESTAMP,
        DEFAULT_SEQUENCE_NUMBER,
        JXSV_PACKETIZATION_CODESTREAM,
        JXSV_TRANSMISSION_SEQUENTIAL,
        0u,
        DEFAULT_TTL,
        0,
        0,
        0,
        0,
        0,
        DEFAULT_PATH_PAYLOAD_SIZE,
        0u,
    };
    for (index = 1; index < argc; ++index)
    {
        unsigned long long value;

        if (strcmp(argv[index], "--help") == 0)
        {
            print_usage(argv[0]);
            exit(EXIT_SUCCESS);
        }
        if (argv[index][0] != '-')
        {
            if (positional_count >= 3u)
            {
                print_usage(argv[0]);
                return 0;
            }
            positionals[positional_count++] = argv[index];
            continue;
        }
        if (strcmp(argv[index], "--dry") == 0)
        {
            options->dry_run = 1;
            continue;
        }
        if (strcmp(argv[index], "--unpaced") == 0)
        {
            options->unpaced = 1;
            continue;
        }
        if (index + 1 >= argc)
        {
            print_usage(argv[0]);
            return 0;
        }
        if (strcmp(argv[index], "--sdp") == 0)
        {
            options->sdp_path = argv[++index];
            continue;
        }
        if (strcmp(argv[index], "--frame-rate") == 0)
        {
            ++index;
            if (!parse_rate(argv[index], &options->frame_rate_numerator,
                            &options->frame_rate_denominator))
            {
                print_usage(argv[0]);
                return 0;
            }
            options->frame_rate_configured = 1;
            continue;
        }
        if (!parse_unsigned(argv[index + 1], (unsigned long long)UINT32_MAX, &value))
        {
            print_usage(argv[0]);
            return 0;
        }
        if (strcmp(argv[index], "--payload-type") == 0)
        {
            /* librtp refuses to send 72-76, which look like RTCP on the wire. */
            if (value > RTP_MAX_PAYLOAD_TYPE || (value >= RTP_FIRST_RESERVED_PAYLOAD_TYPE &&
                                                 value <= RTP_LAST_RESERVED_PAYLOAD_TYPE))
            {
                print_usage(argv[0]);
                return 0;
            }
            options->payload_type = (uint32_t)value;
        }
        else if (strcmp(argv[index], "--ssrc") == 0)
        {
            options->ssrc = (uint32_t)value;
            options->ssrc_configured = 1;
        }
        else if (strcmp(argv[index], "--clock-rate") == 0)
            options->clock_rate = (uint32_t)value;
        else if (strcmp(argv[index], "--bitrate-mbps") == 0)
        {
            options->bitrate_mbps = (uint32_t)value;
            options->bitrate_configured = 1;
        }
        else if (strcmp(argv[index], "--path-payload-size") == 0)
            options->path_payload_size = (size_t)value;
        else if (strcmp(argv[index], "--packetmode") == 0)
        {
            if (value > 1u)
            {
                print_usage(argv[0]);
                return 0;
            }
            options->packetization_mode = (uint8_t)value;
        }
        else if (strcmp(argv[index], "--transmode") == 0)
        {
            if (value > 1u)
            {
                print_usage(argv[0]);
                return 0;
            }
            options->transmission_mode = (uint8_t)value;
        }
        else if (strcmp(argv[index], "--sequence") == 0)
        {
            if (value > UINT16_MAX)
            {
                print_usage(argv[0]);
                return 0;
            }
            options->sequence_number = (uint16_t)value;
        }
        else if (strcmp(argv[index], "--timestamp") == 0)
            options->timestamp = (uint32_t)value;
        else if (strcmp(argv[index], "--initial-frame-counter") == 0)
        {
            if (value > 31u)
            {
                print_usage(argv[0]);
                return 0;
            }
            options->initial_frame_counter = (uint8_t)value;
        }
        else if (strcmp(argv[index], "--frames") == 0)
            options->frame_limit = (size_t)value;
        else if (strcmp(argv[index], "--ttl") == 0)
        {
            if (value > 255u)
            {
                print_usage(argv[0]);
                return 0;
            }
            options->ttl = (uint8_t)value;
        }
        else
        {
            print_usage(argv[0]);
            return 0;
        }
        ++index;
    }
    if (positional_count == 0u)
    {
        print_usage(argv[0]);
        return 0;
    }
    options->input_path = positionals[0];
    if (positional_count >= 2u)
        options->host = positionals[1];
    if (positional_count == 3u)
        options->port = positionals[2];
    if (positional_count == 2u)
    {
        print_usage(argv[0]);
        return 0;
    }
    if (options->clock_rate == 0u || options->path_payload_size <= JXSV_PAYLOAD_HEADER_SIZE ||
        options->path_payload_size > SIZE_MAX - RTP_FIXED_HEADER_SIZE)
    {
        print_usage(argv[0]);
        return 0;
    }
    return 1;
}

static void fill_media_parameters(jxsv_media_parameters *parameters, const sender_options *options,
                                  const jxsv_picture_segment_metadata *metadata, uint16_t width,
                                  uint16_t height)
{
    *parameters = (jxsv_media_parameters){0};
    /* rate belongs in a=rtpmap (RFC 9134 section 8.1), not in the a=fmtp parameters. */
    parameters->present = JXSV_MEDIA_PACKETMODE | JXSV_MEDIA_TRANSMODE | JXSV_MEDIA_PROFILE |
                          JXSV_MEDIA_LEVEL | JXSV_MEDIA_SUBLEVEL | JXSV_MEDIA_DEPTH |
                          JXSV_MEDIA_WIDTH | JXSV_MEDIA_HEIGHT | JXSV_MEDIA_EXACTFRAMERATE |
                          JXSV_MEDIA_SAMPLING | JXSV_MEDIA_COLORIMETRY | JXSV_MEDIA_TCS |
                          JXSV_MEDIA_RANGE;
    parameters->packetmode = options->packetization_mode;
    parameters->transmode = options->transmission_mode;
    parameters->profile = metadata->ppih;
    parameters->level = (uint8_t)(metadata->plev >> 8u);
    parameters->sublevel = (uint8_t)metadata->plev;
    parameters->depth = metadata->sample_bit_depth;
    parameters->width = width;
    parameters->height = height;
    parameters->frame_rate_numerator = options->frame_rate_numerator;
    parameters->frame_rate_denominator = options->frame_rate_denominator;
    parameters->sampling = sampling_from_structure(metadata->sampling_structure);
    parameters->colorimetry = colorimetry_from_metadata(metadata);
    parameters->tcs = tcs_from_metadata(metadata);
    parameters->range =
        metadata->full_range != 0u ? JXSV_MEDIA_RANGE_FULL : JXSV_MEDIA_RANGE_NARROW;
    if (metadata->interlace_mode != 0u)
        parameters->present |= JXSV_MEDIA_INTERLACE;
}

static void print_plan(const sender_options *options, const jxsv_picture_segment_metadata *metadata,
                       size_t frame_count, size_t maximum_picture_size, size_t packets_per_frame,
                       uint16_t width, uint16_t height)
{
    fprintf(stderr, "dry run: would send to %s:%s\n", options->host, options->port);
    fprintf(stderr, "  input: %s\n", options->input_path);
    fprintf(stderr, "  pictures: %zu", frame_count);
    if (options->frame_limit == 0u)
        fprintf(stderr, ", looping\n");
    else
        fprintf(stderr, ", %zu frame%s\n", options->frame_limit,
                options->frame_limit == 1u ? "" : "s");
    fprintf(stderr, "  format: %ux%u, %u-bit, %u/%u fps\n", width, height,
            metadata->sample_bit_depth, options->frame_rate_numerator,
            options->frame_rate_denominator);
    fprintf(stderr,
            "  RFC 9134: T=%u K=%u, payload %zu bytes, %zu packets/frame, %zu byte segment\n",
            options->transmission_mode, options->packetization_mode, options->path_payload_size,
            packets_per_frame, maximum_picture_size);
    fprintf(stderr, "  RTP: PT=%u, clock 90000 Hz\n", options->payload_type);
    fprintf(stderr, "  pacing: %s\n",
            options->unpaced ? "unpaced frame bursts" : "bounded bursts every 250 microseconds");
}

int main(int argc, char **argv)
{
    sender_options options;
    uint8_t *file_data = NULL;
    loaded_frame *frames = NULL;
    jxsv_slice *slices = NULL;
    uint8_t *serialized = NULL;
    size_t file_size = 0u;
    size_t frame_count = 0u;
    size_t frame_index;
    size_t maximum_picture_size = 0u;
    size_t maximum_packets = 0u;
    size_t sent_frames = 0u;
    uint32_t lcod = 0u;
    uint16_t width = 0u;
    uint16_t height = 0u;
    uint16_t ppih = 0u;
    uint16_t plev = 0u;
    uint8_t depth = 0u;
    uint64_t timestamp_remainder = 0u;
    uint64_t deadline_remainder = 0u;
    uint64_t timestamp_step;
    uint64_t period_ns;
    struct timespec deadline;
    struct addrinfo *address = NULL;
    jxsv_picture_segment_metadata metadata;
    jxsv_codestream_view view;
    jxsv_media_parameters parameters;
    jxsv_stream_config config;
    jxsv_packetizer packetizer;
    int socket_fd = -1;
    int exit_code = EXIT_FAILURE;

    if (!parse_options(argc, argv, &options))
        return EXIT_FAILURE;
    file_data = read_file(options.input_path, &file_size);
    if (file_data == NULL || file_size == 0u)
    {
        fprintf(stderr, "cannot read %s\n", options.input_path);
        goto cleanup;
    }
    if (!load_input(file_data, file_size, &options, &frames, &frame_count))
        goto cleanup;
    if (jxsv_picture_segment_parse(frames[0].segment, frames[0].size, &metadata, &view) !=
            JXSV_STATUS_OK ||
        !read_codestream_geometry(view.data, view.size, &lcod, &width, &height, &ppih, &plev,
                                  &depth))
    {
        fprintf(stderr, "cannot inspect the first picture segment\n");
        goto cleanup;
    }
    (void)lcod;
    (void)ppih;
    (void)plev;
    (void)depth;
    if (metadata.interlace_mode != 0u)
    {
        fprintf(stderr, "interlaced and segmented inputs are not supported by this sender\n");
        goto cleanup;
    }
    if (!options.frame_rate_configured && metadata.frame_rate_numerator != 0u &&
        metadata.frame_rate_denominator != 0u)
    {
        options.frame_rate_numerator = metadata.frame_rate_numerator;
        options.frame_rate_denominator = metadata.frame_rate_denominator;
    }
    for (frame_index = 0u; frame_index < frame_count; ++frame_index)
    {
        const size_t data_bytes = options.path_payload_size - JXSV_PAYLOAD_HEADER_SIZE;
        size_t packets = frames[frame_index].size / data_bytes +
                         (frames[frame_index].size % data_bytes != 0u ? 1u : 0u);
        if (frames[frame_index].size > maximum_picture_size)
            maximum_picture_size = frames[frame_index].size;
        if (packets > maximum_packets)
            maximum_packets = packets;
    }
    if (options.packetization_mode == JXSV_PACKETIZATION_SLICE)
        maximum_packets = MAXIMUM_SLICES + 1u;
    fill_media_parameters(&parameters, &options, &metadata, width, height);
    if (options.dry_run)
        print_plan(&options, &metadata, frame_count, maximum_picture_size, maximum_packets, width,
                   height);
    if (!emit_sdp(&options, &parameters))
        goto cleanup;
    if (options.dry_run)
    {
        exit_code = EXIT_SUCCESS;
        goto cleanup;
    }
    if (!options.ssrc_configured && !generate_ssrc(&options.ssrc))
    {
        fprintf(stderr, "cannot generate RTP SSRC\n");
        goto cleanup;
    }
    serialized = malloc(RTP_FIXED_HEADER_SIZE + options.path_payload_size);
    if (serialized == NULL)
    {
        fprintf(stderr, "out of memory\n");
        goto cleanup;
    }
    if (options.packetization_mode == JXSV_PACKETIZATION_SLICE)
    {
        slices = calloc(MAXIMUM_SLICES, sizeof(*slices));
        if (slices == NULL)
        {
            fprintf(stderr, "out of memory\n");
            goto cleanup;
        }
    }
    config = (jxsv_stream_config){
        options.transmission_mode,
        options.packetization_mode,
        JXSV_SCAN_PROGRESSIVE,
        options.path_payload_size,
        maximum_picture_size,
        maximum_packets,
        options.packetization_mode == JXSV_PACKETIZATION_SLICE ? MAXIMUM_SLICES : 0u,
        width,
        height,
        options.initial_frame_counter,
    };
    if (jxsv_packetizer_init(&packetizer, &config, slices,
                             options.packetization_mode == JXSV_PACKETIZATION_SLICE
                                 ? MAXIMUM_SLICES
                                 : 0u) != JXSV_STATUS_OK)
    {
        fprintf(stderr, "invalid packetizer configuration\n");
        goto cleanup;
    }
    socket_fd = open_destination(options.host, options.port, options.ttl, &address);
    if (socket_fd < 0)
        goto cleanup;
    if (clock_gettime(CLOCK_MONOTONIC, &deadline) != 0)
    {
        perror("clock_gettime");
        goto cleanup;
    }
    timestamp_step = (uint64_t)options.clock_rate * (uint64_t)options.frame_rate_denominator;
    period_ns = (UINT64_C(1000000000) * (uint64_t)options.frame_rate_denominator) /
                (uint64_t)options.frame_rate_numerator;
    fprintf(stderr, "sending %zu picture segment%s to %s:%s\n", frame_count,
            frame_count == 1u ? "" : "s", options.host, options.port);

    for (sent_frames = 0u; options.frame_limit == 0u || sent_frames < options.frame_limit;
         ++sent_frames)
    {
        const loaded_frame *frame = &frames[sent_frames % frame_count];
        jxsv_frame packetizer_frame = {0};
        size_t packet_index = 0u;
        size_t packets_this_frame = 0u;
        size_t packets_per_burst;

        packetizer_frame.picture_segment[0] = frame->segment;
        packetizer_frame.picture_segment_size[0] = frame->size;
        if (jxsv_packetizer_begin_frame(&packetizer, &packetizer_frame) != JXSV_STATUS_OK)
        {
            fprintf(stderr, "cannot start frame %zu\n", sent_frames);
            goto cleanup;
        }
        if (jxsv_packetizer_frame_packets(&packetizer, &packets_this_frame) != JXSV_STATUS_OK)
        {
            fprintf(stderr, "cannot count packets for frame %zu\n", sent_frames);
            goto cleanup;
        }
        packets_per_burst = pacing_burst_packets(packets_this_frame, period_ns);
        for (;;)
        {
            jxsv_packetizer_packet emitted = {0};
            jxsv_status status = jxsv_packetizer_next(&packetizer, &emitted);
            rtp_header header = {0};
            uint8_t *const payload = serialized + RTP_FIXED_HEADER_SIZE;
            size_t payload_size;
            size_t written;
            ssize_t sent;

            if (status == JXSV_STATUS_DONE)
                break;
            if (status != JXSV_STATUS_OK)
            {
                fprintf(stderr, "packetizer failed on frame %zu: %d\n", sent_frames, status);
                goto cleanup;
            }
            /* The payload is built where the RTP packet carries it, after the 12-byte header,
             * so rtp_packet_write moves nothing. */
            memcpy(payload, emitted.payload_header, JXSV_PAYLOAD_HEADER_SIZE);
            memcpy(payload + JXSV_PAYLOAD_HEADER_SIZE, emitted.data, emitted.data_size);
            payload_size = JXSV_PAYLOAD_HEADER_SIZE + emitted.data_size;
            header.timestamp = options.timestamp;
            header.ssrc = options.ssrc;
            header.sequence_number = options.sequence_number;
            header.payload_type = (uint8_t)options.payload_type;
            header.marker = emitted.marker;
            if (rtp_packet_write(&header, payload, payload_size, serialized,
                                 RTP_FIXED_HEADER_SIZE + options.path_payload_size,
                                 &written) != RTP_STATUS_OK ||
                written != RTP_FIXED_HEADER_SIZE + payload_size)
            {
                fprintf(stderr, "RTP serialization failed on frame %zu\n", sent_frames);
                goto cleanup;
            }
            if (!options.unpaced && packet_index % packets_per_burst == 0u)
            {
                struct timespec packet_deadline = deadline;
                const uint64_t offset =
                    (period_ns * (uint64_t)packet_index) / (uint64_t)packets_this_frame;
                timespec_add_nanoseconds(&packet_deadline, offset);
                if (sleep_until(&packet_deadline) != 0)
                {
                    perror("sleep");
                    goto cleanup;
                }
            }
            sent = sendto(socket_fd, serialized, written, 0, address->ai_addr, address->ai_addrlen);
            if (sent < 0 || (size_t)sent != written)
            {
                perror("sendto");
                goto cleanup;
            }
            options.sequence_number = (uint16_t)(options.sequence_number + 1u);
            ++packet_index;
        }
        if (options.frame_limit != 0u && sent_frames + 1u == options.frame_limit)
            break;
        options.timestamp += (uint32_t)(timestamp_step / options.frame_rate_numerator);
        timestamp_remainder += timestamp_step % options.frame_rate_numerator;
        if (timestamp_remainder >= options.frame_rate_numerator)
        {
            ++options.timestamp;
            timestamp_remainder -= options.frame_rate_numerator;
        }
        timespec_add_nanoseconds(&deadline, period_ns);
        deadline_remainder += (UINT64_C(1000000000) * (uint64_t)options.frame_rate_denominator) %
                              (uint64_t)options.frame_rate_numerator;
        if (deadline_remainder >= options.frame_rate_numerator)
        {
            timespec_add_nanoseconds(&deadline, 1u);
            deadline_remainder -= options.frame_rate_numerator;
        }
        if (sleep_until(&deadline) != 0)
        {
            perror("sleep");
            goto cleanup;
        }
    }
    exit_code = EXIT_SUCCESS;

cleanup:
    if (socket_fd >= 0)
        close(socket_fd);
    if (address != NULL)
        freeaddrinfo(address);
    if (frames != NULL)
    {
        for (frame_index = 0u; frame_index < frame_count; ++frame_index)
        {
            if (frames[frame_index].owned)
                free(frames[frame_index].segment);
        }
        free(frames);
    }
    free(slices);
    free(serialized);
    free(file_data);
    return exit_code;
}
