# Light only: Elo 7.1 USB, Burst Pro Air, Kone Pro Air, Turtle Beach KP7, Torch

NOBODY HERE HAS ONE and every byte is from OpenRGB, except for the Torch: thats on the desk and its bytes are out of Swarm.

| device                   | id                       | sim             | interface                | lights |
|--------------------------|--------------------------|-----------------|--------------------------|--------|
| Elo 7.1 USB              | `1e7d:3a34`              | `elo-usb`       | 3                        | 1      |
| Burst Pro Air            | `1e7d:2ca6`              | `burst-pro-air` | 0                        | 4      |
| Kone Pro Air             | `1e7d:2c8e`, `1e7d:2c92` | `kone-pro-air`  | 2 (dongle), 1 (cable)    | 2      |
| Turtle Beach Command KP7 | `10f5:503a`              | `kp7`           | 4                        | 33     |
| Torch                    | `1e7d:3a56`              | `torch`         | 3                        | 1      |

- Code: `src/lib/families/light_only.cpp`
- None of them can be asked what they show. So rockcat keeps one profile on the pc (`light_*` in `~/.config/rockcat/<pid>.ini`) and sends all of it on every write
  - a new one shows up as "fully lit, blue" until something gets written, whatever it really shows
- The firmware version is bcdDevice, so probably wrong

## Elo 7.1 USB

16 byte output reports with id `ff`.

- once after opening: `[ff 01]`, `[ff 02]`, `[ff 03 00 01]`, black, `[ff 01]`
- colour: `[ff 04 00 00 r g b]`
- no effects of its own. If it remembers the colour without power: no idea

## Burst Pro Air

30 byte feature report `06`.

- mode: `[06 01 4c 06 06 mode speed brightness 0f]`, 1 fully lit, 2 blinking, 3 breathing, 4 colour wave
- colours: `[06 01 4c 06 14]`, then `[n ff r g b]` for light 1 to 4: wheel, logo, left button, right button
- the pc draws by sending colours in mode 1

The other id (`2cab`) isnt in OpenRGB and stays [name only](swarm-ident.md).

## Kone Pro Air

Output reports without an id, so a `00` goes in front.

- light: `[10 kind 0b store mode 64 64 brightness speed r g b r g b]`
  - frame from the pc: kind `10`, store 0, mode 9
  - to keep it: kind `50`, store 1. 0 off, 1 fully lit, 2 breathing, 5 heartbeat, 6 rainbow, 8 blinking, `0a` battery
  - brightness 0 to 100, speed 1 to 11
- before keeping something the settings go through once
  - `[90 00 04 00 18 25 51 32]`, the answer is `[90 ? 26 ...]`
  - back goes `[10 50 14 00]` + byte 10 to 28 of the answer + byte 41
  - no answer within a second (asleep, out of range): rockcat says busy and writes nothing

## Turtle Beach KP7

A keypad with 28 lit keys, three lights on top and two at the wrist rest.

- `[0e 00 01 00 00]` as a feature report gives the lights to the pc
- a frame is two output reports, `[ef 00]` + 62 bytes and `[ef 01]` + 37 bytes, r g b per light
- when nothing comes for a moment it goes back to its own colour show, so rockcat repeats the last frame every 50 ms
  - that also means `rockcat-cli direct` only lasts as long as the command, it needs the gui or the engine
- the keypad numbers its lights its own way, `KP7_PLACE` in the code has the order
- docked to a KB7 a hub with id `503e` shows up too, thats not the keypad

## Torch

A microphone, so most of it is a boring usb sound card (interface 0 to 2, `snd-usb-audio` does that on its own). Gain is `Mic Capture Volume` in alsa, 0 to 31 dB, any mixer has it. Whats left for rockcat is the light on interface 3.

The report descriptor has no ids, just 4 bytes in and 4 bytes out. Inside the dock (board `LH-MP01-MIC BASE PCB VER:03`, 2021-05-25) are two chips that matter:

- 3S (Solid State System) SSS1630, the usb sound chip, with a 24C08 EEPROM next to it
- Levetop LT32A01, a 32 bit microcontroller. GUESS: that one does the knobs and the light, and gets the 4 bytes from the sound chip

The microphone itself hangs on the dock with a usb c plug, but the dock has I2S and the power for the leds on that connector. On a pc it doesnt show up as anything.

I found no register list for the SSS1630. What the mic takes does look like the one in the CM119A datasheet (C-Media, a similar chip), so the words below are from there. `80` in the first byte would mean the registers are for the controller behind the chip.

`[80 xx yy zz]`, the last three bytes are 24 bits: 3 for the mode, then 7 each for r, g and b.

| mode | what                                               |
|------|----------------------------------------------------|
| 0    | fully lit, black is off                            |
| 1    | breathing                                          |
| 2    | a frame from the pc                                |
| 3    | Swarm sends this when it quits, light back to the mic |
| 4    | Swarm sends this before anything else              |

- `[00 00 00 00]` lets go of the registers. **Until that comes the mute button does nothing**, the press only arrives afterwards. Swarm does it every 300 ms, rockcat after every change and every frame
- Swarm leaves 100 ms after every report. The mic takes frames a lot faster: with half the time for the colour and half for letting go, mute is instant up to 25 frames a second and a bit slow at 50. Letting go only after every 8th frame makes it slow too. rockcat goes with 25, `tuning fps` goes from 5 to 100
- one colour, and thats the logo. The mask in Swarms module only has the logo too, the strips inside the grille are the mics own business as far as anybody knows
- no speed, and it cant be asked what it shows
- it forgets the colour without power (OFF on the knob counts) and goes back to the one of its pattern. rockcat sends the kept one again when the mic shows up, as long as the gui is running
- Swarm has nothing else for it, no sound settings at all. The pattern knob (cardioid, stereo, whisper) has no command either. Its OFF position takes the whole mic off usb, so for rockcat thats the same as unplugging it
- ROCCAT NEON (beta 0.94.3, the program the Torch was actually made for) knows even less: its driver only sends mode 2, 3, 4 and the zeros, byte for byte like Swarm, and lists one led (the logo), no effects of the mics own and no other features. So breathing (mode 1) is only in Swarm
- Swarm writes `08` in front of all that, its only where windows wants a report id. on linux its a `00` and never reaches the mic
- **better not set the top bit of the last byte.** In the CM119A datasheet thats the EEPROM control: top bit starts an access, the next one makes it a write, the rest is the address. The lowest bit of green lands right there, so going by the datasheet Swarm asks for an EEPROM write with half of all bright blues lol. If the Torch even listens to that: no idea, asking it to read address 0 to 63 brought nothing back. rockcat sends green without its lowest bit anyway, nobody can see that
- no feature reports (asking for one is an error), and no firmware to be found: the Swarm module only has an empty stub for it, NEON says it has none
- it answers with 4 bytes: buttons, then three registers
  - first byte: `01` volume up, `02` volume down, one press per click of the volume knob. The kernel makes normal volume keys out of those, so the knob turns whatever the pc plays on, not the mic
  - second byte: `01` for a moment on every mute or unmute, by the volume knob or the sensor. It doesnt say which of the two it was, and the kernel makes no key out of it
  - `[00 00 00 20]` after mode 4
  - `[00 00 c1 00]` after letting go, and while mode 0 or 1 is on the second byte goes 0, 1, 0, 1 too. no idea what that is
