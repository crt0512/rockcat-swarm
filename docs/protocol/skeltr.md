# Skeltr

`1e7d:2fc6`, the one with the phone holder.

- Code: `src/lib/families/skeltr.cpp`, tables in `skeltr_tables.inc`, pretend one `skeltr`
- From roccat-tools 5.9.1 (`skeltr/libroccatskeltr/`), checked on a real one (firmware 1.25)

## Reports

Ryos conversation: select `[04 profile request]`, read, poll `04` after writes. Byte sum at the end of every report.

| id   | select        | bytes | what                                      |
|------|---------------|-------|-------------------------------------------|
| `05` |               | 4     | `[05 04 active count]`                    |
| `06` | `40`          | 149   | primary, a byte per slot, 144 slots       |
| `07` | `50`          | 6     | game mode key mask                        |
| `08` | `60`          | 95    | F1 to Pause, 15 plain then 15 with Fn     |
| `09` | `b0`          | 65    | Easy-Shift zone, 20 keys                  |
| `0a` | `90`          | 8     | Caps Lock, Fn                             |
| `0b` | `d0`          | 23    | T1 to T3, then with Easy-Shift            |
| `0d` | `a0`          | 35    | M1 to M5, then with Easy-Shift            |
| `0e` | profile, slot | 2002  | one macro, the Sova layout                |
| `0f` |               | 8     | firmware in byte 2                        |
| `10` | `70`          | 36    | light                                     |
| `13` |               | 8     | `[13 08 mode]`, 1 = the pc owns the light |
| `17` |               | 5     | [bluetooth](#phone-and-bluetooth)         |
| `18` |               | 17    | `[18 11 rgb x 5]`, the zones from the pc  |

- `08` and `09` have 3 bytes per key
- Easy-Shift zone: 1 to 5, Q to T, A to G, Z to B
- Inputs are Swarms key numbers = the slots of `06`
  - T1 to T3 255 to 257, Caps Lock 258
  - Esc and Fn cant be set
- Macro slots
  - M keys 0 to 9
  - thumb keys 10 to 15
  - Easy-Shift zone 16 to 35

## Light

`[10 24 profile mode preset speed start sleep wake switch flow (index r g b) x 5 brightness ? minutes sum]`

- mode: 1 = the zones show their own rgb
- preset
  - 0 off, 1 fully lit, 2 blinking, 4 breathing
  - 5 pulsing (`ROCKCAT_EFFECT_IMPULSE`), 6 heartbeat, 7 fade fx, 8 heatmap
- speed 0 to 2, brightness 0 to 5
- flow: 0 off, 1 all together, 2 up, 3 down, 4 left, 5 right
- start, sleep, wake, switch: effects for those moments, kept, no setting for them yet
- index: place in Swarms palette, 30 = own colour
- zones: keys, top left, bottom left, top right, bottom right
  - five leds, NOT one per key
  - the thumb keys have no light
- Frames from the pc (`18`)
  - 40 a second went through, none refused
  - asking after 20 ms is fine, roccat-tools waits 160

## Events

5 bytes on the control interface, recorded while the pc had the light:

| bytes                   | what                         |
|-------------------------|------------------------------|
| `03 00 09 usage 00/01`  | key down / up                |
| `03 00 09 e0..e3 00/01` | phone buttons, left to right |
| `03 00 0a 39/ff 00/01`  | Caps Lock                    |
| `03 00 10 01/00 00`     | "open driver"                |
| `03 00 e0 00/01 00`     | phone connected or not       |
| `03 13 fa 01 00`        | after key presses, ignored   |

- the usage is the factory one, whatever the key is set to
- Caps Lock comes on top of its `09` event
  - `ff` = its Easy-Shift, from roccat-tools, only `39` was seen
- "open driver" is the last phone button and T2 out of the box, same as on the Ryos
- phone connected (`01`) or not (`00`) comes every 5 seconds
- Not seen yet, only in the firmware: phone connected `01`, the four phone buttons

## Phone and bluetooth

The keyboard has its own bluetooth chip, the pc never talks to the phone.

- Where it comes from
  - firmware `Skeltr_V1.25.bin` from the Swarm module (not encrypted, ARM Thumb, loads at 0)
  - the Swarm module, `bluetooth_setting_ctrl_fm_c`
- Reading `17`: `[17 04 state auto 00]` (`0x6694`)
  - state 2 nobody there, 3 pairing, 6 connected
- Writing `17` with a 1 in the last byte (`0x8b7a`) = holding the pair button
  - starts pairing, or stops it if its already on
- Byte 3 should be "auto connect"
  - the firmware compares it with the old value, then saves the old value, so that box in Swarm never did anything lol
- Select `c0` makes it ask the chip right now, it does that by itself anyway
- The four buttons are all firmware (`0x3bbc`, `0x8ea8`)
  - answer / hang up, a pulse on the headset line, sound goes over too
  - sound on phone or pc
  - typing on phone or pc, hold 2 seconds to pair
  - "open driver"
- Sound is analog through the jacks, no usb sound device
- No report says or switches where typing and sound go
- Tried with an android phone and an iphone
  - bluetooth works
  - without the audio cable the call button does nothing much, which fits
  - with the cable: not tried yet

## Effects engine

Wave, ripple, equalizer, fire, colour flow and lua on five lights. The keyboards own effect stays stored under it.

- a key press counts where the key is, but always lights the one under the keys
- side light positions are `SKELTR_ZONES`, drawn after the openings in the frame
- Equalizer
  - the side lights are the bars, lower pair fills first, then the upper
  - `m_split`: how far apart those are
  - `m_flip`: the bars hang from the top
  - `m_keys`: light under the keys follows the music, keeps its colour or is off
- Works on the real one with fully lit stored (2026-12-07)
- NOT known
  - if it works over the other stored effects
  - if the keyboard dims frames by its own brightness, rockcat thinks it doesnt (`dims_frames`)
  - if its own effect comes back by itself after `13 08 00`

## On a real one

Firmware 1.25 (`tests/captures/skeltr-readonly.cap`), written, read back and restored byte for byte on 2026-12-07. What roccat-tools doesnt tell:

- **mode 1 in `10` ignores the colours**
  - it keeps the old colours but stores the new checksum, which then doesnt fit
  - after that select `70` answers status `4` for that profile
  - with mode 0 the colours get stored
  - so rockcat writes the light twice, mode 0 first, then the real one
  - a light report with a bad checksum gets read anyway and fixed at the next save
- **the size byte isnt checked**
  - profile 2 of this one had `0b 26` instead of `0b 17` with the keys shifted, whoever wrote that
  - rockcat ignores it when reading
- **the last byte of `05` is how many of the five slots are used**, 3 here
  - the other two were blank (`06`, `09`, `0a`, `10` all 0), so no key does anything
  - rockcat shows a blank slot as factory profile and writes that before switching there

## Isku+ Force FX

`1e7d:3214`, second model in `skeltr.cpp`, pretend one `isku-plus-force-fx`. NOT in roccat-tools, never seen a real one.

- Where it comes from
  - monitor `isku_plus_force_device_c` (vtable `0x8d5188`), `FUN_004bdc00` reads a profile with the Skeltr selects (`60 90 d0 b0 a0 40`)
  - `isku+_force_fx.dll`, its default has the Skeltr report ids (`06 08 0a 0b 0d`) and key numbers
- Easy-Shift is `0b`, not `09` (shared read `FUN_004eaac0`)
  - so theres two reports with id `0b`
    - Easy-Shift, select `b0`, 65 bytes
    - thumb keys, select `d0`, 23 bytes
  - writing can only tell them apart by size, GUESS that the firmware does that
- No key mask report
- Light is three reports, so no light settings yet
  - `10`, select `70`, 20 bytes, goes back untouched
  - select `c1` (23 bytes) and `c2` (103 bytes), ids unknown, not touched
- The factory Easy-Shift report is the first 20 entries of Swarms 294 byte buffer
- Note : the [Isku+](isku-plus.md) has the same key numbers but Ryos selects and ids
