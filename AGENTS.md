# Contributing to libjxsv

## Scope

libjxsv maps JPEG XS to and from RFC 9134 payloads, including the ISO/IEC 21122-3 boxes the format
needs. RTP headers, sockets, timing, and decoding belong to the caller.

libjxsv reads only the codestream structure that packetizing needs. Whether a codestream conforms to
its profile and level is for an encoder or an analyzer to judge.

## Rules

- No allocation, no global state, no printing. Every function but `jxsv_media_parameters_equal`
  returns a status, and an error publishes no new result. `incident` in the depacketizer's result is
  the one exception.
- On loss, the depacketizer drops the frame in progress and resynchronizes by itself. Extend
  `tests/test_depacketizer.c` with any change to that logic.
- `src/internal.h` holds what the source files share. It is not installed.

## Standards

- Follow the published text, then verified errata. When they are ambiguous, record that in the
  requirements entry instead of adding a vendor-specific workaround. Drafts are not targets.
- Every RFC 9134 behavior has an entry in `docs/standards/rfc9134-requirements.yaml` that names its
  code and its tests. Change the entry with the behavior. The `requirements-ledgers` test fails when
  a named file or function is gone.
- The ISO/IEC 21122 texts are sold, so this repository does not quote or summarize them. Cite the
  clause next to the code or test that needs it.

## Checks

| Change | Run |
| --- | --- |
| Anything | `make check` |
| Parsing, sizes, or reassembly | Also `make test-sanitizers` and `make fuzz` |

On macOS, `brew install llvm` provides clang-format, clang-tidy, and libFuzzer. GCC on Linux catches
narrowing that Clang accepts.

Add a new fuzz crash input to `tests/fuzz/corpus/<target>/`, which `test_fuzz_regressions` replays
in every build.

## Changes

Use Conventional Commits (`fix: …`) on a branch. Note user-visible changes in `CHANGELOG.md`. The
version lives in `include/jxsv/jxsv.h`.
