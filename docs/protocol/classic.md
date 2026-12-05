# Nyth, Tyon, Kiro, Savu, Kone EMP, Kone Pure Owl-Eye, Leadr, Kova AIMO

The mice that talk like the Kova 2016 ([kova.md](kova.md)) with reports of their own sizes. One table per mouse in `src/lib/families/classic.cpp` (`NYTH`, `TYON`, `KIRO`, `SAVU`), one profile class for all of them. Everything here is out of roccat-tools 5.9.1 (`nyth/`, `tyon/`, `kiro/`, `savu/`). A black Nyth and a black Tyon were here since, see their own sections. Pretend ones: `nyth`, `tyon`, `kiro`, `savu`, `kone-emp`, `kone-pure-owl-eye`, `leadr`, `kova-aimo`.

The conversation is the Kova one: `[04 profile request]` select, read the report, after a write poll `04` until it says ready. Settings on `06` (select `80`), buttons on `07` (select `90`), 3 bytes per button, normal layer then Easy-Shift. Macros on `08`, firmware in byte 2 of `09`.

| | Nyth `2e7c` / `2e7d` | Tyon `2e4a` / `2e4b` | Kiro `2c38` | Savu `2d5a` |
|---|---|---|---|---|
| profiles | 5, `[05 04 index count]` | 5, `[05 03 index]` | 1 | 5, `[05 03 index]` |
| settings | 33, checksum | 30, checksum | 65 with the buttons in it, no select, checksum at 50, 13 spare bytes after | 16, checksum |
| buttons | 123, no checksum, 20 buttons | 99, no checksum, 16 buttons | in the settings at 20, 10 buttons, one layer | 47, checksum, 7 buttons |
| dpi | 5 levels, 16 bit, 200 to 12000 in 10s | 5 levels, a byte x 50, 200 to 8200 | 5 levels, a byte x 50, 250 to 4000 | 4 fixed: 400 800 1600 4000, byte 7 says which |
| lights | 2, index r g b, on bits 0 1, own colour bits 4 5 | 2 (wheel, bottom), index r g b spare, own colour bit 4 for both | 1, own colour bit 2 | 1, index `10` = own colour |
| effect | byte 21: 0 off 1 lit 2 blink 3 breathe 4 heartbeat | byte 16, same numbers | byte 13, 1 to 3 | bit 1 of byte 9 = breathing, bit 0 = on |
| colour flow | byte 20 (0 off, 1 to 3 how) | byte 15, same | byte 12 | bit 2 of byte 9 |
| macros | two halves of 1024 | two halves of 1024, short names, pauses, see "Tyon on a real one" | none | its own 2083 byte layout, not done |
| extra | button set preset `0a` (select `a0`, 30 bytes) carried along | | left handed bit 6 of byte 10 | |

Polling is the shared `0 125, 1 250, 2 500, 3 1000` everywhere, on the Tyon and Kiro in the low half of the byte (the Tyon keeps its talk fx switch in the other half, the Kiro its side button switches).

Factory settings: the Nyth and Kiro ones are roccat-tools default arrays. Tyon and Savu have only default rmp files, their settings are put together from those values (that only matters for the pretend ones). The Savu's factory buttons are the type bytes out of the rmp, the Tyon's were read off a real one (see below).

## Nyth sensor (TCU and DCU)

Out of roccat-tools (`nyth_control_unit.c`, `nyth_tcu_calibration_assistant.c`). Report `0f`, 6 bytes, not per profile: `[0f 06 dcu tcu 00 action]`, `ff` in `dcu` or `tcu` leaves that one alone.

- read: `dcu` is the lift-off distance (0 off, 1 extra low, 2 low, 3 normal), `tcu` 1 = calibrated to the surface, 0 = factory tracking
- calibrate: write `tcu 1 action 1`, move the mouse in slow circles, the mouse sends the input report `[03 xx 30 ..]` when its done (roccat-tools gives it 15 s, about 8 is normal), then `tcu 1 action 3` keeps it and `tcu 1 action 4` throws it away
- `tcu 0 action 0` goes back to the factory tracking, `dcu N tcu ff action 0` sets the lift-off distance

