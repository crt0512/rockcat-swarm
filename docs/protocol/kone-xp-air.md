# Kone XP Air and its dock

| what           | pid    | firmware | sim                |
|----------------|--------|----------|--------------------|
| on the dongle  | `2cb6` | 0.030    | `kone-xp-air`      |
| on the cable   | `2cb2` | 0.030    |                    |
| on bluetooth   | `2cb2` | 0.030    |                    |
| the dock       | `2cb8` | 1.09     | `kone-xp-air-dock` |

- Code: `src/lib/families/kone_xp_air.cpp`, `src/lib/families/kone_xp_air_dock.cpp`
- Where it comes from
  - the Swarm module `KONE_XP_AIR`, everything the mouse gets told is in its `nordic_x86.dll`
  - the module `KONE_XP_AIR_DOCK`, there its `HOLTEK_x86.dll`
  - a real set of both
- The dock is a usb device of its own and has no idea theres a mouse on it

# The mouse

A [Kain](kain.md) inside: same settings, same four bytes per button. The way in is a different one.

## The tunnel, report `06` on interface 2

A feature report of 30 bytes, everything goes through it.

- out: `[06 to command op length data]`, at most 25 bytes of data
  - `to`: 1 = the mouse, 0 = the thing on the usb (the dongle, or the mouse on the cable)
  - `op`: `06` write, `07` read, `04` `05` see below
- back: read `06` until byte 3 isnt 0 anymore: `[06 to command status length data]`
  - `08` = fine
  - `00` = not yet, whatever is behind it is OLD
- how long that takes here: a write 6 to 8 ms, a read 22 to 27 ms. Swarm just sleeps 80
  - on the cable a read takes 5
- while the mouse saves a profile (a good 100 ms) it hears nothing. An answer to an older command comes back then: ask again
- anything sent within 5 ms of a light frame gets refused by the dongle (the transfer fails), on the cable not
- interface 0 answers to the same report, but has no events

There is one tunnel for everybody. Two programs at once would mix up their pages, so rockcat locks the hidraw node (`flock`) for as long as it talks.

## Bluetooth

The id of the cable, but on bus `0005` and without a usb interface.

- The same tunnel with `to` = 0
  - `06` feature, like on usb
  - `07` output, does exactly the same. The answer still waits in `06`
  - `08` input, the events
- Feature reports dont get through BlueZ before 5.85: it cuts the number of the kernels request down to 8 bits, so every one hangs for 5 s and fails
- What rockcat does instead (`src/lib/transport_bluetooth.cpp`). It doesnt look at the version, nothing in it depends on the bug. Only tried with 5.82
  - send: `07` through the hidraw node
  - read: `06` from BlueZ over dbus (`ReadValue`). Writing it there is not allowed
    - `ExportClaimedServices = no` in `/etc/bluetooth/main.conf` hides it, the default is `read-only`
- The dbus part comes from `libsystemd`, `libelogind` or `basu`. Built without any of them it goes straight through the kernel, so that needs 5.85
- A question and its answer take about 40 ms
- 44 light frames a second get across, any more queue up and the lights lag behind. rockcat stops at 40
- No signal and no pairing, those two are for the dongle

## Commands

| cmd  | what                                                                    |
|------|-------------------------------------------------------------------------|
| `35` | firmware, 13 bytes: 5 major, 6 minor, 7 revision (16 bit), 9 build. Swarm turns 0.0.3 into 0.030 |
| `44` | status: `[1 = saved, 0 = charging, battery %, ff = energy saving, 3 x battery lights, ...]`, asked after every write. Writing `[profile slot]` to it loads a macro out of the flash |
| `45` | `[active count]`, write it to switch profile                            |
| `46` | settings, 78 bytes in 4 pages                                           |
| `47` | buttons, 125 bytes in 5 pages                                           |
| `48` | macros, 1043 bytes in 42 pages, see below                               |
| `49` | odds and ends: `04` look at the battery again, `05` + 16 bit, `SetCheckRestOnSetting` in the dll, no idea what it does, `08 ff` / `08 00` energy saving on / off (dims the LEDs while the mouse is used). `09` + 3 the battery lights. `01` = FACTORY RESET, `11` = the same and it wipes the whole flash first |
| `43` | debounce, 19 bytes, see below                                           |
| `4f` | the sensor, see below                                                   |
| `4d` | a light frame: 7 x r g b. no answer                                     |
| `4e` | `[01 01 01 ff]` the pc takes the lights, `[00 00 00 ff]` gives them back |

- Pages: write `[page profile]` to the command, then read it or write 25 bytes to it. The last page is shorter
- Seen in the dll, not used
  - `4a` Easy-Shift state, `4b` storage for Swarm, `4c` a light preview
  - to the dongle: `13` its firmware

