# Using the API

The [README](../README.md) shows how to send and receive one frame. This page covers what a real
application needs next. [`jxsv.h`](../include/jxsv/jxsv.h) documents each function and field.

- [Buffers](#buffers)
- [Pacing](#pacing)
- [Loss and errors](#loss-and-errors)
- [Slice mode](#slice-mode)
- [Interlaced and PsF video](#interlaced-and-psf-video)
- [SDP parameters](#sdp-parameters)
- [Checking a codestream](#checking-a-codestream)
- [Compatibility](#compatibility)

## Buffers

You own all memory. The limits in `jxsv_stream_config` decide the sizes:

| Call | Storage |
| --- | --- |
| `jxsv_picture_segment_build` | The size `jxsv_picture_segment_size` returns |
| `jxsv_packetizer_init` | Codestream mode: none. Slice mode: `maximum_slices` of `jxsv_slice` |
| `jxsv_depacketizer_init` | `maximum_packets` of `jxsv_fragment` and `maximum_picture_size` bytes. With `T=0`, another `maximum_picture_size` bytes for reassembly |

Outputs point into these buffers instead of copying:

| Pointer | Valid until |
| --- | --- |
| `jxsv_packetizer_packet.data` | You change or free the picture segment |
| `jxsv_depacketizer_result.picture_segment`, `.codestream` | The next push or init |

Use a packetizer or depacketizer from one thread at a time.

## Pacing

`jxsv_packetizer_frame_packets` returns the packet count of the frame you began, so you can spread
its packets over the frame period.

## Loss and errors

Push payloads in RTP sequence-number order. `jxsv_depacketizer_push` returns:

| Status | What happened | What to do |
| --- | --- | --- |
| `IN_PROGRESS` | The frame needs more packets | Keep pushing |
| `COMPLETE` | A frame or field is ready | Use `result` before the next push |
| `DUPLICATE_PACKET`, `IGNORED_PACKET` | A copy, a late packet, or the rest of a dropped frame | Keep pushing |
| Any other | The frame in progress was dropped | Count it and keep pushing |

You never reset the depacketizer. After a drop it waits for a packet that can start a frame. If the
packet that revealed the loss can start one, it is kept.

A completed frame can still carry bad values, which a decoder may tolerate. Check:

- `box_status`: the first box value that breaks ISO/IEC 21122-3.
- `codestream_status`: why the codestream header could not be read.
- `metadata_mismatches`: `JXSV_MEDIA_*` bits for a width, height, or scan mode unlike your config.

## Slice mode

With `K=1`, the boxes and codestream header go first, and each slice starts its own packet. A
receiver can then start decoding before the frame is complete. Set `maximum_slices`, and pass slice
storage to the packetizer.

With `T=0` as well, you may send a field's packets in any order, except that its marker packet goes
last.

## Interlaced and PsF video

A frame has two picture segments, one per field, in display order:

- Set `scan_mode`, and `height` to the full frame height.
- Write the same boxes in both fields, with `interlace_mode = 1`.
- Give each packet the RTP timestamp of its `field_index`. The second field's timestamp must not be
  earlier than the first's.
- On the receiver, `result.field_index` names the field, and `result.frame_complete` marks the second.

## SDP parameters

`jxsv_media_parameters_parse` and `jxsv_media_parameters_serialize` convert the value of an
`a=fmtp` line. Set a `JXSV_MEDIA_*` bit in `present` for each parameter you fill in.

- Before you announce a stream, `jxsv_media_parameters_validate` checks the parameters against your
  config and box metadata, and names each mismatch.
- If parsing fails, `jxsv_media_fault` holds the reason and the offset of the entry at fault.
- After parsing, `transmode` and `range` hold the RFC 9134 defaults if the line left them out.
- `rate` belongs in `a=rtpmap:<pt> jxsv/90000`, so it is never written to `a=fmtp`.

## Checking a codestream

Sending and receiving check only the structure they need. To test a codestream against its declared
profile, level, and sublevel, call `jxsv_picture_segment_check`.
[Capabilities](capabilities.md#jpeg-xs-codestreams) lists what it knows.

A received segment may leave its frame rate or sample format unknown. These fields then read as 0.
`jxsv_picture_segment_build` requires both.

## Compatibility

Before 1.0, a minor release may change functions and struct layouts, and the shared library version
changes with it. Treat a status you do not know as an error.
