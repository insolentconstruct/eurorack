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
TARGET = plaits_controls_test
include beads/test/plaits_sources.mk
CC_FILES = plaits_controls_test.cc plaits_fm_banks.cc reverb.cc \
	trigger_generator.cc resources.cc units.cc pitch_quantizer.cc \
	random.cc $(PLAITS_CC_FILES) \
	acid_engine.cc \
	analog_percussion_engine.cc \
	attractor_engine.cc \
	blown_engine.cc \
	bowed_engine.cc \
	brass_engine.cc \
	bubbletime_engine.cc \
	buzz_engine.cc \
	bytebeat_engine.cc \
	chords_supersaw_engine.cc \
	circuit_zaps_engine.cc \
	clap_engine.cc \
	csaw_engine.cc \
	cymbal_engine.cc \
	diatonic_chord_engine.cc \
	digital_modulation_engine.cc \
	dual_sync_engine.cc \
	fluted_engine.cc \
	fold_engine.cc \
	freshets_formant_engine.cc \
	gendy_engine.cc \
	glisson_engine.cc \
	granular_cloud_engine.cc \
	harmonics_engine.cc \
	helix_engine.cc \
	kick_engine.cc \
	lockstep_engine.cc \
	loopback_engine.cc \
	lpc_words_controller.cc \
	lpc_words_engine.cc \
	lpc_words_synth.cc \
	metalwork_engine.cc \
	morph_engine.cc \
	natural_speech_engine.cc \
	noise_bank_engine.cc \
	palette_chord_bank.cc \
	particle_burst_engine.cc \
	phase_flock_engine.cc \
	phase_weave_engine.cc \
	plucked_engine.cc \
	pulsar_engine.cc \
	question_mark_engine.cc \
	raw_fm_engine.cc \
	reed_pipe_engine.cc \
	ring_mod_engine.cc \
	rulefield_engine.cc \
	saw_comb_engine.cc \
	saw_square_engine.cc \
	saw_swarm_engine.cc \
	scale_stack_engine.cc \
	scale_voices.cc \
	scanned_engine.cc \
	shakers_engine.cc \
	sideband_engine.cc \
	skins_engine.cc \
	snare_engine.cc \
	spectral_spiral_engine.cc \
	speech_sounds_controller.cc \
	speech_sounds_engine.cc \
	speech_sounds_lpc.cc \
	speech_sounds_phonemes.cc \
	struck_bell_engine.cc \
	struck_drum_engine.cc \
	sub_oscillator_engine.cc \
	tapfield_engine.cc \
	toy_engine.cc \
	triple_engine.cc \
	triple_engine_data.cc \
	undertow_engine.cc \
	virtual_analog_variant_engine.cc \
	vosim_engine.cc \
	vowel_engine.cc \
	vowel_fof_data.cc \
	vowel_fof_engine.cc \
	wave_paraphonic_engine.cc \
	wave_scan_engine.cc \
	wavetable_chord_engine.cc \
	wavetable_scale_stack_engine.cc \
	wavetable_scale_voices.cc \
	z_filter_engine.cc \
	zxphase48k_engine.cc \
	zxpulse48k_chord_bank.cc \
	zxpulse48k_engine.cc

STUBS = beads/test/common_stubs
HOST_FLAGS = -ffp-contract=off $(PLAITS_FLAGS)
include beads/test/host.mk
VPATH += beads/blob/models beads/blob/libraries
