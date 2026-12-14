# Copyright 2026 Insolent Construct.
# Author: Insolent Construct
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#
# See http://creativecommons.org/licenses/MIT/ for more information.

TARGET = build/settings_sector_check

# -funsigned-char: stmlib's checksum sums chars, unsigned on the Cortex-M7.

$(TARGET): beads/build/tools/settings_sector_check.cc beads/settings.h \
		beads/settings.cc beads/settings_storage.h \
		stmlib/system/sector_storage_h7xx.h
	mkdir -p build
	g++ -DTEST -DSTM32H7XX -Ibeads/test/common_stubs \
		-Wall -Werror -Wno-unused-local-typedefs -I. -funsigned-char \
		-Wno-int-to-pointer-cast \
		-fsanitize=address,undefined,integer-divide-by-zero \
		-fno-sanitize-recover=all -fno-pie $< beads/settings.cc \
		beads/profile.cc beads/dsp/pitch_quantizer.cc stmlib/utils/random.cc \
		-no-pie -o $@

.PHONY: test
test: $(TARGET)
	ASAN_OPTIONS=detect_leaks=0 python3 beads/build/tools/settings_sector_test.py