A real one (black, firmware 1.38) reads `0f 06 00 00 00 00` untouched: factory tracking, and a lift-off distance of 0, which by roccat-tools would be "off". Calibrating and the lift-off distance have only run against the pretend mouse so far.

## Tyon on a real one

A black Tyon (`2e4a`) with firmware 1.33, read out with `backup` (`tests/captures/tyon-black-readonly.cap`). The settings (30 bytes) and buttons (99) are where roccat-tools has them, every settings checksum was right. Written on profile 2, which was not the active one, and read back: dpi, active level, levels on, polling, effect, speed, colour flow, both light colours, a button in each layer. The mouse answered "ready" and "busy" only. Restored from the backup afterwards, all five profiles byte for byte what they were.

- **buttons**: the roccat-tools order is right. Every button but left and right got a letter of its own and was pressed: wheel click, wheel up and down, the two left of the left button (front = left forward), the two right of the right button, the fin (pushed left = fin left), the jog on the thumb side (paddle up and down), the thumb buttons in front of and behind it (thumb forward and back) and the pedal under the thumb. The Swarm numbers the Leadr picture prints on them are another order: 1 2 3 left, right, middle, 4 5 wheel up and down, 6 7 left forward and back, 8 9 right forward and back, 10 11 fin left and right, 12 13 thumb forward and back, 14 the pedal, 15 16 the paddle (which of 10/11 and 15/16 is which is a guess). The views of Tyon and Leadr map them that way (`inputs` in `tools/assets/views.json`).
- **factory buttons**: profiles 2 and 3 on this one were the same and look untouched (dpi 800 1600 3200 6400 8200, roccat blue). They are what "reset buttons" writes now. The roccat-tools rmp had the fin the other way around (fin right tilting left) and another Easy-Shift layer.
- **lights**: Swarm left bits 4 and 5 set in byte 14 (`30` with both lights off, `33` with both on), rockcat sets only bit 4. With only bit 4 both lights still showed the colours sent (wheel red, bottom green, seen on the mouse), so bit 4 is enough. What bit 5 does is not known.
- **types `60` to `8b`**: the Tyon counts its own way up there (roccat-tools `tyon_profile_buttons.h`): `60` to `69` XInput buttons 1 to 10, `6a` to `73` XInput axes (Rx, Ry, X, Y, Z, up then down), `74` to `7f` DInput buttons 1 to 12, `80` to `85` DInput axes (X, Y, Z), `86` home, `87` end, `88` page up, `89` page down, `8a` left ctrl, `8b` left alt. Below `60` it is the shared list plus `17` to `19` (sensitivity cycle, up, down), `42` (EasyWheel sensitivity) and `47` (EasyWheel Aero Flip 3D). The factory layout agrees: DInput Y on the paddle (`82 83`), ctrl and alt right of the right button (`8a 8b`), on the Easy-Shift layer DInput X on the paddle, page up and down, home and end. The Kova codes for home and friends (`62` to `68`) are gamepad buttons here, so the Tyon has a type list of its own (`tyon_type_label`).
- **macros**: report `08` in two halves of 1026 bytes like the Kova (`[08 01 ..]`, `[08 02 ..]`), read back with `[04 profile|10 button]` and `[04 profile|20 button]`. Worked out from the firmware (`TyonMouse_Ver133.bin` out of the Windows driver 1.17, a plain Cortex-M image for `0x2000`: set report handler at `358a`, flash jobs at `8db2`, playing at `4d7e`) and checked on the real one:
  - the body is profile, button, loop, 24 unused bytes, 24 of set name, 24 of macro name, count at 75, keystrokes from 77 (roccat-tools `tyon_macro.h`). The Kova has 40 and 32 bytes of names there, everything else is the same. No checksum is looked at
  - a macro lives in external flash at `a000 + (profile * 30 + button - 2) * 800`, button being its number in the button report (0 to 31, Easy-Shift layer from 16). So the first two buttons (left and right on the normal layer) have no slot, the firmware does not take a select for them either. Pressing a button of type `30` loads the slot of that profile and button and plays it
  - two slots share a 4 KiB sector. Writing one reads the neighbour into ram, erases the sector, writes the two halves and puts the neighbour back. The status report says ready about 60 ms after each half while this still runs. Whatever comes next lands in the buffer the mouse is flashing from: with the second half sent right away the slot ends up all zeros, and a select straight after the second half reads zeros (the macro is there a moment later). 300 ms after the first half and 2 s after the second always worked, rockcat waits 500 ms and 1 s (`TYON_MACRO`), 1.5 s per macro
  - a slot nobody wrote to reads as zeros up to the count, a count of 480 and `ff` from there (the firmware cleans the first 79 bytes of what it hands out)
  - all 150 slots were read: a macro the Windows driver left behind years ago sat in the slot the formula says, with its names in the short layout. Macros written with the pauses came back whole, neighbours included, also two in one sector in a row

