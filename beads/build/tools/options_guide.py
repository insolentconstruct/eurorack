# Copyright 2026 Insolent Construct.
#
# Author: Insolent Construct (insolentconstruct@gmail.com)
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

"""Generate options guides from options_tables TSV; Python 3 stdlib only."""

import argparse
import csv
import io
import math
from pathlib import Path
import sys
import textwrap
from html import escape

KNOBS = ()


def load_panel_geometry():
    """Read panel_geometry.tsv: x/y centre and drawn size (knob cap or real)."""
    rows = []
    path = Path(__file__).with_name("panel_geometry.tsv")
    for line in path.read_text().splitlines():
        if line.startswith("#") or line.startswith("letter\t"):
            continue
        letter, kind, name, x, y, d, cap = line.split("\t")
        if kind == "outline":
            size = tuple(float(v) for v in d.split("x"))
            continue
        rows.append(
            dict(
                letter=letter,
                kind=kind,
                name=name,
                x=float(x),
                y=float(y),
                d=float(cap or d),
                key=f"{letter}:{kind}:{name}",
            )
        )
    return rows, size


PANEL_GEOMETRY, PANEL_SIZE_MM = load_panel_geometry()
PANEL_CROP_MM = (11.0, 89.0)
# Controls the options pages use, as (manual letter, kind).
PANEL_USED = {
    ("A", "button"), ("A", "led"), ("B", "button"), ("C", "button"),
    ("J", "knob"), ("K", "knob"), ("L", "knob"), ("J", "led"),
    ("K", "led"), ("L", "led"), ("M", "button"),
}
# (geometry key, label lines, side): names follow the manual.
PANEL_LABELS = (
    ("B:button:FREEZE", ("FREEZE", "[B]"), "left"),
    ("C:button:SEED", ("SEED", "[C]"), "right"),
    ("A:button:quality selector", ("[A]",), "below"),
    ("J:knob:FEEDBACK", ("FEEDBACK", "[J]"), "left"),
    ("M:button:CV assign", ("CV assign", "[M]"), "left"),
    ("K:knob:DRY/WET", ("DRY/WET", "[K]"), "right"),
    ("L:knob:REVERB", ("REVERB", "[L]"), "right"),
)
CONSTANTS = {}
COLOURS = {
    "green": "#247443",
    "yellow": "#a87900",
    "red": "#bd3030",
    "coral": "#ff595c",
    "amber": "#ffd100",
    "blue": "#5fdeff",
    "teal": "#00fffd",
    "violet": "#f000ff",
    "pink": "#ff00aa",
    "meter": "#777",
    "unchanged": "#777",
}
ATTRIBUTION = (
    "Panel layout from the Mutable Instruments Beads panel file, "
    "geometry only (CC BY-SA 3.0)."
)
STEPS = [
    "Open: hold the CV-assign button [M] {hold}; all three mix LEDs pulse. Release.",
    "Change page: tap [M]. Pages 1-5 pulse FEEDBACK, DRY/WET, REVERB, "
    "FEEDBACK and DRY/WET, then FEEDBACK and REVERB.",
    "[A] shows each stored value in turn. Turn a mix knob (not a big "
    "knob) to change it.",
    "Close: hold [M] {hold} or press another button. On page 1 with Pitch "
    "scale on Scale, tap SEED to step the scale. Release the exit button "
    "before normal use.",
]
SAVE_NOTE = (
    "Wait about 1 s after the last change before closing or powering off. "
    "After a failed save attempt, [A] blinks slowly red and the edits stay active "
    "until the next save writes them. The 15% LED brightness setting also uses "
    "slow red."
)
NOTES = [
    SAVE_NOTE,
    "Move a knob more than a tenth of its travel before it responds.",
]
CUSTOM_PAGES = (
    "Custom layouts can add pages 6-7: DRY/WET and REVERB, then all "
    "three. Taps skip empty pages."
)
PRINT_STEPS = [
    "Open: hold [M] {hold} (all mix LEDs pulse), release.",
    "Tap [M] for pages 1-5: FEEDBACK, DRY/WET, REVERB, FEEDBACK+DRY/WET, "
    "then FEEDBACK+REVERB.",
    "[A] shows values; turn a mix knob to edit.",
    "Close: hold [M] {hold} or press another button; release before normal use. "
    "Page 1 Scale: SEED steps.",
]
SHORT = {
    "Clouds-style": "Clouds",
    "Auto (Stock)": "Auto",
    "Wide/smooth filter": "Wide",
    "Granular (Stock)": "Granular",
    "Fast release": "Fast",
    "Width (wider →)": "wider →",
    "Beads (Stock)": "Beads",
    "Automatic (Stock)": "Auto",
    "Off (stock)": "Off",
    "After the grains": "After",
    "Before the buffer": "Before",
}
# On the printable, with width's card on page 1: [A] gestures off the pages.
PAGE_GESTURES = ("Manual gain",)
OFF_PAGES = "Off the pages: "
# A line under a setting's card in the guides.
CARD_NOTES = {
    "Processor": "Granular ↔ Spectral resets the recording.",
    "Resonator": "SEED and hits strike it.",
    "Random pitch steps": "Relative to PITCH; scale follows.",
}
# Stereo width is set with [A]+DRY/WET, outside the pages.
WIDTH_ROWS = [
    dict(knob="[A] + DRY/WET", setting="Stereo width", value=value,
         colour=colour, pulse="steady")
    for value, colour in (("Stock", "green"), ("Width (wider →)", "meter"))
]


