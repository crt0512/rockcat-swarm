# Kone AIMO Remastered

`1e7d:2e2c`, Swarm product type 47 (`KONE_AIMO_16K`).

- Everything here was checked on real ones with firmware 1.05 unless it says otherwise
- HID feature reports on the interface that declares report `0x06`, little endian
- Where it comes from
  - `ROCCAT_Swarm_Monitor.exe`, `kone_aimo_base_device_c`, does all the talking
  - `KONE_AIMO.dll` v1.0009, `kone_aimo_kernel_c` and the UI pages, has the layouts
- The original Kone AIMO (`2e27`) has a shorter settings report, see [kone-aimo-original.md](kone-aimo-original.md)

## Transfer rules

- Write: `SetFeature(report)`, then poll `GetFeature(0x04, 3 bytes)`
- Read: write the select `[04 a b]`, wait for the status, then `GetFeature` the data report
- Status is byte 1 of `0x04`: `1` ready, `2` invalid data, `3` busy
  - Swarm waits 150 ms before the first poll and gives up after 100 busy answers (`FUN_0042d6c0`)
- Checksum: 16 bit byte sum of everything before it, on `0x06` and macros (`FUN_0042e190`)
  - Note : macros have a twist, see [Macros](#macros---report-0x08)

## Report overview

| id     | bytes | access  | what                                  |
|--------|-------|---------|---------------------------------------|
| `0x04` | 3     | set/get | select `[04 a b]`, status `[04 s ?]`  |
| `0x05` | 4     | set/get | active profile                        |
| `0x06` | 126   | set/get | settings, select `[04 profile 80]`    |
| `0x07` | 75    | set/get | buttons, select `[04 profile 90]`     |
| `0x08` | 1026  | set/get | half a macro                          |
| `0x09` | 9     | get     | info, firmware in byte 2 (105 = 1.05) |
| `0x0d` | 46    | set     | direct LED colours                    |
| `0x0e` | 6     | set     | who owns the LEDs                     |
| `0x0f` | 6     | set/get | sensor calibration                    |
| `0x10` | 16    | set/get | Swarms Easy-Shift / AIMO state        |

## Settings - report `0x06`, 126 bytes

| offset | bytes | what                                     | factory                |
|--------|-------|------------------------------------------|------------------------|
| `0x00` | 2     | `06 7e`                                  |                        |
| `0x02` | 1     | profile, 0-4                             |                        |
| `0x03` | 1     | unknown                                  | 6                      |
| `0x04` | 1     | DPI levels on, bit n = level n           | `0x1f`                 |
| `0x05` | 1     | active DPI level, 0-4                    | 1                      |
| `0x06` | 2x5   | DPI X, x 50                              | 400 800 1200 1600 3200 |
| `0x10` | 2x5   | DPI Y, x 50                              | same                   |
| `0x1a` | 1     | polling, 0-3 = 125 / 250 / 500 / 1000 Hz | 3                      |
| `0x1b` | 1     | angle snapping                           | 0                      |
| `0x1c` | 1     | unknown                                  |                        |
| `0x1d` | 1     | debounce, ms                             | 8                      |
| `0x1e` | 2     | LEDs on, 11 bits                         | `0x07ff`               |
| `0x20` | 1     | unknown                                  | 0                      |
| `0x21` | 1     | effect                                   | 9 (AIMO)               |
| `0x22` | 1     | effect speed                             | 6                      |
| `0x23` | 1     | brightness, 0 = LEDs off                 | 255                    |
| `0x24` | 25    | unknown                                  |                        |
| `0x3d` | 5x11  | LED colours, `[alpha R G B A]` each      |                        |
| `0x74` | 1     | colour theme, bit 7 a flag               | `0x80` to `0x88`       |
| `0x75` | 1     | unknown                                  | 1                      |
| `0x76` | 6     | unknown                                  |                        |
| `0x7c` | 2     | checksum                                 |                        |

- DPI goes from 100 to 16000, Swarm always writes the same for X and Y
- `0x03` does nothing on the real one
  - what Swarm calls "sensitivity" is just the Windows pointer speed (what a shocker i know)
- Only 250 and 1000 Hz were measured
- The last byte of a LED is amber, the firmware overwrites it with its own white mix
- Where to look
  - DPI: `FUN_6a4133f0` (values), `FUN_6a413640` (factory)
  - polling, angle snapping, debounce: `FUN_6a41f580`, `FUN_6a41f240`, `FUN_6a41f3e0`, resets in `FUN_6a420090`
  - lighting: `FUN_6a457150` (defaults), `FUN_6a456fd0` (LED write)

### Lighting effect values

| value | Swarm name      | what the mouse does                               |
|-------|-----------------|---------------------------------------------------|
| 0     |                 | LEDs off                                          |
| 1     | Fully lit       | the stored colours                                |
| 2     | Blinking        | blinking                                          |
| 3     | Breathing       | breathing                                         |
| 4     | Heartbeat       | not rendered, keeps the last frame                |
| 5     |                 | colour cycle                                      |
| 6     | Snake           | snake                                             |
| 7     | Breathing (2nd) | a dot running over white                          |
| 8     | Heartbeat (2nd) | similar moving light                              |
| 9     | AIMO            | not rendered, see [On a real one](#on-a-real-one) |
| 10    | Colorwave       | moving colours                                    |
| 11    | Custom          |                                                   |

- 5 is firmware only, Swarm never offers it
- 4, 7, 8 and 9 are drawn by the pc, rockcats engine does the same
- Swarm sends `[0e 06 01 00 00 ff]` for effect 1 and `[0e 06 01 01 00 ff]` for the rest, then draws with `aimo.dll`
- Names are from `CMouse_Effect_Setting` in `utility.dll` (`FUN_65e67040`)

### AIMO colour themes

- The low bits of `0x74` pick one of 10 themes in `data/Swarm/aimo_color_theme.dat`
  - the file is a `QDataStream` of 10 x 3 `QColor`s
- Factory profiles use 0, 6, 8, 5, 1
- Which LED gets which colour
  - colour 1: 0, 1, 5
  - colour 2: 2, 3, 6, 7
  - colour 3: 4, 8, 9, 10

### LED indices

Front to back:

| LED            | Position     |
|----------------|--------------|
| 0              | scroll wheel |
| 1, 2, 3, 4, 9  | left side    |
| 5, 6, 7, 8, 10 | right side   |

## Buttons - report `0x07`, 75 bytes

```
07 4b <profile> { <type> <p1> <p2> } x 24
```

- No checksum
  - Swarm sends one anyway (77 bytes), the mouse doesnt care
- 0-11 are the buttons, 12-23 the same with Easy-Shift[+]
- Order: left, right, middle, tilt left, tilt right, wheel up, wheel down, thumb forward, thumb backward, thumb Easy-Shift, DPI up, DPI down
- Factory (`FUN_6a44ea50`)
  - normal: `01 02 03 09 0a 0d 0e 07 08 41 15 16`
  - Easy-Shift: `00 00 23 21 22 26 27 00 00 00 11 12`
- Types: ROCCATs common table, see `rockcat_button_type` in `include/rockcat/rockcat.h`
  - `0x01` click, `0x30` macro, `0x33`-`0x37` EasyAim, `0x41` Easy-Shift, `0x51`-`0x54` its variants
  - `0x05` shortcut
    - p1 modifiers: Shift `0x02`, Ctrl `0x04`, Alt `0x08`, Win `0x10`
    - p2 HID usage, comes out as a keyboard report on interface 1
  - `0x17`-`0x19` (sensitivity) do nothing on this mouse (`FUN_00003016` in the firmware)
  - `0x8c`-`0xbb` are host actions, N = type - 0x8b
    - the mouse only sends `[03 00 f2 N 00]` on press and `[03 00 f2 N 01]` on release
    - rockcat uses N = 1 / 2 for brightness up / down (`0 1 2 3 6 11 21 39 72 134 255`)
- Note : writing a profile hands the LEDs back to the firmware (`0x0e` then says `host = 0`)

## Macros - report `0x08`

- Write: two reports of 1026 bytes, `[08 01 data[0..1023]]` and `[08 02 data[1024..2047]]`, rest zeros
- Read: select `[04 profile|0x10 button]` / `[04 profile|0x20 button]`, then `08` (`FUN_004b1560`)

| offset  | bytes | what                                    |
|---------|-------|-----------------------------------------|
| `0x000` | 1     | profile                                 |
| `0x001` | 1     | button, 0-23                            |
| `0x002` | 1     | loop count                              |
| `0x003` | 40    | macro set name                          |
| `0x02b` | 32    | macro name                              |
| `0x04b` | 2     | keystroke count, mode in the top 4 bits |
| `0x04d` | 4x480 | keystrokes                              |
| `0x7cd` | 2     | checksum                                |

- Mode: 0 on press, 1 while pressed, 2 infinite
- Keystroke: `[usage action delay16]`, action 1 press / 2 release, delay in ms
- Checksum: byte sum of everything before it plus `0x0e + 0xd2 + 0x07`
  - Swarm keeps a `[0e d2 07]` header (id and size) in front of the macro on the pc and sums it in
  - THE HEADER NEVER GOES TO THE MOUSE
    - rockcat up to 2.1.5 sent it, the mouse took `0e d2` for profile 14, button 210
    - the macro ended up on profile 2, button 11, probably `(profile x 24 + button) & 127`
- Empty slot: all `ff`
- Swarm leaves a few garbage bytes after the checksum (`4a` here), they mean nothing

## Profile switching - report `0x05`

- `GetFeature(0x05, 4)` gives `[05 04 active count]`
- Write the same with a new `active` to switch (`FUN_004b9840`)

## Firmware notes

`KONE_AIMO_16K_V1.05.bin` out of the Swarm module, plain Cortex-M (vectors at 0, RAM at `0x10000000`). For Ghidra use `-processor ARM:LE:32:Cortex` and `tools/re/FwFix.java`.

- **LEDs are R, G, B + amber**
  - every firmware effect goes through `FUN_00005a04`: amber = min(R, G), then R and G get reduced by 20 % of it
  - thats why the mouses own white looks mint
- **Easy-Shift[+] colour is hard-coded**
  - `FUN_00006462` makes all 11 LEDs #059cfa (`R 05 G 9c B fa`) while its held, no report changes that
  - `FUN_000067d6` skips it only when the live effect (`RAM 0x10000d87`) is 9 (AIMO)
  - so for another colour: keep effect 9 stored and draw from the pc ("render with engine")
- **Button events**: `03 00 ee hi lo`, a bitmask of pressed buttons once the host enabled it
  - Easy-Shift alone gives `02 00`

## Sensor calibration (TDCU) - report `0x0f`

`[0f 06 mode state value]`, mode 0 factory, 2 custom, value is the result (16 bit). From `dcu_calibration_fm` (`FUN_6a467480`, `FUN_6a467b80`).

1. `[0f 06 02 ff 00 00]` without waiting, the mouse sends `03 00 30 01 00`
2. Move the mouse until `0x04` goes from `3` (busy) to `1`
3. `[0f 06 02 01 00 00]` keeps it, `[0f 06 02 00 00 00]` throws it away

## Direct lighting

- `[0e 06 x host override brightness]` (`FUN_0000143a`, case 0xe)
  - `host`: 1 = the pc has the LEDs, 0 = back to the profile
  - `override`: not 0 = use `brightness` instead of the profiles one
    - Note : without it nothing shows on a profile with brightness 0
  - Swarm sends `[0e 06 01 01 00 ff]`
  - rockcat sends `[0e 06 01 01 ff ff]` and does the brightness itself
- `[0d 2e]` + 11 x `[R G B A]` are the colours, A = amber
  - rockcat draws the white part, min(R, G, B), as R 200 / G 190 / B 170 / A 255 (calibrated by eye)

## On a real one

Firmware 1.05, recording in `tests/captures/kone-aimo-remastered-readonly.cap`.

- Written on profile 5 and read back
  - dpi, active level, polling, angle snapping, debounce
  - effect, speed, brightness, every LED
  - a button per layer, a macro (on button 9)
- With that profile active
  - red breathing at half brightness worked
  - the macro typed
  - Easy-Shift + front thumb turned the volume up
- Restored afterwards, all five profiles byte for byte the same
- Effect 9 (AIMO) without an engine isnt nothing, this one breathed between pale purple and blue by itself
