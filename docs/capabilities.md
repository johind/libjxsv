# Capabilities

## Interoperability

Progressive video in sequential codestream mode is tested against GStreamer. Its `rtpjxsvdepay`
recovers what libjxsv sent, and libjxsv recovers what `rtpjxsvpay` sent, byte for byte. The test is
in [jpegxs-stream-example](https://github.com/johind/jpegxs-stream-example).

The other modes are tested only with libjxsv on both sides.

## Limits

| Limit | Value |
| --- | --- |
| Packets per picture segment, codestream mode | 4,194,304 |
| Packets per slice or header, slice mode | 2,048 |
| Slices per picture segment, slice mode | 2,047 |

A progressive frame is one picture segment, and an interlaced or PsF frame is two.

A sender that starts anew with a sequence number up to 3,000 behind the last one is ignored until it
catches up, because its packets look like late copies. `jxsv_depacketizer_reset` avoids that.

## Codestreams

Any profile, level, and sublevel passes through, because libjxsv reads only what it needs to split a
frame. Two features are not supported: TDC slice headers, and extension markers inside slices.

- Slice mode refuses to send a codestream that uses either.
- Codestream mode refuses to send TDC in the first slice header, and does not read further.

libjxsv does not check whether a codestream keeps to its profile, level, and sublevel.

## Editions

The boxes follow ISO/IEC 21122-3:2019, and the codestream structure ISO/IEC 21122-1:2022. libjxsv
also knows these later additions, with values taken from other sources:

| Addition | Source |
| --- | --- |
| 4:2:0 sampling | VSF TR-08:2026 Table 1 |
| One component (4:0:0) | VSF TR-08:2026 Table 1 |
| Profile `TDC444.12`, in the SDP only | VSF TR-08:2026 |
| Profiles `Main420.12` and `High420.12` | SVT-JPEG-XS |
| Sublevels `Sublev2bpp` and `Sublev4bpp` | SVT-JPEG-XS |
| Levels `1k-1` and `5k-1` | SVT-JPEG-XS |

## VSF TR-08

libjxsv can carry a TR-08 stream but does not enforce its rules. For the parts libjxsv handles:

- Use codestream mode.
- Choose a `maximum_payload_size` that is 4 more than a multiple of 8, such as 1436.
- Set `maximum_bitrate_mbps` to the actual maximum of your stream, not the limit of its sublevel.
- Set `interlaced` to 1 for interlaced video, and give each field its own timestamp.

SMPTE ST 2110-22:2022 §7 also requires `TP` in the `a=fmtp` line and a `b=AS` line. libjxsv writes
neither, so add them yourself, for example `;TP=2110TPN` after the other parameters.
