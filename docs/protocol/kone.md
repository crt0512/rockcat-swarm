# Kone

`1e7d:2ced`, the very first one, before there was a plus in the name.

- NOT in rockcat yet, there is no code for it
- Read out of firmware 1.41, the vendor driver, the linux kernel driver and roccat-tools
- Never tried on a real one, but the kernel driver was, and the firmware agrees with it
- The part of the firmware that answers USB requests is the bootloader, and thats not in the update file. So what gets READ is from the two drivers, what a WRITE does is from the firmware

## How it talks

Same idea as the [Valo](valo.md), HID control requests with made up report types instead of feature reports.

- Write: `21 09` (SET_REPORT), read: `a1 01` (GET_REPORT)
- wValue is `CC5a`, the command sits where the report type should be
- wIndex is the profile for `005a`, 0 for everything else
- The data has no report id in front
- After writing a profile or the settings read `065a` until its not `3` anymore
  - `1` done
  - `2` wrong checksum
  - `3` busy
  - `4` calibrating
  - the kernel waits 80 ms before every try, roccats own driver just sleeps a whole second
- Checksums are the usual 16 bit byte sum, little endian, in the last two bytes

| read               | bytes | what                                                |
|--------------------|-------|-----------------------------------------------------|
| `005a`, wIndex 1-5 | 975   | profile                                             |
| `015a`             | 36    | settings                                            |
| `025a`             | 2     | firmware                                            |
| `045a`             | 1     | weight in the bottom: 0 none, 1-4 = 5, 10, 15, 20 g |
| `065a`             | 1     | status                                              |

| write              | bytes | what                                     |
|--------------------|-------|------------------------------------------|
| `005a`, wIndex 1-5 | 975   | profile                                  |
| `015a`             | 36    | settings, also loads the startup profile |
| `055a`             | 1     | TCU calibration                          |

NEVER SEND THESE:

- `0e5a` is the firmware update
- `005a` with wIndex 0, 6 or 7 overwrites the firmware of the SENSOR. Forget to set the profile number and the mouse is probably toast, what a lovely design
- `075a` is the laser power, as far as i can tell. Its a laser, leave it alone
- `025a` reads and writes sensor registers directly
- `045a` with 1 to 13 are factory tests, 12 overwrites the calibration

## Profile, `005a`

| offset | bytes   | what                                               |
|--------|---------|----------------------------------------------------|
| 0      | 2       | `cf 03`, the length                                |
| 2      | 2       | 0                                                  |
| 4      | 1       | profile, 1-5                                       |
| 5      | 2       | sensitivity, 100-1000                              |
| 7      | 1       | seperate x / y: 1 on, 2 off                        |
| 8      | 2       | sensitivity x                                      |
| 10     | 2       | sensitivity y                                      |
| 12     | 1       | enabled dpi steps, bit 0 = 800                     |
| 13     | 1       | startup dpi, 1-6                                   |
| 14     | 1       | polling: 1 = 125, 2 = 500, 3 = 1000 Hz             |
| 15     | 1       | TCU: 1 on, 2 off                                   |
| 16     | 1       | colours: 1 chosen, 2 and 3 random                  |
| 17     | 1       | movement                                           |
| 18     | 1       | effect: 1 full, 2 pulsing, 3 blinking, 4 heartbeat |
| 19     | 1       | effect speed, higher = faster                      |
| 20     | 5 x 5   | lights                                             |
| 45     | 8 x 116 | buttons                                            |
| 973    | 2       | checksum                                           |