## Tyon sensor, paddle, sensitivity and lights from the pc

Out of roccat-tools (`tyon_control_unit.c`, `tyon_sensor.c`, `tyon_xcelerator.c`, `tyon_talk.c` and the two assistants) and the firmware 1.33 (set report handler `358a`, sensor state machine `7e3c`, control unit `7922`, talk `9cd6`). Report `03` (what the mouse has to say) comes out of interface 3, another hidraw node than the one taking the feature reports.

**Sensor (TCU and DCU)**, report `0f`, 6 bytes, not per profile: `[0f 06 dcu tcu median action]`. Not the Nyth procedure, the pc does the measuring:

- `[0c 03 01 00]` makes the sensor take a picture, reading `0c` with 1029 bytes then gives `[0c 03 00]`, 30 x 30 pixels and zeros. The mouse has to lie still. A picture read too early is all zeros and gets taken again
- the average of the pixels is the median. roccat-tools takes five pictures half a second apart and keeps the last, rockcat does the same
- the picture is no picture on firmware 1.33: the capture routine (`7d0e`) reads all 900 pixels from the sensor and then overwrites each one with the low four bits of a byte of the sensor's own firmware blob (the table at `a828`, one of three stretches of it in turn). So every value is 0 to 15, evenly spread, the average is always about 7 whatever the mouse lies on, and there is nothing to show as a camera picture. What the surface really is like the mouse works out itself in the try-out step, from the sensor's own registers
- `tcu 1 median action 0` tries it out, the mouse answers `[03 xx 30 01]` (fine) or `[03 xx 30 ff]` (no good). `action 1` keeps it (the firmware takes 8 to 64, anything else becomes 16), `tcu 0 action 2` is back to the factory tracking
- `dcu ff ff 01` sets the lift-off distance (0 off, 1 extra low, 2 low, 3 normal)
- discarding puts back what was there: the old median as a try-out again (the stored one never left the flash) or the factory tracking

The black one here read `0f 06 01 01 07 3d`: extra low, calibrated with median 7 by the Windows driver years ago. Four pictures on the same pad averaged 7 again. A calibration was run and discarded, the report read the same afterwards. Setting the lift-off distance to what it was got taken.

**Paddle (X-Celerator)**, through the info report: `[09 08 08 ..]` starts, the mouse then sends `[03 00 e0 06 position]` about 90 times a second (123 at rest on the one here), `[09 08 0b min mid max]` stores, `[09 08 0a ..]` ends. Function `01` of that report resets the whole mouse. The steps are the roccat-tools assistant: 128 positions within 10 of each other averaged for the rest position, then 20 away upwards (smaller numbers), a second to settle, 128 for that end, the same downwards. What roccat-tools calls max is the upper end. Start, positions and end were seen on the real one, storing was not sent yet.

**Sensitivity**: byte 3 says x and y differ, bytes 4 and 5 are x and y, 1 to 11 with 6 in the middle. rockcat shows them as -5 to 5. Written to profile 5 and read back.

**Lights from the pc** are the talk fx report: `[10 10 ff ff ff on zone 00 effect speed r g b r g b]`. The three `ff` leave Easy-Shift and Easy-Aim alone, zone 3 shows the second colour and zone 4 the first, each on both lights at once, effect 1 is fully lit. `on` 0 gives the lights back to the profile. 83 frames a second went through. Both lights can only be one colour this way. The smooth colour flow is drawn by the pc over this, like on the Kova, the mouse has "fully lit" stored meanwhile.

## Unsure

