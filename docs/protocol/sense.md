# Sense AIMO, Sense AIMO XXL

Mousepads with a light on the left and one on the right. The small one is tested (firmware 1.16), nobody here has the XXL (yet), but the Swarm monitor runs both with the same code.

- `1e7d:343a`, the wide one `1e7d:343b`, sim `sense-aimo`
- Code: `src/lib/families/sense.cpp`
- From `RoccatSenseAimoController` in OpenRGB, the profiles and the pause between writes from the Swarm monitor, the rest from asking a real one
- Interface 0. No select, no status, no checksum. Interfaces 1 and 2 said nothing the whole time, not even when the profile changes

| report | bytes | what                                                                            |
|--------|-------|---------------------------------------------------------------------------------|
| `01`   | 5     | version, `01 16` = 1.16                                                         |
| `02`   | 19    | `[02 profile]`, per light `[mode speed brightness 00 r g b ff]`, then the theme |
| `03`   | 9     | frame, `[03 r g b ff r g b ff]`                                                 |
| `04`   | 4     | `[04 profile 00 brightness]` when read, see below                               |
| `05`   | 3     | no idea, answers with what was read before it                                   |
| `06`   | 96    | `[06]`, then all five profiles: a `02` without its id and a `00` behind it      |

## Profiles

- five of them, counted from 0
- reading `02` gives the active one, thats also how to find out which one it is
- writing `02` stores the profile AND switches to it. so theres no way to store one with it and stay where you are
- writing `06` stores all five and leaves the active one alone, thats how rockcat writes a profile that isnt active (read all, change one, write all)
- Swarm sends a `04` with the number behind the `02` when it switches. on its own a `04` did nothing at all on the real one, so rockcat leaves it out

## Light

- modes: 1 fully lit, 3 breathing, 4 heartbeat, 9 what a new one has (AIMO), `0a` colour wave, `0b` the pc draws
- speed: 0 fast to 255 slow. rockcat shows 1 to 11 with 11 fast
- every light has its own mode, speed and brightness. rockcat sets both the same
- factory: mode 9, speed 7, brightness 255, red, theme `80`. the theme is Swarms business and stays how it is
- the pc draws: mode `0b` goes in first, afterwards the old one goes back
- OpenRGB leaves a `0b` in the profile it was used on, so a pad that comes from there has no effect of its own until it gets a new one
- 15 ms between two writes. frames dont need that, about 160 a second got through
