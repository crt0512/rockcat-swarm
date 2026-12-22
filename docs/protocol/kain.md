# Kain 100 and 120 AIMO

Kain 120 `1e7d:2d5c` (tested), Kain 100 `1e7d:2d00` (same monitor class `kain_base_c`, own sensor, nobody here has one). The Kain 200 (`2d5f`, `2d60`) has a class of its own (`kain_200_base_c`, wireless, battery) and stays name only.

- Code: `src/lib/families/kain.cpp`
- roccat-tools never knew this one. Everything is from `ROCCAT_Swarm_Monitor.exe` (class `kain_120_device_c`), the module `kain.dll` (its button presets) and reading a real gray one with firmware 1.15
- Talks like the Kone AIMO, the shared part is in [README.md](README.md)
- Shows up as four hidraw nodes
  - interface 0 the mouse, interface 1 a 64 byte in/out pipe nobody uses here, interface 2 keyboard + consumer + system power + a vendor report `03` (the events, see below)
  - interface 3 has the feature reports and is the one to talk to
  - interface 2 ALSO declares a report `04` (an input report), which is why it showed up twice before the scan started preferring the node where the probe report is a feature report

## Reports

| id   | bytes | what                                                          |
|------|-------|---------------------------------------------------------------|
| `04` | 4     | select and status                                             |
| `05` | 4     | `[05 04 active count]`, write it to switch profile            |
| `06` | 63    | settings                                                      |
| `07` | 69    | buttons                                                       |
| `08` | 1043  | macros, not looked at                                         |
| `09` | 9     | info, firmware in byte 2 (`73` = 1.15)                        |
| `0d` | 11    | colours from the pc, `[0d 0b r g b r g b r g b]`              |
| `0e` | 6     | `[0e 06 01 01 00 ff]` the pc takes the lights, `01 00` gives them back |
| `11` | 13    | something per profile with a checksum, the monitor sends it when it changes. no idea yet |
| `12` | 64    | `[12 40 00 x x y y 01]` live dpi, the monitor sends it when you pick a level |

- `0a`, `0d` and `12` fail when you read them, the rest reads fine
- Selects are four bytes because report `04` is
  - settings `[04 profile 80 00]`
  - buttons `[04 profile 90 00]`
- A frame goes out about every 30 ms in Swarm and nobody waits for the status. 167 frames a second worked here without complaints. The third rgb is a light the 120 doesnt have, it just gets the wheel colour

## Settings, report `06`

The factory profiles (2 to 5 on the one here were never touched): dpi 400 800 1200 1600 3200 with 800 picked, 1000 Hz, roccat blue, and colour wave / breathing / heartbeat / fully lit.

| offset | bytes | what                                                                 |
|--------|-------|----------------------------------------------------------------------|
| 0      | 2     | `06 3f`                                                              |
| 2      | 1     | profile, 0-4                                                         |
| 3      | 2     | `06 06` on every profile seen, probably sensitivity x / y. left alone |
| 5      | 1     | dpi levels enabled, bit n = level n                                  |
| 6      | 1     | active dpi level, 0-4                                                |
| 7      | 10    | dpi x, 5 x 16 bit LE, x 50 (the monitor: 50 to 16000)                |
| 17     | 10    | dpi y, same                                                          |
|        |       | Kain 100: a code per 100 dpi from 200 to 8500 instead (`config/kain/kain_dpi.ini` of the monitor, `KAIN_100_DPI` in the code) |
| 27     | 1     | unknown, `01` on the one changed profile, `00` on the factory ones   |
| 28     | 1     | unknown, `00`                                                        |
| 29     | 1     | polling, 0-3 = 125 / 250 / 500 / 1000 Hz                             |
| 30     | 1     | effect, rockcat numbers: 0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat, 9 AIMO (the pc draws it), 10 colour wave |
| 31     | 1     | effect speed, factory 6                                              |
| 32     | 1     | brightness, factory `ff`                                             |
| 33     | 1     | `0f`, maybe a light switch mask. left alone                          |
| 36     | 15    | 3 lights `[palette index, brightness, r, g, b]`: logo, wheel, a third nobody uses |
| 51     | 1     | AIMO theme, bit 7 a flag                                             |
| 61     | 2     | checksum                                                             |