- the Nyth numbers its buttons in roccat-tools order here. Swarms pictures put marker 4 under the wheel, 5 in front of it and 6 at the front left, so its order is another one and the markers on the mouse view probably point at the wrong buttons. the module dll knows
- the Nyth side buttons: Side 1 to 12 go row by row from the top front slot (seen from the left), the way Swarm prints the numbers into the side. checked on a real one: with the factory buttons Side 1 to 9 type 1 to 9, Side 10 `0`, 11 `-` and 12 `=`, so the numbers are the same as roccat-tools ones. a double cap presses the switch on the outside of its row: on 1+2 it types 1, 3+4 types 4, 5+6 5, 7+8 8, 9+10 9, 11+12 `=`. which caps are in is only kept in the gui (`gui.ini`), the button set report `0a` (its last two bytes look like a 12 bit mask of the side slots, factory `ff 0f`) is carried along untouched
- light from the pc on the Nyth: the same talk fx `10` as the Tyon (roccat-tools `nyth_talk.h`, same 16 bytes). On the real black one 83 frames a second went through, the effects engine draws on it like on the Tyon. The Kiro (`10` with 13 bytes) is not done
- light from the pc on the Kova AIMO: the Swarm monitor only writes Easy-Shift through `10`, no colours, but the Tyon talk report sent to the real black one (`2cf1`, firmware 1.03) was taken at 83 frames a second, so it gets the engine the same way. The mouse has "fully lit" stored while the engine draws, its own AIMO stays a hardware effect
- sensitivity bytes (x, y, advanced) survive everywhere but only the Tyon can set them so far
- the Savu macros

## Kone EMP

`1e7d:2e24`, table `EMP`. NOT in roccat-tools: this one comes out of ROCCATs Swarm. The monitor (`ROCCAT_Swarm_Monitor.exe` 1.9477, class `kone_emp_device_c`, vtable `0x8cc51c`) keeps per profile a settings report of `0x29` bytes and a button report of `0x47`, writes settings with their checksum at 39 (`FUN_004f8880`), reads macros for every button slot whose type is `30` (`FUN_004f9050`, 22 slots, halves of 1024 on `08` through the shared `FUN_004b0f40`), and drives the lights from the pc with a 16 byte `10` (`FUN_004f8240`, not done here). The module (`kone_emp.dll`) has the reset functions that name every byte: `FUN_6c119080` (dpi, sensitivity) and `FUN_6c123250` (lights), plus setters (`FUN_6c12e110` `15`, `FUN_6c12e290` `16`, `FUN_6c12e410` `14`, `FUN_6c12df70` custom colour: index `1e` then r g b).

| byte | what | factory |
|---|---|---|
| 3 | advanced sensitivity | 0 |
| 4, 5 | sensitivity x, y | 6, 6 |
| 6 | dpi levels on | `1f` |
| 7 to 11 | dpi x, (v + 1) x 100 | 400 800 1200 1600 3200 |
| 12 to 16 | dpi y, same | |
| 17 | active level | 1 |
| 18 | polling | 3 |
| 19 | lights on, bit per light | `0f` |
| 20 | colour flow (GUESS from the reset values) | 1 |
| 21 | effect (GUESS, Nyth numbers assumed) | 3 |
| 22 | speed | 2 |
| 23 to 38 | 4 lights, index r g b, index `1e` = custom rgb | |
| 39 | checksum | |

Buttons: 11 on two layers, numbered like the markers Swarm puts on its picture (left, right, wheel, side front, side back, tilt left, tilt right, wheel up, wheel down, two behind the wheel). That the report order is the marker order is a GUESS. Nobody knows the factory buttons, so "reset buttons" says no.

## Kone Pure Owl-Eye, Leadr, Kova AIMO

Same way as the EMP: the size of every report out of the monitor class, the meaning of every byte out of the reset functions and setters of the module. None in roccat-tools. The Kova AIMO was read and written on a real one later (end of this part), the other two never seen for real.

Kone Pure Owl-Eye `1e7d:2dcd`, table `OWL`. Monitor `kone_pure_owl_eye_device_c`: settings `0x23` (35), buttons `0x3b` (59 = 9 buttons on two layers, checksum), macros in halves. Module `kone_pure_owl-eye.dll`: `FUN_6b798ef0` (bytes 3 to 17 exactly like the EMP), `FUN_6b7a30c0` (lights), `FUN_6b7ad610` (colour: rgb at 26 to 28 and bit `4 + led` of byte 21).