## To the dongle (`to` = 0)

- `25` read: `[64 00 percent 00]`, the signal. Swarm has four words for it: from 90, from 70, from 50, below
- `01` write, no data: pair with a mouse. `08` = done, `00` = not yet, anything else is a no
  - only from the dll, never sent to a real one
  - the manual: slider underneath on 2.4GHz, hold the pairing button for 3 seconds

## Is the mouse there

- Status `0c`: the dongle couldnt get it across. The mouse sleeps, or is just waking up
  - or the dongle was just plugged in: then its `0c` for everything until it gets the two questions below. Swarm asks them whenever it opens it
  - rockcat says it again a few times, then its asleep. The gui waits and loads once its back

When nothing comes back at all rockcat asks the dongle, and says "is it off or asleep?" if thats what it is.

- `[06 00 00 04]`, then `[06 00 00 05]`
- byte 13 of the second answer: 1 = connected
- bytes 5 to 12 have the radio address of the mouse in them, keep that out of anything public

## Settings

| offset | bytes | what                                                        |
|--------|-------|-------------------------------------------------------------|
| 0      | 3     | `06 4e profile`                                             |
| 3      | 2     | `06 06`                                                     |
| 5      | 1     | dpi levels enabled, bit n = level n                         |
| 6      | 1     | active dpi level                                            |
| 7      | 10    | dpi x, 5 x 16 bit, plain dpi (50 to 19000)                  |
| 17     | 10    | dpi y, Swarm always writes the same as x                    |
| 27     | 1     | angle snapping                                              |
| 29     | 1     | polling, 0-3 = 125 / 250 / 500 / 1000 Hz                    |
| 30     | 1     | effect                                                      |
| 31     | 1     | speed, 1 to 11                                              |
| 32     | 1     | brightness                                                  |
| 33     | 1     | minutes until the lights go out, factory 5                  |
| 34     | 1     | what they do then. left alone                               |
| 36     | 35    | 7 lights `[index brightness r g b]`                         |
| 71     | 5     | `[01 64 r g b]`, the colour of the profile in Swarm         |
| 76     | 2     | checksum                                                    |

- The lights: 1 wheel, 2 front left, 3 front right, 4 back left, 5 back right
  - from the pictures in the module
  - 0 and 6 are never shown in Swarm. in a frame they get the wheel colour
- The mouse draws 0 to 4 and 10 itself, 9 (AIMO) is up to the pc
- When the mouse itself goes to sleep is nowhere in the dll, looks like it cant be set

## Buttons

