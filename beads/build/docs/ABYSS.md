<!--
Copyright 2026 Insolent Construct.

Author: Insolent Construct

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

-->

# Abyss

Select Abyss in the Processor option with the FEEDBACK knob in its top
quarter. The indication pulses red. Entering Abyss overwrites the live
recording. Returning to Granular reloads the saved frozen recording when
available. Changing quality clears the Abyss tail.

| Control | Effect |
| --- | --- |
| TIME | Scales the eight reverb delay lengths. |
| SIZE | Sets the nominal decay time before the tone tilt and other loop losses. |
| SHAPE | Increases modulation depth and rate. |
| DENSITY | Blends in two input all-passes per channel. |
| FEEDBACK | Counterclockwise blooms after each onset. Noon gives a conventional decay. Clockwise swells towards a cutoff. |
| PITCH | Knob and CV sweep from off at centre through subtle loop detune, a fifth, then an octave. The fifth and octave shift up clockwise and down counterclockwise. |
| REVERB | Tilts the feedback damping from dark to bright. |
| DRY/WET | Crossfades input and reverb. |
| FREEZE | Ramps into and out of hold over about 10 ms. The tail repeats at unity feedback using tap lengths rounded to whole samples when FREEZE engages. DRY/WET still passes dry audio. |

ASSIGN cycles Gravity, Mix and Tone. If the saved target is stereo WIDTH
or diffusion, Abyss starts at Gravity each time it is selected, and the
selection is not saved. Granular keeps the saved target.

Abyss is an eight-line feedback delay network with an orthonormal Hadamard
matrix, separately diffused stereo injection and a different modulation
rate per line. Delays and control time constants scale with the codec rate.
For moving taps the loop damps each line according to its round-trip time
and a two-band tilt.

With no modulation, PITCH is off within about 2.8% of knob travel on either
side of centre. The notch LED follows the raw knob position and pitch-law
setting. Abyss uses the position after CV or random modulation. Just outside
the notch, the paired shifts rise to ±9 cents. Farther out the loop crossfades
to a fifth and then an octave. The shifted reads replace up to 20% of one
feedback tap before the matrix. The upward voices filter out high frequencies
before shifting to reduce aliasing (#419).

Gravity shapes the wet output with a retriggerable onset envelope. During
full hold the loop bypasses damping and shimmer.

Abyss uses both recording banks (512 KiB and 256 KiB) and runs at 24, 32
and 48 kHz. The [RC1 module timing runs](TESTING.md#release-candidate-1)
passed at all three rates. For the measured Bright digital workload at
48 kHz, the callback peaked at 32,541 cycles and the full interrupt at
33,675 cycles.

Design references include [Jot and Chaigne, Digital Delay Networks for
Designing Artificial Reverberators](https://aes2.org/publications/elibrary-page/?id=5663)
and [Dattorro, Effect Design, Part 1](https://aes.org/publications/elibrary/elibrary-page/?id=10160).
