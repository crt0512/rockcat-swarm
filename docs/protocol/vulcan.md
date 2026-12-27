# Vulcan 100 / 120 AIMO, Vulcan TKL AIMO, Vulcan 80, Horde, Horde AIMO

| keyboard                | pid    | sim               | tested |
|-------------------------|--------|-------------------|--------|
| Vulcan 100 AIMO         | `307a` |                   | no     |
| Vulcan 120/121/122 AIMO | `3098` | `vulcan-120-aimo` | yes    |
| Vulcan TKL AIMO         | `2fee` | `vulcan-tkl-aimo` | no     |
| Vulcan 80               | `305c` | `vulcan-80`       | no     |
| Horde                   | `300c` | `horde`           | no     |
| Horde AIMO              | `303e` | `horde-aimo`      | yes    |

- Code: `src/lib/families/vulcan.cpp` (`MODELS[]`), tables in `vulcan_tables.inc` and `vulcan_keys.inc`, pretend one in `src/lib/sim_vulcan.h`
- 120, 121 and 122 only differ in the palm rest
- Everything up to [Firmware version](#firmware-version) is about the 100 / 120, the others have their own parts below

## Where it comes from

roccat-tools never heard of these.

- Firmware `VULCAN_AIMO/firmware/VULCAN_AIMO_v1.36.bin` from the Swarm module
  - plain Cortex-M, loads at `0x2000`, first 8 KiB are the bootloader
  - Ghidra: `analyzeHeadless ... -loader BinaryLoader -processor ARM:LE:32:Cortex -loader-baseAddr 0x2000 -postScript FwFix.java`
  - the switch tables (`__ARM_common_switch8`) dont decompile, read those off the disassembly
- `ROCCAT_Swarm_Monitor.exe` 1.9477, `vulcan_aimo_device_c` / `vulcan_base_device_c`
  - default profile in its Qt resources, `config/vulcan/VULCAN_AIMO`, five raw reports per value
- `VULCAN_AIMO/VULCAN.dll` v1.0029, Qt resources under `vulcan_aimo_config/`
  - `key_pos_mapping.txt`, `rgb_led_mapping.ini`, `key_data_mapping.txt`, `default.dat`
- Note : `tools/re/qrcfind.py` only finds resources with png files in them, the `config/` ones have none
  - trick: payloads sit back to back as `[u32 length][bytes]`, so the sorted data offsets of a tree have to chain up

## One setup, not five

The firmware keeps exactly ONE copy of every report, Swarm had its five profiles on the pc.

- rockcat shows one profile, the number in `05` is ignored
- the profile byte in the reports is just carried along
- each report has a 4 KiB page in external flash
  - `0x71000` report `09`
  - `0x75000` light
  - `0x78000` keys
  - `0x79000` F keys
  - `0x7a000` Caps/Fn
  - `0x7b000` Easy-Shift
  - `0x7d000` profile record
- five setups in files on the pc would be a gui feature for later

## Reports

The Ryos generation: feature reports, select and status on `04`, byte sum at the end, see [README.md](README.md).

| id   | bytes | select | what                                      |
|------|-------|--------|-------------------------------------------|
| `04` | 3     |        | select and status, `[04 profile request]` |
| `05` | 4     |        | `[05 04 active count]`                    |
| `06` | 133   | `a0`   | keys, one byte per matrix slot (128)      |
| `07` | 95    | `a1`   | F1 to Pause, then with Fn                 |
| `09` | 43    | `a3`   | "extend keys", kept                       |
| `0a` | 8     | `a4`   | `[0a 08 profile caps fn]`                 |
| `0b` | 65    | `a5`   | Easy-Shift, 20 keys                       |
| `0d` | 443   | `b1`   | [lights](#lights-report-0d)               |
| `13` | 8     |        | light control, not used                   |

- `05`: writing it makes the firmware reload everything from flash (`FUN_0000a94c`)
- `07` and `0b` have 3 bytes per key
- `09`: `[09 2b profile]`, 12 x 3 bytes, 2 unknown, checksum
  - Swarm calls them "extend keys" (Ins, Home, PgUp, Del, End, PgDn, FX, volume), not understood
- `0b` comes in two sizes
  - 65: what the firmware takes, `[0b 41 00]` + 20 keys (`FUN_00008130`)
  - 294: Swarms default and what the real one answers, `[0b 26 01 profile]` + 96 keys like the Ryos, only 20 used
  - rockcat writes back whatever size it read
- `13`: see [Lights from the pc](#lights-from-the-pc)
- No macros in hardware, `08` and `0e` have no handler. Swarm did them from the pc
- In the firmware
  - `FUN_0000acfc` SET_REPORT handler, has the selects (also takes `f0`) and sizes
  - `FUN_00007380` checksum check
- Status `4` after a select = the stored copy is broken, rockcat treats it like ready
- Swarm only ever reads `0d` back (`FUN_0056f450(0xb1, profile)`)

## Keys

- Numbered like Swarms `kb_matrix.xml`, 1 to 113, also the led number
  - Esc 1, F1 2, FX 112, volume wheel 113
- `vulcan_keys.inc` is made with `tools/assets/kbmatrix.py` from `Assets/Vulcan_120_121_122_AIMO/keyboard/base/kb_matrix.xml`
  - US and DE, picture space 680x370, the 100 has the same file

| key                            | normal           | Easy-Shift          | Fn                |
|--------------------------------|------------------|---------------------|-------------------|
| most keys                      | `06`             |                     |                   |
| 1 to 5, Q to T, A to G, Z to B | `06`             | `0b`, in that order |                   |
| F1 to Pause (2 to 16)          | `07`, first half |                     | `07`, second half |
| Caps Lock (62)                 | byte 3 of `0a`   |                     |                   |
| Fn (104)                       | byte 4 of `0a`   |                     |                   |
| FX, volume (112, 113)          | no idea          |                     |                   |

- `06` and `0a` have 1 byte per key, `07` and `0b` 3
- The letters are the US ones, Caps Lock is "Left+" in Swarm
- Slots (`KEY_SLOT`) are from `vulcan_aimo_config/key_pos_mapping.txt`
  - Note : the monitor has another `key_pos_mapping.txt` with different numbers, dont mix them up
- Order of the Easy-Shift and F keys: `[EASY_KEY]` and `[F_KEY]` in `key_data_mapping.txt`
- Types are the Ryos ones as far as anyone can tell
  - below `73` HID usage
  - `b3`..`b6` profile 1 to 4 on Fn + F1..F4
  - `b8` shortcut, `c0`..`c3` and `cc`..`cf` media and app keys
  - `f1` Fn, `ff` Easy-Shift
  - doesnt fit
    - left Windows is `00`, "disabled" on a Ryos, here probably "do what the key does" (GUESS)
    - Fn + Scroll Lock is `fc`, no name
- Factory layout is Swarms default profile (`FACTORY_*` in `vulcan_tables.inc`)
  - Easy-Shift does nothing out of the box

## Lights, report `0d`

| offset | bytes | what                              |
|--------|-------|-----------------------------------|
| 0      | 3     | `0d bb 01`, the size is two bytes |
| 3      | 1     | profile                           |
| 4      | 1     | effect                            |
| 5      | 1     | speed, 1 to 11                    |
| 6      | 1     | unknown, kept                     |
| 7      | 1     | brightness step, 1 to 69          |
| 8      | 1     | AIMO colour theme, bit 7 a flag   |
| 9      | 432   | colours                           |
| 441    | 2     | checksum                          |

- The firmware drops the WHOLE report when speed or brightness are out of range
- Byte 6 is 5 in both defaults, maybe a 0-5 brightness like on the Ryos (GUESS)
- Brightness goes through a table in the monitor (`0x827780`: 0, 0, 48, 51, ... 250, 255)
- Theme: Swarm sets the flag (`0x80`), the firmware default is 0 (`FUN_005719f0` in the monitor)
- Colours are 12 blocks of 36 bytes: 12 red, 12 green, 12 blue
  - where a key is comes from `rgb_led_mapping.ini`, which counts in the 436 byte frame of the stream
  - red is at `4 + 36 * (slot / 12) + slot % 12`, green +12, blue +24
- Effects: rockcat offers 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat and shows anything else as it is
  - 9 is AIMO, drawn by the pc (`FUN_00571b70`)
  - the list in `utility.dll` (around `0x65e675b2`) has 0, 1, 2, 3, 4, 6, 7, 8, 10, 11, 0x11, 0x12
    - which is which wasnt untangled: AIMO, Colorwave, Colour cycle, Snake, Fully lit, Heartbeat, Breathing, Blinking, Fade FX, Ripple FX
- No on/off per key, "off" writes black
- One brightness for the board, so the alpha of a colour goes into the colour

## Lights from the pc

Frames go to a second interface, the one with usage page 1 / usage 0 (interface 3).

- A frame is 436 bytes: `a1 01 01 b4` + the 432 colour bytes like in `0d`
  - sent as 7 output reports of 64 bytes, report id 0, 1 ms apart, last one padded
- Keep at least 25 ms between frames, see [On a real one](#on-a-real-one)
- Write `05` back to end it
- rockcat does this for the 100 / 120 (`direct_frame`, finds the interface with `hid_sibling`)
  - wave, ripple, heatmap, equalizer, fire and drip, fully lit stored meanwhile
  - the TKL AIMO too, see [there](#vulcan-tkl-aimo)
  - the 80 is left out until somebody tries one
- Header byte order: OpenRGB sends the size the other way round (`a1 01 b4 01`) below firmware 1.16
  - 1.36 (100 / 120) and 1.16 (TKL) both compare all four bytes with `a1 01 01 b4`, and Swarm never sends anything else
- Swarm also sends `[13 08 a profile b level 00 00]` on the control interface
  - a and b flip depending on who owns the leds, which is which wasnt worked out
  - level is the brightness step
  - not needed on the real one
- Where to look
  - monitor: `FUN_0042b900(0x1e7d, pid, 0, 1, -1)` opens it, `hid_write(dev, buf, 0x41)`, `FUN_0056f2b0` and `FUN_00571b70` for `13`
  - firmware: `FUN_00003698` collects packets until it has `0x1b4` bytes

## Events

`03` on the control interface like the Ryos, all seen on the real 120. They come without asking.

| what             | report                             |
|------------------|------------------------------------|
| key down / up    | `03 00 fb n 01` / `03 00 fb n 00`  |
| Easy-Shift down  | `03 00 0a ff 00`, `03 00 fd 01 00` |
| Easy-Shift up    | `03 00 0a ff 01`, `03 00 fd 00 00` |
| wheel up / down  | `03 00 cc 01 m` / `03 00 cc ff m`  |
| new brightness   | `03 00 0c step 00`                 |
| volume up / down | `02 e9 00 00` / `02 ea 00 00`      |
| mute             | `02 e2 00 00`                      |

- n = slot in `06` + 16 (Esc `11`, A `1c`)
- m = what the wheel does, 0 volume, 1 FX
  - volume: each notch also sends volume up / down, then `02 00 00 00`
  - FX: each notch also sends the new brightness step, 1 to 69
- The brightness step dims frames from the pc too, so rockcat leaves that to the keyboard (`dims_frames`)
  - if it ends up in `0d` wasnt checked
- The FX and speaker keys switch the wheel mode inside the keyboard and send nothing
  - the speaker key is lit in volume mode
- The wheel doesnt click

## Firmware version

- byte 2 of `0f`, `83` = 1.31. rockcat falls back to bcdDevice when `0f` doesnt answer
  - bcdDevice alone is NOT the firmware, thats what rockcat showed for a while
- byte 6 of `0f` is the layout: 0 US, 1 DE, 2 UK, 3 FR, 6 JP

## Vulcan TKL AIMO

`1e7d:2fee`, tables in `vulcan_tkl_tables.inc` and `vulcan_tkl_keys.inc`. NOBODY HERE HAS ONE.

- Where it comes from
  - the `VULCAN` module Turtle Beach still served (`vulcan-tkl_220`, `VULCAN.dll` v1.0012, `data/VULCAN_TKL`), has the default profile and the mapping files
  - `FW_V1.16.bin` (loads at `0x2000`) has the sizes: `06` 133, `07` 143, `09` 43, `0b` 65, `0d` 443

Like the 100 / 120, except:

- Keys are numbered 1 to 123 like on the Vulcan Pro
  - Esc 1, F1 to F12 2 to 13, `1` 23, Caps Lock 67, Fn 116
  - US, DE and JP in its `kb_matrix.xml` (same file as `assets/roccat/keyboards/2fee/`)
  - slot table is the full size one
- `07` is 143 bytes: `[07 8f profile]`, 23 keys x 3 bytes, the same with Fn, checksum
  - F1 to F12, Ins Home PgUp Del End PgDn, arrows, right Ctrl (`[F_KEY]`)
  - Fn out of the box
    - Print Screen, Scroll Lock, Pause on Ins, Home, PgUp
    - media on F9 to F12
    - no names for the rest (`9c 9e fc a4 fe 8e fd 9a`), probably light and volume
- Easy-Shift: same 20 keys, now 23 to 27, 46 to 50, 68 to 72, 88 to 92
- Key 14 (`MUTE`) sits where Print Screen is on the big one and has `46` (Print Screen) in `06`
  - what the knob does wasnt looked at
- Led slots use the same formula
- Light from the pc: `[15 00 01]` takes it, `[15 00 00]` gives it back (from OpenRGB), the frames are the ones of the 100 / 120
  - the firmware (`0x3930`) drops every frame while effect 1 or 10 is stored
  - with 11 stored it dims frames by the brightness step, with 9 they show at full brightness
  - so rockcat stores 11 in `0d` while the engine draws and puts the old effect back afterwards (`park_effect`)

**Turtle Beach Vulcan II TKL**, `10f5:5023`, sim `vulcan-ii-tkl`: the same board with the vendor id of Turtle Beach, says OpenRGB, which treats the two alike. rockcat does the same. NOBODY HERE HAS ONE.

## Vulcan 80

`1e7d:305c`, blue keys and no palm rest, tables in `vulcan_80_tables.inc` and `vulcan_80_keys.inc`. NOBODY HERE HAS ONE either.

- Where it comes from
  - `VULCAN_80/vulcan_80.dll` v1.0027
    - default profile (compressed, `tools/re/qrcblobs.py` gets it)
    - `vulcan_config/key_pos_mapping.txt`, `led_mapping.ini`, `key_data_mapping.txt`, `kb_matrix.xml`, uncompressed as `[u32 length][text]`
  - `VULCAN_80/firmware/VULCAN_80_V1.19.bin` (Cortex-M, loads at `0x2000`)
  - monitor `vulcan_device_c` (vtable `0x8ca26c`), `FUN_0057b980` writes `0d`, `config/vulcan/led_mapping.ini`

### Keys

- Reports, sizes, selects and slots 1 to 111 are the AIMO ones (`FUN_00002cb0`), one setup too
- Four new keys above the numpad, one byte each in `06`

| key         | number | slot | factory |
|-------------|--------|------|---------|
| Mute        | 112    | 96   | `d2`    |
| Volume down | 113    | 104  | `d1`    |
| Volume up   | 114    | 112  | `d0`    |
| light       | 115    | 120  | `aa`    |

- `aa` has no name of its own, it shows as whatever the Ryos calls it
- Note : `assets/roccat/keyboards/305c/` has a later `kb_matrix.xml` with 1 to 123, rockcat uses the module one with 1 to 115

### Light, report `0d`, 156 bytes

| offset     | what                             |
|------------|----------------------------------|
| 0          | `0d 9c`                          |
| 2          | profile                          |
| 3          | unknown, 0                       |
| 4          | effect                           |
| 5          | speed, 0 to 11, bigger is faster |
| 6          | brightness multiplier, 5         |
| 7 to 10    | 0                                |
| 11         | brightness step, 0 to 9          |
| 12, 13     | unknown, `01 0f`                 |
| 14 to 139  | one brightness per key           |
| 140 to 153 | unknown, `ff` then zeros         |
| 154        | checksum                         |

- Profile is at 2 here, NOT at 3 like on the AIMO
- rockcat stays with speed 1 to 11
- Brightness
  - the step goes through `00 0f 1e 32 46 64 82 a0 c8 ff` (firmware `0xa682`)
  - then x byte 6 / 5 (`FUN_00008194`)
  - the pwm value ends up in byte 10
  - changed on the keyboard? Then it writes the new step back to 11 (`FUN_000022e4`)
- A key is at 14 + its slot in `06`, 126 of them (`FUN_00003318`)
  - the module does `13 + pos - (pos > 64)` with `pos` from `led_mapping.ini`, comes out the same
  - except the US `\` (key 53), which has the `pos` of End. Looks like a typo, rockcat goes by the rule
- Only the brightness of a key can be set, not the colour
  - shown as blue with the byte as alpha
  - LIGHT ON is 255, LIGHT OFF 0, the api takes any alpha (brightest channel x alpha)
- Effects (`FUN_00008788` starts, `FUN_00002144` runs them)
  - 0 off
  - 1 the bytes per key
  - 7 a band running across and back, "breathing"
  - 8 fills up column by column and empties again, "heartbeat"
  - `0x11` keys light up when pressed and fade, Fade FX
  - anything else turns into 7
  - Swarm drew all other numbers from the pc (`FUN_0057beb0`), not done

## Horde, Horde AIMO

`1e7d:300c` and `1e7d:303e`, tables in `horde_tables.inc`, picture in `horde_keys.inc`. The AIMO one is tested (firmware 1.28), the plain one isnt.

- From their modules (`HORDE` v1.0032, `HORDE_AIMO` v1.0136), default profile and `key_data_mapping.txt`
- Firmware `HORDE_V1.28.bin` and `HORDE_AIMO_V1.28.bin`, Cortex-M, loads at `0x2000`

| id   | select | bytes | what                                          | checksum checked |
|------|--------|-------|-----------------------------------------------|------------------|
| `06` | `a0`   | 149   | keys, `[06 95 profile]` + 144 slots           | yes              |
| `07` | `a1`   | 95    | F1 to F12, Print, Scroll, Pause, then with Fn | yes              |
| `08` | `a2`   | 35    | M1 to M5, then with Easy-Shift                | yes              |
| `09` | `a3`   | 11    | the dial, not in rockcat                      | no               |
| `0a` | `a4`   | 8     | Caps Lock and Fn                              | yes              |
| `0b` | `a5`   | 65    | Easy-Shift for 1 to 5, Q to T, A to G, Z to B | yes              |
| `0c` | `b0`   | 6     | `[0c 06 profile 3f]`, no idea, not in rockcat | yes              |
| `0d` | `b1`   | 58    | light                                         | no               |

- `06`: the key number (`kb_matrix.xml` index) IS the slot, Esc 127, A 120, F1 15, Fn 69
- `07`: keys 15 23 31 39 14 22 30 38 13 21 29 37 55 62 111
- `08`: keys 125 133 143 142 141, out of the box the Ryos `d3` to `d7` and `d8` to `dc`
- `09`: `[09 0b profile] [7f 00 00] [7f 00 00]`, one entry per direction of the dial (259) in its custom mode
- `0a`: Caps Lock is key 258, it has no slot
- `0b`: asked for 294 bytes it gives the 65 and then whatever was left in its buffer
- The plain Horde
  - same sizes, also keeps five copies of everything (`FUN_00006c58`)
  - rockcat shows one profile and passes the light on as it is, until somebody has one

### Horde AIMO profiles

- Five real ones in the keyboard, not like the Vulcans
- `05` is `[05 04 active count]`, writing it switches
  - the count was 2 on mine, the firmware keeps it (0 or above 5 becomes 1) and does nothing else with it
- A write counts at once if it is for the active profile
- `0f` is `[0f 08 80 67 00 01 03 00]`, byte 2 is the firmware, `80` = 1.28
- Factory bug: the `08` of profiles 2 to 5 has a wrong checksum
  - the firmware makes them itself and forgets to start the sum at 0 for each one
  - the select says `04` then, the keys in there are fine
  - rockcat reads them anyway, the first write makes them right

### Horde AIMO light

Six strips from left to right. Counted on the number row (ISO) they are 3, 4, 4, 4, 3 and 4 keys wide, the last one is the numpad.

- `0d`

| byte     | what                                                              |
|----------|-------------------------------------------------------------------|
| 2        | profile                                                           |
| 3        | flags, only bit 0 does something                                  |
| 4        | effect                                                            |
| 5        | speed, 1 to 11                                                    |
| 6        | `05`, no idea                                                     |
| 7        | AIMO theme, bit 7 goes away when a colour gets picked on the dial |
| 8 to 10  | no idea                                                           |
| 11       | brightness, 0 to 23 (the steps of the dial)                       |
| 12       | brightness when idle, 0 to 5                                      |
| 13       | idle after that many minutes                                      |
| 14 to 43 | six strips of `[index r g b ff]`                                  |
| 44 to 55 | zeros                                                             |

- The index of a strip
  - 0 to `32`: colour out of the keyboards own palette (51 of them at `0xc8a7`), the rgb next to it doesnt count
  - `33`: the rgb counts, this is what rockcat writes
  - out of the box it is 0, so all red
- Effects (dispatch at `0x26c8`), names are the usual Swarm numbers, only read out of the firmware and not compared by eye

| number  | what it does                                   | in rockcat    |
|---------|------------------------------------------------|---------------|
| 1       | stands still                                   | Fully lit     |
| 2       | on and off                                     | Blinking      |
| 3       | breathing                                      | Breathing     |
| 4       | heartbeat                                      | Heartbeat     |
| 7       | from the middle to the sides and back          | Breathing 2.0 |
| 8       | a band going to and fro                        | Heartbeat 2.0 |
| 9       | drifts through colours of its own              | AIMO          |
| `0a`    | rainbow                                        | Colorwave     |
| 6, `0b` | drift through colours of their own, like 9     | not offered   |

- 9, `0a`, 6 and `0b` dont care about the colours of the strips
- No "off", that is brightness 0
- The dial goes 9, `0a`, 6, 1, 8, 7, `0b`
- Themes: Swarm painted the strips with them, the keyboard only keeps the number, so rockcat doesnt offer them

### Horde AIMO light from the pc

- `[13 08 01 00 00 00 00 00]` takes the light, `[13 08 00 ..]` gives it back
- `[18 18 00 00]` + 6 x `r g b` + `00 00` is a frame, no checksum, nothing gets stored
  - without the `13` first: status `02`
- 67 frames a second went through without a single no, the engine does 30
- The keyboard dims frames by its own brightness, except with effect 9 stored
- Key presses
  - going by the firmware `03` only talks about keys after `[15 x 01]` ("Swarm is running"), which also changes what the dial does
  - rockcat leaves that alone, so no Ripple, no light for Easy-Shift and no idle animation from the engine
  - not tried on the real one

## Backups

- Reports back to back, each as long as that board has it
- `08` (Horde) goes last, so AIMO backups keep their old size

## Neighbours

- Vulcan Pro, TKL Pro, II, II Max, II Mini have other reports altogether, see [vulcan-pro.md](vulcan-pro.md)

## On a real one

Vulcan 120 AIMO (`1e7d:3098`, bcdDevice `0100`), 2026-12-01.

- Reading
  - all selects and sizes are right, status `01` every time
  - `0b` comes with 294 bytes, the 65 byte form at the front
  - `06`, `07`, `0a`, `0b` were byte for byte Swarms default, so slots and factory reports are right
  - `0d` was the firmwares default: effect 1, speed 6, byte 6 `00`, brightness 69, theme `00`, all black
- Writing `0d` works, right colours on the right keys, read back the same
- `0f` answers `[0f 08 83 66 00 01 09 0a]`
  - byte 2 is the firmware on the Ryos, `83` would be 1.31 (Swarm ships 1.36), not checked in the firmware
- `13` reads `[13 08 00 ...]`, the stream doesnt change it
- Light stream works on interface 3, no `13` needed
  - a write is `00` and the 64 bytes
  - writing `05` back as it is (`05 04 00 01`) brings the stored lights back
- It needs time to take in a frame
  - back to back (71 a second): first two or three rows right, the rest flashed wildly
  - 10 ms between frames (42 a second): flickered at the start, then clean
  - 30 ms (23 a second): clean
  - the engine does one every 33 ms, faster is asking for trouble

Horde AIMO (`1e7d:303e`, firmware 1.28), 2026-12-14.

- Reading: all five profiles, `06`, `07`, `0a`, `0b` are byte for byte the factory tables
- Writing `07`, `08`, `0b` and `0d` (profile 5), only the bytes that were meant to change did
- Switching profiles through `05`
- Which strip sits where, with a colour on each
- Wave and fire from the engine
- Not tried: the effects by eye, the idle minutes, key events
