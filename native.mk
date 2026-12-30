# Only this bootstrap step needs the host binutils. The resulting compiler
# emits static x86-64 Linux executables using just the embedded image.
RTFLAGS = -std=c11 -Os -Wall -Wextra -fPIE -ffreestanding -fno-stack-protector \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-ident \
          -fvisibility=hidden -DCOX_NATIVE_RT=1

build/rt-%.o: src/%.c src/runtime.h native.mk
	@mkdir -p build
	$(CC) $(RTFLAGS) -c $< -o $@

build/rt-runtime.o: src/maps.inc src/decimal.h src/standard.inc src/standard.h src/standard.def

build/runtime.elf: build/rt-runtime.o build/rt-linux.o src/linux.ld
	$(LD) -pie --no-dynamic-linker -z text --build-id=none -T src/linux.ld $(filter %.o,$^) -o $@

build/native.h: build/runtime.elf tools/embed.sh
	sh tools/embed.sh $< > $@.tmp && mv $@.tmp $@

# Both headers are checked in for cross-compilation. Regenerate on the
# matching toolchain after editing the shared freestanding runtime.
.PHONY: regen-x86 check-x86
build/rt-core.o: src/runtime.c src/runtime.h native.mk
	@mkdir -p build
	$(CC) $(RTFLAGS) -DCOX_CORE_ONLY -c $< -o $@

build/core.elf: build/rt-core.o build/rt-linux.o src/linux.ld
	$(LD) -pie --no-dynamic-linker -z text --build-id=none -T src/linux.ld $(filter %.o,$^) -o $@

build/core.h: build/core.elf tools/embed.sh
	sh tools/embed.sh $< > $@.tmp
	sed 's/RT_/CORE_/g;s/rt_text/core_text/g' $@.tmp > $@

regen-x86: build/native.h build/core.h
	cp build/native.h src/x86_rt.h
	cp build/core.h src/x86_core_rt.h
check-x86: build/native.h build/core.h
	cmp build/native.h src/x86_rt.h
	cmp build/core.h src/x86_core_rt.h
