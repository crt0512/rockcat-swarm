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
| macros | two halves of 1024 | off, see "Tyon on a real one" | none | its own 2083 byte layout, not done |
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
- **types `80` to `8d`**: the paddle is `82 83` and the right buttons `8a 8b` in the factory layout, the Easy-Shift layer has `80 81 86 87 88 89`. Likely the X-Celerator / gamepad functions. No names for them yet, they show as unknown and are kept as they are.
- **macros**: off for now. Report `08` is 1026 bytes on this one (the hid descriptor says so), two halves like the Kova, not the one 2002 byte report roccat-tools has (a 2002 byte write is answered "ready" and does nothing). Written as two halves in the Kova layout, a macro only played with a 16 bit byte sum of the first 1997 bytes at 1997 (the Kone AIMO has one there too). Reading one back does not work: `[04 profile|10 button]` and `[04 profile|20 button]` select nothing, `08` then hands back whatever report was in the buffer last. Worse, which stored macro a button plays made no sense: after writing a macro for every button of a profile, only the thumb pedal played one, and that was the macro of the paddle. Without a way to read them back rockcat would be guessing, so the Tyon has no macros until somebody works out how it files them.

## Unsure

- the Nyth numbers its buttons in roccat-tools order here. Swarms pictures put marker 4 under the wheel, 5 in front of it and 6 at the front left, so its order is another one and the markers on the mouse view probably point at the wrong buttons. the module dll knows
- the Nyth side buttons: Side 1 to 12 go row by row from the top front slot (seen from the left), the way Swarm prints the numbers into the side. checked on a real one: with the factory buttons Side 1 to 9 type 1 to 9, Side 10 `0`, 11 `-` and 12 `=`, so the numbers are the same as roccat-tools ones. a double cap presses the switch on the outside of its row: on 1+2 it types 1, 3+4 types 4, 5+6 5, 7+8 8, 9+10 9, 11+12 `=`. which caps are in is only kept in the gui (`gui.ini`), the button set report `0a` (its last two bytes look like a 12 bit mask of the side slots, factory `ff 0f`) is carried along untouched
- light from the pc (talk fx `10` on Nyth and Tyon, `10` with 13 bytes on the Kiro) is not done
- sensitivity bytes (x, y, advanced) survive but nothing can set them yet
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
