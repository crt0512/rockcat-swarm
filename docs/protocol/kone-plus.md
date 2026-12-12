# Kone[+] and friends

The Kone line between the original Kone and the Kone AIMO, all talking the same way. A Kone Pure Military (firmware 1.12) was on the desk here, nobody has held any of the others. The Kone Pure Color is the Kone Pure in other colours, same id.

| mouse                   | usb id      | sim                     | buttons | lights |
|-------------------------|-------------|-------------------------|---------|--------|
| Kone[+]                 | `1e7d:2d51` | `kone-plus`             | 12      | 4      |
| Kone XTD                | `1e7d:2e22` | `kone-xtd`              | 12      | 4      |
| Kone XTD Optical        | `1e7d:2e23` | `kone-xtd-optical`      | 12      | 4      |
| Kone Pure               | `1e7d:2dbe` | `kone-pure`             | 9       | 1      |
| Kone Pure Optical       | `1e7d:2db4` | `kone-pure-optical`     | 9       | 1      |
| Kone Pure Military      | `1e7d:2dbf` | `kone-pure-military`    | 9       | 1      |
| Kone Pure Optical Black | `1e7d:2dc2` | (uses the Military one) | 9       | 1      |

- Code: `src/lib/families/kone_plus.cpp`, pretend ones in `kone_plus_sim.inc`
- All from roccat-tools 5.9.1 (`koneplus/`, `konextd/`, `konextdoptical/`, `konepure/`, `konepuremilitary/`, `konepureoptical/`)
- Talks like everything else, see [README.md](README.md)
  - roccat-tools waits 110 ms after a write before polling
  - use the node that declares report `06` (interface 0)

## Reports