- Dpi steps: 800, 1200, 1600, 2000, 2400, 3200
- Sensitivity goes in steps of 50
- Movement: 1 none, 2 clockwise, 3 counterclockwise, 4 vertical, 5 horizontal
- Speed only has 10 real steps, about 25 apart
- Light: `[number, 1 on / 2 off, r, g, b]`, number 1-5
- Note : byte 15 is "dcu_flag" in the kernel and supposedly always the same. The firmware very much uses it, see [TCU](#tcu)

## Buttons

| offset | bytes  | what                         |
|--------|--------|------------------------------|
| 0      | 1      | button, 1-8                  |
| 1      | 1      | type                         |
| 2      | 1      | 0 normal, 1 = macro too long |
| 3      | 16     | set name                     |
| 19     | 16     | macro name                   |
| 35     | 1      | event count                  |
| 36     | 20 x 4 | events                       |

- Event: HID usage, 0 = down / 1 = up, delay in ms (16 bit)
  - `f0` to `f4` are mouse buttons: left, right, middle, forward, back
- More than 20 events dont fit, then the mouse only sends event `e0` and the pc has to type
- Left and right click cant be changed, they arent in here at all

| nr | button     | factory                  |
|----|------------|--------------------------|
| 1  | top        | `05` with `e3`, left win |
| 2  | tilt left  | `0f`                     |
| 3  | tilt right | `10`                     |
| 4  | forward    | `0b`                     |
| 5  | back       | `0c`                     |
| 6  | wheel      | `03`                     |
| 7  | plus       | `0d`                     |
| 8  | minus      | `0e`                     |

| type        | what                                                           |
|-------------|----------------------------------------------------------------|
| `01` - `03` | left, right, middle                                            |
| `04`        | double click                                                   |
| `05`        | a key                                                          |
| `06`        | macro                                                          |
| `07`        | off                                                            |
| `08`        | nothing really, the kernel thinks its xy stuff                 |
| `09`, `0a`  | show dpi, show profile                                         |
| `0b`, `0c`  | forward, back                                                  |
| `0d`, `0e`  | dpi up, down                                                   |
| `0f`, `10`  | tilt left, right                                               |
| `11`, `12`  | profile up, down                                               |
| `13`        | show TCU state                                                 |
| `19`        | a key with a modifier                                          |
| `20` - `27` | open player, next, previous, play, stop, mute, volume up, down |

- `13` and `19` are only in the firmware, the kernel and roccat-tools dont know them
- `19`: first event is the key, and where down / up would be goes the modifier
  - 4 shift, 5 ctrl, 6 alt, 7 win
- `14` to `18` are internal (laser tests, button test, long macros), dont use them
- `20` to `27` dont do anything on their own, the mouse only tells the pc with event `e1`

## Settings, `015a`

| offset | bytes | what                                    |
|--------|-------|-----------------------------------------|
| 0      | 2     | `24 00`, the length                     |
| 2      | 1     | startup profile, 1-5                    |
| 3      | 1     | unknown, factory `14`                   |
| 4      | 1     | TCU on / off, only the pc cares         |
| 5      | 23    | unknown, the firmware never reads it    |
| 28     | 4     | calibration data                        |
| 32     | 2     | laser power, second byte is the inverse |
| 34     | 2     | checksum                                |

- Read them first and only change what you want, the last bytes are specific to that mouse
- Lives in the same flash page as profile 5, so dont unplug it while its writing either of them

## TCU

Measures the mousepad, then picks a matching laser power. Also stops the cursor when the reading is too far off the calibrated one, so basically lift off detection.

Calibrating according to the kernel driver, all `055a`:

- `1`, then `2`, then wait 5 seconds
- `3`, `0`, `4`, then wait a second
  - `4` is the one that saves
- Read the settings again, the calibration data changed

- It only stays on if byte 15 of the profile is 1
- Byte 15 = 2 goes back to the factory laser power

## Events

The last 3 bytes of the normal 12 byte mouse report, so plain hidraw sees them.

| 9    | 10           | 11               | what            |
|------|--------------|------------------|-----------------|
| `a0` | dpi step     | 0                | show dpi        |
| `b0` | profile      | 0                | show profile    |
| `c0` | state        | laser power or 0 | TCU             |
| `d0` | 0 down, 1 up | button           | button test     |
| `e0` | 0 down, 1 up | button           | macro too long  |
| `e1` | 0 down, 1 up | `20` to `27`     | media key       |
| `f0` | dpi step     | 0                | dpi changed     |
| `f1` | profile      | 0                | profile changed |
| `f2` | result       | ?                | sensor test     |

- Theres no way to ask which profile or dpi is active, only the events say it. After plugging in its the startup one
- Profile up and down stop at 5 and 1, they dont wrap around

## Linux

- The kernel already has a driver for it, `hid-roccat-kone`, and it can do everything in here thats worth doing
  - sysfs files: `profile1` to `profile5`, `settings`, `startup_profile`, `weight`, `tcu`, `firmware_version`, ...
  - so the easy way for rockcat is reading and writing those
- hidraw: events, yes. Writing, no, it can only do types 1 to 3 and puts the id in front of the data
- libusb: settings and profile 1, yes. usbfs looks at wIndex and theres no interface 2 to 5, so the other profiles are out

## Fun stuff

- Holding left click and the top button while plugging it in starts a laser adjust mode. Plus and minus change the power and the top button SAVES it, so maybe dont

## Where to look

- `KoneMouse_Ver141.bin`, STM32, loads at `0x08004000`
  - main loop with all the commands `0x0800e710`
  - loading a profile `0x08017e2c`
  - macros `0x08006edc`
  - dpi switch `0x0801b460`, profile switch `0x0801b854`
  - laser power `0x08005f74`, from the calibration `0x080065c4`, lift off `0x080069d4`
  - sensor firmware `0x0801e400`
  - factory profiles `0x0801ec00` and every `0x400` after that, settings `0x0801ffd0`
- `Kone.sys` (32 bit), every request it can send `0x10ab2` onwards
- `KoneHID.EXE`
  - profiles: read `0x406830`, write `0x406df0`
  - settings: read `0x406bc0`, write `0x407210`
- `drivers/hid/hid-roccat-kone.c` in the kernel