`07 7d profile`, 30 slots of `[b0 b1 code group]`, checksum. What the groups mean is in [kain.md](kain.md#buttons-report-07).

| slot | button           | slot | button            | slot | button         |
|------|------------------|------|-------------------|------|----------------|
| 0    | left             | 5    | upper thumb front | 10   | lower thumb back |
| 1    | right            | 6    | upper thumb back  | 11   | tilt left      |
| 2    | wheel click      | 7    | dpi up            | 12   | tilt right     |
| 3    | wheel up         | 8    | dpi down          | 13   | thumb rest     |
| 4    | wheel down       | 9    | lower thumb front | 14   | profile button |

- 15 to 29 are the same with Easy-Shift held
- rockcat numbers them the way Swarm does (1 to 15 on the picture), `SLOT_OF` in the code turns that around
- shortcuts from Swarm have b0 = 1, the factory ones 0
- the profile button with Easy-Shift comes as `0b 08`, no idea what it does. It reads as "Something else" and stays

## Macros

One for every slot of every profile, 1043 bytes. A page head has three bytes here, `[page profile slot]`.

| offset | bytes | what                                             |
|--------|-------|--------------------------------------------------|
| 0      | 5     | `08 13 04 profile slot`                          |
| 5      | 40    | name of the set                                  |
| 45     | 32    | name                                             |
| 77     | 2     | 1                                                |
| 79     | 2     | how often it plays                               |
| 81     | 960   | events, `[wait key]`                             |
| 1041   | 2     | checksum                                         |

- Events
  - wait: ms before the key, 1 to 127. + 128 = let go
  - a longer one gets `[00 01 n n]` in front, n x 20 ms (02 = x 50, 03 = x 100)
- The button is `[00 01 mode 07]`: 0 = plays as often as it says, 1 = while held, 2 = until its pressed again
  - Swarm writes 0 into "how often" for 1 and 2
- Reading: `44` with `[profile slot]` first, else the pages have whatever was in there last
- Writing: the button has to be a macro before the macro comes. If it isnt, the mouse says fine and drops it
- It says "saved" too early. A command that comes too soon after the last page ruins it (2 of 13)
  - rockcat waits 600 ms, reads it back and writes it again if its wrong
- The wheel (slots 3, 4, 18, 19) cant have one, the firmware refuses it

Where they go depends on the firmware, and 0.030 has a bug there:

| firmware | flash address                                                        |
|----------|----------------------------------------------------------------------|
| 0.030    | `(profile * 30 + slot + 8) * 4096`                                   |
| 0.051    | `(profile * 15 + slot / 2 + 8) * 4096`, the odd slots 2048 further   |

- The flash ends at `0x80000`. On 0.030 all of profile 5 is behind that
  - it says fine and even plays the last one it got, after switching it off its gone
- Slots 28 and 29 of profile 4 land on `0x7e000` and `0x7f000`, where the mouse has its settings and the debounce
- rockcat refuses both below 0.051 and doesnt touch the buttons then
  - from the firmware image in Swarm, which version fixed it is unknown

## Debounce

`43`, for the whole mouse: `[11 0d mode, 14 x ms, checksum]`. The mouse only takes it with the `11 0d`.

- Left and right are the first two, factory 10. The others 5
- Swarm goes from 0 to 10, writes that to left and right, a 10 to all others and mode 1. rockcat only changes left and right
- mode 1: the other buttons count at once and are deaf for that long after. 0: they have to be steady for that long first

## Sensor

`4f`, for the whole mouse. Read: `[what a b]`, a and b is what the calibration measured. Write: `[what action]`.

- what: 0 = very low, 1 = low, 2 = calibrated
- Calibration: `[02 ff]` starts it, the mouse has to be moved for about 10 s, then event `30`. `[02 01]` keeps it, `[02 00]` brings back the one before

## Battery lights

`49` with `[09 warn charge below]`, bytes 4 to 6 of the status have the same three.

- warn: ff = blink red when the battery is low, 0 = dont
- charge: ff = the lights show how full it is while it charges, 0 = dont
- below: ff = 10 %, `14` = 20 %, `1e` = 30 %. The dll sends `20` and `30`, the firmware 0.051 doesnt take those
- In the dll and the firmware, but Swarm has no button for it

## Events, input report `08` on interface 2

| report              | what                          | from     |
|---------------------|-------------------------------|----------|
| `[08 00 01 profile]` | profile is now 0-4           | dll      |
| `[08 00 b0 level]`  | dpi level is now 1-5          | dll      |
| `[08 00 30 what]`   | the calibration is through, 1 = worked, ff = didnt | firmware |
| `[08 00 53 ...]`    | comes by itself, has the battery % in byte 6. ignored | real one |

A profile switched from the pc sends nothing.

# The dock

Interface 0, plain feature reports, no status, no checksum.

| id   | bytes | what                                                                      |
|------|-------|---------------------------------------------------------------------------|
| `01` | 5     | read: `[01 01 09 ...]` = firmware 1.09                                    |
|      |       | write: `[01 ff 00]` = Swarm is there, see below                           |
| `02` | 39    | `[02 profile]`, 4 x `[effect speed fa 00 r g b brightness]`, five zeros   |
| `03` | 17    | a frame, 4 x `[r g b ff]`                                                 |
| `05` | 3     | `aa 55` = FACTORY RESET                                                   |
| `08` | 4     | minutes until the lights go out. cant be read, so not used                |

- The lights, seen from the top with the front towards you: 1 left back, 2 left front, 3 right front, 4 right back
  - the picture is the front, so only 2 and 3 can be seen on it
- Swarm gives all four the same effect, speed and brightness, rockcat too
- `01` tells it if theres a Swarm
  - `[01 ff 00]`: yes, and the dock shows what is in `02`. Swarm sends that when it starts
  - `[01 00 00]`: no. It goes back to its own lights and `02` does nothing. rockcat never sends that
- Frames (`03`) only show while the effect in `02` is 9 (AIMO), there is no switch for it
  - rockcat stores 9 while it draws, the real effect waits as `parked_effect` in `2cb8.ini`
- The speed is a delay: `(12 - speed) * 5`, so 5 is fast and 55 slow. Swarm adds 40 for blinking
- It forgets everything without power. rockcat keeps the last setup (`dock_light` in `2cb8.ini`) and writes it back
- After replugging it had 39 zeros in `02`: no effect, no colours, brightness 0
  - every light without the `fa` gets the factory colours from rockcat, else a picked effect stays black
- It comes with 18 in there, that reads as speed 9
- 0, 1, 3, 4 and 10 it draws itself, 9 (AIMO, thats what it comes with) is up to the pc
- 2 (blinking) just freezes the last frame, so the pc draws that one
- Swarm copies the profile of the mouse over to it. rockcat doesnt, its a device with one setup

## Not done

- `49 05` (no idea what it does) and what the lights do when they go out (settings byte 34)
