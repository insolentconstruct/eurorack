#!/usr/bin/env bash
# flash.sh PREFLIGHT.py DIR: flash DIR/probe.elf to a Seed3 in ROM DFU, wait
# for it to return to DFU and read the rows into DIR/result.bin.
set -euo pipefail
preflight=${1:?usage: flash.sh PREFLIGHT.py DIR}
dir=${2:?usage: flash.sh PREFLIGHT.py DIR}
elf=$dir/probe.elf
devices() { lsusb -d 0483:df11 2>/dev/null | awk '{print $2 "/" $4}' | tr -d ':'; }
[ "$(devices | grep -c .)" = 1 ] || { echo "need exactly one board in DFU" >&2; exit 2; }
python3 -I "$preflight" "$elf"
arm-none-eabi-objcopy -O binary -j .isr_vector -j .boot "$elf" "$dir/boot.bin"
arm-none-eabi-objcopy -O binary -j '.blob_services' -j '.blob_lut_*' -j .text \
  -j .data -j .region "$elf" "$dir/main.bin"
size=$(stat -c %s "$dir/main.bin")
sha256sum "$dir/boot.bin" "$dir/main.bin" "$elf"
sudo dfu-util -a 0 -s 0x08021400 -D "$dir/main.bin" > "$dir/main.log" 2>&1 || true
grep -q '^File downloaded successfully' "$dir/main.log" || { tail -5 "$dir/main.log" >&2; exit 4; }
sudo dfu-util -a 0 -s "0x08021400:$size" -U "$dir/main.rb.$$" > "$dir/rb.log" 2>&1
cmp "$dir/main.bin" "$dir/main.rb.$$" || { echo "read-back differs" >&2; exit 4; }
before=$(devices)
sudo dfu-util -a 0 -s 0x08000000:leave -D "$dir/boot.bin" > "$dir/boot.log" 2>&1 || true
grep -q '^File downloaded successfully' "$dir/boot.log" || { tail -5 "$dir/boot.log" >&2; exit 4; }
start=$(date +%s)
# The probe reboots into ROM DFU under a new device number when it is done.
timeout 1800 bash -c '
  sleep 2
  until now=$(lsusb -d 0483:df11 2>/dev/null | awk "{print \$2 \"/\" \$4}" | tr -d ":") &&
      [ -n "$now" ] && [ "$now" != "$0" ]; do
    sleep 2
  done
' "$before" || { echo "no DFU return in 1800 s" >&2; exit 3; }
echo "back in DFU after $(( $(date +%s) - start ))s"
sudo dfu-util -a 0 -s 0x08010000:65536 -U "$dir/result.bin.$$" > "$dir/up.log" 2>&1
cat "$dir/result.bin.$$" > "$dir/result.bin"
