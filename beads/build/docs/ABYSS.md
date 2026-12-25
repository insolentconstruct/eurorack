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

Abyss is a deep reverb that can bloom, swell and shimmer. It takes the place of the grains.

To select it, open the options, go to page 3, and turn **FEEDBACK** to about 2 o'clock, the fourth of five positions: **[A]** pulses red. Abyss needs the memory that holds your recording, so it erases the live one. When you go back to Granular, a recording saved with **FREEZE** comes back.

| Control | What it does |
| --- | --- |
| **TIME** | Size of the space |
| **SIZE** | Length of the tail |
| **PITCH** | Shimmer. Off at 12 o'clock, then a subtle detune, a fifth, and an octave: up when turned CW, down when turned CCW |
| **SHAPE** | Movement: deeper and faster modulation |
| **DENSITY** | Diffusion, for a smoother start to the tail |
| **FEEDBACK** | Gravity. At 12 o'clock the tail decays normally. CCW, it blooms after each note. CW, it swells, then drops. Fully CW it swells from a quiet level and drops back to it |
| **REVERB** | Tone, from dark to bright |
| **DRY/WET** | Balance between the input and the reverb |
| **FREEZE** | Holds the tail. You can still play dry sound over it |

With nothing patched into their CV inputs, the **TIME**, **SIZE**, **SHAPE** and **PITCH** attenurandomizers move these settings slowly and at random: slowest CCW, faster CW.

Tap **[M]** to choose what the assignable CV input controls: Gravity, Mix or Tone. If the CV is set to width or diffusion elsewhere, Abyss starts on Gravity each time, and your choice here is not saved.

Changing the quality with **[A]** clears the tail.

How it works, with its timing and references, is in [INTERNALS.md](INTERNALS.md#abyss-internals).