- The palette index is `14` for roccat blue and `01` for the red / orange factory ones. A colour picked in Swarm left `ff` there, so thats what gets written when you set one
- The monitor only ever draws AIMO (9) itself, 1 to 4 and 10 are the mouse's own. The rest of the effects the engine draws on top while the mouse has fully lit stored

## Buttons, report `07`

`[07 45 profile]`, then 16 slots of 4 bytes, then the checksum. A slot is `[b0 b1 code group]`, which reads as `0x<group><code>0000` in `kain_default_btn_presets.ini` inside `kain.dll`. Slots 0-7 are the buttons in this order: left, right, wheel click, wheel up, wheel down, top thumb, bottom thumb, DPI button. 8-15 the same with Easy-Shift held. All zero = nothing.

Every group was tried on the real one by putting it on the top thumb and pressing it (the logs live outside the repo). What came out:

| group | codes | what |
|-------|-------|------|
| `00`  | -     | nothing |
| `01`  | `01` left, `02` right, `03` middle, `04` double click, `05` forward, `06` back, `07` tilt left, `08` tilt right, `09` scroll up, `0a` scroll down | the mouse buttons. `00` and `0b`+ do nothing |
| `02`  | `01` cycle, `02` up, `03` down | dpi. `0c` / `0d` (the "Precision" preset, with b0 = 1 in some modules) showed nothing, probably dpi while held, not mapped |
| `03`  | `07` volume up, `08` volume down, `09` browser home, `0a` favorites, `0b` search, `0c` stop, `0d` refresh, `0e` ctrl+t, `0f` ctrl+n, `10` my computer | multimedia and browser. `01`-`06` send nothing but an event for the pc, `02` `03` `04` are previous / next / play-pause by the presets |
| `04`  | `01` insert, `02` delete, `03` home, `04` end, `05` page up, `06` page down, `07` left ctrl, `08` left shift, `09` left alt, `0a` win, `0b` caps lock | fixed keys |
| `05`  | `01` power down, `02` sleep, `03` wake | the system power keys. yes it really put the pc to sleep. not offered |
| `06`  | `[00 key mods 06]` | any key, mods are the hid bits (01 ctrl, 02 shift, 04 alt, 08 win), b0 does nothing |
| `07`  | -     | nothing without more data, the mouse even said busy. probably macros |
| `08`  | `01` cycle, `02` next, `03` previous, `04`-`08` profile 1-5 | profiles |
| `09`  | `03` dpi with the wheel, `05` alt+tab, `06` win+tab | Easy-Wheel (hold and scroll). `01` `02` `04` showed nothing |
| `0a`  | `01` Easy-Shift, `02`-`05` only an event (`[03 00 ff 06 down]`) | probably the lock / all devices kinds Swarm did itself, not mapped |
| `0b`  | `01`-`06` only an event (`[03 00 f1 code 06 down]`) | more things for the pc, not mapped |
| `0c`  | -     | nothing, probably the timer |

In the library: what has a `ROCKCAT_BT_*` number gets it, the browser keys, caps lock and win+tab get the numbers the Swarm monitor uses for them (`0x7f`-`0x86`, `0x6f`, `0x47`), insert and delete show as a shortcut. A slot nothing here knows reads as "Something else" and stays on the mouse untouched, same for anything you dont change. The media keys show up but cant be picked: nothing on linux presses the key when the mouse only says "the pc should do that now".

## Events, report `03` on interface 2

| report | what |
|--------|------|
| `[03 00 b0 level]` | dpi level is now 1-5 |
| `[03 00 20 profile]` | profile is now 1-5 |
| `[03 00 ee 00 c7/e7]` | Easy-Shift down / up |
| `[03 00 ef c7/e7]` | a button down / up |
| `[03 00 f0 code 06 1/0]` | group `03` thing for the pc, down / up |
| `[03 00 f1 code 06 1/0]` | group `0b` thing for the pc |
| `[03 00 ff 06 1/0]` | group `0a` `02`-`05` |
| `[03 00 10 ff/01]` | tilt left / right |

- `c7` is down: a dpi press always came as `c7`, the new level, `e7`
- the library reads them from interface 2 by itself (`event_interface` in the device table)
