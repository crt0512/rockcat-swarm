# Ryos MK FX

`1e7d:2fda`. The [older boards](#the-older-boards-mk-mk-glow-mk-pro-tkl-tkl-pro) (MK, MK Glow, MK Pro, TKL, TKL Pro) use the same reports for everything but the light, they are at the end.

- Code: `src/lib/families/ryos.cpp`
- From roccat-tools 5.9.1 (`ryosmk/libroccatryosmk/`, `ryosmkfx/libroccatryosmkfx/`), checked on a real one (firmware 1.31)
- Talks like the mice, see [README.md](README.md)
- Shows up as three hidraw nodes, use interface 1
- Timing
  - after a select: ready at once, rockcat waits 2 ms (0.2 s per profile instead of 1.5)
  - after a write: 150 ms like Swarm and roccat-tools

## Reports

| id   | bytes | select | what                                             |
|------|-------|--------|--------------------------------------------------|
| `04` | 3     |        | select and status, `[04 profile request]`        |
| `05` | 3     |        | active profile, `[05 03 xy]`                     |
| `06` | 125   | `a0`   | primary keys, one byte per key                   |
| `07` | 95    | `a1`   | F1 to F12, Print, Scroll, Pause, then with Fn    |
| `08` | 35    | `a2`   | M1 to M5, then with Easy-Shift                   |
| `09` | 23    | `a3`   | T1 to T3 (thumb keys), then with Easy-Shift      |
| `0a` | 8     | `a4`   | Caps Lock and Fn, one byte each                  |
| `0b` | 294   | `a5`   | 96 keys with Easy-Shift held                     |
| `0c` | 6     | `b0`   | game mode key mask, passed through               |
| `0d` | 32    | `b1`   | [light settings](#light-settings-report-0d)      |
| `0e` | 1026  |        | half a [macro](#macros)                          |
| `0f` | 8     |        | info, firmware in byte 2 (`83` = 1.31)           |
| `13` | 8     |        | who owns the leds, and "did you take that frame" |
| `17` | 239   | `b3`   | stored lights, the colour of every key           |
| `18` | 232   |        | one frame from the pc                            |

- `05`: y = active profile, x = how many (5), write it to switch
- `07`, `08`, `09` and `0b` have 3 bytes per key
- `06` to `0d` and `17` start with id, size, profile and end with a checksum
  - `0b` has a two byte size (`26 01`), so its profile is the fourth byte
- Not looked at
  - `11` reset, `12`, `14`, `15` device state, `16` talk
  - `19` light macro, `1b` / `1c` firmware update

## Keys

- Numbered by their place in the key matrix, 0 to 119
  - same number in `06`, in the light reports and in Swarms `kb_matrix.xml`
  - not every slot has a key
  - thumb keys are 121 to 123 and have no led
- What a key does is one byte, or three: `type p1 p2`
  - below `73`: HID usage, the key is that key
  - `b8` shortcut
    - p1 modifiers: bit 0 ctrl, 1 shift, 2 alt, 3 win
    - p2 HID usage
  - `be` plays the macro of that key
  - functions
    - `aa`-`ae` M1 to M5
    - `b0` / `b1` profile up / down, `b3`-`b7` profile 1 to 5
    - `cb`-`d2` media keys
    - `d3`-`d7` shift+1 to 5, `d8`-`dc` ctrl+1 to 5
    - `dd` open driver, `f1` Fn, `ff` Easy-Shift
  - full list: `rockcat-cli --device 2fda types`

Where the bytes are:

| key                             | normal           | with Easy-Shift   | with Fn           |
|---------------------------------|------------------|-------------------|-------------------|
| most keys                       | `06`             | `0b`              |                   |
| Esc                             | `06`             |                   |                   |
| F1 to F12, Print, Scroll, Pause | `07`, first half |                   | `07`, second half |
| M1 to M5                        | `08`, first half | `08`, second half |                   |
| T1 to T3                        | `09`, first half | `09`, second half |                   |
| Caps Lock                       | byte 3 of `0a`   |                   |                   |
| Fn                              | byte 4 of `0a`   |                   |                   |

- `06` and `0a` have 1 byte per key, the others 3
- Layers in rockcat: 0 normal, 1 Easy-Shift, 2 Fn
  - roccat-tools calls the second half of `07` Easy-Shift, but on the real one its Fn
  - the second half of `09` really is Easy-Shift, Easy-Shift + T1 toggles Caps Lock
  - for `08` I trust roccat-tools
- Which key of `0b` is which slot: `ZONE_INPUT`, from `ryos_key_relations.c`
- Out of the box
  - Caps Lock is Easy-Shift
  - M1 to M5 are shift+1 to 5, with Easy-Shift ctrl+1 to 5
  - Fn + F1 to Pause do whats printed on them
  - `reset-buttons` uses the roccat-tools table, profile 1 here was byte for byte the same

## Light settings, report `0d`

| offset | bytes | what                                            |
|--------|-------|-------------------------------------------------|
| 0      | 2     | `0d 20`                                         |
| 2      | 1     | profile, 0-4                                    |
| 3      | 1     | brightness, 0-5                                 |
| 4      | 1     | brightness when idle, 0-5                       |
| 5      | 1     | minutes until idle, 1-255                       |
| 6      | 1     | mode: 0 one colour, 1 the colours of `17`       |
| 7      | 1     | effect                                          |
| 8      | 1     | unknown, 0                                      |
| 9      | 1     | effect speed, 1-3                               |
| 10     | 1     | unknown, 0                                      |
| 11     | 1     | macro feedback                                  |
| 12     | 1     | idle style: 0 dim, 1 starlit sky, 3 fall asleep |
| 13     | 1     | unknown                                         |
| 14     | 6     | colour for mode 0, r g b, 16 bit each           |
| 20     | 10    | unused                                          |
| 30     | 2     | checksum                                        |

- DONT write 0 minutes
  - should mean never, but leaves a real MK FX in a bad way, so rockcat only writes 1 to 255
  - the keyboard doesnt go idle while the pc sends frames
- Effects
  - 0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat
  - 5 equalizer, 6 ripple, 7 wave, 8 heatmap, 9 game preset, all drawn by the pc
  - 10 fade, a key lights up when pressed
- Macro feedback: 1 = the lights show a macro running
- Byte 13 is `1e` on the active profile and 0 on the others, no idea why

## Brightness

- The firmware only knows 0 to 5
  - above 5 counts as 5, the brightness key goes around
  - the step sets the current of the three led drivers (`7f8c`: register 3 of the chips at `aa`, `ac`, `a8`, set to 0, 3, 6, 9, 12 or 15)
  - so 5 is all you get, nothing is held back
- Everything in between rockcat does with the colours
  - takes the step at or above what you want and dims every colour by the rest (0.8 to 1), as light (pwm x step)
  - 140 of 255 = step 3, full blue stored as `3a 0f`
  - 60 = step 2 with `3b 09`
  - what you asked for is kept on the pc (`brightness` per profile)
    - doesnt fit the step anymore? (brightness key, other program) then the step wins
  - Note : colours read back from a dimmed profile can be off by a few
- Frames from the pc get dimmed by the step too
  - so the engine only dims what falls between the steps
  - `[13 08 mode 00 flag step ..]` with flag set could override the step (`c2ac` / `c2bc`), rockcat doesnt so the brightness key keeps working
- Anything thats not a full colour looks darker than on the Vulcans
  - `COLOUR_TO_HARDWARE` works like a screen, 128 is 22 % of full, on a Vulcan its half

## Colours

The leds dont take 0 to 255, a colour is a pwm value (0-63) and a brightness step (0-15).

- brightness = pwm x (step + 1)
- `COLOUR_TO_HARDWARE` in `ryos_tables.inc` has the pair for each of the 256 values, from roccat-tools
- in `0d` the pair is 16 bit, pwm in the low byte

`17` and `18` have all 120 keys in the same 228 bytes:

| offset | bytes | what                                         |
|--------|-------|----------------------------------------------|
| 0      | 15    | lit or not, a bit per key                    |
| 15     | 60    | red, a nibble per key                        |
| 75     | 60    | green                                        |
| 135    | 60    | blue                                         |
| 195    | 7     | red palette, pwm values                      |
| 202    | 7     | green                                        |
| 209    | 7     | blue                                         |
| 216    | 4     | red palette, brightness steps, a nibble each |
| 220    | 4     | green                                        |
| 224    | 4     | blue                                         |

- The nibble of a key is 0 for none or 1-7 for a palette entry, even keys in the low nibble
- NO free rgb per key, each channel has 7 values
  - up to 7 reds, greens and blues fit exactly
  - more get rounded to the 7 best (k-means, `pick_palette`)
- Nine slots have no key and MUST stay dark: 32, 71, 91, 100, 101, 102, 111, 113, 119
  - five are keys on japanese, korean or brazilian boards
  - with them lit M3, M5, right Ctrl, Y, C and B came on in the wrong colour and more keys glowed
  - rockcat always sends them black
- T1 to T3 cant be set, the firmware runs them
  - dark while Fn is held
  - the brightness keys (Fn + F11) leave them alone unless everything else is off
- `17` is `[17 ef profile]`, the 228 bytes, 6 more (1 unknown, 5 unused), checksum
- All keys the same colour? Then rockcat writes mode 0 into `0d` and the same picture into `17`

## Lighting from the pc

- `[13 08 01 00 00 00 00 00]` takes the leds, `[13 08 00 ...]` gives them back
  - stays that way until told otherwise, switching profile doesnt end it
  - so the gui gives them back every time it reads or writes a profile
- A frame is `[18 e8]`, the 228 bytes, checksum
- After a frame read `13`, byte 6: 1 taken, 3 busy, anything else refused
- About 37 frames a second (`rockcat-cli direct demo`)

## Effects the pc draws

- Effects 5 to 9 show nothing on the keyboard and make it report key presses
  - not needed for the engine anymore, owning the leds is enough (`7754`, `8818`, checked at `6fd0`)
  - they still count as "the engine is on" when a profile has them
- So the keyboard keeps its own effect as fallback (`engine_over_any` in the device table)
  - nobody has checked if a stored blinking or breathing shows through
- The engine (`src/lib/engine.cpp` `run_keyboard`, effects in `src/lib/kb_effects.cpp`)
  - draws wave, ripple, heatmap, equalizer under their own numbers
  - plus fire and drip, which ROCCAT never had. Those store 9 and the real effect stays on the pc
  - takes the leds when one of them is set, gives them back for anything else
  - runs in the gui or with `rockcat-cli --device 2fda engine`
  - settings per effect live on the pc, `rockcat_effect_options()` lists them

## Macros

Same format as the [Kova 2016](kova.md), two halves of 1024 bytes in `0e`.

- write `[0e 01 ...]`, `[0e 02 ...]`
- select `[04 profile+10 slot]`, `[04 profile+20 slot]`
- slots
  - 0-4 M1 to M5, 5-9 with Easy-Shift
  - 10-12 T1 to T3, 13-15 with Easy-Shift
  - from 16: the keys of `0b`, 16 + position in there
- plain keys without Easy-Shift and the function keys cant have one

## Events

`[03 subtype type data action]`, seen on the real one:

| key                       | down                               | up                                 |
|---------------------------|------------------------------------|------------------------------------|
| Caps Lock (Easy-Shift)    | `03 00 0a ff 00`, `03 00 fd 01 00` | `03 00 0a ff 01`, `03 00 fd 00 00` |
| T2 (open driver)          | `03 00 10 01 00`                   | `03 00 10 00 00`                   |
| any key, effect 5 to 9 on | `03 00 fb NN 01`                   | `03 00 fb NN 00`                   |

- NN is the slot of the key + 16 (Esc `11`, A `4d`, Space `80`)
  - makes ripple and heatmap possible without reading what you type, nothing of it is kept
  - also comes whenever the pc owns the leds
- Easy-Shift comes twice and they disagree on how
  - `0a`: action byte, 0 = down
  - `fd`: data byte, 1 = on
- Fn sends nothing, M1 to M5 neither, they just type
- In roccat-tools but not seen yet
  - `01` / `02` profile (data = which), `03` macro key, `04` live recording
  - `0b` multimedia, `0c` backlight

## What was tried on the real keyboard

- Read: all five profiles, firmware, active profile (`tests/captures/ryos-mk-fx-readonly.cap`)
- Written on profile 5 and read back
  - brightness, effect, speed, idle settings, key colours
  - a key in `06`, `08` and `0b`, a macro on M1
  - restored afterwards, byte for byte the same
- Switching profile works
  - Note : the keyboard forgets which keys are down, so the Enter that sent the command gets stuck
  - `rockcat-cli profile N` waits 400 ms first because of that
- Not tried: reset

## The older boards: MK, MK Glow, MK Pro, TKL, TKL Pro

| board        | pid    | leds                           | sim            | tested        |
|--------------|--------|--------------------------------|----------------|---------------|
| Ryos MK      | `3138` | none                           | `ryos-mk`      | no            |
| Ryos MK Glow | `31ce` | one brightness for all         | `ryos-mk-glow` | no            |
| Ryos MK Pro  | `3232` | blue, on / off / blink per key | `ryos-mk-pro`  | firmware 1.26 |
| Ryos TKL     | `3106` | probably blue, no idea how     | `ryos-tkl`     | no            |
| Ryos TKL Pro | `316a` | blue, on / off per key         | `ryos-tkl-pro` | no            |

- From roccat-tools (`ryosmk/libroccatryosmk/`, `ryostkl/libroccatryostkl/`)
- Same as the MK FX: `06` to `0c`, `0e`, `0f`, `05` and the events
- TKL boards have no M keys and no `08`, M1 to M5 answer "no such key"
- MK Pro has 0 as profile count in `05`, rockcat says 5 anyway

### Light settings, `0d`, 16 bytes

`[0d 10 profile brightness dim minutes ? ? ? ? illumination feedback dimstyle ? sum sum]`

- brightness, dim: 0 to 5
- feedback: 0 / 1
- dimstyle: 0 dim, 1 starlit, 2 macro, 3 fall asleep
- illumination: 0 the automatic set shows, 1 the manual one
- the four unknown bytes are `f4 01 00 00` on the real MK Pro, so 500 of something, passed through
- MK has no leds, its read and kept but cant be changed
- TKL: same treatment for now, see [below](#tkl-has-light-but-how)

### MK Pro: two sets of 11 layers, `17`, 1382 bytes

`[17 66 05 profile mode]`, then 11 layers of 125 bytes. Size is 16 bit.

- Select `d0` manual (mode 1), `c0` automatic (mode 0)
- A layer
  - effect: 0 nothing, 1 a pressed key fades, 2 ripple
  - fade time in seconds
  - 123 bytes, primary keys and the three thumb keys: bit 0 lit, bit 1 blinks
- Layers: normal, left shift, right shift, left ctrl, right ctrl, left alt, right alt, left win, right win, Easy-Shift, Fn
- rockcat only changes the normal layer of the set `0d` picks, lit bits and effect, the rest goes back untouched
- Factory lights 116 of 120, the 111 ISO keys plus 5 slots for japanese / korean boards

### TKL Pro: a report per layer, `17`, 253 bytes

`[17 fd profile mode layer effect delay fade]`, 120 x 16 bit BIG endian, three thumb bytes. Never seen a real one.

- Key bits
  - 15 lit
  - 12-13 off / blink / breathe
  - 6-8 breathe speed
  - 2-4 blink speed
- Thumb bytes: bit 7 lit
- Selects
  - `c0 | layer` automatic, only layers 0, 9, 10
  - `d0 | layer` manual, all 11
- rockcat only changes bit 15 and the effect of the normal layer

### TKL: has light, but how

ROCCATs picture of it has blue keys, roccat-tools has no light report for it though. The picture is the same one the TKL Pro has (it even says TKL PRO on it), so thats not much to go by either. Id need a real one to figure out how that works, until then rockcat offers no light settings for it.

What to look at once theres one:

- does brightness in `0d` do anything, the MK Glow works like that
- does it answer `17` like the TKL Pro
- does it take frames from the pc (`18`)

### Lighting from the pc

- `13` takes the leds like on the MK FX
- A frame is `[18 14 profile data[15] sum sum]`, a bit per key
  - then wait on `04`, 10 ms first. No "took it" byte in `13` here
  - 48 frames a second on the real MK Pro
- A colour is lit from half brightness on, the 9 slots without a key stay dark
- Engine effects work on MK Pro and TKL Pro: wave, heatmap, equalizer, fire, drip
  - squashed into on and off (`one_colour()` in `devices.h`), on above 55 %, off below 45 % so edges dont flicker
  - "fully lit" is stored meanwhile
  - colour options are hidden, wave is always "key colours, brightness waves", rainbow bars are plain bars
  - not dimmed by the engine, that would only switch keys off
    - `0d` byte 3 can be written (5, 2, 5 read back), if it dims frames nobody has looked yet

### Not done

- light macros (`19`, select `e0`) and dimstyle 2
- fade time, the other layers, blink / breathe per key, the bytes survive though
- MK Glow probably has a level for the whole board somewhere, roccat-tools only changes brightness
- Select delay
  - MK Pro: 2 ms works (backup 1.5 s instead of 10)
  - boards nobody here has: the safe 150 ms
