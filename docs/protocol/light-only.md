# Light only: Elo 7.1 USB, Burst Pro Air, Kone Pro Air, Turtle Beach KP7

NOBODY HERE HAS ONE. Every byte is from OpenRGB.

| device                   | id                       | sim             | interface                | lights |
|--------------------------|--------------------------|-----------------|--------------------------|--------|
| Elo 7.1 USB              | `1e7d:3a34`              | `elo-usb`       | 3                        | 1      |
| Burst Pro Air            | `1e7d:2ca6`              | `burst-pro-air` | 0                        | 4      |
| Kone Pro Air             | `1e7d:2c8e`, `1e7d:2c92` | `kone-pro-air`  | 2 (dongle), 1 (cable)    | 2      |
| Turtle Beach Command KP7 | `10f5:503a`              | `kp7`           | 4                        | 33     |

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
