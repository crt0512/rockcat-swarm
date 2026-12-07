# Valo

`1e7d:3201`, the 2009 one with the LCD and 41 macro keys. Older than everything else in here and it shows.

- NOT in rockcat yet, there is no code for it, this is only what the thing speaks
- Read out of the vendor driver and firmware 193, nothing of it was ever tried on a real one
- No Swarm module and not in roccat-tools either, so nobody to copy from :(

## How it talks

No feature reports. Its all HID control requests with made up report types, the descriptor doesnt mention any of it.

- Write: `21 09` (SET_REPORT), read: `a1 01` (GET_REPORT)
- wValue is `CC5b`, so report id `5b` and the command sits where the report type should be
- wIndex is abused for parameters, most commands ignore it
- The data has no report id in front
- After every write read `025b` until its not `3` anymore
  - `1` done
  - `2` wrong checksum
  - `3` busy
- Checksums are the usual 16 bit byte sum, little endian, in the last two bytes
- Stored stuff has to be loaded first: write the load command with a single `00`, wait for the status, then read

| load   | then read | bytes  | what                                 |
|--------|-----------|--------|--------------------------------------|
| `aa5b` | `005b`    | 16     | settings                             |
| `aa5b` | `055b`    | 13     | active profile and layers            |
| `ee5b` | `0a5b`    | 20     | sync stamp                           |
| `f05b` | `0b5b`    | 24     | where the macros live                |
| `dd5b` | `095b`    | 41     | type of every macro key              |
| `bb5b` | `035b`    | 2      | length of a macro                    |
| `bb5b` | `045b`    | length | the macro                            |
| `cc5b` | `085b`    | 338    | unknown, the driver never touches it |
| none   | `015b`    | 1      | LCD contrast                         |
| none   | `025b`    | 1      | status                               |
| none   | `065b`    | 1      | Esc switch                           |
| none   | `075b`    | 2      | firmware, `c1 00` = 193              |

| write            | bytes   | what                                               |
|------------------|---------|----------------------------------------------------|
| `005b`           | 16      | settings                                           |
| `015b`           | 1       | LCD contrast, 0-5, factory 5                       |
| `045b`           | 13      | active profile and layers                          |
| `055b`           | 1       | Esc switch, 1 = Esc and the record key swap places |
| `085b`           | 20      | sync stamp                                         |
| `095b`           | 24      | where the macros live                              |
| `5bNN`, wIndex 3 | 64 + 40 | LCD text                                           |
| `5aNN`           | 64 each | a macro                                            |
| `5bNN`, wIndex 7 | ?       | the unknown 338 byte thing                         |

NEVER SEND THESE:

- `1e5b` is the firmware update
- `065b` with 1 to 7 are factory tests
  - 6 wipes the whole flash, the driver uses that one for "restore defaults" and then waits 70 seconds

## Settings, `005b`

| offset | bytes | what                                      |
|--------|-------|-------------------------------------------|
| 0      | 2     | `10 00`, the length                       |
| 2      | 1     | logo brightness, 0-5                      |
| 3      | 1     | LCD brightness, 0-5                       |
| 4      | 1     | key brightness, probably 0-5 too          |
| 5      | 1     | dim the keys to 50% after, in 0.1 minutes |
| 6      | 1     | turn the keys off after, in 0.1 minutes   |
| 7      | 2     | LCD row 1 cycle time, in 0.1 seconds      |
| 9      | 2     | LCD row 2 cycle time                      |
| 11     | 1     | enabled keys                              |
| 12     | 1     | windows key: 0 normal, 1 opens the driver |
| 13     | 1     | on screen display, only the pc cares      |
| 14     | 2     | checksum                                  |

- Enabled keys: bit 0 left win, 1 right win, 2 context, 3 caps lock, 4 tab
- Factory is `10 00 03 03 00 32 32 c8 00 c8 00 1f 00 00` + checksum
- The units come from how the driver prints the numbers
- Note : the driver only ever fills the low byte of the cycle times, the firmware takes all 16 bit

## Profiles

5 profiles with 4 layers each, everything counts from 0.

- `[0d 00 active 00 L1 01 L2 02 L3 03 L4 04 L5]`
  - L1 to L5 = active layer of that profile
  - no checksum on this one
- Where the macros live: `18 00`, then one byte per profile x 4 + layer (20 of them), checksum
  - 1 = on the keyboard, 0 = on the pc
  - on the pc means the keyboard only says which key got pressed, something else has to do the work
  - the driver always sends 0 for profiles 1 to 4, only profile 5 lives on the keyboard
- Sync stamp: `14 00`, 16 bytes of whatever you want, checksum
  - the driver puts the unix time in there and keeps a copy, if they differ somebody changed stuff without it

## Macro keys

| index | keys                                      | standard function  |
|-------|-------------------------------------------|--------------------|
| 0-17  | upper row, M0 to M14, then the block of 3 | Shift + number row |
| 18-35 | lower row, same order                     | Ctrl + number row  |
| 36-40 | left side, M-5 down to M-1                |                    |

| type        | what                                                           |
|-------------|----------------------------------------------------------------|
| `00`        | standard                                                       |
| `01`        | off                                                            |
| `02` - `04` | mail, calculator, my computer                                  |
| `05` - `0c` | browser, search, home, back, forward, stop, refresh, favorites |
| `0d` - `12` | open player, next, previous, play, stop, mute                  |
| `13` - `17` | profile 1 to 5, seems to need the pc                           |
| `18`        | shortcut                                                       |
| `20`        | macro                                                          |

A key gets written as a macro no matter what type it is, the types without data just stop after byte 5 (plus checksum, so length 8).

| offset | bytes | what                         |
|--------|-------|------------------------------|
| 0      | 2     | length, 8 or 44 + 4 x events |
| 2      | 1     | profile                      |
| 3      | 1     | layer                        |
| 4      | 1     | key index                    |
| 5      | 1     | type                         |
| 6      | 2     | 0                            |
| 8      | 16    | set name, padded with spaces |
| 24     | 16    | macro name, same             |
| 40     | 2     | event count, max 500         |
| 42     | 4 x n | events                       |
| end    | 2     | checksum                     |

- Event: HID usage, 1 = down / 2 = up, delay in ms (16 bit)
  - `f0` to `f4` are mouse buttons: left, right, middle, then the two side ones
- Shortcut: one event, byte 0 is the key, byte 1 the modifiers as bits
  - 4 ctrl, 5 shift, 6 alt, 7 win, bit 3 = none
- Writing: cut it into blocks of 64, wValue `5aNN` with NN counting from 1
- wIndex low = profile x 4 + layer, high = key index, for writing and for `bb5b`
- `dd5b` only wants the low byte
- Note : the driver waits 14 seconds after the last block. The firmware copies a whole flash sector around for a single key, so dont unplug it in the middle

## LCD

2 rows of 16 characters, each row cycles through up to 3 texts. The whole thing is 104 bytes, block 1 is 64, block 2 the other 40.

- Per row (52 bytes): row number (0 / 1), then 3 x 17 bytes
  - first byte 0, 1, 2 = which text, `ff` = unused
  - then 16 characters, padded with spaces
- If only one row is in use the driver puts `aa` as first byte of the empty one, havent looked into why
- Dont send text between event `05 01` and `05 02`, the keyboard is using the LCD itself then

## Events

The key report on interface 0 is 12 bytes, 8 normal ones and 4 "constant" ones. Those 4 arent constant at all (what a shocker i know), so this works with plain hidraw.

Byte 9 is the type, 10 and 11 the data:

| type | 10            | 11                    | what                           |
|------|---------------|-----------------------|--------------------------------|
| `01` | profile, 1-5  | 0                     | profile switched               |
| `02` | layer, 1-4    | 0                     | layer switched                 |
| `03` | key index + 1 | 0                     | macro key pressed              |
| `05` | 1 / 2         | 0                     | keyboard busy / done           |
| `06` | 1             | ?                     | windows key, opens the driver  |
| `07` | key index     | profile x 4 + layer   | macro recorded on the keyboard |
| `08` | 1             | 0                     | wiped itself                   |
| `09` | 0 / 1         | 0                     | both windows keys off / on     |
| `0a` | value         | 1 logo, 2 LCD, 3 keys | brightness changed             |

- `04` is one of the factory tests, `0b` gets sent around recording and the driver ignores it
- `0c` and `0d` pause and stop a running macro if you ask the driver, didnt find the firmware sending them

## Linux

The keyboard wants exactly `21` and `a1` as request type, and thats a problem for the commands that use wIndex.

- hidraw
  - events, yes
  - reading contrast, status and `035b`, yes
  - writing, no, it can only do types 1 to 3 and puts the id in front of the data
- libusb
  - settings, contrast, profiles, Esc switch, all good with wIndex 1. Only needs interface 1 (media keys), so typing keeps working
  - the LCD doesnt work. usbfs looks at the low byte of wIndex and theres no interface 3
  - same for macros, it only lets profile 1 layer 1 and 2 through, which are the ones nobody stores on the keyboard
- A small kernel driver could send all of it, the kernel doesnt check itself
- Macros of profile 1 to 4 dont need any of that, event `03` and something that types is enough

## Where to look

- `ValoKeyboard_Ver193.bin`, plain 8051
  - request handler `0x0226`
  - main loop that does the actual work `0x4126`
  - factory settings `0xa34f`, saving them `0x93dd`
  - macro key press `0x82a2`, storing a macro `0x9af0`
- `ValoMonitor.EXE`, the only program that talks to the keyboard
  - settings: read `0x405000`, write `0x4054e0`
  - profiles: read `0x405330`, write `0x405bf0`
  - macros: read `0x404b30`, write `0x405890`
  - LCD: text `0x4069b0`, sending `0x405d50`
  - events `0x4016c0`
- `ValoOption.exe`, key types `0x41f7a0`
