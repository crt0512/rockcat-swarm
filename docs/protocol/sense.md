# Sense AIMO, Sense AIMO XXL

NOBODY HERE HAS ONE (yet). Mousepads with a light on the left and one on the right.

- `1e7d:343a`, the wide one `1e7d:343b`, sim `sense-aimo`
- Code: `src/lib/families/sense.cpp`
- From `RoccatSenseAimoController` in OpenRGB, the pause between writes from the Swarm monitor
- Interface 0. No select, no status, no checksum

| report | bytes | what                                                                            |
|--------|-------|---------------------------------------------------------------------------------|
| `01`   | 5     | version, `01 12` = 1.12                                                         |
| `02`   | 19    | `[02 profile]`, per light `[mode speed brightness 00 r g b ff]`, then the theme |
| `03`   | 9     | frame, `[03 r g b ff r g b ff]`                                                 |
| `04`   | 4     | `[04 profile ...]` switches the profile in Swarm, not used                      |

- modes: 1 fully lit, 3 breathing, 4 heartbeat, 9 what a new one has, `0a` colour wave, `0b` the pc draws
- speed: 0 fast to 255 slow. rockcat shows 1 to 11 with 11 fast
- every light has its own mode, speed and brightness. rockcat sets both the same
- the pad has profiles but `02` only ever answers with the active one, so rockcat shows one profile: that one
- the pc draws: mode `0b` goes in first, afterwards the old one goes back
- 15 ms between two writes