def read_tsv(data):
    global KNOBS, CONSTANTS
    data, constants = data.split("\nconstant\tname\tvalue\n")
    CONSTANTS = {
        name: float(value)
        for _, name, value in csv.reader(
            io.StringIO(constants), delimiter="\t"
        )
    }
    rows = list(csv.DictReader(io.StringIO(data), delimiter="\t"))
    KNOBS = tuple(dict.fromkeys(row["knob"] for row in rows))
    assert rows and list(rows[0]) == [
        "page",
        "LED",
        "knob",
        "setting",
        "value",
        "colour",
        "pulse",
    ]
    pages = {}
    for row in rows:
        pages.setdefault(row["page"], {}).setdefault(row["knob"], []).append(
            row
        )
    assert list(pages) == ["1", "2", "3", "4", "5"]
    assert all(set(page) == set(KNOBS) for page in pages.values())
    return rows, pages


def zones(rows):
    if rows[0]["setting"] == "Pitch scale":
        values = [row["value"] for row in rows[:2]] + ["Scale"]
    else:
        values = [SHORT.get(r["value"], r["value"]) for r in rows]
    bands = zone_bands(rows)
    starts = [0] + [high for low, high in bands]
    ends = [low for low, high in bands] + [1]
    return list(zip(starts, ends, values))


def zone_bands(rows):
    setting = rows[0]["setting"]
    if setting == "Stereo width":
        return [(CONSTANTS["kWidthStockThreshold"],
                 CONSTANTS["kWidthEnabledThreshold"])]
    # More than three values are always equal steps in the firmware.
    if setting in ("LED brightness", "SEED latch") or (
            len(rows) > 3 and setting != "Pitch scale"):
        count = len(rows)
        band = CONSTANTS["kOptionsProfileZoneBand"]
        return [(i / count - band, i / count + band)
                for i in range(1, count)]
    if len(rows) == 2:
        return [(CONSTANTS["kOptionsHalfLow"],
                 CONSTANTS["kOptionsHalfHigh"])]
    band = CONSTANTS["kOptionsZoneBand"]
    return [(CONSTANTS[name] - band, CONSTANTS[name] + band)
            for name in ("kOptionsZoneLow", "kOptionsZoneHigh")]


def indication(row):
    if row["colour"] == "unchanged":
        return "—"
    if row["colour"] == "meter":
        return "green → yellow → red"
    colour = row["colour"]
    pulse = row["pulse"]
    if pulse.startswith("slow"):
        pulse = "slow blink"
    elif pulse.startswith("fast"):
        pulse = "fast blink"
    elif pulse.startswith("2 "):
        pulse = "two pulses"
    return colour + "; " + pulse


