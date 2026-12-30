# Nyth, Tyon, Kiro, Savu, Kone EMP, Kone Pure Owl-Eye, Leadr, Kova AIMO

Mice that talk like the Kova 2016 ([kova.md](kova.md)), just with reports of their own sizes.

- Code: `src/lib/families/classic.cpp`, one table per mouse (`NYTH`, `TYON`, `KIRO`, `SAVU`, ...), one profile class for all
- Pretend ones: `nyth`, `tyon`, `kiro`, `savu`, `kone-emp`, `kone-pure-owl-eye`, `leadr`, `kova-aimo`
- Where it comes from
  - Nyth, Tyon, Kiro, Savu: roccat-tools 5.9.1 (`nyth/`, `tyon/`, `kiro/`, `savu/`)
  - the rest: Swarm
- Tested on real ones: Nyth, Tyon and Kova AIMO, all black
  - and the Kone EMP
  - the Kova 2016 was tried in gray and white, see [kova.md](kova.md)

## Conversation

- `[04 profile request]` to select, then read the report
- after a write poll `04` until it says ready
- reports
  - `06` settings (select `80`)
  - `07` buttons (select `90`), 3 bytes per button, normal layer then Easy-Shift
  - `08` macros
  - `09` info, firmware in byte 2

## Nyth, Tyon, Kiro, Savu

|                | Nyth               | Tyon               | Kiro            | Savu              |
|----------------|--------------------|--------------------|-----------------|-------------------|
| pid            | `2e7c`, `2e7d`     | `2e4a`, `2e4b`     | `2c38`          | `2d5a`            |
| profiles       | 5                  | 5                  | 1               | 5                 |
| settings bytes | 33                 | 30                 | 65              | 16                |
| button bytes   | 123                | 99                 | in the settings | 47                |
| buttons        | 20                 | 16                 | 10, one layer   | 7                 |
| dpi levels     | 5                  | 5                  | 5               | 4, fixed          |
| dpi            | 200 to 12000       | 200 to 8200        | 250 to 4000     | 400 800 1600 4000 |
| lights         | 2                  | 2                  | 1               | 1                 |
| effect         | byte 21            | byte 16            | byte 13         | byte 9            |
| colour flow    | byte 20            | byte 15            | byte 12         | byte 9            |
| macros         | two halves of 1024 | two halves of 1024 | none            | not done          |

- Switching profile
  - Nyth: `[05 04 index count]`
  - Tyon, Savu: `[05 03 index]`
- Checksums
  - settings: all of them
  - buttons: only the Savu
- Dpi
  - Nyth: 16 bit, steps of 10
  - Tyon, Kiro: a byte x 50
  - Savu: byte 7 says which of the four
- Polling: 0 to 3 = 125 / 250 / 500 / 1000 Hz
  - Tyon and Kiro only use the low half of the byte
  - the other half is the talk fx switch (Tyon) or the side button switches (Kiro)
- Effects: 0 off, 1 lit, 2 blink, 3 breathe, 4 heartbeat
  - Kiro only has 1 to 3
  - Savu squeezes everything into byte 9: bit 0 on, bit 1 breathing, bit 2 colour flow
- Colour flow: 0 off, 1 to 3 how fast I think
- Lights: index r g b
  - Nyth: bits 0 1 = on, bits 4 5 = own colour
  - Tyon: wheel and bottom, a spare byte after each, bit 4 = own colour for both
  - Kiro: bit 2 = own colour
  - Savu: index `10` = own colour
- Kiro oddities
  - no select needed
  - buttons sit in the settings at 20
  - checksum at 50, 13 spare bytes after it
  - left handed is bit 6 of byte 10
