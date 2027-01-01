# Using the API

Start with the [README](../README.md), which shows how to send and receive a progressive frame.
[`jxsv.h`](../include/jxsv/jxsv.h) has the full API.

## Memory

Each stream needs its own buffers:

| For | Allocate |
| --- | --- |
| `jxsv_picture_segment_build` | The size `jxsv_picture_segment_size` returns |
| `jxsv_packetizer_init` | Slice mode only: a `jxsv_span` for each slice of a frame |
| `jxsv_depacketizer_init` | A `jxsv_fragment` for each packet, and the bytes of the picture segment |
| Out-of-order transmission | As many bytes again for the depacketizer |

The depacketizer holds one progressive frame or one field at a time, and its storage is the limit
for both. `jxsv_picture_segment_build` also works in place, with the codestream already at the end
of the output.

Use each packetizer and depacketizer from one thread at a time.

## Sending

The box metadata has a few rules:

- The bit depth and sampling structure must match the codestream.
- The frame rate counts frames, not fields. It is a whole number, or one divided by 1.001.
- The colour fields hold ITU-T H.273 codes.

`jxsv_codestream_header_parse` reads what the codestream says about itself: its size, components,
bit depth, subsampling, slice count, profile, and level.

`jxsv_packetizer_begin_frame` refuses a frame that differs from your config in width, height, or
scan mode, or that exceeds the [limits](capabilities.md#limits). It then sends nothing, so you can
continue with the next frame. `jxsv_packetizer_cancel_frame` abandons a frame that has begun.

## RTP headers

- Number the packets in the order you send them, in every mode.
- Give all packets of a frame or field the same 90 kHz timestamp, and each frame a later one.
- When receiving, use one depacketizer per SSRC, and pass the marker as 0 or 1. Call
  `jxsv_depacketizer_reset` when the sender starts a new SSRC.

## Loss and errors

`jxsv_depacketizer_push` recovers by itself. Push each packet once, whatever it returns. Two values
answer two questions.

The return value says what became of this packet:

| Status | Meaning |
| --- | --- |
| `JXSV_STATUS_IN_PROGRESS` | The frame or field needs more packets |
| `JXSV_STATUS_COMPLETE` | A frame or field is ready in `result` |
| `JXSV_STATUS_DUPLICATE_PACKET` | A copy of a packet already held |
| `JXSV_STATUS_IGNORED_PACKET` | A late or empty packet, or part of a frame that was dropped |
| `JXSV_STATUS_METADATA_MISMATCH` | The packet has another mode than your config |
| `JXSV_STATUS_LIMIT_EXCEEDED` | The frame exceeds your storage or the [limits](capabilities.md#limits) of libjxsv |
| Any other | The packet, frame, or call is invalid |

The last three drop the frame in progress, except for `JXSV_STATUS_INVALID_ARGUMENT`, which changes
nothing.

`result.incident` says what the packet revealed about the ones before it. It is set by every push
except one that returns `JXSV_STATUS_INVALID_ARGUMENT`, also by one that completes a frame:

| Incident | Meaning |
| --- | --- |
| `JXSV_STATUS_OK` | Nothing |
| `JXSV_STATUS_PACKET_LOSS` | Sequence numbers are missing |
| `JXSV_STATUS_DISCONTINUITY` | A frame ended early or is missing without a gap, or the sequence jumped back |

An incident drops the frame that was in progress. Count incidents and failed pushes to count losses.

A complete frame can still hold invalid values, which some decoders tolerate. Check `box_status` and
`codestream_status` in the result, and `metadata_mismatches` for a width, height, or scan mode that
differs from your config. A frame rate or bit depth of 0 is unknown.

Packets up to 3000 sequence numbers late are ignored, so you can push both paths of an SMPTE ST
2022-7 pair without removing copies. The depacketizer does not use them to repair a loss: that needs
a reordering buffer in front of it.

## Slice mode

Slice mode sends the boxes and codestream header first, then starts a new packet for each slice. A
receiver can then decode slices as they arrive, but the libjxsv depacketizer still returns whole
frames or fields.

Both sides set the mode, and the packetizer needs storage for the slices of a whole frame:

```c
sender.stream.packetization_mode = JXSV_PACKETIZATION_SLICE;

static jxsv_span slices[68]; /* 1080 lines in slices of 16 */
status = jxsv_packetizer_init(&packetizer, &sender, slices, 68);
```

`slice_count` from `jxsv_codestream_header_parse` is the number for one codestream.

Slice mode also allows `JXSV_TRANSMISSION_ARBITRARY`. The packetizer still returns packets in order,
and you may shuffle those of a progressive frame or of one field. Number them in the order you send
them. The depacketizer takes the marker packet at any place.

## Interlaced and PsF video

Set `scan_mode`, and keep `height` at the full frame height. Encode each field as its own
half-height codestream, and build both picture segments with the same metadata and `interlaced = 1`.
Pass them in display order:

```c
const jxsv_span fields[2] = {{first_field, first_size}, {second_field, second_size}};
status = jxsv_packetizer_begin_frame(&packetizer, fields, 2);
```

`out.field_index` says which field a packet belongs to. The timestamps of interlaced fields are half
a frame apart, and PsF segments share one (SMPTE ST 2110-10:2022 §7.6.1).

The depacketizer returns each field separately, with `result.frame_complete` set on the second. It
also returns a second field whose first was lost, with `frame_complete` 0.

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

If the line gives no size, leave both at 0. `result.codestream_header` holds the real one, with the
height of one field.

`unrecognized` has the bit of each parameter whose value libjxsv does not know, such as a profile
from a later edition. An answerer must reject an offer with a value it does not support (RFC 9134
§8.2).

`profile` is the same code as `ppih`, `level` the high byte of `plev`, and `sublevel` its low byte.
To compare an SDP with metadata you build yourself, set `ppih` and `plev` there too: building a
picture segment ignores them, but `jxsv_media_parameters_compare` does not.

`jxsv_media_parameters_compare` cannot tell `KEY` from `YCbCr-4:2:2`: the boxes are the same. A
`component_count` of 1 in the codestream header does.