DETAILS = [
    "Hold the CV-assign button [M] for three seconds, with the mix knobs still, then "
    "release; all three mix LEDs pulse while held. Tap [M] to move between "
    "the pages; Beads remembers the last "
    "page until it is powered off. Hold [M] again, or press another "
    "button, to close. That press does nothing else until the button is released.",
    "When a page opens, the quality LED [A] shows each stored value in "
    "turn, left to right, for about two seconds each, with that knob's mix "
    "LED lit. Turning a knob, or tapping SEED to step the scale, ends this.",
    "A Hygrostat profile can skip the stored values, so [A] shows the "
    "page's first setting at once ([preview](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#options-page-preview)), "
    "and always open on the first page instead of the last one used "
    "([opening page](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#options-page-on-opening)).",
    "Move a knob more than a tenth of its travel to take it over; smaller "
    "bumps are ignored. Pitch scale, Random pitch steps, Delay mode, Attacks "
    "and Limiter use thirds. "
    "LED brightness, Processor, Reverb character, SEED latch and "
    "Resonator ring time use quarters; Resonator uses fifths and Resonator "
    "material eighths. "
    "Synth uses thirds with three playable synths, halves with two, and any "
    "position with one, in Beads, Plaits, Rings order. The remaining settings "
    "use two halves. Near a boundary, "
    "turn a little past it to switch.",
    "Settings save by themselves about a second after you stop turning. "
    "Closing also attempts a save. A Hygrostat "
    "profile can also close the pages after a chosen time without "
    "interaction ([idle timeout](https://github.com/insolentconstruct/eurorack/"
    "blob/drizzlet/beads/build/docs/FEATURES.md#options-page-idle-timeout)). "
    "By default the pages stay open. The page LED flashes on open and close, "
    "even if a save fails when closing. A successful save also flashes the page LED.",
    "After the stored values, [A] shows the page's first setting, then "
    "the last knob you took over. The first value of every setting is steady green. Other "
    "values use yellow and red, with a slow red blink for 15% brightness. "
    "The factory scale bank uses warm major and "
    "cool minor colours, with slow blinks for pentatonics. Raag Shri is two "
    "pink pulses and a pause. Unused knobs "
    "leave the LED alone.",
    "Scale: on page 1, tap SEED [C] to step through the eight scales "
    "instead of closing; a long press does not step, and the taps do not "
    "play grains. Pitch scale snaps each new grain's final pitch after "
    "combining PITCH, CV and randomness, including Beads wavetable grains. "
    "Plaits and Spectral also follow Pitch scale. Grains already playing, the continuous "
    "wavetable oscillator and delay pitch keep their pitch. The root is "
    "the unshifted pitch, and +1 V is still one octave. Pelog and the "
    "raags are microtonal.",
    "Hygrostat can replace the factory scale bank, change its order and choose "
    "each scale's colour and blink pattern. Use the guide made with that "
    "profile; this guide lists the factory bank.",
    "Random pitch steps: Fifths and octaves snaps counter-clockwise PITCH "
    "randomness relative to the PITCH setting. For a C note, this gives C/G "
    "across octaves; G below C is a downward fourth. Recent notes, with "
    "PITCH patched, gives each new grain one of the last notes sent to "
    "PITCH, relative to the PITCH setting (a negative CV plays below it); "
    "turn further counter-clockwise to "
    "choose from more of them (up to eight). Unpatched it plays as Free. "
    "Free and clockwise "
    "stay continuous before Pitch scale, which applies afterward and can "
    "change the interval. This affects granular playback and Beads wavetable "
    "grains, not the delay pitch, the continuous oscillator, Plaits or "
    "Spectral; in the wavetable synth Recent notes plays as Free.",
    "Attacks: Snap moves each new grain's start back to the nearest earlier "
    "recorded hit within a tenth of a second, if there is one; TIME still "
    "scans, so it does not slice "
    "the buffer. Hits are found while recording, so turn Attacks on before "
    "freezing. Snap and trigger also starts a grain on each hit, on top of "
    "DENSITY's grains, frozen or not. Granular playback only.",
    "Delay mode: Auto (Stock) switches to delay with SIZE fully CW; "
    "Disabled stays granular. Wide/smooth filter keeps the switch and adds a "
    "neutral, unfiltered zone around the middle of the delay filter "
    "(SIZE attenurandomizer plus SIZE CV), with no resonant boost. The "
    "wavetable synth is unaffected.",
    "Clouds-style changes the reverb character and, until a diffusion "
    "amount is set with [A]+REVERB, adds grain diffusion. Switching briefly "
    "fades the sound and clears the tail.",
    "A Hygrostat profile can make DRY/WET bring the grains in more gently "
    "([Mix law](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#mix-law)) and reverb only the grains, before "
    "DRY/WET, as on Clouds ([Reverb input](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#reverb-input)); "
    "fully dry then has no reverb.",
    "Hygrostat can divide OUT R's grain gates by 2, 4, 8 or 16, keeping "
    "the first gate and the original pulse width "
    "([Grain trigger output](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#grain-trigger-output)). Grain "
    "timing and audio stay unchanged; delay, spectral and synths keep "
    "their stock output.",
    "Hygrostat's Mix law Send keeps dry at its fully dry level. DRY/WET "
    "sets each new grain's level; at zero no new grains start, while "
    "existing grains and reverb finish. Recording continues. Granular "
    "only ([Mix law](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#mix-law)).",
    "A Hygrostat profile can trim synth audio to half, quarter or eighth "
    "level, keeping input gain and OUT R triggers unchanged "
    "([Synth output level](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#synth-output-level)). "
    "There is no panel gesture.",
    "Grain stealing follows the 2021 and 2024 firmware by default; a "
    "Hygrostat profile can choose the 2026 source's instead "
    "([Grain stealing](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#grain-stealing)).",
    "In delay, a Hygrostat profile can give FEEDBACK a unity notch for "
    "sound on sound ([Delay feedback](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#delay-feedback)) and make "
    "DENSITY crossfade to a new delay time instead of bending the pitch "
    "([Delay time](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#delay-time)).",
    "On page 5, choose where the resonator sits in the signal path. "
    "Material and Ring time can be set with the resonator Off or in an "
    "engine without one; they take effect once a resonator plays. In "
    "Chord, each new grain strikes one of three voices at its own pitch "
    "([Resonator](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/FEATURES.md#resonator)).",
    "Frozen feedback Evolving runs frozen grains, or frozen delay "
    "slices in delay mode, through a slowly moving all-pass loop; "
    "FEEDBACK sets how far they drift. Its timing is set in samples for "
    "48 kHz, so at 32 and 24 kHz the drift, the fade-in and the loop's "
    "echoes are 1.5 and 2 times slower.",
    "Processor Spectral: Clouds' spectral processing replaces the grains. "
    "TIME picks the stored spectrum, SIZE warps it, SHAPE quantizes it and "
    "PITCH shifts it (following the pitch scale). DENSITY sets how quickly "
    "the spectrum is renewed, and scrambles its phases towards either end. "
    "Holding SEED glitches it; FREEZE holds it. There is no grain "
    "diffusion, stereo width, monophonic grains, Evolving, Attacks, Random "
    "pitch steps, TIME Scan, delay mode, buffer trim, FREEZE autosave or "
    "wavetable synth; the R gate follows the grain clock DENSITY would set. "
    "The new processor takes over when the page closes and FREEZE is off. "
    "A frozen buffer saved to flash comes back with Granular.",
    "Processor Oliverb is Parasites' Oliverb adapted for Beads, a pitch-shifting "
    "reverb. As in Parasites, high DENSITY can self-oscillate; FREEZE is the "
    "hold. TIME sets "
    "pre-delay, SIZE sets tank size, PITCH shifts the feedback by "
    "up to two octaves each way. DENSITY and DENSITY CV set decay. SHAPE sweeps "
    "from low-pass to high-pass through noon. The Diffusion setting and assigned Diffusion CV "
    "set diffusion, with noon as the default. TIME, SIZE, PITCH and SHAPE "
    "attenuverters set signed CV depth. Unpatched, the controls stay steady.",
    "In Oliverb, DRY/WET crossfades, FEEDBACK sets modulation rate and "
    "REVERB sets modulation depth. Assign CV can still reach those knobs. "
    "FREEZE mutes the reverb input, sets loop gain to one and opens the "
    "damping filters. Pitch shift and modulation continue. SEED has no audio "
    "effect, and OUT R is silent in gate mode.",
    "Oliverb and Abyss keep the Granular settings for when Granular "
    "returns: Reverb character, Pitch scale, Synth and Synth start, "
    "Frozen feedback, Delay mode, Random pitch steps, Attacks, SEED "
    "latch and the page-5 resonator settings can still be edited there "
    "but have no effect in them. The resonator settings also do nothing "
    "in Spectral and the synths.",
    "Oliverb always runs at Parasites' 32 kHz. In Oliverb the quality sets "
    "input clipping and the quality to return to, and its LED shows the "
    "selected quality; changing it keeps the tail. Release FREEZE to change "
    "Processor or quality. The shared reverb tail resets at handoff. "
    "Returning from Oliverb keeps a suspended recording when its engine, "
    "quality and input channel count still match. See [Abyss](https://github.com/insolentconstruct/eurorack/blob/drizzlet/beads/build/docs/ABYSS.md) "
    "for its controls.",
    "If a Hygrostat profile assigns Processor to [A]+SEED or [A]+FREEZE, "
    "hold [A] and press the assigned button to switch to Spectral. Repeat "
    "to return to the previous engine. After booting into Spectral, the "
    "shortcut returns to Granular. Each selection saves. Once the new "
    "engine is ready, [A] shows its Processor colour, then returns to "
    "quality. Two red flashes signal a refused switch, for example while "
    "FREEZE is held or an engine is switching. During Plaits or Rings "
    "play, [A]+FREEZE still steps the bank or polyphony.",
    "Synth Plaits plays six Plaits voices instead of the wavetable "
    "synth: FEEDBACK picks one of the eight models in the current bank, "
    "TIME, SIZE and SHAPE set "
    "HARMONICS, TIMBRE and MORPH, DRY/WET sets the decay and FREEZE "
    "sustains, except for models with their own envelope. With DENSITY at "
    "noon and SEED unpatched the last voice drones until SEED plays a "
    "note. The models in each bank are listed in the README's \"Plaits "
    "synth\" section.",
    "Synth Rings, with the Rings synth installed, plays Rings' resonator. "
    "While it plays, hold [A] and press FREEZE to step its polyphony: one, "
    "two or four voices ([A] flashes green, yellow or red).",
    "Synth start Manual: the synth never starts by itself. It needs both "
    "audio inputs unpatched and FREEZE off: hold the quality button [A] for "
    "about a second and a half and release it to start or stop it. Patching "
    "an input stops it once FREEZE is off.",
    "Limiter Off lets loud peaks clip.",
    "Stereo width is not on the pages: hold [A] and turn DRY/WET, then "
    "release [A] to save. Fully CCW is Stock; turn clockwise to spread the "
    "grains wider, up to a full random spread fully CW. New grains take the "
    "new width; the Plaits drone and Rings follow it while they sound. When width is on, short presses of [M] add WIDTH after "
    "the three mix destinations of the assignable CV input (7); all three "
    "mix LEDs pulse together for WIDTH.",
]


