# Lighting effects in Lua

The effect "Lua script" hands every frame to a script. Pick it under ILLUMINATION, tick "Enable Effects Engine", choose "Lua script" as the engine effect and point it at a `.lua` file. From the command line:

```
rockcat-cli set effect=lua
rockcat-cli fx 27 file /path/to/script.lua
```

Like every effect the engine draws it runs while rockcat-swarm is open (window or tray) or `rockcat-cli engine` runs. Lua itself has to be installed, any of 5.4, 5.3, 5.2, 5.1 or LuaJIT will do (`liblua5.4-0` on Debian, `lua` on Arch). rockcat looks for it when the first script is loaded and says so if there is none.

The file is read again whenever it changes, so a script can be written and watched at the same time. A mistake shows up under the file chooser (and in `rockcat-cli fx 27`), the keys show the profile's colours dimly until the file is fixed.

Two examples are in [examples/](examples/): `typing-sparks.lua` and `music-columns.lua`.

## What a script has to have

```lua
function render(t, dt)
    -- t: seconds since the engine started, dt: seconds since the frame before (about 1/60)
end
```

and may have

```lua
function key(i, down, t)
    -- key i went down (true) or up (false) at time t
end

use_audio = true   -- listen to what the computer plays, see audio()
```

## What it gets

| | |
|---|---|
| `leds` | how many lights the device has. Keys are numbered 1 to `leds` |
| `keys[i]` | `{x = .., y = ..}`: where key i sits, 0 to 1 from left to right and from the top row to the bottom row. `nil` for a number without a key |
| `aspect` | height of the board over its width, for when distances matter: a step of 1 in y is `aspect` as long as a step of 1 in x |
| `set(i, r, g, b)` | the colour of key i for this frame, each part 0 to 1 |
| `get(i)` | `r, g, b` of key i right now. At the start of every frame that is the colour the profile has for the key, so a key that is not set shows its profile colour |
| `hsv(h, s, v)` | `r, g, b` for a hue (0 to 1, goes around), saturation and brightness. `set(i, hsv(0.6, 1, 1))` works |
| `audio(band)` | how loud band 1 to 24 is, 0 to 1, low notes first. Without a number: how loud it is altogether. Always 0 unless the script says `use_audio = true` |

`math`, `string` and `table` are there. Files, programs and other libraries are not (`io`, `os`, `require`, `dofile`, `loadfile`, `debug`): a lighting effect has no use for them, and a script found somewhere should not be able to do more than light keys.

A call that takes longer than a quarter of a second is stopped and counts as a mistake. A frame has about 16 ms, so keep `render` light: a loop over the keys is fine, a loop over the keys for every key 60 times a second already is not on a slow machine.

Globals stay between frames, that is where a script keeps what it knows (which keys are held, when something started).

On a mouse the lights sit in a row: `keys[i].x` runs from 0 to 1 over them and `y` is 0.5. Mice do not report key presses to the engine, `key` is never called there.

The brightness of the profile is applied after the script, and so are the idle and wake animations.
