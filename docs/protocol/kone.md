# Kone

`1e7d:2ced`, the very first one, before there was a plus in the name.

- Code is in `src/lib/families/kone.cpp`, it goes through the kernel driver, see [Linux](#linux)
- Read out of firmware 1.41, the vendor driver, the linux kernel driver and roccat-tools
- Tried on a real one (firmware 1.41): settings and profiles match this doc byte for byte, both checksums too
    - a light written and seen changing on the mouse, profile switched from the pc, backup restored
    - buttons, macros, dpi and the rest were only written to the pretend one so far (`ROCKCAT_SIM=kone`)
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
    - the real one had 2 in there in all five profiles while its settings said TCU on, so which of the two wins is still open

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
- The 23 unknown bytes on the real one: `01 01 02 02 03 03 04 04 05 05 01 06 02 07 03 08 04 09 05 0a 06 0b 03`, looks like a table of pairs, no idea of what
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

Laser power, read out of the firmware (`0x08005f74` and `0x080065c4`), nothing of it tried on a real one:

- its two registers of the sensor, `2c` and `2d`, the second is the inverse of the first. The firmware writes both and reads them back until they fit
- the value is settings byte 32, a different one per mouse (`3d` on the one here, `36` in the firmware file)
- the TCU doesnt measure a power, it turns the stored one DOWN by how far settings byte 28 and 29 are apart
    - `30` and more apart = 40 less, then 2 less off for every 2 less apart (`22` apart = 26 less), down to 8 less at `10`
    - `0a` to `0f` apart = 2 less, 8 or 9 = unchanged, under that it goes UP a little: 1 more at 6, 2 more at 4, 3 more at 2
    - the one here has `3c` and `1a`, so `22` apart, so `3d` becomes `23` with the TCU on
- `rockcat_get_laser_power` works this out of the settings for the gui (Advanced page) and `rockcat-cli tdcu`. Read only, the sensor itself cant be asked
- lift off (`0x080069d4`) goes by two things at once
    - an analog reading (ADC1, injected channel 2) against settings byte 29
    - register 5 of the sensor (surface quality on the Avago ones, i think) against settings byte 30
    - either one 33 or more off for 51 checks in a row = lifted, both back within 33 for 5 checks = down again
    - the analog one is most likely the little window with two parts in it on the bottom, between cable and sensor: a light that shines at the pad and a receiver next to it. Not traced on the board, its a guess from the picture
- not found yet: what byte 28 measures exactly, and the code behind `075a`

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

- hidraw: events, yes. Writing, no, it can only do types 1 to 3 and puts the id in front of the data
- libusb: settings and profile 1, yes. usbfs looks at wIndex and theres no interface 2 to 5, so the other profiles are out
    - and the mouse interface would have to be taken away from the kernel while talking, so no cursor meanwhile
- The kernel has a driver for it, `hid-roccat-kone`, and it can do everything in here thats worth doing. Thats what rockcat uses
    - files in `/sys/class/kone/roccatkoneN/`
    - it never lets a profile go anywhere but slot 1 to 5, and it does the waiting on `065a` itself
    - a profile or the settings have to be ONE write of exactly 975 / 36 bytes, checksum already in
    - it only sends what differs from what it remembers, and reading gives back what it remembers (from when the mouse got plugged in, plus what was written since). So reading back right after a write proves nothing, replug first
    - wrong checksum, busy forever, whatever: all of it comes back as the same i/o error

### What rockcat makes of it

The files show up as made up feature reports, so recordings, `rockcat-cli raw` and the pretend mouse work like for every other device. First byte is the id, the rest is the file. The text files come as a little endian number.

| id          | bytes   | file               | write |
|-------------|---------|--------------------|-------|
| `11` - `15` | 1 + 975 | `profile1` - `5`   | yes   |
| `20`        | 1 + 36  | `settings`         | yes   |
| `21`        | 1 + 2   | `firmware_version` | no    |
| `22`        | 1 + 1   | `weight`           | no    |
| `23`        | 1 + 1   | `tcu`              | yes   |
| `24`        | 1 + 1   | `startup_profile`  | yes   |
| `25`        | 1 + 1   | `actual_profile`   | no    |
| `26`        | 1 + 1   | `actual_dpi`       | no    |

- Any other id goes to hidraw like always
- Switching the profile from the pc = writing `24`. There is nothing else, so it also changes what the mouse wakes up with
- Buttons: the types get translated to the numbers every later ROCCAT uses. What has none there (`08`, `09`, `0a`, `13`, ...) shows up as `e0` + its number
    - a key with more than one modifier doesnt fit, type `19` has room for one
    - macros over 20 events are refused, nobody on the pc is there to type the long ones
    - `20` to `27` are refused too: the mouse only sends the `e1` event and nothing on the pc presses the real key for it. Its keyboard interface stops at usage `65`, so the plain key type cant do volume either
    - gui and `rockcat-cli types` only list what can be set (`rockcat_assignment_settable`). A button that already is a media one still reads back as that
- Dpi: the profile only has the level it starts with (byte 13). Reading the profile the mouse runs also reads `26`, so the level switched to on the mouse is the one marked active
    - it only becomes the startup level when another one gets picked, a write that didnt touch it leaves byte 13 alone
    - the kernel knows the live level from the `f0` events, the mouse cant be asked
- Lights: effect, speed, movement (byte 17) and the random colours (byte 16, rockcat writes 2 for "on" and keeps a 3 thats already there)
    - 2 = one random colour for all, 3 = a random one per light, going by the vendor driver
    - no engine effects: the only way to change a light is a profile write and thats flash every time
    - no colour flow, the mouse has no such thing
- The weight is read only, `rockcat-cli info` shows it
- TCU: writing 1 to `23` makes the kernel run the whole calibration (`1`, `2`, five seconds, `3`, `0`, `4`), that write takes six seconds
    - hold the mouse STILL on the pad meanwhile
    - the vendor driver had a second step, lifting the mouse a few times before finishing. The kernel skips it and its file cant be told to wait, so rockcat cant do it either
    - when its done its stored, a "discard" cant bring the old one back. rockcat switches the TCU off for that
    - after it rockcat sets byte 15 to 1 in all five profiles, "off" sets it back to 2 and writes 0 to `23`. Thats what the firmware goes by according to this doc, NOT seen working on a real one yet
    - a profile write never changes byte 15, it keeps whatever the mouse has there
    - the factory has both off: byte 15 = 2 in the profiles of the firmware file, and 0 in its settings

### Permissions

The sysfs files are `root:root` with the group allowed in (0660 and 0440), and `uaccess` only works on device nodes. So the udev rule hands them to the `input` group when the mouse gets plugged in, on top of the usual hidraw line.

- YOU HAVE TO BE IN THE `input` GROUP, else its "cannot open device" for everything but `list`
    - `sudo usermod -aG input $USER`, then LOG OUT AND BACK IN
- Without the rule (or the group) only root gets anywhere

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