# (title, text, shorter text for the printable guide)
GESTURES = [
    (
        "Monophonic grains",
        "Hold the quality button [A], then press SEED [C] to toggle. Best "
        "with the first two SHAPE settings (square and decay). The [A] LED "
        "is dimmed while on. Only Granular and the wavetable synth play it; "
        "elsewhere [A] flashes red twice and the setting stays.",
        "Hold [A], press SEED [C]. Suits square and decay shapes.",
    ),
    (
        "Buffer trim",
        "By default, hold [A] and press FREEZE [B] to start a fresh recording "
        "window and clear the FREEZE latch in Granular. In Spectral, Oliverb "
        "and Abyss, FREEZE stays as it was and [A] flashes red twice. "
        "During Plaits or Rings play, this chord steps banks or polyphony. "
        "Otherwise it runs the profile's action.",
        "Hold [A], press FREEZE [B]. Trim clears the latch in Granular. "
        "Two red flashes mean FREEZE stays as it was. During Plaits or "
        "Rings play, steps banks or polyphony.",
    ),
    (
        "Plaits banks",
        "With the Plaits synth playing, FEEDBACK selects one of eight models "
        "and [A]+FREEZE [B] steps through the installed banks. The factory "
        "banks cycle green, red and yellow. [A] shows the bank colour and "
        "FREEZE stays as it was.",
        "In Plaits play, hold [A], press FREEZE [B] to step banks.",
    ),
    (
        "Stereo width",
        "Hold [A] and turn DRY/WET; fully CCW is Stock. The [A] LED shows "
        "the width as a meter; releasing [A] saves it. Once on, [M] can "
        "route CV to it (all three mix LEDs pulsing).",
        "Hold [A], turn DRY/WET; fully CCW is Stock. [M] can route CV to it.",
    ),
    (
        "Manual gain",
        "Hold [A] and turn FEEDBACK to set the input gain by hand; the [A] "
        "LED shows it as a meter. With an input patched, holding [A] for "
        "1.5 s and releasing it returns to automatic gain.",
        "Hold [A], turn FEEDBACK. With an input patched, a long [A] press "
        "returns to automatic.",
    ),
    (
        "Grain diffusion",
        "Hold [A] and turn REVERB; fully CCW is none. Once set, [M] can "
        "route CV to it (REVERB LED pulsing) in Granular and Oliverb; "
        "the synths and Spectral skip it. A target chosen there stays "
        "when you change engine, and is idle where diffusion isn't "
        "played (delay mode, Spectral, Abyss and the synths).",
        "Hold [A], turn REVERB; fully CCW is none. [M] can route CV to it.",
    ),
    (
        "Wavetable synth (Manual)",
        "With Synth start on Manual, both inputs unplugged and FREEZE off, "
        "hold [A] for about a second and a half and release it to start or "
        "stop it.",
        "Synth start Manual, no inputs, FREEZE off: hold [A] 1.5 s, release.",
    ),
]
WARNING = (
    "Don't hold SEED while powering on: it resets all settings to defaults "
    "(calibration is kept)."
)


