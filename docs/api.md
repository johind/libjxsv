# Using the API

Start with the [README](../README.md), which shows how to send and receive a progressive frame.
[`jxsv.h`](../include/jxsv/jxsv.h) has the full API.

## Memory

Each stream needs its own buffers:

| For | Allocate |
| --- | --- |
| `jxsv_picture_segment_build` | The size `jxsv_picture_segment_size` returns |
| `jxsv_packetizer_init` | Slice mode only: `maximum_slices` of `jxsv_slice` |
| `jxsv_depacketizer_init` | `maximum_packets` of `jxsv_fragment`, `maximum_picture_size` bytes |
| Out-of-order transmission | Another `maximum_picture_size` bytes for the depacketizer |

Use each packetizer and depacketizer from one thread at a time.

## Sending

The box metadata has a few rules:

- `ppih` and `plev` must match the codestream header.
  [`rtp_sender.c`](../examples/rtp_sender.c) shows how to read them.
- The frame rate counts frames, not fields. It is a whole number, or one divided by 1.001.
- The colour fields hold ITU-T H.273 codes.

`jxsv_packetizer_begin_frame` refuses a frame that does not fit the limits, width, height, and scan
mode in your config. It then sends nothing, so you can continue with the next frame.

To abandon a frame, call `jxsv_packetizer_next` until it returns `JXSV_STATUS_DONE`, without sending
the packets.

## RTP headers

- Number the packets in the order you send them, in every mode.
- Give all packets of a frame or field the same 90 kHz timestamp, and each frame a later one.
- When receiving, use one depacketizer per SSRC, and pass the marker as 0 or 1.

## Loss and errors

`jxsv_depacketizer_push` recovers by itself. Push each packet once, whatever it returns, because a
packet that reveals a loss can already belong to the next frame:

| Status | Meaning |
| --- | --- |
| `JXSV_STATUS_IN_PROGRESS` | The frame needs more packets |
| `JXSV_STATUS_COMPLETE` | A frame or field is ready in `result` |
| `JXSV_STATUS_DUPLICATE_PACKET` | An exact copy, ignored |
| `JXSV_STATUS_IGNORED_PACKET` | A late packet, or part of a frame whose start is missing |
| `JXSV_STATUS_PACKET_LOSS` | Packets are missing, and the frame in progress was dropped |
| `JXSV_STATUS_DISCONTINUITY` | The packet does not continue the stream |
| `JXSV_STATUS_LIMIT_EXCEEDED` | The packet or frame exceeds a limit of your config or of [libjxsv](capabilities.md#limits) |
| Any other | The packet, frame, or call is invalid |

If every packet returns `JXSV_STATUS_DISCONTINUITY`, the sender's mode differs from your config.

A complete frame can still hold invalid values, which some decoders tolerate. Check `box_status` and
`codestream_status` in the result, and `metadata_mismatches` for a width, height, or scan mode that
differs from your config. A frame rate or bit depth of 0 is unknown.

## Slice mode

Slice mode sends the boxes and codestream header first, then starts a new packet for each slice. A
receiver can then decode slices as they arrive, but the libjxsv depacketizer still returns whole
frames or fields.

Both sides set the mode and the slices per frame, and the packetizer needs storage for them:

```c
config.packetization_mode = JXSV_PACKETIZATION_SLICE;
config.maximum_slices = 68; /* 1080 lines in slices of 16 */

static jxsv_slice slices[68];
jxsv_packetizer_init(&packetizer, &config, slices, 68);
```

Slice mode also allows `JXSV_TRANSMISSION_ARBITRARY`. The packetizer still returns packets in order,
and you may shuffle those of a progressive frame or of one field. The one with the marker goes last.

## Interlaced and PsF video

Set `scan_mode`, and keep `height` at the full frame height. Encode each field as its own
half-height codestream, and build both picture segments with the same metadata and
`interlace_mode = 1`. Pass them in display order:

```c
const jxsv_frame frame = {{first_field, second_field}, {first_size, second_size}};
```

`maximum_picture_size` now limits one field, but `maximum_packets` and `maximum_slices` count both.

`out.field_index` says which field a packet belongs to. The timestamps of interlaced fields are half
a frame apart, and PsF segments share one (SMPTE ST 2110-10:2022 §7.6.1).

The depacketizer returns each field separately, with `result.frame_complete` set on the second.

## SDP

libjxsv reads and writes the parameters after `a=fmtp:<payload type>`. Set a bit in `present` for
each one you fill in:

```c
const jxsv_media_parameters parameters = {
    .present = JXSV_MEDIA_PACKETMODE | JXSV_MEDIA_WIDTH | JXSV_MEDIA_HEIGHT,
    .packetmode = 0, /* codestream mode */
    .width = 1920,
    .height = 1080,
};
char fmtp[256];
size_t fmtp_size;
if (jxsv_media_parameters_serialize(&parameters, fmtp, sizeof(fmtp), &fmtp_size) == JXSV_STATUS_OK)
{
    printf("a=rtpmap:96 jxsv/90000\r\n");
    printf("a=fmtp:96 %.*s\r\n", (int)fmtp_size, fmtp); /* not NUL-terminated */
}
```

After parsing, fill in the receiver's config:

| Config field | Parameter |
| --- | --- |
| `packetization_mode` | `packetmode` |
| `transmission_mode` | `transmode`, which is 1 if the line leaves it out |
| `width`, `height` | `width`, `height`, if `present` has their bits |
| `scan_mode` | Interlaced with `JXSV_MEDIA_INTERLACE`, PsF with `JXSV_MEDIA_SEGMENTED` too |

If the line gives no size, use any even one except 0. `result.width` and `result.height` hold the
real one.

`profile` is the same code as `ppih`, `level` the high byte of `plev`, and `sublevel` its low byte.

`jxsv_media_parameters_validate` cannot tell `KEY` from `YCbCr-4:2:2`: the boxes are the same.

## Checking a codestream

Sending and receiving check only the structure of a codestream. To check its profile, level, and
sublevel too, call `jxsv_picture_segment_check`. [Capabilities](capabilities.md#codestream-check)
lists the editions it follows.
