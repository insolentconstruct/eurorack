# Changelog

Put new changes under an `## Unreleased` heading. For a release, replace it with a dated heading.

## Unreleased

- Shakers no longer breaks down when a ringing voice gets a new note: its
  resonators could grow without bound (#640). A fixed note sounds as before.

- Manual delay toggle is back, now with an [A] light: [A] breathes its
  quality colour while the chord holds the delay (Hygrostat, #309).
- A knob catching up no longer jumps when calibration or a button chord
  releases knobs that were not held.
- Abyss with FEEDBACK (Gravity) fully CW no longer goes silent on a sustained
  input. The cut after the swell, and the swell's start, now stop 20 dB down
  instead of at silence (#618). Gravity's depth is now smoothed, so moving it
  does not step the level.
- Prototype, off by default: a profile can replace the six Plaits voices
  with one voice recorded by the grains in mono Sunny tape (feature 61,
  [Voice into grains](docs/FEATURES.md#voice-into-grains)). SHAPE plays its
  TIMBRE and PITCH its root. Its CPU use is not measured on a module.
- A frozen-buffer backup is read back and checked before it is marked
  saved. One that reads back wrong is not marked saved and is written again
  at the next freeze; the LEDs do not show this. The check is
  one more CRC pass in the main loop, about 15 to 40 ms per backup
  (estimated).
- Known limit: a FREEZE gate that drops and rises again while the backup is
  being checked or marked saved is not seen. The recording stays marked
  saved and no new backup starts until the next release, so after a power
  cut the module starts with the recording from before that gap (#552).
- Autosave no longer counts the time spent in Oliverb or a synth: a FREEZE
  that arrives as the grains return waits the full delay, and no longer
  erases the saved recording at once.
- A button or gesture flash that starts exactly as the millisecond counter
  wraps (after 49.7 days of power) now shows, and a new flash is never
  drawn for a tick with the last one's timing (#592).
- **Behaviour change:** a knob held again with [A] or [M] and turned before
  it has caught up with its parameter keeps the value being played and
  catches up from where the knob now is. Before, as in the original
  firmware, the next turn jumped to where the knob was when it was held:
  after setting manual gain with [A] and [M], a second hold could make
  feedback jump (#586).
- Plaits synth: the drone at DENSITY noon with SEED unpatched is gone. Noon
  plays no new notes, as on the granular processor; notes already sounding
  decay (square-wave chords, which have no decay, hold), and a SEED press
  still plays one. String and modal lose their
  dust-excited sound with it, which patches built on the drone will miss.
- A refused manual synth start (FREEZE on, or outside Granular) no longer
  resets the manual gain to automatic or writes flash, and [A] flashes red
  twice (#583).
- OUT R now holds short Sync and Add gates, and Snap and trigger gates in
  Granular, longer (#581).
- Holding [A] and pressing FREEZE or SEED again repeats the [A] action, as
  in the original firmware: Rings polyphony, the Plaits bank and the other
  actions no longer need [A] released and held again between presses.
  Releasing [A] afterwards does nothing.
- Plaits synth: TIME, SIZE and SHAPE and their CVs now change every note
  while it sounds, and PITCH and its CV the newest note; earlier notes keep
  their pitch and every note keeps its random offsets (#572). Patches that
  relied on a note holding its settings sound different. Some models
  read a control only when a note starts, and Speech, LPC Words and Shakers
  notes keep TIME; eight models keep their note's pitch and Wave Scan its SIZE. Older notes of six costly models keep
  their settings. DETAILS.md lists every model.
- New option **Bandwidth**, stock by default: **Grains too** brings delay
  mode's low-pass/high-pass to the grains, on the SIZE attenurandomizer while
  SIZE CV is unpatched. The knob then no longer randomizes SIZE or pan; with
  SIZE CV patched it works as stock (#413).
- In delay mode, a clock patched into SEED sets the delay time with the
  SEED latch on Sync or Add too, as with it Off (#574). Before, they ran
  on DENSITY's free time. Only Ignore does that now. This changes how
  patches latched on Sync or Add sound.
- The TIME, SIZE, SHAPE and PITCH attenurandomizers in Abyss move their
  settings slowly and at random, as in the Plaits drone, instead of drawing
  a new value every 0.25 ms (#569). With CV patched, counter-clockwise does
  the same; clockwise is unchanged. Drift depth is now smoothed and decay
  ramps over each block, so neither steps the level; the drift rate still
  changes once per block (#615). PITCH stays within its
  range when the knob and random movement add up.
- The TIME, SIZE and SHAPE attenurandomizers in the Rings synth move their
  settings slowly and at random, as in the Plaits drone, instead of drawing
  a new value every 0.25 ms (#570). With CV patched, counter-clockwise does
  the same; clockwise is unchanged. All three settings are smoothed as Rings
  smooths its own controls (about 50 ms).
- Shakers no longer reads outside its pitch table when a custom scale with
  a very long period rounds PITCH far past its usual range.
- Custom profiles can let REVERB reach fully wet (Reverb full wet, #38). Off
  by default; the sound is unchanged without it. It covers the granular
  processor, delay, Spectral and all three synths.
- The Rings synth no longer ignores the PITCH attenurandomizer: as on the
  Plaits synth, it gives each note its own random pitch, whether or not PITCH
  CV is patched, and Pitch scale snaps the result. PITCH CV stays 1 V/octave.
  Known limit: as in stock Rings, a new note can retune a voice still ringing.
  Known issue: high up, some Rings models fall silent, as in Mutable
  Instruments' Rings (#620), and at the very top the FM voice can alias.
  A note that the scale puts past Rings' range
  plays the end of the range, which can be off the scale: slightly with a
  built-in scale, possibly by much more with a wide-stepped custom one.
- In Spectral, FEEDBACK raises the reverb while FREEZE holds a spectrum, as
  on Clouds; it did nothing before. The extra reverb follows the freeze
  envelope: after release it fades over several seconds, heard later when
  REVERB is high, as their sum stops at maximum. With REVERB at maximum, or
  never frozen, the sound is unchanged while REVERB stays still. REVERB
  moves in Spectral are now smooth: the reverb's decay ramps over each block
  instead of stepping (#576).
- The grain interval stays in range after hours without a grain, so the
  first grain after 12 hours or more steals like any other after a long
  pause, in the granular processor and the synth (#504). About 20
  instructions per granular audio block, none per sample.
- Releasing FREEZE while the supply is too low to save is now also kept
  for later when the supply dips only during the settings write itself. The
  save is tried again 10, 20 and 40 s later while FREEZE is released, in
  synth mode, Spectral, Oliverb and Abyss too. A brief dip during a
  settings write no longer stops later settings writes until power-up
  (#510).
- A restored frozen recording in Clean tape or Vintage digital keeps its
  last frame, and every restored recording gets back the copy of its first
  frames past the end, so reads across the end of the buffer no longer
  glitch until FREEZE is released (#514).
- Frozen delay slices longer than about a second no longer invert their
  envelope near full SHAPE (#515).
- Long delay slices also end at zero gain near full SHAPE, so the restart
  no longer clicks: the slice envelope follows the sample count. Other
  slices change by at most 1.2e-4 (about -78 dBFS) (#520).
- A knob converter that never calibrates no longer stops the start-up:
  after three attempts its knobs read as centred (#516).
- The monophonic and overwrite reserve cues dim the quality LED as stock again;
  the measured curves apply to brightness only (#240).

## 2026.12.12 (tag `drizzlet-2026.12.12`, release candidate 2 "Haar")

- Oliverb always runs at Parasites' 32 kHz, as Parasites does, whatever the
  quality. At 24 and 48 kHz its rescaled tank held some shimmer tails that
  Parasites lets die away, and let some of Parasites' held tails decay; both
  now follow Parasites. High DENSITY still self-oscillates where Parasites
  does, and FREEZE is the hold. In Oliverb the quality sets input clipping
  and the quality to return to, its LED shows the selected quality, and a
  quality change keeps the tail (#420).
- The delay-mode SEED latch fade is on in the factory profile; a profile
  can still switch at once, as stock (#183).
- Grains from SEED latch Sync or Add edges and from Snap and trigger hits no
  longer pan at random at DENSITY noon: with no randomness they play centred,
  as a regular clock does (#438).
- Plaits, Rings, Spectral and the resonator hold a quantized note through CV
  noise at a scale midpoint, with Braids' hysteresis (#441).
- Recent notes ignores CV noise during glides: steady glides of 0.13 semitone
  per second or faster count only where they stop (#243).
- Changing the gain ceiling while playing ramps the gain instead of
  stepping it (#446).
- The trigger divider keeps its interval arithmetic in range after hours
  without a SEED edge (#451), and Plaits Speech no longer reads past its
  phoneme table on the last consonant (#452).
- The Rings resonator no longer reads past its damping table at full
  damping (#468).
- Grains stop after a fast SEED clock stops (#469), and plugging into SEED
  no longer fires a grain from an earlier gate (#475); together they add
  about 3 instructions per audio block. A fast clock that stops while SEED
  is unlatched, in delay mode, in Oliverb or in another synth no longer
  fires its old grains or notes on return, its timeout keeps running
  through a reverb change, and one that stops high no longer holds OUT R
  high (#491). About 3 more instructions per granular audio block, up to
  22 per silent transition block.
- Snap hears the first attack after FREEZE is released (#471). The attack
  detector keeps running while frozen: about 290 more instructions per
  frozen block with Snap, as Snap and trigger already spent.
- Stereo Spectral freezes both channels at the same hop: each frame keeps
  the controls it was ready with, and both channels transform the same
  frame (#480).
- Evolving frozen feedback's slower timing at 32 and 24 kHz is documented
  (#477).
- The Plaits drone follows Stereo width.

- A FREEZE press or gate that arrives as an engine, quality or media change
  finishes fading out now holds the change (#432).
- A pause for a same-rate handoff (a quality change at one rate, a Processor
  change, Plate or Bloom, a mono switch) lets the last queued fade blocks
  play out instead of cutting them (#456). Quality changes at one rate are
  now silent; changes between rates keep Beta 2's smaller converter-restart
  click, which Mutable Instruments also found unavoidable (#53).
- A live synth change clears the shared reverb tank instead of replaying the
  old tail out of order (#470).
- A reconfigure restarts the feedback resonator and the grain diffuser from
  silence (#474).
- Audio starts at power-up with the FREEZE gate high (#467).

- Two startup failures no longer leave [A] silently white (#112). A CV
  converter that never calibrates gives up after three tries, with the CV
  inputs read as 0 V. A crash after clock setup shows a steady red [A] with
  one mix LED per startup stage reached. The firmware clears the updater's
  white as soon as its interface starts, so steady white means the firmware
  never got that far.
- Buttons held at power-up start no panel gesture until released; SEED's
  settings reset still works, and with [A] also held it no longer turns on
  monophonic grains (#442).
- Keep presses that start during the storage warning suppressed until release,
  and accept quick re-presses after the warning (#423).
- [A] gestures and [A]+knob amounts whose options save is refused (a
  profile that failed to load, a low supply or a stuck mirror sector) blink
  [A] slowly red, as options pages do (#448).
- [A]+SEED after an [A]+knob edit writes State once (#443); an [M]+knob
  edit can no longer be undone by a save running at the same moment (#440).
- The Spectral refusal cue no longer covers the calibration rejection blink
  (#444), and LED cues no longer replay after 49.7 days powered (#445).
- [M] skips Stereo width in Oliverb and Spectral (#472), and diffusion in the
  synths and Spectral. [A]+SEED's monophonic grains are refused with the red
  double flash where they aren't played: Spectral, Oliverb, Abyss, Plaits
  and Rings. OPTIONS.md lists the settings Oliverb, Abyss and the synths
  keep but ignore (#478).
- With no playable synth, the Synth page keeps its value (#473).

- A power cut during any save that erases a flash sector no longer resets the
  settings or the Drizzlet options: each keeps its values from before the save
  or loads the new ones. Any record the erase would remove is kept first in
  the other settings sector or, if it can't take one, in a staging area after
  the frozen recording (#447, #453). After going back to stock, two rare cases
  can roll stock saves back when Drizzlet returns; see the README, Saved data.
- Power-up rewrites, when the supply allows, a settings sector whose
  States end at an unreadable word, which stock firmware would fault on
  after a downgrade (#482).
- When sector 14 was rebuilt for a staged options record and its blank first
  slot never programs, power-up no longer erases sector 14: the staged
  record still loads, and a later change that staging can't hold stays in
  RAM (#485).
- A first settings-sector State slot that never programs and still reads
  blank no longer erases the sector at every power-up or save: the State
  stays in the calibration's trailer and later saves stay in RAM until
  power-up (#488). A later slot that still refuses after one rewrite keeps
  State saves in RAM while it refuses, rather than erasing on each save.
- A frozen recording is restored only when its checksum validates, so a
  stock backup cut short no longer returns as a partial recording (#484).
  A recording frozen by stock firmware is not restored after upgrading.
- Releasing FREEZE after a buffer backup, finished or cut short, doubles
  how long FREEZE must stay engaged before the next backup starts, from 10 s up to 320 s; an on
  phase shorter than the wait skips the backup, so a slow LFO on FREEZE
  can erase the buffer sectors less often. A minute with FREEZE off, in a
  mode that makes backups, resets the wait (#476).
- Releasing FREEZE while the supply is too low to save is recorded once the
  supply recovers and backups run again, so the discarded recording isn't
  restored at power-up (#483).
- Spectral keeps playing through a flash erase instead of cutting out for a
  second or two (#439).
- The factory test's calibration is saved by the main loop rather than the
  interrupt that receives the request, so it can't cut into another save
  (#464). It replies 0 when that save is refused.
- A calibration rejected at its last step no longer reaches the CVs for a
  block; accepted values are copied in with interrupts masked (#481).

- Require zero open bugs and owner approval before publishing, and publish
  release candidates as GitHub pre-releases.
- The release gate ignores open bugs labelled `other-module`, such as a
  Peaks tuneup bug, and lists them in its summary.
- `make wav` refuses blob builds, whose update needs the sound region; use
  `build.sh OUTPUT_DIR --wav`.

## 2026.12.03 (tag `drizzlet-2026.12.03`, release candidate 1 "Rime")

- Known issue: with DENSITY at maximum decay, some Oliverb tails sustain after the input stops, even with FREEZE off. It depends on sample rate and pitch shift (#420).
- Spectral uses the Clouds feedback curve and plays closer to Granular's level across all qualities. FREEZE feedback smoothing follows the same timing at every sample rate.
- Live synth changes fade out and back in, including when the voice bank is reused.
- Page 2 Reverb character adds Plate and Bloom.
- At 48 kHz, the 16-partial Feedback resonator feeds Bloom's tank and onset detector while the recording bypasses the tail.

- Custom profiles can reduce TIME CV sensitivity to one eighth (#39).
- A custom profile can assign Manual delay toggle to [A]+SEED or [A]+FREEZE (#309).
- Custom profiles can set a fixed reverb decay while REVERB still controls the mix (#38).

- LED brightness adds a 15% level on page 4. Measured RGB light curves preserve quality LED colours while dimming.
- Refresh the factory pitch-scale colours and the light-blue boot cue using measured LED output.

- Save only edited page options and let later panel gestures take precedence.
- Save a new profile's starting quality before recording its identity.
- Return ASSIGN CV to FEEDBACK when the active engine cannot run the resonator.
- Reset the resonator once when its new placement starts rendering.
- Begin the synth fade-in on the first resumed audio block.
- Confirm an options save only after it reaches flash. A slow red [A] blink
  signals refusal while edits stay active in RAM. The module retries once after
  at least a second when power and storage allow. A successful save clears the blink.
- [A]+SEED and [A]+FREEZE run once per press and release the mix knob locks.
  Both buttons must be released before the chord can run again.
- Buffer trim leaves FREEZE latched in Spectral, Oliverb, and Abyss and shows a
  double red blink.
- Options entry and exit ignore pulses that do not register as button presses.
- Quality changes apply with the audio inputs open while Manual self-play is idle, after FREEZE clears. A playing synth keeps its rate.
- In Abyss, ASSIGN cycles Gravity, Mix, and Tone. With WIDTH or diffusion saved, Abyss starts on Gravity, the selection is not saved and Granular keeps the saved target.

- Retry a failed frozen-buffer backup up to three times while FREEZE stays on, after waits of 10, 20 and 40 seconds. Once the buffer is saved, only the frozen flag is retried.
- Let a Chiptune drone decay through the gate when it ends.
- Apply saved Clouds-style reverb before audio starts.
- Follow the installed profile's width and diffusion defaults until the amounts are edited.
- Keep the current page's preview when an earlier page's SEED tap finishes saving.

- Retry a codec start or restart after a DMA failure instead of staying silent.
- Cancel an unfinished frozen-buffer backup before entering synth mode.
- Finish an automatic synth-entry fade after a late audio peak.
- Ignore buttons held through a storage warning until they are released.
- Resume jack detection when calibration is cancelled before the first measurement.
- Recover calibration and settings independently from partially damaged dumps.
- Guard writes and use RAM defaults when neither calibration copy is usable.
- Preserve a measured calibration during recalibration after a stock factory reset.
- Lock flash between frozen-buffer backup operations.
- Retry an incomplete settings or calibration-copy sector erase.
- A settings save no longer revives older settings past an empty slot.
- Processor gains Oliverb, a dedicated modulated and pitch-shifting reverb based on Clouds Parasites (#216).
- Abyss adds a large-space Processor mode with an infinite FREEZE tail, gravity shaping and a PITCH sweep from off through subtle detune to fifth and octave shimmer.
- Abyss reduces aliasing by filtering upward shimmer before shifting, with a stronger roll-off near the octave voice's upper limit (#419).

- Palette blob models gain ZxPulse48k; each selection starts its oscillators and chord state afresh.

- Palette blob models gain ZxPhase48k; each selection starts its oscillators and modulation afresh.

- Palette blob models gain VA Variant; each selection starts its oscillators and filters afresh.

- Palette blob models gain Vowel FOF; each selection starts its synthesis state afresh.

- Palette blob models gain Granular Cloud; each selection starts its grains and random stream afresh.

- Resonator Material bounds are prepared in the main loop; controls and their completed bound reach audio together on the next pass.

- A refused calibration save now gives the rejection blink and keeps the calibration selected from flash, including a partially completed write.

- Palette Natural Speech is available as a removable model; selecting it again starts fresh, including its bank and word selectors.

- Palette Wave Scan is available as a removable model; selecting it again starts fresh, including its model selector.

- Palette VOSIM prepares its DC seed over 16 blocks on each selection, adding 4 ms of silence at the synth rate; returning to it starts a fresh voice.

- Custom options pages can limit automatic input gain to +24, +18 or +12 dB; Stock stays +32 dB and manual gain is unchanged (#59).

- Hygrostat Mix law Send keeps dry present, lets grains finish at zero send and keeps recording (#48).
- Hygrostat can divide the granular OUT R gate by 2, 4, 8 or 16 without changing grain timing (#29).

- Hygrostat can lower the Beads, Plaits and Rings synth output to half, quarter or eighth level, keeping the input gain and OUT R triggers unchanged (#51).
- Custom profiles refuse Synth start on [A]+FREEZE when Plaits or Rings can be selected, keeping their bank and polyphony controls reachable. Beads-only profiles keep that start gesture.

- [A]+FREEZE follows the synth that actually plays, a fallback included: Plaits steps its bank, Rings its polyphony, and Beads' synth or silence run the profile's [A]+FREEZE action (Buffer trim by default) (#353). The saved Synth choice never changes.
- Synth gains a third value, Rings, offered on page 3 (thirds) only when the Rings synth is installed; without it the page looks as before. While Rings plays, [A]+FREEZE steps its polyphony (one, two, four voices; [A] green, yellow, red), saved; polyphony and FEEDBACK changes apply while FREEZE sustains it. A Synth action steps through the installed synths; earlier builds read a saved Rings as not set. Rings plays at about the Plaits synth's level (one fixed gain after Rings' own output).
- Options pages: LED brightness keeps the chosen level when the pages close before the save, instead of returning to the old level for up to a second (#355); SEED latch and TIME scan take effect while their knob turns, as the other page settings do (#356).
- [M] moves the CV from stereo width to diffusion in one step, never passing through no target (#357). A manual gain, width or diffusion set with [A] is saved when an [A]+SEED or [A]+FREEZE gesture runs; stock's [A]+FREEZE skipped that save too (#358).
- Plaits synth: ending the drone (DENSITY leaving noon, or a SEED note) no longer clicks (#354). The droning voice decays from full level through the low-pass gate, as a played note does; everything else plays bit for bit as before.
- A calibration run that doesn't complete (a rejected step, or leaving it with [M]+FREEZE) no longer leaves what it measured in use, where the next settings rewrite saved it over the calibration; only a completed run replaces the calibration (#346). A recalibration that can't be saved because the profile failed to load blinks all LEDs, as a rejected one does (#347). A record slot in the calibration copy's sector that never programs no longer makes every save erase that sector: a failed compaction is not retried until the next power-up, and the options stay in RAM until a later write succeeds (#348).
- A recalibration more than 25% from the factory values, which is not saved, now blinks all LEDs for about a second, as a rejected calibration step does, and the stored calibration stays in use.
- Beads' synth: its wavetables move from the app into flash after it, written by the same WAV, and play bit for bit as before (#195). A playable selection, including Rings, plays as saved. If it is unavailable, the playing engine falls back to Beads, then Plaits, then silence, with the three mix LEDs blinking fast in normal synth play (not while a display such as the options page shows). The saved Synth choice stays unchanged.
- Plaits synth: all 24 models are installed in flash after the app, written by the same WAV (#194). They play bit for bit as before, except that a model fades in over its first 48 samples (1 ms) each time a voice switches to it, from a fresh start where it used to keep its old filters; Wave terrain's terrains 5-7 keep their path inside the wavetable bank where Plaits read past it, and 6-op FM no longer plays the previous model's leftovers in its first blocks. The RC1 WAV plays for about 11.5 minutes.
- Drizzlet's options move to their own record in flash sector 14, after the calibration copy; the settings sector is written exactly as stock writes it. Options saved by Beta 2 or 3 start from the profile's defaults after updating; calibration and stock settings are kept. Changing an option no longer writes the settings sector, and a recalibration keeps the options. SEED at power-up resets the options too.
- Calibration safety: either flash copy of the calibration is erased only while the other holds a usable one, read back; a settings sector left at exactly the factory calibration takes the copy's calibration back.
- The pitch notch cue lights [A] pure blue instead of green (#313), apart from every quality colour.
- Resonator (#88): Rings' modal resonator, 24 modes in stereo, after the grains or before the buffer; Off by default, on options page 5 with its Material (Wood, String, Glass, Bell, and Drizzlet's own Marimba, Drum, Bowl and Gong: a Drum or Gong strike bends the pitch, Bowl and Gong beat between left and right) and Ring time (Short to Very long). PITCH tunes it with Pitch scale and Recent notes; Attacks hits and SEED strike it as Rings' strum does (SEED stays the clock in delay mode). [M] can send the CV input to its damping. Hygrostat can set exact structure, brightness, damping, pickup position and amount. All 32 grains still play.
- Resonator: a fourth placement, In the feedback (#88): After the grains, with half of FEEDBACK's loop through the resonator, so each pass rings its modes again. The resonance is scaled by a bound on the bank's own peak gain, never by its level, so its loop gain never exceeds the grains' own; in tests it never sustained where After the grains dies away. Placement now takes quarters of FEEDBACK on page 5.
- Resonator: Chord adds three voices of eight modes each. Each new grain strikes a voice near its pitch, or retunes an unused voice or one whose level estimate has fallen at least 42 dB from its peak; otherwise it strikes the nearest voice. Page 5 selects the five placements in fifths of FEEDBACK.
- Resonator: its limiter starts at rest, so the first strikes after it starts are no longer about 24 dB quiet for two seconds (#352).
- An assigned Processor chord on [A]+SEED or [A]+FREEZE switches to Spectral and back to the previous engine. Booting in Spectral returns to Granular. The selection saves, and [A] shows the destination colour after the handoff. While Plaits or Rings plays, [A]+FREEZE still steps the bank or polyphony.
- Custom profiles can also assign Reverb character, Frozen feedback, Synth (on [A]+SEED) or TIME modulation to those chords (#301). These actions save and show the options colour.
- Custom profiles can put Manual gain, Stereo width or Diffusion on any of [A]+FEEDBACK, [A]+DRY/WET and [A]+REVERB, or leave manual gain off the knobs (#301). Without a choice, manual gain stays on FEEDBACK. Older firmware refuses these profiles.
- Snap and trigger with SEED unpatched no longer stops the synths or replaces the delay's knob timing (#290). Each hit adds a grain on top of DENSITY's own grains, at noon too, in granular playback only; synths, delay and spectral ignore hits. With SEED patched, hits add grains instead of joining the SEED clock, so latch Off no longer counts them in its divider and Ignore no longer drops them.
- Snap and trigger starts grains from hits while FREEZE is on, too (#294); marks are still taken only while recording.
- SEED latch Sync is a hard sync (#293): each edge starts a grain as well as restarting the grain clock, so a clock faster than DENSITY's rate, or DENSITY at noon, plays a grain per edge instead of none. Both synths follow.
- Changing Processor while FREEZE is on no longer silences the module (#288): the current engine plays on, and the change happens when FREEZE is released.
- The [A] hold acts when [A] is released, and not at all if an [A]+knob setting was edited or a button pressed meanwhile (#289), so slow width, diffusion or Plaits bank gestures no longer clear a saved manual gain or toggle the synth first. Stock acts at 1.5 s while held; a long [A] press during calibration also steps on release; [A]+FEEDBACK ends as in stock.
- Custom profiles: Monophonic grains or Buffer trim on the [A] hold, and Synth start on Manual or Adjustable without a gesture, are refused by the firmware and by Hygrostat (#291, #292). A refused layout plays with the standard controls and saves nothing until it is re-exported from Hygrostat; no saved data is erased.
- Optional Hygrostat options-page choices, today's behaviour by default (#285): skip the walk through the stored values when a page opens; always open on the first page instead of the last one used.
- Optional Hygrostat Start in quality (#287): a profile can choose the quality Beads starts in after the profile is installed and after a settings reset, until something is saved; Keep current by default. Saved settings now record which profile saved them (fields 16 and 18).
- Recent notes now waits up to 1 s after a glide, so glides down to a tenth of a semitone per second count only where they stop (#243); stepped notes still count after 10 ms.
- Optional Hygrostat delay choices, stock by default: a unity notch on FEEDBACK for sound on sound, with a 10 Hz bass filter in the loop (#10); DENSITY crossfades to a new delay time, once it stops moving, instead of bending the pitch (#30).
- Plaits synth: the 6-op FM banks are unpacked once for all six voices instead of at each voice's model switch (#270). Same sound; a voice switching to a 6-op model costs 13 to 18 CPU points less in that block on a development board.
- Plaits synth Speech: the word decoder reverses bits through a 256-byte table (#270). Same sound; Speech's worst six-voice block is 6.1 CPU points lighter on a development board.
- Plaits synth Speech: the five word banks are decoded once when the synth starts and shared by all six voices (#270). Same sound; Speech's worst block (a bank change or a switch to Speech) is 14.4 CPU points lighter on a development board. The decoded banks use 36 KB more of the delay memory the synth already borrows.
- Plaits synth 6-op FM: two of Plaits' six-operator chain renderers are on (#270). Same sound; on a development board most 6-op FM blocks are 1.4 to 2.0 CPU points lighter, but switch-in blocks and FM B's worst steady block are unchanged.
- Spectral mode sets up its 4096-point FFT directly, so only that size's CMSIS tables are linked: the application is 38,912 B smaller, sound and audio code unchanged (#275).
- Plaits synth: Virtual analog, Phase distortion, Granular formant, Harmonic and Waveshaping skip Plaits' AUX output, which Beads never plays (#270). Same sound; their worst six-voice block is 8.7 to 23.5 CPU points lighter on a development board.
- Grain stealing returns to the 2021 and 2024 firmware's by default (#237): grains arriving 5 to 25 ms apart re-sort again, a little louder in dense textures and 3.4 to 3.6 points more peak load (Cold digital not measured). The 2026 source's stealing, used in Betas 1 to 3, is a Hygrostat choice. Granular and wavetable synth.
- Audio output is one frame later (21 µs at 48 kHz, 31 µs at 32 kHz, 42 µs at 24 kHz), so the audio callback can run to about the full block instead of stopping a frame short (#1). In uninterrupted playback it is otherwise identical; a quality, mono/stereo or synth change drops the one pending frame, inside the fade. Feedback loops through OUT and IN gain one frame of delay, and audio moves one frame against gates or triggers. Module-qualified through the beads-tuneup build, which has the same codec driver: late samples start at 96.9%, 97.3% and 97.7% of the block at 48, 32 and 24 kHz (from 90.8%, 86.6% and 82.7%). On the module a Beta 4 test build is clean up to 97.8% at 48 kHz and 98.1% at 32 kHz, so the working limits there rise from 90% to 96.5% and 97.0%; 24 kHz is not yet measured and keeps 90%.
- Plaits synth Speech: turning TIME (HARMONICS) down from a word bank to the phonemes during or after a word no longer plays a burst of noise (#280). The word's frame numbers were read from the much shorter phoneme table; the current frame now finishes and Speech returns to scanning the phonemes. Stock Mutable Instruments Plaits code; every other path is unchanged.
- The Stock reverb loads its delay-line reads before the sample's writes, as in beads-tuneup (#258). Same sound; on a development board about 1,200 fewer cycles per block (1.0 CPU point) in the busiest 48 kHz granular case and in the wavetable synth, 0.5 to 0.6 points at 32 and 24 kHz. The Clouds-style reverb is unchanged.

## 2026.11.16 (tag `drizzlet-2026.11.16`, beta 3 "Smirr")

- Custom profiles can use options pages 5-7; page LEDs: 4 FEEDBACK+DRY/WET, 5 FEEDBACK+REVERB, 6 DRY/WET+REVERB, 7 all three.
- Optional options-page idle timeout in Hygrostat (Off, 5, 10, 20 or 30 s); Off by default.
- Optional delay-mode SEED latch fade in Hygrostat (Off: stock switch; Fade: 10 ms dip, no pop); Off by default (#183).
- Optional Hygrostat choices, all stock or unchanged by default: manual gain at unity when no gain is saved (#19); Attacks sensitivity Low or High (#58, #47); SEED unlatched at power-on (#41); a smooth PITCH knob without notches (#43).
- Optional Hygrostat choices, stock by default: a gentler DRY/WET law whose wet side rises linearly (#21); reverb on the grains only, before the dry/wet mix as on Clouds (#20). Granular, delay and spectral; both synths unchanged.
- Random pitch steps gains Recent notes (#220): with PITCH patched, each new counter-clockwise grain plays one of the last one to eight notes sent to PITCH. Page 1 DRY/WET is now in thirds: Free, Fifths and octaves (middle), Recent notes. Beta 2 reads a saved Recent notes as Free.
- Recent notes takes a glided note where the glide stops, not on the way, for glides faster than half a semitone per second (#243); stepped notes still count after 10 ms.
- Plaits synth banks (#190): FEEDBACK selects one of eight models in the green, red or yellow bank, as on Plaits, instead of all 24; [A]+FREEZE steps the bank during Plaits synth play and keeps FREEZE. The bank is saved; Hygrostat chooses the starting bank (green by default).
- With Version at boot on, the light-blue cue flashes once, then three times for Beta 3.
- Plaits synth Speech: changing word bank no longer overruns the audio block (#225). The bank decodes over several blocks; a word started meanwhile plays when it is loaded, 1.75 to 7 ms later, then exactly as before.
- At 66% and 33% LED brightness, the quality LED no longer halves white (#240): its red dims faster (level^1.5) and lit green and blue keep a small offset (+4 at 66%, +8 at 33%), a rule chosen by eye on a module; to be measured with a light sensor in Beta 4. 100% is unchanged.

## 2026.11.09 (tag `drizzlet-2026.11.09`, beta 2 "Fog")

- Hold the converter in reset while its clocks change on quality changes; the click is about 25 dB quieter, not gone.
- Mark profiles with format number 1 instead of a release date; firmware accepts profiles of its own format.

- Hygrostat builds custom firmware, controls, defaults and guides.
- Replace and reorder the scale bank; edit notes, repeat intervals and LEDs.
- Revise factory scale colours; pentatonics blink and Shri uses two pink pulses.
- Keep synth reverb tails by default; optionally Clear on exit in Hygrostat.
- Invalid profiles use standard controls without saving; storage repair remains available.
- Older Drizzlet options, width and diffusion reset to profile defaults.
- Add optional boot-version, delay and pitch-notch lights.
- Add optional manual input attenuation with unity at noon.
- Add optional live CV-assignment lights and fully lit FREEZE during saves.
- Add LED brightness (100%, 66%, 33%) and SEED latch (Off, Ignore, Sync, Add) at page 4, initially 100% and Off.
- Page 2: FEEDBACK selects Frozen feedback, DRY/WET Delay mode, REVERB Reverb character.
- Add optional TIME scanning with the attenurandomizer.
- Add random fifths/octaves at page 1, DRY/WET.
- Expand options to four pages with stored-value previews.
- Move stereo width to [A]+DRY/WET.
- Make mono/stereo and synth switching pop-free at 48 kHz.
- Add Spectral processing at page 3, FEEDBACK.
- Add attack snapping/triggers at page 1, REVERB.
- Add evolving frozen feedback at page 2, FEEDBACK.
- Add six-voice, 24-model Plaits synth at page 3, DRY/WET.
- Set grain diffusion with [A]+REVERB; assign CV with [M].
- Add addressed combo HEX for ST-Link recovery. Erase only the sectors being written. Never use a full-chip or mass erase: it also wipes calibration and settings.
- Pause saves during supply sags; resume when supply recovers.
- Recover calibration automatically and start despite damaged settings.
- Hold SEED at boot to repair lost calibration/settings, then recalibrate.
- Skip damaged frozen buffers.
- Prevent settings-save failures that left modules unable to start.

## 2026.10.18 (beta 1 "Mist")

- Add three options pages with automatic saving.
- Include print, phone and text options guides.
- Add Chromatic and eight scales at page 1, FEEDBACK; SEED steps scales.
- Add Clouds-style reverb/diffusion at page 1, REVERB.
- Add stereo width and CV assignment at page 1, DRY/WET.
- Add Auto, Never and Wide detent delay at page 2, DRY/WET.
- Hold [A], then FREEZE to trim recording; saves retain trim.

## 2026.10.16 (alpha 2)

- Add manual synth start/stop: hold [A] 1.5 seconds, inputs unpatched, FREEZE off.
- Interrupted buffer saves double the wait, up to 320 seconds.
- Hold [A], then SEED for monophonic grains; disable before downgrading.
- Fix delay tempo after prolonged absence of clocks.
- Prevent empty frozen delay slices from very fast SEED edges.

## 2026.10.14 (alpha 1)

- Add Stock, Fast release and Off limiter: hold [M] three seconds, DRY/WET.
- Reject damaged, interrupted or failed frozen-buffer saves.
- Prevent settings saves from breaking buffer backups.
- Fix frozen delay playback with negative FM.

## 2026.10.11

- First build of unmodified Mutable Instruments Beads source.

## Earlier Mutable Instruments firmware

### 2024 recovery firmware → vanilla source

- Improve grain stealing; our module stopped clicking at high DENSITY/PITCH.

### Factory firmware → 2021 forum release

- Fix left-channel overload crackles in 48 kHz stereo.
- Smooth recording resumption after FREEZE.
- Smooth delay TIME/clock changes and slice transitions.
- Reduce delay-tap modulation and smooth granular/delay transitions.
- Improve grain stealing.
- Reduce supply whine with some power supplies.
- Smooth dry wavetable pitch and improve high notes.
- Narrow attenurandomizer noon notches and SIZE deadband.
- Keep PITCH transposition at unpatched attenurandomizer extremes.
- Let reverb tails fade at minimum REVERB.
- Lower wavetable root one octave.
- Remove PITCH CV low-pass filtering.
- Change clocked DENSITY probability and quantized-CV response.
- Increase FEEDBACK range 30%.
- Add four FM wavetables.
- Toggle autosave with [M]+FREEZE; dim FREEZE during saves.
- Filter delay with SIZE attenurandomizer.
- Show overwrite point/manual gain on [A]; gain clipping follows quality.

### 2021 forum release → 2024 recovery firmware

- Hold SEED at boot to reset settings while keeping valid calibration.
- Smooth knob/CV changes.
- Improve delay DENSITY/FM response and frozen-slice/TIME stability.
- Let both FM inputs affect the clock divider.