| id        | bytes        | what                                          |
|-----------|--------------|-----------------------------------------------|
| `01`      |              | plain mouse report                            |
| `03`      | 5 (8)        | [events](#events-report-03)                   |
| `04`      | 3            | select and status                             |
| `05`      | 3            | active profile, `[05 03 profile]`             |
| `06`      | 43 / 46 / 31 | settings                                      |
| `07`      | 77 / 59      | buttons                                       |
| `08`      | 2082         | one macro, in one piece                       |
| `09`      | 6            | info, `[09 06 firmware dfu ? ?]`              |
| `0a`      | 8            | unknown                                       |
| `0c`      | 4 / 1028     | sensor registers and picture (not done)       |
| `0d`      |              | SROM write, XTD and Pure only                 |
| `0e`      | 3            | who handles the multimedia buttons            |
| `0f`      | 6            | distance and tracking control unit (not done) |
| `10`      | 16           | Talk FX, the lights from the pc               |
| `1b` `1c` |              | firmware update, nope                         |

- `04` selects
  - settings `[04 profile 80]`
  - buttons `[04 profile 90]`
  - macro `[04 profile button]`
  - Note : status 0 is "critical" in roccat-tools
- `05` is 3 bytes here, the Kone AIMO has 4. Write it to switch
- `09` firmware 100 = "1.00"
  - writing `0b` as firmware RESETS THE MOUSE, rockcat never does that
- `0c` has the 30x30 sensor picture for calibrating
- `0e` is `[0e 03 state]`
  - 1 the driver handles the multimedia buttons
  - 0 the mouse sends them itself
- `0f` is `[0f 06 dcu tcu median action]`

## Settings, report `06`

Same for all of them:

- byte 2 is the profile, 0-4
- sensitivity 1-11, 6 is the middle
- xy sync 1 = x and y are seperate
- dpi levels enabled: bit n = level n
- polling 0-3 = 125 / 250 / 500 / 1000 Hz
- effect speed 1-3
- a light is index, r, g, b, index `ff` = use the rgb
- colour flow: 0 off, 1 all at once, 2 up, 3 down, 4 left, 5 right

### Kone[+] and Kone XTD, 43 bytes

| offset | what                       |
|--------|----------------------------|
| 0      | `06 2b profile`            |
| 3      | xy sync                    |
| 4, 5   | sensitivity x, y           |
| 6      | dpi levels enabled         |
| 7      | 5 dpi levels x             |
| 12     | active dpi level           |
| 13     | 5 dpi levels y             |
| 18     | Talk FX allowed, XTD only  |
| 19     | polling                    |
| 20     | lights on, bit n = light n |
| 21     | effect mode                |
| 22     | colour flow                |
| 23     | effect                     |
| 24     | effect speed               |
| 25     | 4 lights                   |
| 41     | checksum                   |

- Effects: 0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat
- Lights: top left, bottom left, top right, bottom right
- Dpi
  - Kone[+]: dpi / 100, 100-6000
  - XTD: dpi / 50, the vendor tool offers 200-8200 in steps of 200
  - y levels "can be set differently, reported in events, but not used" says roccat-tools
- Effect mode "does nothing", also roccat-tools. Premium design
- Colours
  - Kone[+]: only its table of 33, rockcat picks the closest and never writes `ff`
    - if it would take `ff` is anybodys guess
  - XTD: the index of the first light decides table or custom for all four, so rockcat sets all to `ff`

### Kone XTD Optical, 46 bytes

Same as above up to 25, except:

| offset | what                                               |
|--------|----------------------------------------------------|
| 7      | 5 dpi levels, y                                    |
| 13     | 5 dpi levels, x                                    |
| 18     | advanced: bit 0 angle snap, bit 1 sensor alignment |
| 41     | the advanced byte again                            |
| 42     | angle snap strength, 1-6                           |
| 43     | sensor alignment, degrees + 30                     |
| 44     | checksum                                           |

- Dpi is dpi / 50, 100-6400 in steps of 100
  - x and y are called that way around in roccat-tools, which writes the same into both
- Both advanced bytes get written, only the one at 41 gets read
- Alignment is 0-60
  - the roccat-tools struct says signed +-30, but it always writes +30

### Kone Pure, 31 bytes

| offset | what                                    |
|--------|-----------------------------------------|
| 0      | `06 1f profile`                         |
| 3-17   | like the Kone[+]                        |
| 18     | unknown                                 |
| 19     | polling                                 |
| 20     | bit 0 = light on                        |
| 21     | 0 = colour out of the table, 1 = custom |
| 22     | colour flow                             |
| 23     | effect: 0 off, 1 fully lit, 2 breathing |
| 24     | effect speed                            |
| 25     | the one light                           |
| 29     | checksum                                |

- Dpi is dpi / 50, 200-8200 in steps of 200
- The light bit is "only recognized when effect type = breathing"
- Breathing is 2 here, rockcat calls it 3 like everywhere else

### Kone Pure Optical, 31 bytes

The Pure with another dpi block:

- 7-11 five codes, 12-16 unused, 17 active level
- codes: `10` 400, `00` 800, `11` 1200, `12` 1600, `13` 2000, `02` 3200, `03` 4000
  - nothing else exists, rockcat refuses 2400

### Kone Pure Military and Optical Black, 31 bytes

NO checksum on these.

| offset | what                               |
|--------|------------------------------------|
| 3-17   | like the Kone[+]                   |
| 18     | advanced, like the XTD Optical     |
| 19-24  | like the Pure                      |
| 25     | the light: index, red, BLUE, green |
| 29     | angle snap strength, 1-6           |
| 30     | sensor alignment, degrees + 30     |

- Dpi is dpi / 50, 100-5000 in steps of 100, x and y seperate
- Blue before green is probably not a typo, roccat-tools has an extra struct for it

## Buttons, report `07`

`[07 size profile]`, 3 bytes per button (function, parameter 1, parameter 2), checksum.

- Note : the Kova and Kone AIMO have no checksum here, these do
- 12 button mice (77 bytes)
  - left, right, middle, thumb forward, thumb backward, tilt left, tilt right, wheel up, wheel down, plus, minus, top
  - then the same with Easy-Shift[+]
- Pures (59 bytes)
  - left, right, middle, thumb forward, thumb backward, wheel up, wheel down, plus, minus
  - then the same with Easy-Shift[+]
- Functions: the usual `ROCKCAT_BT_*`, plus
  - `17` / `18` / `19` sensitivity cycle / up / down
  - `42` Easy-Wheel sensitivity, `47` Easy-Wheel aero flip 3d
  - a shortcut is `05 modifiers key`
- Factory, from the default rmp files
  - normal: `01 02 03 07 41 09 0a 0d 0e 15 16 1a`
  - Easy-Shift: `08 07 25 06 00 21 22 26 27 11 12 1b`
  - Pures: same without tilt and top

## Macros, report `08`

One report, 2082 bytes, select `[04 profile button]`. Button is its index in `07`, 0-23 (Pures 0-17).

| offset | what                                                                 |
|--------|----------------------------------------------------------------------|
| 0      | `08`                                                                 |
| 1      | size, 16 bit, `22 08`                                                |
| 3      | profile                                                              |
| 4      | button                                                               |
| 5      | loop count                                                           |
| 6      | 24 bytes unknown                                                     |
| 30     | 24 bytes macro set name                                              |
| 54     | 24 bytes macro name                                                  |
| 78     | number of keystrokes, 16 bit                                         |
| 80     | 500 keystrokes of 4 bytes: key, 1 press / 2 release, delay ms 16 bit |
| 2080   | checksum                                                             |

- rockcat only has room for 480 keystrokes
- The 24 unknown bytes get written as zeros, same as roccat-tools
- No `22 08` as size = empty slot (GUESS)

## Events, report `03`

`[03 00 type data1 data2]`, some mice add 3 bytes of junk.

| type        | what                                      |
|-------------|-------------------------------------------|
| `10`        | tilt                                      |
| `1b`        | scroll                                    |
| `20`        | profile switched, data1 = profile         |
| `60`        | quicklaunch                               |
| `80` / `90` | timer start / stop                        |
| `a0`        | open driver                               |
| `b0`        | dpi switched, data1 = level + 1           |
| `c0`        | sensitivity                               |
| `f0`        | multimedia                                |
| `ff`        | a button with Easy-Shift or talk function |

- `ff`: data1 = button + 1, data2 0 down / 1 up
- rockcat turns `20` `b0` `c0` into "changed" and `ff` into Easy-Shift

## Lights from the pc, report `10`

- Everyone but the XTD: `[10 10 ff ff ff state zone 0 effect speed r g b r g b]`
  - the three `ff` leave Easy-Shift, its lock and Easy-Aim alone
  - state 1, zone 1, effect 1, speed 1 and the colour twice, like roccat-tools does it
  - one colour for the whole mouse
  - the Pures have one light anyway, so the effects engine draws on them (equalizer, fire, lua, strobe), the profile keeps "fully lit" stored meanwhile so the mouse shows its own colour once the engine is gone
  - a real Military (firmware 1.12) took 166 of these a second without complaining
  - off: state 0 and zeros after the `ff`
- Kone XTD: `[10 10 02 effect rgb rgb rgb rgb]`
  - mode 2 = "gfx", effect 1 on, 2 blink, a colour per light
  - roccat-tools never switches it off again, so `direct off` sends the off from above and hopes
    - still stuck? try switching profile or writing a setting

## Not done

- No name in the api yet, but they survive every write
  - sensitivity x / y, xy sync
  - Talk FX allowed (XTD)
  - colour flow direction
  - angle snap strength, sensor alignment
- TCU / DCU (`0f` and `0c`)
- The original Kone (`2ced`), see [kone](kone.md)
  - uses USB control requests with odd wValues (`0x5a`, `0x15a`, ...), only the kernel driver `hid-roccat-kone` can send those, hidraw cant
