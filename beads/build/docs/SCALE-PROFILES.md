# Scale profiles

Scale profiles, added in Beta 2, let Hygrostat replace the musical scale
bank, choose its cycle order, and assign each scale an RGB colour and
indication pattern. Off and Chromatic remain the first two direct knob
choices. The Scale choice uses the editable bank. Custom banks are checked by
host tests, not yet on a module.

## Identity and limits

The bank has up to 14 entries, with stable IDs 2 through 15. Factory scales keep
IDs 2 through 9. Bank order controls SEED stepping, not saved identity: moving
an entry does not change the selected scale. An omitted selection falls back
to Off. Editing a definition deliberately changes what that ID plays.

Each entry has 1–24 degrees, including a zero-degree root, and a repeat
interval from 0.01 to 128 semitones (at least one cent). Degrees are finite, strictly increasing and
less than the repeat interval. Values are normal float32 semitones or positive zero; subnormals and negative
zero are rejected. Cents are converted
by the editor. Names hold at most 31 UTF-8 bytes. LED colours have three 8-bit
channels; indication patterns are steady, slow, fast or two pulses.

## Wire format

The profile starts at application offset 1024. Versions 2 and 3 allow up
to 4096 bytes. Version 1 retains its 512-byte limit. The table below shows
version 2. From RC1, builds with Plaits blobs also read version 3, which uses
bytes 14 and 15 for the Plaits bank and section counts and appends both tables before the CRC.
See the [version 3 ABI](../../blob/ABI.md#region-1). The profile format
number stays 1 and is independent of the wire and options record versions.

| Header byte(s) | Meaning |
| --- | --- |
| 0–3 | DZPF magic, little endian 0x46505a44 |
| 4 | Version 2 |
| 5 | Feature entry count |
| 6–7 | Payload bytes: 6 × feature count + 144 × scale count |
| 8–11 | Profile format, little endian (1) |
| 12 | Custom bank: 0 factory, 1 explicit bank |
| 13 | Scale count, 0–14 |
| 14–15 | Zero |

Six-byte feature entries follow the header, then the scale records, then CRC32
of the header and payload. Factory mode requires no scale records. An explicit
empty bank has custom-bank byte 1 and count 0. Payload bounds are checked before
the checksum or any record reads.

The profile format number is assigned, not a date or a hash. Firmware accepts
only its own number. Increase it only when an existing byte, feature ID, value
or placement changes meaning or becomes invalid. New features, values and
reserved-byte uses that older firmware already rejects keep the number; so do
default and layout changes. The Beta 2 candidate's date number (0x20261101) is
no longer accepted.

| Scale record byte(s) | Meaning |
| --- | --- |
| 0 | Stable ID, 2–15; unique in the bank |
| 1 | Degree count, 1–24 |
| 2–4 | Red, green, blue |
| 5 | Pattern: 0 steady, 1 slow, 2 fast, 3 double |
| 6–7 | Zero |
| 8–11 | Repeat interval, little-endian IEEE float32 semitones |
| 12–43 | NUL-terminated UTF-8 name, zero padding |
| 44–139 | 24 little-endian float32 degrees; unused values positive zero |
| 140–143 | Zero |

Invalid names, values, IDs, lengths, reserved fields or checksums are rejected.
The fixed Fifths and octaves random-interval option remains independent of an
edited scale with ID 2. Generated guides and shared links must carry the same
bank used by the firmware. Custom banks need their own CPU assessment; historical
factory-scale costs do not establish the maximum cost of a 24-degree bank.

## [A] gestures (RC1)

Each feature entry is: ID, state, value, page slot, amount slot, action.
Amount slots are 1 [A]+DRY/WET, 2 [A]+REVERB and 3
[A]+FEEDBACK. Actions are 1 [A]+SEED, 2 [A]+FREEZE and 3 the [A] hold.
Each slot holds one setting.

- Manual gain is feature 40, Manual gain knob. Off, or no entry, keeps it on
  [A]+FEEDBACK, as stock. Adjustable with amount slot 1–3 puts it on that
  knob. Fixed (value 0) puts it on no knob. Adjustable without a slot is
  refused. Feature 27 (Input gain at power-on) is not reused: its value is a
  power-on mode, and its Off must stay stock, so it can't also place the knob.
- Stereo width and Diffusion can also take slot 3. While feature 40 is Off,
  slot 3 belongs to manual gain, so another setting there is refused.
- Reverb character, Processor, Frozen feedback, Synth and TIME modulation
  can take action 1 or 2 when Adjustable. Synth uses action 1 only.
  These gestures change and save the value.
- Manual delay is retired: its profiles load and its chord no longer switches to delay.
- Synth start can use either chord in a Beads-only profile. If the profile can select Plaits or Rings, assign
  Synth start to [A]+SEED or the [A] hold. The hold is reserved for Synth start.

Among public releases, amount slot 3, feature 40 and these added actions
require RC1 or later. Earlier releases reject profiles that use them.
LED brightness (feature 18) at 15% (value 3) also requires RC1 or later.
The profile format stays 1.
