# Sova

Membrane `1e7d:2f76` and mechanical (MK) `1e7d:2f94`.

- Code: `src/lib/families/sova.cpp`, pretend ones `sova-membrane` and `sova-mk`
- From roccat-tools 5.9.1 (`sova/libroccatsova/`)
- Tested
  - membrane (firmware 1.27): read, written, switched
  - MK (firmware 1.23): read and lit from the pc, nothing written yet
- Talks like a [Ryos](ryos.md), same events on `03`
  - interface 1 has the reports, the other two nodes declare nothing
  - ready right after a select, so 2 ms wait instead of 150 (backup takes 0.7 s instead of 5)

## Reports

| id   | bytes | select        | what                                        |
|------|-------|---------------|---------------------------------------------|
| `05` | 4     |               | `[05 04 active count]`                      |
| `06` | 149   | `a0`          | primary, a byte per slot, 144 slots         |
| `07` | 95    | `a1`          | F1 to F12, Print, Insert, Del, then with Fn |
| `0a` | 13    | `a4`          | Caps Lock in byte 3                         |
| `0b` | 294   | `a5`          | 40 keys with Easy-Shift held                |
| `0c` | 6     | `b0`          | game mode key mask                          |
| `0d` | 160   | `b1`          | light                                       |
| `0e` | 2002  | profile, slot | one macro                                   |
| `0f` | 8     |               | info, firmware in byte 2 (`7f` = 1.27)      |

- `05`: the count says 1 on the real one, write it back with the new active profile to switch
- `07` and `0b` have 3 bytes per key
- `0a`: the rest is unknown and passed through
- `0b`: two byte size, 168 bytes of leftovers after the 40 keys
- `0e`: `[0e size16 profile slot loop setname[40] name[32] count16 keys[480 x 4] sum]`
- Note : the first select after a write ends in status 4 and the read gives you the old selection, so rockcat just selects again

## Keys

- Inputs are Swarms numbers from `kb_matrix.xml`, 0 to 143 = the slot in `06`
  - roccat-tools has Z, U and Y in the wrong slots (`sova_key_relations.c`)
  - which kind a key is (plain, Easy-Shift, function, Caps Lock) is still from there
- Layers
  - 0 normal
  - 1 Easy-Shift, only the 40 keys of `0b`, macro slot = place in `0b`
  - 2 Fn, second half of `07`
- Esc and Fn cant be changed
- Factory reports are the roccat-tools defaults, they match the real one

### MK

Same reports, but the slots go column by column from the left like on the Ryos (F1 0, Esc 1, ` 2, 1 3, Tab 4, Caps Lock 5, ...).

| key                | membrane          | MK                |
|--------------------|-------------------|-------------------|
| Esc                | 120               | 1                 |
| Caps Lock          | 225               | 5                 |
| Fn                 | 241               | 71                |
| F1 to F6           | 72 17 25 50 43 32 | 0 8 17 16 24 32   |
| F7 to F12          | 24 16 73 41 49 64 | 40 49 48 56 64 72 |
| Print, Insert, Del | 96 80 81          | 80 88 89          |

- Caps Lock and Fn
  - membrane: outside the slots
  - MK: have a slot (holding `39` and `e7`), Caps Lock is still byte 3 of `0a` though
- Own key table and factory `06`, the rest (`07 0a 0b 0c 0d`) is the same as the membrane
- Swarm calls Insert and Del "Scroll" and "Break" here, rockcat doesnt

## Light

Report `0d`:

| byte   | what                                   |
|--------|----------------------------------------|
| 4      | effect, 0 to 6                         |
| 5      | speed, 0 to 2                          |
| 6 to 9 | effects for on, sleep, wake and switch |
| 11     | brightness, 0 to 5                     |
| 13     | minutes until it sleeps                |

- Effects: 0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat, 5 impulse, 6 heatmap
- Speed is 1 to 3 in rockcat
- 6 to 9 are passed through

### Light from the pc

Works like on the [Ryos](ryos.md), on both:

- `[13 08 01 ...]` takes the leds
- `18` is a frame, `13` byte 6 says if it was taken
- `[13 08 00 ...]` gives them back

| offset | bytes | what                         |
|--------|-------|------------------------------|
| 0      | 2     | `18 a1`                      |
| 2      | 15    | a bit per led, 1 = on        |
| 17     | 142   | brightness per led, 0 to 255 |
| 159    | 2     | checksum                     |

- The led number is the key number, MK keys are 0 to 95
- "fully lit" is stored while the engine draws

Membrane, one backlight for the whole board:

- same level in every slot fades the whole thing
- 144 frames a second went through
- the engine does equalizer, a flame and scripts
  - settings are the mouse ones without colours and single key stuff
  - idle and wake up work too, the keyboard says when keys go down

MK, a white led with its own brightness per key:

- 53 frames a second went through, none refused
- brightness is the whole byte
  - Swarm has a `v / 255 * 63` next to the frame code, ignore that
- its own brightness setting (`0d` byte 11, Fn + F11) doesnt dim frames, so the engine does
- a key is as bright as the brightest channel of its colour times alpha
- the engine does wave, ripple, heatmap, equalizer, fire and drip
- Stuck frames
  - with heatmap (6) stored the last frame stays after giving the leds back and typing does nothing
  - switching profile and back clears it
  - so the pc probably has to draw heatmap, like on the Ryos
- Note : the engine is a bit finicky on the MK (2026-12-05), not as smooth as on the Ryos boards, no idea why yet

### No light per key in the MK profiles

- a light per key only exists while the pc sends frames
- `17` isnt used here, select `b3` is refused
- bytes 14 and up of `0d` are unused
- Where to look
  - firmware `Sova_Mechanical_V1.23.bin` (Cortex-M, loads at `0x2000`)
    - five `0d` at `0x75000`
    - `FUN_000065e8` builds them, `FUN_00008eec` hands bytes 3 to 13 to the light engine
    - `FUN_000024f4` saves the brightness after Fn + F11
  - monitor `sova_mechanical_device_c`
    - `FUN_004f10e0` writes `0d`, never `17`
    - `FUN_004ef960` draws two effects from key presses: 6 heatmap (`FUN_00452600`), 7 probably ripple (`FUN_00455840`)

## Not tried on the real one

- writing a macro
- changing the Fn and Easy-Shift layers (writing them back unchanged works)
- if led bit off and brightness 0 look the same