| byte | what |
|---|---|
| 3 to 17 | like the EMP: advanced sensitivity, x and y, dpi mask, dpi x, dpi y ((v + 1) x 100), active level |
| 18 | polling |
| 21 | bit 0 light on, bit 4 custom rgb |
| 22 | colour flow |
| 23 | effect |
| 24 | speed |
| 25 to 28 | the light, index r g b |
| 33 | checksum |

Leadr `1e7d:2e4c` and `2e4e`, table `LEADR`. Said to be a Tyon without the cable, and the buttons agree: monitor `leadr_device_c` keeps 99 bytes per profile (`FUN_004f61d0` walks 32 macro slots in it), the Tyon size. The settings are the Owl-Eye layout with two lights (25 to 28 and 29 to 32, bits 0 / 1 and 4 / 5 of byte 21, factory `03`), checksum at 33 (`FUN_004f6610`). Module `leadr.dll`: `FUN_6b319160`, `FUN_6b323510`, `FUN_6b32de60`. Which of the two ids is the dongle is not known, wireless only things (battery, sleep) are not done.

Kova AIMO `1e7d:2cf1`, `2cf2`, `2cf3`, table `KOVA_AIMO`. The Kova 2016 report grown to 37 bytes: monitor `kova_aimo_device_c` (settings `0x25` with checksum at 35, buttons `0x4b` like the Kova 2016, halves macros), module `KOVA_AIMO` (`FUN_65f12c70` dpi, `FUN_65f4a440` lights, `FUN_65f4eed0` / `FUN_65f4edd0` effect and speed).

| byte | what | factory |
|---|---|---|
| 6 | dpi mask | `1f` |
| 7 to 11 | dpi, x 50 | 400 800 1600 3500 7000 |
| 12 | active level | 1 |
| 13 | polling | |
| 14 | lights on bits 0 1, custom rgb bits 4 5 | `33` |
| 15 | colour flow | 0 |
| 16 | effect | 9 (AIMO) |
| 17 | speed, 1 to 10 | 2 |
| 18 to 25 | 2 lights, palette index r g b like the Kova 2016 | |
| 26 to 34 | unknown, kept | |
| 35 | checksum | |

Its buttons use the Kova 2016 names and the Kova 2016 factory layout (same shell, GUESS).

On a real black one (`2cf1`, firmware 1.03, 2026-12-01):

- the report set is the Kova 2016 one, only `06` (37 instead of 28) and `0e` (6 instead of 3, read as six zeros) are bigger. Firmware in byte 2 of `09` like the 2016 (`67` = 1.03)
- the settings decode as in the table: dpi 400 800 1600 3500 7000, polling 1000, both lights on (`14` = `03`), colour flow on, effect 9, speed 6 in all five profiles
- the first byte of a light is not a brightness: `14` with `00 48 ff`, `01` with `ff 00 00`, `0a` with `00 ff 00`, one number per colour, so the palette index of the Kova 2016. rockcat sets the custom colour bits (4 and 5 of byte 14) when it writes a colour, like on the 2016, so the index is not looked at then
- effect 9 is AIMO and the mouse runs it by itself (the colours cycled with nothing on the pc). rockcat offers it as an effect of the mouse
- speed 6 everywhere. The module setter (`FUN_65f4edd0`) writes byte 17 with no check, the range comes from the slider in Swarms `utility.dll`: the effect panel of `CMouse_Effect_Setting` (built in `FUN_65e60670`) makes its speed slider with `FUN_65e5dd20(.., 10, 1)`, 1 to 10
- the effects Swarm knows for mice, from the same class (the button list after `0x65e629b0`, picture and value): 0 lighting off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat, 5 Photon FX, 6 snake, 7 breathing (second kind), 8 heartbeat (second kind), 9 AIMO, 10 colour wave, 12 colour cycle, 19 battery. Its labels in the translations: LIGHTING OFF, FULLY LIT, BLINKING, BREATHING, HEARTBEAT, AIMO FX. Every mouse shows a part of the list. rockcats own numbers agree except 5 and 12: rockcat calls 5 colour cycle (the Kone AIMO table), Swarm has Photon FX there and colour cycle on 12
- profile 4 written back from a backup, the next backup was byte for byte the same
