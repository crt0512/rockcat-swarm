# Burst Core, Burst Pro, Kone Pro, Kone XP

NOBODY HERE HAS ONE. Lights only.

| mouse      | pid    | sim          | lights | `06` | from one light to the next | frame `0d` |
|------------|--------|--------------|--------|------|----------------------------|------------|
| Burst Core | `2de6` | `burst-core` | 1      | 63   |                            | 11         |
| Burst Pro  | `2de1` | `burst-pro`  | 2      | 63   | 10                         | 11         |
| Kone Pro   | `2c88` | `kone-pro`   | 2      | 69   | 5                          | 11         |
| Kone XP    | `2c8b` | `kone-xp`    | 20     | 174  | 6                          | 122        |

- Code: `src/lib/families/kone_pro.cpp`
- Where it comes from
  - OpenRGB: `RoccatBurstController`, `RoccatKoneProController`, `RoccatKoneXPController`
  - the Swarm monitor for the select and the status, its the same conversation as the [Kain](kain.md)
- All of it on interface 3

## Conversation

- `05` is `[05 04 active count]`, five profiles
- `09` is `[09 09 version ...]`, 104 = 1.04
- `[04 profile 80 00]`, wait for `04`, read `06`
- writing `06`: checksum at the end, wait for `04`
- lights from the pc: `[0e 06 01 01 00 ff]` takes them, `[0e 06 01 00 00 ff]` gives them back
- frame: `[0d size]`, then r g b per light, on the XP r g b ff ff ff
  - there is always room for three lights in the short one

## Settings, report `06`

`[06 size profile]`, the rest is only what OpenRGB knows. rockcat reads it, changes the lights and sends the rest back as it was.

| offset | what                                                        |
|--------|-------------------------------------------------------------|
| `1e`   | effect                                                      |
| `1f`   | speed, 1 to 11                                              |
| `20`   | brightness, 0 to 255                                        |
| `24`   | the lights, `[14 brightness r g b]` each, on the XP then 64 |

- effects are the usual numbers: 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat, `0a` colour wave. The XP also has 0 off and 5 "Photon FX"
- 9 is AIMO, drawn by the pc
- which end of the speed is the fast one: OpenRGB says 11 on the Burst and the Kone Pro and 1 on the XP. rockcat shows the number as it is
- XP: dpi, polling and idle time sit where the Kain has them or close to it (5, 6, 7 to `1a`, `1d`, idle minutes `21`), not used yet
- XP lights: 9 left, 9 right, the wheel, the dpi button

## Not done

- buttons, dpi, polling, macros. Probably like the Kain, a recording of a real one would settle it
- events. A profile switched on the mouse gets noticed because the engine asks every two seconds