- Nyth button set preset: `0a` (select `a0`, 30 bytes), carried along
- Macros
  - Tyon: short names and needs pauses, see [Tyon on a real one](#tyon-on-a-real-one)
  - Savu: a 2083 byte layout of its own because of course it does
- Factory settings
  - Nyth, Kiro: default arrays of roccat-tools
  - Tyon, Savu: put together from the default rmp files, only matters for the pretend ones
  - Savu buttons: type bytes out of the rmp
  - Tyon buttons: read off a real one

## Nyth sensor (TCU and DCU)

Report `0f`, 6 bytes, not per profile: `[0f 06 dcu tcu 00 action]`. From roccat-tools (`nyth_control_unit.c`, `nyth_tcu_calibration_assistant.c`).

- `dcu`: lift-off distance, 0 off, 1 extra low, 2 low, 3 normal
- `tcu`: 0 factory tracking, 1 calibrated to the surface
- `ff` in either leaves that one alone
- Calibrating
  - write `tcu 1 action 1`
  - move the mouse in slow circles until it sends `[03 xx 30 ..]`
    - about 8 s is normal, roccat-tools gives it 15
  - `tcu 1 action 3` keeps it, `tcu 1 action 4` throws it away
- Back to factory tracking: `tcu 0 action 0`
- Set the lift-off distance: `dcu N tcu ff action 0`
- On a real one (firmware 1.38)
  - reads `0f 06 00 00 00 00` untouched, so factory tracking and lift-off "off"
- Tested on every mouse I have that supports it
  - calibration works, they felt better on the surface they got calibrated on, the Tyon alot better
  - lift-off could be a bit borked, it makes some difference but not much

## Tyon on a real one

Black (`2e4a`), firmware 1.33, recording in `tests/captures/tyon-black-readonly.cap`.

- What was tried
  - settings and buttons are where roccat-tools has them, checksums all right
  - written on profile 2 and read back: dpi, levels, polling, effect, speed, colour flow, both colours, a button per layer
  - restored afterwards, byte for byte the same

### Buttons

- the roccat-tools order is right, every button but left and right was pressed to check
  - wheel click, wheel up, wheel down
  - the two left of the left button (front = left forward)
  - the two right of the right button
  - fin (pushed left = fin left)
  - paddle up and down, the jog on the thumb side
  - thumb forward and back, in front of and behind the paddle
  - pedal under the thumb
- Swarm numbers them differently (the Leadr picture has those numbers), mapped with `inputs` in `tools/assets/views.json`
  - 1 2 3 left, right, middle
  - 4 5 wheel up, down
  - 6 7 left forward, back
  - 8 9 right forward, back
  - 10 11 fin left, right (which is which is a GUESS)
  - 12 13 thumb forward, back
  - 14 pedal
  - 15 16 paddle (same GUESS)
- Factory buttons are from profiles 2 and 3 of this one, they look untouched
  - dpi 800 1600 3200 6400 8200, roccat blue
  - the roccat-tools rmp has the fin the other way around and another Easy-Shift layer

### Button types

The Tyon counts its own way from `60` on, so it has its own list (`tyon_type_label`). Names are from `tyon_profile_buttons.h`.

| type         | what                                      |
|--------------|-------------------------------------------|
| `17` to `19` | sensitivity cycle, up, down               |
| `42`         | EasyWheel sensitivity                     |
| `47`         | EasyWheel Aero Flip 3D                    |
| `60` to `69` | XInput buttons 1 to 10                    |
| `6a` to `73` | XInput axes Rx, Ry, X, Y, Z, up then down |
| `74` to `7f` | DInput buttons 1 to 12                    |
| `80` to `85` | DInput axes X, Y, Z                       |
| `86` `87`    | home, end                                 |
| `88` `89`    | page up, page down                        |
| `8a` `8b`    | left ctrl, left alt                       |

- the rest below `60` is the shared list
- Note : the Kova codes for home and friends (`62` to `68`) are gamepad buttons here
- the factory layout agrees
  - DInput Y on the paddle (`82 83`), ctrl and alt right of the right button (`8a 8b`)
  - with Easy-Shift: DInput X on the paddle, page up and down, home and end

### Lights

- Swarm sets bits 4 and 5 in byte 14 (`30` both off, `33` both on), rockcat only bit 4
- bit 4 is enough, both lights showed the right colour
- no idea what bit 5 does

### Macros

Worked out from the firmware and checked on the real one.

- Firmware: `TyonMouse_Ver133.bin` out of the Windows driver 1.17, plain Cortex-M, loads at `0x2000`
  - set report handler `358a`, flash jobs `8db2`, playing `4d7e`
- Transfer: two halves of 1026 bytes on `08` like the Kova
  - write `[08 01 ..]`, `[08 02 ..]`
  - read with `[04 profile|10 button]`, `[04 profile|20 button]`
- Layout (`tyon_macro.h`)
  - profile, button, loop
  - 24 unused bytes
  - set name, 24 bytes (Kova: 40)
  - macro name, 24 bytes (Kova: 32)
  - count at 75, keystrokes from 77
  - no checksum is looked at
- Where it lives: external flash at `a000 + (profile * 30 + button - 2) * 800`
  - button is its number in the button report, 0 to 31, Easy-Shift from 16
  - left and right on the normal layer have no slot, they cant even be selected
  - a button of type `30` plays its own slot
- YOU HAVE TO WAIT between the halves
  - two slots share a 4 KiB sector, so writing one makes the mouse save the neighbour, erase and write it all back
  - it says ready after about 60 ms while still flashing, whatever comes next lands in that buffer
    - second half too early: slot ends up all zeros
    - select too early: reads zeros, the macro is there a moment later
  - 300 ms after the first half and 2 s after the second always worked
  - rockcat waits 500 ms and 1 s (`TYON_MACRO`)
- Empty slot: zeros up to the count, a count of 480, then `ff`
  - the firmware cleans the first 79 bytes of what it hands out
- All 150 slots were read
  - one had a macro from the Windows driver from years ago, right where the formula says
  - macros written with the pauses came back whole, neighbours too

## Tyon sensor, paddle, sensitivity and lights from the pc

- From roccat-tools: `tyon_control_unit.c`, `tyon_sensor.c`, `tyon_xcelerator.c`, `tyon_talk.c` and the two assistants
- From the firmware 1.33: set report handler `358a`, sensor `7e3c`, control unit `7922`, talk `9cd6`
- Note : `03` (what the mouse has to say) comes out of interface 3, NOT the hidraw node that takes the feature reports

### Sensor (TCU and DCU)

Report `0f`, 6 bytes, not per profile: `[0f 06 dcu tcu median action]`. Not like the Nyth, here the pc does the measuring.

- Taking a picture
  - `[0c 03 01 00]`, then read `0c` with 1029 bytes: `[0c 03 00]`, 30 x 30 pixels, zeros
  - the mouse has to lie still
  - all zeros = read too early, take another
- Median: average of the pixels
  - five pictures half a second apart, the last one counts (same as roccat-tools)
- Calibrating
  - `tcu 1 median action 0` tries it out, answer is `[03 xx 30 01]` fine or `[03 xx 30 ff]` no good
  - `action 1` keeps it, takes 8 to 64, anything else becomes 16
  - discarding = trying out the old median again, or back to factory. The stored one never left the flash
- Back to factory tracking: `tcu 0 action 2`
- Lift-off distance: `dcu ff ff 01`, 0 off, 1 extra low, 2 low, 3 normal
- **Fun Fact:** the picture is bs on firmware 1.33
  - the capture routine (`7d0e`) reads all 900 pixels, then overwrites them with the low 4 bits of the sensors own firmware blob (`a828`, three stretches in turn)
  - so the average is always about 7 no matter the surface, and theres no camera picture to show
  - the real measuring happens inside the mouse during the try-out
- On the real one
  - read `0f 06 01 01 07 3d`: extra low, calibrated with median 7 by the Windows driver
  - four pictures averaged 7 again
  - a calibration was run and discarded, report was the same after
  - writing the old lift-off distance back was accepted
  - calibrating it for real made it alot better, lift-off only makes a small difference

### Paddle (X-Celerator)

Goes through the info report.

- `[09 08 08 ..]` start
  - the mouse then sends `[03 00 e0 06 position]` about 90 times a second, 123 at rest here
- `[09 08 0b min mid max]` store (not sent to the real one yet)
- `[09 08 0a ..]` end
- Note : function `01` of that report RESETS THE WHOLE MOUSE
- Steps, same as the roccat-tools assistant
  - rest: average of 128 positions within 10 of each other
  - up: wait until its 20 away (smaller numbers), a second to settle, 128 positions
  - down: same the other way
  - what roccat-tools calls max is the upper end

### Sensitivity

- byte 3: x and y differ
- bytes 4 and 5: x and y, 1 to 11 with 6 in the middle
- rockcat shows -5 to 5

### Lights from the pc

Talk fx report: `[10 10 ff ff ff on zone 00 effect speed r g b r g b]`

- the three `ff` leave Easy-Shift and Easy-Aim alone
- zone 3 shows the second colour, zone 4 the first
  - always on both lights, so they can only be one colour this way
- effect 1 = fully lit
- `on` 0 gives the lights back to the profile
- 83 frames a second went through
- used for the smooth colour flow like on the Kova, "fully lit" is stored meanwhile

## Kone EMP

`1e7d:2e24`, table `EMP`. NOT in roccat-tools. Tested on a real one, firmware 1.17.

| byte     | what                                                      | factory                |
|----------|-----------------------------------------------------------|------------------------|
| 3        | x and y differ (only Swarm cares)                         | 0                      |
| 4, 5     | sensitivity x, y, 1 to 11, 6 is the middle                | 6, 6                   |
| 6        | dpi levels on                                             | `1f`                   |
| 7 to 11  | dpi x                                                     | 400 800 1200 1600 3200 |
| 12 to 16 | dpi y, the firmware never looks at it                     | same                   |
| 17       | active level                                              | 1                      |
| 18       | polling, bit 4 = talk fx                                  | 3                      |
| 19       | bits 0 to 3 lights on, bits 4 to 7 own colour per light   | `0f`                   |
| 20       | colour flow                                               | 1 (profile 1), 0       |
| 21       | effect, same numbers as the Nyth                          | 3 (profile 1), 1       |
| 22       | speed, 1 to 3                                             | 2                      |
| 23 to 38 | 4 lights, index r g b                                     | `14 00 48 ff`          |
| 39       | checksum                                                  |                        |

- Dpi: (v + 1) x 100
- Lights: left top, left bottom, right top, right bottom
  - own colour = index `1e` AND the bit in byte 19
    - shown exactly as its stored, see "Colour balance" below
    - rockcat always stores colours this way, matched to the leds
  - bit not set = colour out of the palette, the index says which of the 30
    - the firmware has its own version of each, `0048ff` is sent to the leds as `0a28ff`
    - those still look much too green, the firmware blue comes out mint
    - the rgb behind it is leftovers then, mine had purple in there while being blue
  - on and off is one switch for all four: any of the bits 0 to 3 = on
    - rockcat makes a single light black to turn it off, its colour is kept as the closest index
    - with colour flow on that doesnt work, the mouse cycles it anyway
- Colour flow: jumps through the 30 palette colours, no fading, the speed says how long each one stays
- Buttons: 11 on two layers, 71 bytes
  - left, right, wheel, side front, side back, tilt left, tilt right, wheel up, wheel down, two behind the wheel
  - factory: the two behind the wheel are dpi up and down, nothing on Easy-Shift
- Macros: halves like on the Kova, 22 slots
  - `04` only says ready once its in the flash, so no extra pauses like on the Tyon
- Lights from the pc
  - `[11 03 on]` hands them over, 0 gives them back
  - `[12 08 r g b r g b]` left and right side
    - only for frames from the pc, the stored colours are 4 separate ones
    - shown as they are too, so they go through the same colour balance
  - Top and bottom separately is NOT possible from the pc
    - the talk report `10` has two colours at most as well: one per side, or one for all four
    - only the settings report `06` has 4, and that one goes into the flash every time, so its no good for effects
    - would need a changed firmware (`FUN_00008a08` copies each colour onto two lights)
  - as long as its on the mouse shows nothing of its own, so no colour flow either
  - 167 frames a second went through
  - Swarm uses the talk report `10` instead, which the mouse has too
  - holding Easy-Shift shows blue on all four, no matter what
- Colour balance, matched by eye on a real one
  - the pwm is linear, 0 to 255 per channel (firmware `351a`)
  - one step of green is about 36 times as bright as one of blue, one of red about 14 times
    - green 1 next to full blue already looks light blue, green 16 looks mint
    - white is `1207ff`, cyan `0007ff`, magenta `1200ff`
  - rockcat turns the colour linear (srgb, gamma 2.2), divides each channel by that, then scales it back so the brightest channel keeps its value
    - pure colours and the brightness stay the same
    - near blue there is little room: anything below about `004dff` ends up as pure blue, the next step up already looks light blue
  - reading goes the other way, so a colour shows as what the leds really look like
- Brightness: there is none
  - not in the firmware, not in Swarm
  - the two pwm timers drive two lights at a time and swap every tick, so each light is on half the time at most
  - full brightness is a colour with a channel at 255, which is what rockcat sends anyway
- Sensor, NOT done yet
  - `[0f 06 mode what 00 00]`, mode 1 and 2 are lift-off distances, 3 = calibrated
  - `0f 06 03 ff` starts a calibration (move the mouse for 10 s), the mouse sends event `30` with 1 = fine or `ff` = nope
  - `0f 06 03 01` keeps it
- Where to look
  - firmware `KONE_EMP_V1.17.bin`, loads at `2000`
    - `FUN_00003896` set report, `FUN_0000377e` get report
    - `FUN_00007c46` effect and colours, `FUN_00007130` factory settings
    - `95f2` and `95de` factory settings, `9616` factory buttons, `962c` palette
  - `kone_emp.dll`
    - `FUN_6c12df70` own colour, `FUN_6c1309f0` palette, `FUN_6c114ea0` factory buttons, `FUN_6c12ba30` which light is which
  - `ROCCAT_Swarm_Monitor.exe`, `kone_emp_device_c`
- Buttons and the 4 separate lights are checked by hand
- Still open: the effects in the mouse (blinking, breathing, heartbeat) only read back fine so far

## Kone Pure Owl-Eye

`1e7d:2dcd`, table `OWL`. Never seen a real one.

| byte     | what                             |
|----------|----------------------------------|
| 3 to 17  | like the EMP                     |
| 18       | polling                          |
| 21       | bit 0 light on, bit 4 custom rgb |
| 22       | colour flow                      |
| 23       | effect                           |
| 24       | speed                            |
| 25 to 28 | the light, index r g b           |
| 33       | checksum                         |

- Settings 35 bytes, buttons 59 (9 on two layers, checksum), macros in halves
- Where to look
  - monitor `kone_pure_owl_eye_device_c`
  - `kone_pure_owl-eye.dll`: `FUN_6b798ef0` bytes 3 to 17, `FUN_6b7a30c0` lights, `FUN_6b7ad610` colour

## Leadr

`1e7d:2e4c` and `2e4e`, table `LEADR`. Basically a Tyon without the cable, never seen a real one.

- Buttons: 99 bytes, 32 macro slots, same as the Tyon
- Settings: the Owl-Eye layout with two lights
  - lights at 25 to 28 and 29 to 32
  - byte 21: bits 0 1 on, bits 4 5 custom rgb, factory `03`
  - checksum at 33
- Not known: which of the two ids is the dongle
- Not done: battery, sleep and other wireless stuff
- Where to look
  - monitor `leadr_device_c`: `FUN_004f61d0` macro slots, `FUN_004f6610` checksum
  - `leadr.dll`: `FUN_6b319160`, `FUN_6b323510`, `FUN_6b32de60`

## Kova AIMO

`1e7d:2cf1`, `2cf2`, `2cf3`, table `KOVA_AIMO`. The Kova 2016 report grown to 37 bytes.

| byte     | what                                    | factory                |
|----------|-----------------------------------------|------------------------|
| 6        | dpi levels on                           | `1f`                   |
| 7 to 11  | dpi, x 50                               | 400 800 1600 3500 7000 |
| 12       | active level                            | 1                      |
| 13       | polling                                 |                        |
| 14       | lights on bits 0 1, custom rgb bits 4 5 | `33`                   |
| 15       | colour flow                             | 0                      |
| 16       | effect                                  | 9 (AIMO)               |
| 17       | speed, 1 to 10                          | 2                      |
| 18 to 25 | 2 lights, index r g b                   |                        |
| 26 to 34 | unknown, kept                           |                        |
| 35       | checksum                                |                        |

- Buttons: 75 bytes, names and factory layout of the Kova 2016 (same shell, GUESS)
- Macros in halves
- Light index is the Kova 2016 palette: `14` = `00 48 ff`, `01` = `ff 00 00`, `0a` = `00 ff 00`
  - ignored once the custom rgb bits are set, which rockcat does whenever it writes a colour
- Effects Swarm knows for mice, every mouse only shows a part of them
  - 0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat
  - 5 Photon FX, 6 snake, 7 breathing (second kind), 8 heartbeat (second kind)
  - 9 AIMO, 10 colour wave, 12 colour cycle, 19 battery
  - Note : rockcat calls 5 colour cycle because of the Kone AIMO, everything else but 12 agrees
- Where to look
  - monitor `kova_aimo_device_c`
  - module `KOVA_AIMO`: `FUN_65f12c70` dpi, `FUN_65f4a440` lights, `FUN_65f4eed0` effect, `FUN_65f4edd0` speed (no range check)
  - `utility.dll`, `CMouse_Effect_Setting`
    - the speed slider is made in `FUN_65e60670` with `FUN_65e5dd20(.., 10, 1)`, thats where 1 to 10 is from
    - effect list after `0x65e629b0`

On a real black one (`2cf1`, firmware 1.03, 2026-12-01):

- reports are the Kova 2016 ones, except
  - `06` is 37 bytes instead of 28
  - `0e` is 6 instead of 3, all zeros
- firmware in byte 2 of `09` (`67` = 1.03)
- the settings decode like the table says, all five profiles had
  - dpi 400 800 1600 3500 7000, polling 1000
  - both lights on (byte 14 = `03`), colour flow on, effect 9, speed 6
- the mouse runs AIMO by itself, no pc needed, so rockcat offers it as a hardware effect
- profile 4 was written back from a backup, next backup was byte for byte the same

## Unsure

- Nyth button order
  - rockcat uses the roccat-tools one, Swarms pictures have another
    - marker 4 is under the wheel, 5 in front of it, 6 at the front left
  - so the markers in the mouse view probably point at the wrong buttons, the module dll knows
- Nyth side buttons (checked on a real one)
  - Side 1 to 12 go row by row from the top front slot, same numbers as roccat-tools
  - out of the box they type 1 to 9, `0`, `-`, `=`
  - a double cap presses the outside switch of its row
    - 1+2 types 1, 3+4 types 4, 5+6 types 5, 7+8 types 8, 9+10 types 9, 11+12 types `=`
  - which caps are in is only kept in `gui.ini`
  - the last two bytes of `0a` look like a 12 bit mask of the slots (factory `ff 0f`)
- Light from the pc
  - Nyth: same talk fx as the Tyon (`nyth_talk.h`), 83 frames a second on the real one
  - Kova AIMO: same again, 83 frames a second
    - Swarm only ever uses `10` for Easy-Shift there
    - "fully lit" is stored while the engine draws
  - Kiro: `10` with 13 bytes, not done
- Sensitivity survives everywhere, but only the Tyon can set it so far
- Savu macros
