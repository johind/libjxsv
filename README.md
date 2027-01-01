# libjxsv

Packetizes and depacketizes JPEG XS video for RTP (RFC 9134), from C, C++, or Swift, and detects
packet loss. You bring the codec, the RTP stack, and the memory.

```text
              ┌─────────────── libjxsv ───────────────┐
 codestream ──┼─► add RFC 9134 boxes ──► packetize ───┼──► RTP payloads ──► your RTP and UDP
              │                                       │
 codestream ◄─┼── read the boxes ◄──── reassemble ◄───┼─── RTP payloads ◄── your RTP and UDP
              └───────────────────────────────────────┘
```

It never allocates and has no global state, so each stream can run on its own thread without locks.

[jpegxs-stream-example](https://github.com/johind/jpegxs-stream-example) is a complete sender and
receiver up to 2160p50, built with SVT-JPEG-XS and [librtp](https://github.com/johind/librtp).

## Installation

Building takes a C17 compiler and no other libraries. Your own code can stay on C99 or C++11.

With CMake 3.25 or newer:

```cmake
include(FetchContent)
FetchContent_Declare(libjxsv GIT_REPOSITORY https://github.com/johind/libjxsv.git GIT_TAG v0.3.0)
FetchContent_MakeAvailable(libjxsv)
target_link_libraries(your_app PRIVATE jxsv::jxsv)
```

After `cmake --install`, `find_package(jxsv 0.3 CONFIG REQUIRED)` provides the same target, and
`pkg-config jxsv` works for other build systems.

With Swift Package Manager, for Swift 6.0, macOS 13, and iOS 16 or newer:

```swift
platforms: [.macOS(.v13), .iOS(.v16)],
dependencies: [
    .package(url: "https://github.com/johind/libjxsv.git", .upToNextMinor(from: "0.3.0"))
],
targets: [
    .executableTarget(name: "YourApp", dependencies: [.product(name: "Cjxsv", package: "libjxsv")])
]
```

Then `import Cjxsv` and call the same functions as in C.

## Configuration

Sender and receiver describe the stream with the same structure:

```c
#include <jxsv/jxsv.h>

const jxsv_stream_config config = {
    .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
    .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
    .scan_mode = JXSV_SCAN_PROGRESSIVE,
    .width = 1920,
    .height = 1080,
};
```

A receiver usually takes these from the SDP, and may leave an unknown width or height at 0.

## Sending

RFC 9134 puts two boxes in front of each codestream, with details such as the frame rate:

```c
const jxsv_picture_segment_metadata metadata = {
    .maximum_bitrate_mbps = 250,
    .frame_rate_numerator = 50,
    .frame_rate_denominator = 1,
    .sample_bit_depth = 10,
    .sampling_structure = JXSV_SAMPLING_YCBCR_422,
    .colour_primaries = 1, /* BT.709 */
    .transfer_characteristics = 1,
    .matrix_coefficients = 1,
};
size_t segment_size;
jxsv_status status = jxsv_picture_segment_build(&metadata, codestream, codestream_size,
                                                segment, segment_capacity, &segment_size);
```

The profile and level come from the codestream, and a bit depth or sampling that contradicts it is
refused. The result is a picture segment. Pass one per frame to the packetizer and take its
payloads:

```c
const jxsv_packetizer_config sender = {
    .stream = config,
    .maximum_payload_size = 1436, /* 4-byte JPEG XS header included */
};
jxsv_packetizer packetizer;
status = jxsv_packetizer_init(&packetizer, &sender, NULL, 0); /* once per stream */

const jxsv_span frame = {segment, segment_size};
status = jxsv_packetizer_begin_frame(&packetizer, &frame, 1);

jxsv_packetizer_packet out;
while (jxsv_packetizer_next(&packetizer, &out) == JXSV_STATUS_OK)
{
    /* The RTP payload is the 4 bytes of out.payload_header, then out.data. */
    send_rtp(out.payload_header, out.data, out.data_size, out.marker);
}
```

`out.data` points into `segment`, so keep the segment unchanged until the frame is sent. For pacing,
`jxsv_packetizer_frame_packets` returns the frame's packet count.

## Receiving

Push payloads in sequence-number order, after any reordering:

```c
static jxsv_fragment fragments[2048];  /* the most packets of one frame */
static uint8_t bytes[2 * 1024 * 1024]; /* the largest encoded frame, boxes included */

jxsv_depacketizer depacketizer;
jxsv_status status = jxsv_depacketizer_init(&depacketizer, &config, fragments, 2048,
                                            bytes, sizeof(bytes), NULL, 0);

/* For each RTP packet: */
const jxsv_depacketizer_packet in = {payload, payload_size, sequence_number, timestamp, marker};
jxsv_depacketizer_result result;
status = jxsv_depacketizer_push(&depacketizer, &in, &result);
if (status == JXSV_STATUS_COMPLETE)
{
    decode(result.codestream.data, result.codestream.size); /* valid until the next push */
}
if (result.incident != JXSV_STATUS_OK)
{
    report_loss(result.incident); /* an earlier frame was dropped; a failed push drops one too */
}
```

Larger frames are refused, so leave room above the size the encoder aims for. Every length is
checked, so payloads can come straight from the network. After a loss, the depacketizer drops the
damaged frame and resumes at the next one by itself. [Using the API](docs/api.md#loss-and-errors)
explains each status.

## SDP

libjxsv also reads and writes the JPEG XS parameters in an SDP `a=fmtp` line:

```c
jxsv_media_parameters parameters;
jxsv_media_fault fault;
if (jxsv_media_parameters_parse(fmtp, fmtp_size, &parameters, &fault) != JXSV_STATUS_OK)
{
    report_error(fmtp + fault.offset, fault.size); /* the entry at fault */
}
```

`jxsv_media_parameters_compare` lists where they differ from your `config` and `metadata`.

## Modes

libjxsv implements every mode of RFC 9134:

| Transmission | Packetization | Tested with |
| --- | --- | --- |
| Sequential | Codestream, as above | GStreamer, progressive video, both directions |
| Sequential | Slice: each slice starts a new packet | libjxsv only |
| Out of order | Slice | libjxsv only |

All carry progressive, interlaced, and PsF video, and the depacketizer always returns whole frames
or fields. See [how to set up each mode](docs/api.md#slice-mode) and the
[limits](docs/capabilities.md), including two unsupported codestream features.

## Reference

[`jxsv.h`](include/jxsv/jxsv.h) has the full API, and [Using the API](docs/api.md) explains it.
[`examples/roundtrip.c`](examples/roundtrip.c) runs both sides in one program. The
[requirements](docs/standards/) link each RFC 9134 clause to its code and tests.

## Testing

```sh
make check
```

This runs the tests, clang-format, and clang-tidy. With librtp checked out next to this repository,
it also builds `jxsv_rtp_sender`, a short example that streams over UDP. See [AGENTS.md](AGENTS.md)
to contribute.

## Status

Version 0.3. The API may change before 1.0; the [changelog](CHANGELOG.md) lists each change.
Developed with AI assistance. Licensed under the [Apache License 2.0](LICENSE), which grants no
rights to JPEG XS patents.