def instructions(lines):
    hold = CONSTANTS["kOptionsHoldTime"] / 1000
    assert hold == 3, "Update the spoken hold time"
    return [line.format(hold="3 seconds") for line in lines]


def lit_leds(led):
    """Mix LEDs named by a page's LED column."""
    return KNOBS if led == "all three" else led.split(" and ")


def page_leds(knobs):
    led = next(iter(knobs.values()))[0]["LED"]
    return led + (" LEDs" if len(lit_leds(led)) > 1 else " LED")


def markdown(rows, pages):
    out = [
        "<!-- Author: Insolent Construct. Generated by options_guide.py. -->",
        "# Drizzlet hidden options",
        "",
        "**TL;DR:** Open options with the CV-assign button [M], below the FEEDBACK [J] knob, choose a page, then turn "
        "a mix knob.",
        "",
        "[Printable guide](options-guide.svg) · [Phone "
        "guide](options-guide-mobile.svg)",
        "",
        "## Steps",
        "",
    ]
    out += [f"{i}. {step}" for i, step in enumerate(instructions(STEPS), 1)]
    out += [
        "",
        *instructions(NOTES),
        "",
        CUSTOM_PAGES,
        "",
        "The quality LED [A] shows the setting value: steady, slow blink, "
        "fast blink or two pulses; "
        "colours are named below.",
    ]
    for page, knobs in pages.items():
        out += [
            "",
            f"## Page {page} — {page_leds(knobs)} pulsing",
            "",
            "| Knob | Setting | Values left to right | [A] LED per value |",
            "|---|---|---|---|",
        ]
        for knob, values in knobs.items():
            setting = values[0]["setting"]
            shown = values[:2] if setting == "Pitch scale" else values
            names = [r["value"] for r in shown]
            leds = [indication(r) for r in shown]
            if setting == "Not used yet":
                names, leds = ["—"], ["—"]
                setting = "Not used yet"
            if setting == "Pitch scale":
                names += ["Scale"]
                leds += ["see scale list"]
            out.append(
                f"| {knob} | {setting} | {' / '.join(names)} | "
                f"{' / '.join(leds)} |"
            )
        notes = [f"**{v[0]['setting']}:** {CARD_NOTES[v[0]['setting']]}"
                 for v in knobs.values() if v[0]["setting"] in CARD_NOTES]
        if notes:
            out += ["", *notes]
        if page == "1":
            out += ["", "Scale (tap SEED to step through):", ""]
            out += [
                f"- {r['value']}: {indication(r)}"
                for r in knobs["FEEDBACK"][2:]
            ]
    out += ["", "## Other gestures", ""]
    out += [f"- **{title}:** {text}" for title, text, _ in GESTURES]
    out += ["", f"**Warning:** {WARNING}"]
    out += ["", "## Details", ""]
    out += [paragraph + "\n" for paragraph in DETAILS]
    return "\n".join(out)


