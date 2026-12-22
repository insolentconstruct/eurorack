#!/usr/bin/env bash
# build.sh OUT: the release's blob region and the probe that reads it.
set -euo pipefail
out=${1:?usage: build.sh OUT}
here=beads/build/probe_seed3
mkdir -p "$out/obj"
bash beads/build/tools/build_region.sh "$out/region" > "$out/region.log" 2>&1 \
  || { tail -40 "$out/region.log" >&2; exit 1; }
mkdir -p "$out/make/beads"
: > "$out/make/beads/depends.mk"
M="make -f beads/build/link-order.mk KIT_MAKEFILE=beads/makefile KIT_GCC9=1 \
  BUILD_ROOT=$out/make/ -o $out/make/beads/depends.mk -s --no-print-directory"
CCFLAGS=$($M --eval 'q: ; @echo $(CCFLAGS)' q)
CPPFLAGS=$($M --eval 'q: ; @echo $(CPPFLAGS)' q)
TC=$($M --eval 'q: ; @echo $(TOOLCHAIN_BIN)' q)
printf '%s\n%s\n' "$CCFLAGS" "$CPPFLAGS" > "$out/flags.txt"
"${TC}arm-none-eabi-gcc" --version | sed -n 1p >> "$out/flags.txt"
srcs=(beads/dsp/*.cc beads/dsp/fx/*.cc beads/dsp/pvoc/*.cc
  beads/blob/plaits_blob.cc beads/blob/plaits_region.cc
  beads/blob/plaits_libraries.cc beads/blob/plaits_catalog.cc
  beads/resources.cc beads/plaits_resources.cc beads/rings_resources.cc
  beads/profile.cc
  stmlib/dsp/units.cc stmlib/utils/random.cc
  stmlib/third_party/STM/CMSIS/DSP_Lib/CommonTables/*.c
  stmlib/third_party/STM/CMSIS/DSP_Lib/TransformFunctions/*.c
  "$here/probe.cc" "$here/target.c")
objs=()
for s in "${srcs[@]}"; do
  o="$out/obj/$(echo "$s" | tr '/' '_').o"
  if [ "${s##*.}" = c ]; then
    "${TC}arm-none-eabi-gcc" $CCFLAGS -std=c99 -c "$s" -o "$o" &
  else
    "${TC}arm-none-eabi-g++" $CCFLAGS $CPPFLAGS -c "$s" -o "$o" &
  fi
  objs+=("$o")
  while [ "$(jobs -r | wc -l)" -ge 8 ]; do wait -n; done
done
for job in $(jobs -p); do wait "$job"; done
"${TC}arm-none-eabi-gcc" -c -x assembler -DREGION "$here/region.S" \
  -Wa,-I"$out/region" -o "$out/obj/region.o"
"${TC}arm-none-eabi-g++" -mcpu=cortex-m7 -mthumb -mfloat-abi=hard \
  -mfpu=fpv5-d16 -nostartfiles -T "$here/link.ld" \
  -Wl,--gc-sections,-Map="$out/probe.map" "${objs[@]}" "$out/obj/region.o" \
  -lm -lc -lgcc -o "$out/probe.elf"
"${TC}arm-none-eabi-size" -A "$out/probe.elf" > "$out/size.txt"
cp "$out/region/region.bin" "$out/region.bin"
