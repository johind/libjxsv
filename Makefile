# Developer commands for libjxsv. Every target wraps the CMake presets in CMakePresets.json,
# which remain the canonical interface on every platform.

CMAKE ?= cmake
CTEST ?= ctest
# Homebrew LLVM provides clang-format, clang-tidy, and a clang with libFuzzer on macOS. Elsewhere,
# the tools are taken from PATH unless CLANG_FORMAT, CLANG_TIDY, or FUZZ_CC is set.
LLVM_PREFIX ?= $(shell brew --prefix --installed llvm 2>/dev/null)
LLVM_BIN := $(if $(LLVM_PREFIX),$(LLVM_PREFIX)/bin/,)
CLANG_FORMAT ?= $(LLVM_BIN)clang-format
CLANG_TIDY ?= $(LLVM_BIN)clang-tidy
FUZZ_CC ?= $(LLVM_BIN)clang
FUZZ_BUILD_DIR ?= build/fuzz-llvm
# Seconds each libFuzzer target runs in `make fuzz`, after the bounded smoke tests. It must be
# positive: libFuzzer treats 0 as no limit.
FUZZ_SECONDS ?= 30
FUZZ_TARGETS := payload_header depacketizer picture_segment packetizer media_parameters
# The librtp integration test and sender build when the sibling checkout is present.
RTP_SOURCE_DIR ?= ../librtp
RTP_INTEGRATION ?= $(if $(wildcard $(RTP_SOURCE_DIR)/CMakeLists.txt),ON,OFF)

DEV_OPTIONS := -DJXSV_CLANG_FORMAT="$(CLANG_FORMAT)" \
	-DJXSV_CLANG_TIDY="$(CLANG_TIDY)" \
	-DJXSV_BUILD_RTP_INTEGRATION=$(RTP_INTEGRATION) \
	-DJXSV_RTP_SOURCE_DIR="$(abspath $(RTP_SOURCE_DIR))"

.PHONY: check configure build test test-sanitizers test-shared test-release format format-check \
	static-analysis fuzz clean

check: test format-check static-analysis

configure:
	$(CMAKE) --preset dev $(DEV_OPTIONS)

build: configure
	$(CMAKE) --build --preset dev

test: build
	$(CTEST) --preset dev

test-sanitizers:
	$(CMAKE) --preset sanitizer $(DEV_OPTIONS)
	$(CMAKE) --build --preset sanitizer
	$(CTEST) --preset sanitizer

test-shared:
	$(CMAKE) --preset shared $(DEV_OPTIONS)
	$(CMAKE) --build --preset shared
	$(CTEST) --preset shared

test-release:
	$(CMAKE) --preset release $(DEV_OPTIONS)
	$(CMAKE) --build --preset release
	$(CTEST) --preset release

format: configure
	$(CMAKE) --build build/dev --target format

format-check: configure
	$(CMAKE) --build build/dev --target format-check

static-analysis: build
	$(CMAKE) --build build/dev --target static-analysis

fuzz:
	$(CMAKE) --preset fuzz -B $(FUZZ_BUILD_DIR) -DCMAKE_C_COMPILER="$(FUZZ_CC)"
	$(CMAKE) --build $(FUZZ_BUILD_DIR)
	$(CTEST) --test-dir $(FUZZ_BUILD_DIR) --output-on-failure -L fuzz
	@set -e; for target in $(FUZZ_TARGETS); do \
		corpus="$(FUZZ_BUILD_DIR)/fuzz-corpus/$$(echo $$target | tr _ -)"; \
		if [ ! -d "$$corpus" ]; then corpus=""; fi; \
		echo "jxsv_fuzz_$$target: $(FUZZ_SECONDS) s"; \
		"$(FUZZ_BUILD_DIR)/jxsv_fuzz_$$target" -max_total_time=$(FUZZ_SECONDS) $$corpus; \
	done

clean:
	$(CMAKE) -E rm -rf build
