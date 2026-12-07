# Lua

`1e7d:2c2e`, the small ambidextrous one from before Swarm.

- Code: `src/lib/families/lua.cpp`, pretend one `lua`
- From roccat-tools 5.9.1 (`lua/libroccatlua/`)

## You can tell it things but never ask

- Everything is one 8 byte feature report: `[03 command data[5] sum]`
  - sum = byte sum of command and data
- No status, so just wait 100 ms between commands
- Reading `03` gives zeros
- No profiles on the mouse, rockcat shows what it last sent
  - kept in `~/.config/rockcat/2c2e.ini` (`lua_settings`)
  - nothing sent yet = factory settings
  - Note : whatever roccat-tools or Windows sent before, theres no way to know

## Commands

A write sends all of them in this order, takes a bit over a second:

| command | data                                     | what                         |
|---------|------------------------------------------|------------------------------|
| `a0`    | first five dpi steps that are on, 1 to 7 | dpi list                     |
| `a1`    | steps six and seven, how many are on     | rest of the dpi list         |
| `a2`    | 1 to 7                                   | dpi step to use now          |
| `b0`    | left, right, middle, top, wheel up       | buttons                      |
| `b1`    | wheel down                               | the last button              |
| `c0`    | 0 to 3 = 1000 / 500 / 250 / 125 Hz       | polling                      |
| `d0`    | `11` on, `20` breathing, `10` off        | light                        |
| `ee`    |                                          | done, 500 ms after the light |

- Dpi steps: 250, 500, 1000, 1250, 1500, 1750, 2000
  - fixed, they can only be switched on or off
  - at least one stays on
- Buttons
  - top is the one behind the wheel
  - left handed = left and right swapped in `b0`
  - types
    - `01` click, `02` menu, `04` universal scroll
    - `08` forward, `10` back
    - `81` dpi cycle, `82` scroll up, `83` scroll down
    - `85` off
  - no keys, no shortcuts, no macros
- On the real one all eight went through (2026-11-23)
  - if the mouse really did it still needs somebody to check: light to breathing, take out a dpi step, swap the hands

## Light from the pc

- `d0` works alone, no `ee` needed, 2 ms per command
- The light only knows on, breathing and off
  - `12` to `1f` all look like `11`
  - ROCCATs own driver (1.14, `lua_config.exe`) has the same three
- So brightness is faked with PWM (`dimmer` in `lua.cpp`)
  - on and off 100 times a second
  - dims in visible steps and a bit rough, but it dims
  - about 200 switches a second went through, none refused
- Not known: if `d0` alone ends up in the mouses memory
  - 2 ms doesnt look like a flash write
- The engine can do the equalizer and scripts with it
  - "on" is stored meanwhile, when the engine stops the light goes back to the settings
