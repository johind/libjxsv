# Changelog

## 0.3.0

Not released yet. The configuration, the packetizer, and the depacketizer's result have a new API.

Sending:

- **Breaking:** `jxsv_packetizer_config` holds a `jxsv_stream_config`, `maximum_payload_size`, and
  `initial_frame_counter`. `maximum_picture_size`, `maximum_packets`, and `maximum_slices` are gone:
  the storage given to each `init` is the limit.
- **Breaking:** `jxsv_packetizer_begin_frame` takes an array of `jxsv_span`, one or two, instead of
  `jxsv_frame`. `jxsv_span` also replaces `jxsv_slice` and `jxsv_codestream_view`.
- **Breaking:** The builder takes the profile and level from the codestream and ignores `ppih` and
  `plev`. It refuses a bit depth or sampling structure that contradicts the codestream.
- **Breaking:** `interlaced`, 0 or 1, replaces `interlace_mode`, and `sampling_structure` is an
  enum.
- Add `jxsv_codestream_header_parse` for the size, components, bit depth, subsampling, slice count,
  profile, and level of a codestream.
- Add `jxsv_packetizer_cancel_frame`.
- `jxsv_picture_segment_build` accepts a codestream that lies in the output.

Receiving:

- **Breaking:** `jxsv_depacketizer_push` returns only what became of the packet. Loss and
  discontinuities are in `result.incident`, so a packet that reveals a loss and completes a frame
  returns `JXSV_STATUS_COMPLETE`, and that frame is no longer lost.
- **Breaking:** In the result, `picture_segment` is a span, and `codestream_header` replaces `width`
  and `height`.
- **Breaking:** A packet of another mode than the config returns `JXSV_STATUS_METADATA_MISMATCH`, no
  longer `JXSV_STATUS_DISCONTINUITY`.
- A second field whose first was lost is returned, with `frame_complete` 0. So is one whose boxes
  differ from the first field's, with `box_status` `JXSV_STATUS_METADATA_MISMATCH`. The 256-byte
  limit on the boxes of two-field video is gone.
- With out-of-order transmission, the marker packet can arrive before others.
- Packets up to 3000 sequence numbers behind are late, up from 100, so copies from a second network
  path no longer drop frames.
- Empty packets no longer drop the frame.
- A width and height of 0 in the config are undeclared and not compared.
- Add `jxsv_depacketizer_reset`.

SDP:

- **Breaking:** `jxsv_media_parameters_compare` replaces `jxsv_media_parameters_validate`, and
  `JXSV_MEDIA_COLORIMETRY_*` the `JXSV_MEDIA_COLOR_*` names.
- **Breaking:** A profile, level, or other name that libjxsv does not know no longer fails the line.
  Its parameter is in `unrecognized`.
- **Breaking:** A `width` or `height` of 0 and a `rate` other than 90000 return
  `JXSV_STATUS_FIELD_OUT_OF_RANGE`, as other numbers out of range do, also in parameters built in
  code.
- `jxsv_media_parameters_equal` treats a parameter left out as its default.
- Comparing tells `RGB`, `YCbCr`, `CLYCbCr`, and `ICtCp` apart by the matrix coefficients, accepts
  BT.601 for 525 and 625 lines, and refuses constant luminance for BT.2100. It also compares
  `interlace` with the metadata, and refuses an invalid config.
- Add the profile `TDC444.12`.

Everything else:

- **Breaking:** `jxsv_picture_segment_check` is gone. libjxsv no longer checks profiles and levels.
- GCC, Clang, and Swift warn when a returned status is ignored, except that of
  `jxsv_packetizer_cancel_frame` and `jxsv_depacketizer_reset`.
- A shared library that links a static libjxsv no longer exports its functions.
- `jxsv_rtp_sender` is a short example that sends one progressive picture segment, without the
  command-line options. The librtp integration needs librtp 0.2.
- The build directory is no longer a CMake or pkg-config package. Install it, or add libjxsv as a
  subdirectory.
- `make test-sanitizers` and `make fuzz` fail on undefined behavior instead of only printing it.

## 0.2.0

First public release.

- Build and parse JPEG XS picture segments.
- Packetize and depacketize every RFC 9134 mode: codestream and slice packetization, sequential and
  arbitrary order, progressive, interlaced, and PsF.
- Detect loss, duplicates, and discontinuities, and resynchronize at the next frame.
- Parse, write, and check the `a=fmtp` media parameters.
- Check a codestream against its profile, level, and sublevel on request.