class Drawing:
    def __init__(self):
        self.items = []

    def text(
        self,
        x,
        y,
        value,
        size=15,
        weight="normal",
        colour="#222",
        anchor="start",
    ):
        self.items.append(
            (
                f'<text x="{x}" y="{y}" font-size="{size}" '
                f'font-weight="{weight}" fill="{colour}" '
                f'text-anchor="{anchor}">{escape(value)}</text>'
            )
        )

    def lines(self, x, y, value, columns):
        for line in textwrap.wrap(value, columns):
            self.text(x, y, line)
            y += 21
        return y

    def circle(self, x, y, r, colour="white", pattern=""):
        dash = (
            ' stroke-dasharray="6 4"'
            if pattern.startswith("slow")
            else (
                ' stroke-dasharray="1 3"' if pattern.startswith("fast") else ""
            )
        )
        self.items.append(
            f'<circle cx="{x}" cy="{y}" r="{r}" fill="{colour}" '
            f'stroke="#333" stroke-width="2"{dash}/>'
        )
        if pattern.startswith("2 "):
            self.circle(x - 4, y, 1, "#222")
            self.circle(x + 4, y, 1, "#222")

    def arc(self, x, y, a, b, band=False):
        def point(t):
            angle = math.radians(135 + 270 * t)
            return x + 37 * math.cos(angle), y + 37 * math.sin(angle)

        x1, y1 = point(a if band else a + 0.012)
        x2, y2 = point(b if band else b - 0.012)
        self.items.append(
            (
                f'<path d="M {x1:.3f} {y1:.3f} A 37 37 0 '
                f'{int(b - a > .6667)} 1 {x2:.3f} {y2:.3f}" '
                f'fill="none" stroke="{"#aaa" if band else "#555"}" '
                f'stroke-width="{8 if band else 3}"/>'
            )
        )

    def card(self, x, y, width, rows, mobile_card=False, title=None):
        if rows[0]["setting"] == "Not used yet":
            self.text(
                x, y, rows[0]["knob"] + ": Not used yet", colour="#737373"
            )
            return 26
        title = title or f'{rows[0]["knob"]}: {rows[0]["setting"]}'
        self.text(x, y, title, 17, "bold")
        cx, cy = x + width / 2, y + 72
        self.circle(cx, cy, 22)
        self.items.append(
            f'<path d="M {cx} {cy} v -16" stroke="#222" stroke-width="2"/>'
        )
        labels = []
        for a, b, value in zones(rows):
            self.arc(cx, cy, a, b)
            angle = math.radians(135 + 270 * ((a + b) / 2))
            lx, ly = cx + 53 * math.cos(angle), cy + 53 * math.sin(angle)
            anchor = (
                "end"
                if lx < cx - 15
                else "start" if lx > cx + 15 else "middle"
            )
            self.text(round(lx, 2), round(ly + 5, 2), value, 15, anchor=anchor)
            labels.append(ly + 5)
        for a, b in zone_bands(rows):
            self.arc(cx, cy, a, b, True)
        # Leave room for a zone label low on the dial (width's Stock).
        base = max(y + 117, y + math.ceil(max(labels) - y) + 26)
        pitch = rows[0]["setting"] == "Pitch scale"
        for index, row in enumerate(rows):
            if pitch and index == 2:
                self.text(
                    x, base, "Scale (tap SEED to step through):", 15, "bold"
                )
                base += 26
            self.circle(
                x + 9, base - 5, 8, COLOURS[row["colour"]], row["pulse"]
            )
            label = row["value"]
            if mobile_card:
                self.text(x + 25, base, label, 15)
                self.text(
                    x + 25, base + 19, indication(row), 15, colour="#555"
                )
            else:
                self.text(x + 25, base, label, 15)
                self.text(
                    x + width - 3,
                    base,
                    indication(row).replace(" blink", ""),
                    15,
                    colour="#555",
                    anchor="end",
                )
            base += 44 if mobile_card else 21
        note = CARD_NOTES.get(rows[0]["setting"])
        if note and mobile_card:
            self.text(x, base, note, 15, "bold", COLOURS["red"])
            base += 26
        return base - y

    def gestures(self, x, y, columns, short=False, gap=10, part=None):
        """Gesture list in one column; the printable uses the short texts,
        shows stereo width and manual gain on page 1 (part "page") and
        splits the rest in two parts."""
        listed = [g for g in GESTURES if not short or g[0] != "Stereo width"
                  and (g[0] in PAGE_GESTURES) == (part == "page")]
        if part in (0, 1):
            half = (len(listed) + 1) // 2
            listed = listed[:half] if part == 0 else listed[half:]
        if part in (None, 0):
            self.text(x, y, "OTHER GESTURES", 20, "bold")
        y += 30
        for title, text, brief in listed:
            if part == "page":
                title = OFF_PAGES + title
            self.text(x, y, title, 16, "bold")
            y = self.lines(x, y + 22, brief if short else text, columns) + gap
        return y

    def warning(self, x, y, width, columns):
        lines = textwrap.wrap(WARNING, columns)
        box = 21 * len(lines) + 12
        self.items.append(
            f'<rect x="{x - 8}" y="{y}" width="{width + 16}" '
            f'height="{box}" rx="6" fill="#fdf0f0" stroke="{COLOURS["red"]}" '
            'stroke-width="3"/>'
        )
        for i, line in enumerate(lines):
            self.text(x, y + 22 + 21 * i, line, 15, "bold", COLOURS["red"])
        return y + box

    def compact_gestures(self, x, y, titles, heading=False):
        if heading:
            self.text(x, y, "OTHER GESTURES", 20, "bold")
            y += 24
        for title in titles:
            brief = next(g[2] for g in GESTURES if g[0] == title)
            if title == "Wavetable synth (Manual)":
                self.text(x, y, title, 15, "bold")
                y = self.lines(x, y + 21, brief, 43) + 2
            else:
                y = self.lines(x, y, title + ": " + brief, 43) + 2
        return y

    def marker(self, x, y, led):
        """Mix LEDs on the title line: filled is pulsing."""
        single = len(lit_leds(led)) == 1
        for knob, label, width in zip(KNOBS, ("F", "D/W", "R"), (10, 31, 11)):
            self.text(x, y, label, 15)
            lit = knob in lit_leds(led)
            self.circle(x + width + 11, y - 5, 7, "#222" if lit else "white")
            x += width + 40
            if lit and single:
                self.text(x - 16, y, "pulsing", 15, colour="#555")
                x += 56
        if not single:
            self.text(x - 16, y, "pulsing", 15, colour="#555")

    def panel(self, x, y, scale):
        """To-scale top of the panel from panel_geometry.tsv; returns height.

        scale is pixels per PostScript point of the panel file (1 mm is 2.83
        points). Controls the options pages use are drawn heavy and labelled
        by name; the others stay light with only their manual letter.
        """
        mm = scale * 72 / 25.4
        x0 = x + 85
        top, bottom = PANEL_CROP_MM
        y0 = y + 24
        width = PANEL_SIZE_MM[0] * mm
        height = (bottom - top) * mm

        def at(item):
            return x0 + item["x"] * mm, y0 + (item["y"] - top) * mm

        self.text(x, y, "FIND THE CONTROLS", 17, "bold")
        self.text(x + 205, y, "to scale", 15, colour="#555")
        self.items.append(
            f'<rect x="{x0:.1f}" y="{y0:.1f}" width="{width:.1f}" '
            f'height="{height:.1f}" fill="#f6f5f0"/>'
        )
        for yy in (y0, y0 + height):
            self.items.append(
                f'<line x1="{x0 - 4:.1f}" y1="{yy:.1f}" '
                f'x2="{x0 + width + 4:.1f}" y2="{yy:.1f}" stroke="#aaa" '
                'stroke-width="1.5" stroke-dasharray="5 4"/>'
            )
        for xx in (x0, x0 + width):
            self.items.append(
                f'<line x1="{xx:.1f}" y1="{y0:.1f}" x2="{xx:.1f}" '
                f'y2="{y0 + height:.1f}" stroke="#aaa" stroke-width="2"/>'
            )
        for item in PANEL_GEOMETRY:
            if not top <= item["y"] <= bottom or item["kind"] in (
                "jack",
                "mount",
            ):
                continue
            cx, cy = at(item)
            r = item["d"] * mm / 2
            used = (item["letter"], item["kind"]) in PANEL_USED
            stroke = "#222" if used else "#aaa"
            weight = 2 if used else 1.5
            if item["kind"] == "button":
                self.items.append(
                    f'<rect x="{cx - r:.1f}" y="{cy - r:.1f}" '
                    f'width="{2 * r:.1f}" height="{2 * r:.1f}" rx="4" '
                    f'fill="white" stroke="{stroke}" stroke-width="{weight}"/>'
                )
            elif item["kind"] == "led":
                self.items.append(
                    f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{r:.1f}" '
                    f'fill="{"#222" if used else "none"}" stroke="{stroke}" '
                    f'stroke-width="{weight}"/>'
                )
            else:
                self.items.append(
                    f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{r:.1f}" '
                    f'fill="{"white" if used else "none"}" '
                    f'stroke="{stroke}" stroke-width="{weight}"/>'
                )
                if not used:
                    self.text(
                        f"{cx:.1f}", f"{cy + 5:.1f}", item["letter"], 15,
                        colour="#666", anchor="middle",
                    )
        for key, lines, side in PANEL_LABELS:
            item = next(i for i in PANEL_GEOMETRY if i["key"] == key)
            cx, cy = at(item)
            r = item["d"] * mm / 2
            if side == "below":
                for i, line in enumerate(lines):
                    self.text(
                        f"{cx:.1f}", f"{cy + r + 17 + 17 * i:.1f}", line, 15,
                        "bold", anchor="middle",
                    )
                continue
            left = side == "left"
            edge = x0 - 8 if left else x0 + width + 8
            for i, line in enumerate(lines):
                self.text(
                    f"{edge:.1f}",
                    f"{cy - 2 + 17 * i:.1f}",
                    line,
                    15,
                    "normal",
                    anchor="end" if left else "start",
                )
            self.items.append(
                f'<line x1="{edge + (3 if left else -3):.1f}" '
                f'y1="{cy:.1f}" x2="{cx + (-r if left else r):.1f}" '
                f'y2="{cy:.1f}" stroke="#222" stroke-width="1"/>'
            )
        return 24 + height

    def legend(self, x, y):
        self.text(x, y, "READ THE [A] LED", 17, "bold")
        for i, (label, pattern) in enumerate(
            (
                ("steady", "steady"),
                ("slow blink", "slow"),
                ("fast blink", "fast"),
                ("two pulses", "2 "),
            )
        ):
            yy = y + 35 + i * 37
            self.circle(x + 13, yy - 5, 12, "white", pattern)
            self.text(x + 36, yy, label, 16)
        self.text(x, y + 188, "Colours: green / yellow / red", 15)


