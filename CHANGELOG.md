# Changelog

## Unreleased

- `jxsv_rtp_sender` refuses the reserved payload types 72-76 at startup instead of failing on the
  first packet. The librtp integration needs librtp 0.2.

## 0.2.0

First public release.

- Build and parse JPEG XS picture segments.
- Packetize and depacketize every RFC 9134 mode: codestream and slice packetization, sequential and
  arbitrary order, progressive, interlaced, and PsF.
- Detect loss, duplicates, and discontinuities, and resynchronize at the next frame.
- Parse, write, and check the `a=fmtp` media parameters.
- Check a codestream against its profile, level, and sublevel on request.
