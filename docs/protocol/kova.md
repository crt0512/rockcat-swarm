# Kova 2016

Gray (`1e7d:2cee`), white (`2cef`) and black (`2cf0`).

- Code: `src/lib/families/kova.cpp`
- Layouts from roccat-tools 5.9.1 (`kova2016/libroccatkova2016/`), checked on a real gray one (firmware 1.18), the white one works too
- Talks like the Kone AIMO with smaller reports, the shared part is in [README.md](README.md)
- Shows up as two hidraw nodes, use the one that declares report `06`

## Reports

| id   | bytes | what                                               |
|------|-------|----------------------------------------------------|
| `04` | 3     | select and status                                  |
| `05` | 4     | `[05 04 active count]`, write it to switch profile |
| `06` | 28    | settings                                           |
| `07` | 75    | buttons                                            |
| `08` | 1026  | half a macro, `[08 n data...]`, n = 1 or 2         |
| `09` | 8     | info, firmware in byte 2 (`76` = 1.18)             |

- Selects
  - settings `[04 profile 80]`
  - buttons `[04 profile 90]`
  - macro halves `[04 profile+10 button]`, `[04 profile+20 button]`

## Settings, report `06`

| offset | bytes | what                                         |
|--------|-------|----------------------------------------------|
| 0      | 2     | `06 1c`                                      |
| 2      | 1     | profile, 0-4                                 |
| 3      | 2     | unknown, always `00 06`                      |
| 5      | 1     | handedness, `ff` right, `fe` left            |
| 6      | 1     | dpi levels enabled, bit n = level n          |
| 7      | 5     | dpi levels, x 50, 250 to 7000                |
| 12     | 1     | active dpi level, 0-4                        |
| 13     | 1     | polling, 0-3 = 125 / 250 / 500 / 1000 Hz     |
| 14     | 1     | light bits                                   |
| 15     | 1     | colour flow, 0 / 1                           |
| 16     | 1     | effect: 1 fully lit, 2 blinking, 3 breathing |
| 17     | 1     | effect speed, 1-3                            |
| 18     | 4     | light pipe: palette index, r, g, b           |
| 22     | 4     | wheel: palette index, r, g, b                |
| 26     | 2     | checksum                                     |

- Light bits
  - 0 light pipe on (the strip at the back)
  - 1 wheel on
  - 4 / 5 that light uses its own rgb instead of the palette
- Speed 1-3 is what the vendor tools offer, a real profile had 0 in there anyway

## Buttons, report `07`

`[07 4b profile]`, then 24 x 3 bytes: function, parameter 1, parameter 2. No checksum.

- 12 buttons, then the same 12 with Easy-Shift[+]
- Order: left, right, middle, left Smart Cast, left forward, left backward, right Smart Cast, right forward, right backward, top, wheel up, wheel down
- Functions are the usual `ROCKCAT_BT_*`
  - a shortcut is `05 modifiers key`
  - `26` is volume up, roccat-tools has up and down swapped

## Macros, report `08`

1997 bytes cut into two halves of 1024, the second one padded.

- Layout
  - profile, button (0-23), loop count
  - set name, 40 bytes
  - macro name, 32 bytes
  - event count, 16 bit
  - up to 480 events of 4 bytes: key, 1 press / 2 release, 16 bit delay in ms
- Empty slot: all `ff`
- No checksum, the Kone AIMO has the same layout with one at 1997
  - Note : be suspicious! Nobody has played a rockcat macro on a real Kova yet, and a real Tyon wouldnt play one without it (see [classic.md](classic.md))

## Lights from the pc, report `10`

"Talk FX": `[10 10 ff ff ff state zone x effect speed r g b r g b]`

- the three `ff` leave Easy-Shift and Easy-Aim alone
- rockcat sends `01 03 01 01 02` for state, zone, x, effect, speed and the colour twice, then checks `04`
  - Note : with x and speed at 0 green turned the lights OFF
- both lights get the same colour, no way around it
- state 0 and zeros after the `ff` gives them back
- 83 colours a second ran smooth on the real one (`rockcat-cli direct demo`)
- used for "Colour flow, smooth" because the mouses own one goes in visible steps
  - "fully lit" is stored meanwhile, so without the engine it just shows its colours
  - which effect the pc draws is remembered on the pc

## Checked by hand on the gray one

- switching profile through `05`, lights and dpi follow

## Not looked at yet

- `03` input reports
  - Easy-Shift sends nothing on the control node
  - `03 00 e5 0a 00` showed up once, nobody knows why
  - profile and dpi switches werent watched
- reports `0a`, `0c`, `0e`, `0f`, `1a`