SVG_HEADER = """<svg xmlns="http://www.w3.org/2000/svg" {physical}
 viewBox="0 0 {width} {height}" role="img" aria-labelledby="title desc">
<title id="title">Drizzlet hidden options guide</title>
<desc id="desc">Five pages of mix knob settings with quality LED [A] colour and blink
indications. Full text version in OPTIONS.md.</desc>
<metadata>Author: Insolent Construct</metadata>
<rect width="100%" height="100%" fill="white"/>
<g font-family="sans-serif" fill="#222">
"""


def svg(pages, mobile=False):
    d = Drawing()
    width = 390 if mobile else 1100
    margin = 22 if mobile else 35
    columns = 43 if mobile else 46
    d.text(margin, 35, "Drizzlet Hidden Options", 24, "bold")
    y = 70 if mobile else 55
    for i, line in enumerate(instructions(STEPS if mobile else PRINT_STEPS), 1):
        y = d.lines(margin, y, f"{i}. {line}", columns) + 3
    print_notes = [
        "Wait 1 s after edits before closing or powering off. "
        "Slow red [A] can follow a failed save or show 15% LED brightness.",
        "Take over: move a knob more than a tenth of its travel.",
    ]
    for note in instructions(NOTES if mobile else print_notes):
        y = d.lines(margin, y, note, columns)
    if mobile:
        y += d.panel(margin, y + 15, 1.0) + 52
        d.legend(margin, y)
        y += 235
        y = d.gestures(margin, y, 43) + 5
        y += d.card(margin, y + 15, width - 2 * margin, WIDTH_ROWS, True) + 30
        y = d.warning(margin, y, width - 2 * margin, 43) + 35
    else:
        panel_height = d.panel(margin + 370, 20, 1.0)
        d.legend(margin + 745, 70)
        y = math.ceil(max(y + 8, 20 + panel_height + 16))
    for page, knobs in pages.items():
        d.text(margin, y, f"PAGE {page}", 20, "bold")
        d.marker(margin + 100, y, next(iter(knobs.values()))[0]["LED"])
        if not mobile:
            for rows in knobs.values():
                if rows[0]["setting"] in CARD_NOTES:
                    d.text(width - margin, y, rows[0]["setting"] + ": " +
                           CARD_NOTES[rows[0]["setting"]].lower(), 15,
                           "bold", COLOURS["red"], "end")
        # Print pages sit a little closer to fit Letter.
        y += 34 if mobile else 31
        if mobile:
            for knob in KNOBS:
                y += (
                    d.card(margin, y, width - 2 * margin, knobs[knob], True)
                    + 20
                )
        else:
            heights = [
                d.card(margin + i * 330, y, 315, knobs[k])
                for i, k in enumerate(KNOBS)
            ]
            if page == "1":
                heights[1] += 16 + d.card(
                    margin + 330, y + heights[1] + 16, 315, WIDTH_ROWS,
                    title=OFF_PAGES + "[A] + DRY/WET"
                )
                heights[2] = d.compact_gestures(
                    margin + 660, y + heights[2] + 16,
                    ("Manual gain", "Monophonic grains", "Buffer trim")
                ) - y
            if page == "4":
                heights[0] = d.compact_gestures(
                    margin, y + heights[0] + 16, ("Grain diffusion",), True
                ) - y
                heights[1] = d.compact_gestures(
                    margin + 330, y + heights[1] + 16,
                    ("Wavetable synth (Manual)",)
                ) - y
                heights[2] = d.warning(
                    margin + 660, y + heights[2] + 14, 315, 34
                ) - y
            y += max(heights) + 1
    y -= 16
    for line in textwrap.wrap(
        "Author: Insolent Construct • Control sketch • " + ATTRIBUTION,
        41 if mobile else 140,
    ):
        y += 21
        d.text(margin, y, line, 15)
    height = y + 30
    if mobile:
        physical = f'width="390" height="{height}"'
    else:
        # Scaled to fit one Letter page, centred.
        if 190 * height / width >= 253.9:
            fitted = math.ceil(height * 190 / 253.9)
            shift = (fitted - width) // 2
            d.items.insert(0, f'<g transform="translate({shift} 0)">')
            d.items.append("</g>")
            width = fitted
        print_height = 190 * height / width
        physical = f'width="190mm" height="{print_height:.2f}mm"'
    assert (
        mobile or print_height < 254
    ), f"Exceeds Letter-safe print area: {height}x{width}"
    return SVG_HEADER.format(physical=physical, width=width, height=height) + (
        "\n".join(d.items) + "\n</g>\n</svg>\n"
    )


def generate(data):
    rows, pages = read_tsv(data)
    return {
        "OPTIONS.md": markdown(rows, pages),
        "options-guide.svg": svg(pages),
        "options-guide-mobile.svg": svg(pages, True),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output-dir", type=Path, default=Path(__file__).resolve().parents[1] / "docs"
    )
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for name, data in generate(sys.stdin.read()).items():
        (args.output_dir / name).write_bytes(data.encode("utf-8"))


if __name__ == "__main__":
    main()
