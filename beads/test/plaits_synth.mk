# Copyright 2026 Insolent Construct.
#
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
#
# -----------------------------------------------------------------------------
#
TARGET = plaits_synth$(if $(PLAITS_AUX),_aux)_test
include beads/test/plaits_sources.mk
CC_FILES       = 		plaits_synth_test.cc \
		plaits_aux.cc \
		plaits_fm_banks.cc \
		reverb.cc \
		trigger_generator.cc \
		resources.cc \
		units.cc \
		pitch_quantizer.cc \
		random.cc \
		$(PLAITS_CC_FILES)

STUBS = beads/test/common_stubs
HOST_FLAGS = -ffp-contract=off $(PLAITS_FLAGS)
# Out-of-range float to integer conversions trap, as the other sanitizers.
ifneq ($(HOST_SANITIZERS),0)
HOST_FLAGS += -fsanitize=float-cast-overflow
HOST_LDFLAGS += -fsanitize=float-cast-overflow
endif
include beads/test/host.mk

# The test also builds and runs the engines with AUX, as Plaits renders them.
ifeq ($(PLAITS_AUX),)
test:
	$(MAKE) -f beads/test/plaits_synth.mk PLAITS_AUX=1 test
endif
