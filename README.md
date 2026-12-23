# libjxsv

A small C17 library that carries JPEG XS video in RTP, following
[RFC 9134](https://www.rfc-editor.org/rfc/rfc9134). The sender side splits an encoded frame into RTP
payloads. The receiver side puts them back together and reports what went missing. It never
allocates memory and keeps no global state.

```text
              ┌─────────────── libjxsv ───────────────┐
 codestream ──┼─► add RFC 9134 boxes ──► packetize ───┼──► RTP payloads ──► your RTP and UDP
              │                                       │
 codestream ◄─┼── read the boxes ◄──── reassemble ◄───┼─── RTP payloads ◄── your RTP and UDP
              └───────────────────────────────────────┘
```

It works with any JPEG XS codec and any RTP stack.
[jpegxs-stream-example](https://github.com/johind/jpegxs-stream-example) is a complete sender and
receiver up to 2160p50, built with SVT-JPEG-XS and [librtp](https://github.com/johind/librtp).

## Add it to your project

You need a C17 compiler. The header also compiles as C++11.

With CMake 3.25 or newer:

```cmake
include(FetchContent)
FetchContent_Declare(libjxsv GIT_REPOSITORY https://github.com/johind/libjxsv.git GIT_TAG v0.2.0)
FetchContent_MakeAvailable(libjxsv)
target_link_libraries(your_app PRIVATE jxsv::jxsv)
```

After `cmake --install`, use `find_package(jxsv 0.2 CONFIG REQUIRED)` or `pkg-config jxsv`. With
Swift Package Manager, depend on this repository and import `Cjxsv`.

## Send a frame

Describe the stream once. Sender and receiver use the same configuration.

```c
#include <jxsv/jxsv.h>

const jxsv_stream_config config = {
    .transmission_mode = JXSV_TRANSMISSION_SEQUENTIAL,
    .packetization_mode = JXSV_PACKETIZATION_CODESTREAM,
    .scan_mode = JXSV_SCAN_PROGRESSIVE,
    .maximum_payload_size = 1436, /* fits a 1500-byte MTU, with the 4-byte JPEG XS header */
    .maximum_picture_size = 2 * 1024 * 1024,
    .maximum_packets = 2048,
    .width = 1920,
    .height = 1080,
};
```

RFC 9134 sends a *picture segment*: the codestream behind boxes that say what it cannot, such as
the frame rate and colorimetry. Build one, then pull payloads until none are left:

```c
jxsv_picture_segment_build(&metadata, codestream, codestream_size,
                           segment, segment_capacity, &segment_size);

jxsv_packetizer packetizer;
jxsv_packetizer_init(&packetizer, &config, NULL, 0);

const jxsv_frame frame = {{segment, NULL}, {segment_size, 0}};
jxsv_packetizer_begin_frame(&packetizer, &frame);

jxsv_packetizer_packet out;
while (jxsv_packetizer_next(&packetizer, &out) == JXSV_STATUS_OK)
{
    /* RTP payload: the 4 bytes of out.payload_header, then out.data. */
    send_rtp(out.payload_header, out.data, out.data_size, out.marker);
}
```

## Receive a frame

Give the depacketizer its storage, then push each payload in sequence-number order:

```c
static jxsv_fragment fragments[2048];      /* maximum_packets */
static uint8_t bytes[2 * 1024 * 1024];     /* maximum_picture_size */

jxsv_depacketizer depacketizer;
jxsv_depacketizer_init(&depacketizer, &config, fragments, 2048, bytes, sizeof(bytes), NULL, 0);

const jxsv_depacketizer_packet in = {payload, payload_size, sequence_number, timestamp, marker};
jxsv_depacketizer_result result;
if (jxsv_depacketizer_push(&depacketizer, &in, &result) == JXSV_STATUS_COMPLETE)
{
    decode(result.codestream.data, result.codestream.size); /* valid until the next push */
}
```

After a loss, the depacketizer drops the damaged frame and picks up at the next one by itself.

[`examples/roundtrip.c`](examples/roundtrip.c) runs both sides in one small program.

## Documentation

- [Using the API](docs/api.md): buffer sizes, loss handling, interlaced video, slice mode, and SDP.
- [Capabilities](docs/capabilities.md): supported modes, limits, and interoperability results.
- [`jxsv.h`](include/jxsv/jxsv.h): every function, field, and status.
- [Requirements](docs/standards/): each RFC 9134 clause with its code and tests.

## Test

```sh
make check
```

With librtp checked out next to this repository, this also builds `jxsv_rtp_sender`, which streams a
`.jxs` file over UDP. [AGENTS.md](AGENTS.md) covers contributing.

## Status

Version 0.2. The API may change before 1.0; the [changelog](CHANGELOG.md) lists each change.
Developed with AI assistance. Licensed under the [Apache License 2.0](LICENSE), which grants no
rights to JPEG XS patents.
