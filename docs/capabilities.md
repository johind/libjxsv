# Capabilities

## Modes

| Transmission | Packetization | Tested with an independent peer |
| --- | --- | --- |
| Sequential (`T=1`) | Codestream (`K=0`) | GStreamer, progressive, both directions |
| Sequential (`T=1`) | Slice (`K=1`) | Not yet |
| Arbitrary order (`T=0`) | Slice (`K=1`) | Not yet |

Every mode supports progressive, interlaced, and PsF video. RFC 9134 forbids `T=0` with `K=0`.

The GStreamer test is part of
[jpegxs-stream-example](https://github.com/johind/jpegxs-stream-example): `rtpjxsvdepay` recovers
what libjxsv packetized, and libjxsv recovers what `rtpjxsvpay` sent, byte for byte.

## Limits

| Limit | Value |
| --- | --- |
| Packets per frame, `K=0` | 4,194,304 (2048 × 2048) |
| Packets per slice, `K=1` | 2048 |
| Slices per field, `K=1` | 2047 |
| Box prefix in a two-field stream | 256 bytes |

Reordering and jitter buffering happen before libjxsv.

## JPEG XS codestreams

libjxsv does not decode. It reads only the markers and header fields it needs to split a frame, so
any profile, level, and sublevel passes through. Two codestream features are refused: TDC slice
headers (`SLI`) and slice-based extension markers.

`jxsv_picture_segment_check` tests a codestream against its declared profile, level, and sublevel. It
follows ISO/IEC 21122-1:2022, 21122-2:2019, and 21122-3:2019, with these later additions:

| Addition | Confirmed by |
| --- | --- |
| Profiles `Main420.12` and `High420.12` | SVT-JPEG-XS |
| Level `1k-1` | SVT-JPEG-XS for the code only. Its limits, such as an `Lmax` of 2,621,440, have no independent source |
| Level `5k-1` | SVT-JPEG-XS for the code only. Its limits have no independent source |
| Sublevels `Sublev2bpp` and `Sublev4bpp` | SVT-JPEG-XS |
| 4:2:0 sampling structure | VSF TR-07:2026 Table 1 |
| Single component (4:0:0) | VSF TR-08:2026 Table 1 |

It does not check the buffer models of ISO/IEC 21122-2 Annexes B and C.

## VSF TR-08

libjxsv does not enforce TR-08. To send a TR-08 stream, use codestream mode, choose a
`maximum_payload_size` whose value minus 4 is a multiple of 8, set `interlace_mode = 1` for
interlaced video, and write the SDP lines of SMPTE ST 2110-22 yourself.
