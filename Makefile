CC ?= cc
CFLAGS ?= -O2
WARN = -std=c11 -Wall -Wextra -Wpedantic
SOURCES = src/main.c src/scan.c src/compiler.c src/ir.c src/vm.c src/runtime.c
HEADERS = src/front.h src/compiler.h src/ir.h src/runtime.h src/posix.h src/decimal.h src/maps.inc src/standard.inc \
          src/library.inc src/standard.h src/standard.def src/csv_source.h
PREFIX ?= /usr/local
NATIVE ?= $(if $(filter Linux-x86_64 Linux-aarch64,$(shell uname -s)-$(shell uname -m)),1,0)

.PHONY: all clean test stress verify test-arm64 install portable release bench playground check-playground test-web dist
all: cox

ifeq ($(NATIVE),1)
include native.mk
SOURCES += src/native.c src/object.c src/arm64.c
HEADERS += src/object.h src/arm64_rt.h src/x86_rt.h src/arm64_core_rt.h src/x86_core_rt.h
BACKEND = -DCOX_NATIVE
else
TEST_OPTS = --vm-only
endif

# Make tracks file timestamps, but changing the compiler, flags or backend
# also requires a rebuild. Record the exact command only after it succeeds.
cox_command := $(CC) $(WARN) $(CPPFLAGS) $(CFLAGS) $(BACKEND) -Isrc $(SOURCES) $(LDFLAGS) -o cox
ifneq ($(cox_command),$(shell cat build/cox.cmd 2>/dev/null))
.PHONY: force-cox
cox: force-cox
endif

cox: $(SOURCES) $(HEADERS) Makefile
	@mkdir -p build
	$(cox_command)
	@printf '%s\n' '$(subst ','"'"',$(cox_command))' > build/cox.cmd

portable:
	$(MAKE) NATIVE=0 cox

test: cox
	python3 tests/build_flags.py "$(MAKE_COMMAND)"
	python3 tools/pack-std.py --check
	python3 tests/diagnostics.py ./cox $(TEST_OPTS)
	python3 tests/maps.py ./cox $(TEST_OPTS)
	python3 tests/library.py ./cox $(TEST_OPTS)
	python3 tests/csv_data.py ./cox $(TEST_OPTS)
	python3 tests/float_ops.py ./cox $(TEST_OPTS)
	python3 tests/run.py ./cox $(TEST_OPTS)
	python3 tests/features.py ./cox $(TEST_OPTS)
	python3 tests/text_extra.py ./cox $(TEST_OPTS)
	python3 tests/docs.py ./cox $(TEST_OPTS)
	python3 tests/bridge/negative.py ./cox $(TEST_OPTS)
	./cox test compose/engine/tempo.cox
	./cox test examples/plays.cox
ifeq ($(NATIVE),1)
	python3 tests/targets.py ./cox
	python3 tests/bridge/host.py ./cox
endif

stress: cox
	python3 tests/float_io.py ./cox $(TEST_OPTS)
	python3 tests/statistics_exact.py ./cox $(TEST_OPTS)
	python3 tests/generative.py ./cox $(TEST_OPTS)
	python3 tests/native_extra.py ./cox $(TEST_OPTS)

# No network or SDK required. Node runs the compiler bundled in the HTML.
verify: test stress test-web

QEMU ?= qemu-aarch64
test-arm64: cox
	python3 tests/arm64.py ./cox --rounds 100 --stress --qemu "$(QEMU)"
	@set -e; for suite in native_extra maps library float_ops float_io statistics_exact csv_data; do \
	    python3 tests/$$suite.py ./cox --arm64 --qemu "$(QEMU)"; \
	done

install: cox
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 cox $(DESTDIR)$(PREFIX)/bin/cox

clean:
	rm -rf build cox

# GNU/Linux size-oriented release. Keep it separate from the development CLI.
release: $(SOURCES) $(HEADERS)
	@mkdir -p build/release
	$(CC) $(WARN) $(CPPFLAGS) -Os -s -ffunction-sections -fdata-sections \
	    $(BACKEND) -Isrc $(SOURCES) $(LDFLAGS) -Wl,--gc-sections -o build/release/cox

bench: release
	python3 tools/bench.py build/release/cox

playground check-playground:
	python3 tools/pack-std.py --check
	sh web/build-wasm.sh
	python3 web/pack.py $(if $(filter check-playground,$@),--check)

test-web:
	node web/wasm/test.cjs playground.html

dist:
	python3 tools/release.py
