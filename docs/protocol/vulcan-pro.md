# Vulcan Pro, Vulcan TKL Pro, Vulcan II, II Max, II Mini, Pyro, Magma, Magma Mini

Only the Magma was here so far (firmware 1.06), the rest is from Swarm and OpenRGB.

**NEVER WRITE `06`**, it breaks the keyboard. See [what happened](#dont-write-06).

| keyboard       | pid            | sim              | monitor class             | vtable     | module                   |
|----------------|----------------|------------------|---------------------------|------------|--------------------------|
| Vulcan Pro     | `30f7`         | `vulcan-pro`     | `vulcan_pro_device_c`     | `0x8cfd40` | `VULCAN_PRO` v1.0013     |
| Vulcan TKL Pro | `311a`, `3167` | `vulcan-tkl-pro` | `vulcan_tkl_pro_device_c` | `0x8d4e98` | `VULCAN_TKL_PRO` v1.0016 |
| Vulcan II      | `2f4e`         | `vulcan-ii`      | `vulcan2_mk_device_c`     | `0x8cfa90` | `VULCAN_II` v1.0002      |
| Vulcan II Max  | `2ee2`         | `vulcan-ii-max`  | `vulcan2_max_device_c`    | `0x8d0f64` | `VULCAN_II_MAX` v1.0012  |
| Vulcan II Mini | `2f09`         | `vulcan-ii-mini` | `vulcan2_mini_device_c`   | `0x8d2250` | `VULCAN_II_MINI` v1.0014 |
| Pyro           | `314c`         | `pyro`           | `pyrox_device_c`          | `0x8c8920` | `PYRO` v1.0009           |
| Magma          | `3124`         | `magma`          | `magma_device_c`          | `0x8c84f4` | `MAGMA` v1.0009          |
| Magma Mini     | `69a0`         | `magma-mini`     | `magma_mini_device_c`     | `0x8cf29c` | `MAGMA_MINI` v1.0000     |

Two more with the vendor id of Turtle Beach (`10f5`), both only from OpenRGB:

- **Turtle Beach Vulcan II** `10f5:501b`: a Vulcan II, everything the same
- **Turtle Beach Vulcan II TKL Pro** `10f5:5001`, sim `vulcan-ii-tkl-pro`: a relative, see [below](#turtle-beach-vulcan-ii-tkl-pro)

- Code: `src/lib/families/vulcan_pro.cpp`, tables in `vulcan_pro_tables.inc` and the `vulcan_*_keys.inc`
- Where it comes from
  - `ROCCAT_Swarm_Monitor.exe` 1.9477, vtable `+0x84` sends a feature report, `+0x88` reads one
  - the modules Turtle Beach still served
    - default profile (compressed Qt resource)
    - `key_pos_mapping.txt`
    - `rgb_led_mapping`, heading "16. Backlight Setting (ID 0x11)"
    - `key_data_mapping.txt` with `[ES_ZONE]`, `[FN_ZONE]`, `[M_ZONE]`, `[REMAP_KEYS]`
  - NOT the firmware, its encrypted (`fw_V1.21.bin` is noise, `Command_Key.bin` is for `USBCmdLib.dll`)

## Conversation

The Ryos way: select on `04`, status on `04`, byte sum at the end. Different from the [AIMO boards](vulcan.md):

- the select is four bytes, `[04 profile request 00]`
- **five profiles** again, `05` is `[05 04 active count]`
  - NOT the Magma: its count is 1, and it hands out profile 1 for every number you select. Swarm had its five on the pc
  - so rockcat asks for the count before it writes to profile 2 to 5, nobody could ask the other ones yet
  - `FUN_004b1e10` reads it, `FUN_004b8e80` writes it

How it goes:

- reading (`FUN_005da6c0`): select, then read, for each part
- writing (`FUN_005d9bf0`): no select, just the changed reports with their checksum, 150 ms apart. `06` isnt one of them on the Pro, the Magma gets it too (`FUN_0060ef60`)

| id   | select | Pro | TKL Pro | II  | II Max | II Mini | what                       |
|------|--------|-----|---------|-----|--------|---------|----------------------------|
| `06` | `a0`   | 134 | 134     | 134 | 134    | 134     | keys                       |
| `07` | `a2`   | 11  | 11      | 11  | 14     | 11      | "caps"                     |
| `0a` | `a3`   | 125 | 189     | 189 | 181    | 262     | Fn zone                    |
| `0b` | `a4`   | 45  | none    | 53  | 53     | none    | M zone                     |
| `0c` | `a5`   | 85  | 85      | 89  | 518    | 518     | Easy-Shift zone            |
| `11` | `b0`   | 371 | 299     | 377 | 542    | 332     | [light](#lights-report-11) |

- `06`: `[06 86 profile 01]`, one byte per matrix slot (128, HID usages), checksum
  - Swarm calls it `game_mode_default_data`
  - there are two: select `a0` has 00 in byte 3 and `a1` 01. `a0` are the normal keys, `a1` the ones for game mode: same thing, but the left windows key is off (seen on the Magma, the defaults of nearly all the others have it off too)
  - the defaults in the Swarm modules are the game mode ones
  - rockcat shows `a0` and writes neither
- `07`: `[07 0b profile 00 00 0b 0a 00 00]` + checksum out of the box, not understood, kept
- `0a`: `[0a size profile]`, 4 bytes per key of `[FN_ZONE]`, then the same with Fn held
- `0b`: game mode keys (M1 to M6 on Ins to PgDn) and the two knobs of the Pro, kept, not shown
- `0c`: 4 bytes per key of `[ES_ZONE]`
  - 20 keys, the II has Space as a 21st
  - II Max and Mini: one per matrix slot (128), so every key has an Easy-Shift side
- Over 255 bytes the size is two bytes (`[0c 06 02 profile]`), everything after sits one byte further
- Not used
  - a second 134 byte report on select `a0` (`FUN_005d4f10`), Swarm never writes it
  - `0d`, 16 bytes, Swarm sets 2, 3 and 6, 6 looks like the brightness step while the pc draws AIMO
  - `0f`, 128 bytes, select `c1`

## Key entries

`0a`, `0b`, `0c` have 4 bytes per key: `[a b code kind]`

- `a` and `b` are always 0 out of the box, if not the entry is kept as it is
- kinds
  - `0c` a key, code = HID usage
  - `03`, `06`, `08`, `0b` functions
  - `07` macro, `FUN_005da6c0` then fetches 1044 bytes
- anything without a name shows as `kept` and goes back exactly like that

rockcat uses the Ryos names, the AIMO boards have those codes on the same keys:

| keys          | entry                  | Ryos         | what                |
|---------------|------------------------|--------------|---------------------|
| Fn + F1 to F4 | `[08 04]` to `[08 07]` | `b3` to `b6` | profile 1 to 4      |
| Fn + F5       | `[03 10]`              | `c2`         | my computer         |
| Fn + F6       | `[03 09]`              | `c3`         | browser             |
| Fn + F7       | `[03 12]`              | `c0`         | email               |
| Fn + F8       | `[03 11]`              | `c1`         | calculator          |
| Fn + F9       | `[03 02]`              | `ce`         | previous            |
| Fn + F10      | `[03 05]`              | `cf`         | stop                |
| Fn + F11      | `[03 04]`              | `cc`         | play/pause          |
| Fn + F12      | `[03 03]`              | `cd`         | next                |
|               | `[03 07]`              | `d0`         | volume up (GUESS)   |
|               | `[03 08]`              | `d1`         | volume down (GUESS) |
|               | `[03 06]`              | `d2`         | mute (GUESS)        |

- F5 to F8 are like that on the Pro
- the guesses
  - volume: the Pro has those two on its knob
  - mute: fills the gap

Where the normal layer is:

- whatever `[FN_ZONE]` lists: first half of `0a`
  - F1 to Pause, on the TKLs also nav keys, arrows and right Ctrl
- the other keys of `[REMAP_KEYS]`: one byte in `06`, so they stay what they are
- Ins to PgDn on the Pro: in `0b`, not shown yet

Keys are numbered 1 to 123 and use the slot table of the [Vulcan TKL AIMO](vulcan.md#vulcan-tkl-aimo).

## Lights, report `11`

`[11 size16 profile effect speed brightness theme ?]`, then the colours.

- effect, speed (1 to 11) and theme like on the AIMO boards
- brightness is the AIMO step (1 to 69), one byte earlier
- Colour order, from the "Backlight Setting (ID 0x11)" table of each module
  - Pro, TKL Pro: blocks of 12 red, 12 green, 12 blue
  - Vulcan II: r g b per led
    - the table only lists red, green and blue follow it

The colour tables of all of them match the ones in OpenRGB, key for key.

## Light from the pc

- `[0e 05 01 00 00]` takes the lights, `[0e 05 00 00 00]` gives them back (OpenRGB)
- `[09 09 version ...]` is the firmware, 121 = 1.21. byte 6 is the layout like in `0f` of the AIMO boards
- Frames go to a second interface (3, on the TKL Pro of Turtle Beach 4) as raw 64 byte packets, report id 0, 1 ms apart
  - every packet starts with `[a1 n]`, n from 1
  - packet 1 has the size of the frame behind that, low byte first. one byte on the Magmas, two on the rest
  - the other packets leave those bytes 0, so 60 (61) bytes of colours per packet
  - the colours are in the order of report `11`
- Sizes: Pro 384, TKL Pro 308, II 394, II Max 567, II Mini 345, Pyro 378, Magmas 64, Turtle Beach TKL Pro 320
- The II Max swaps eight keys compared to its report `11`: F4 and 5, V and G, F5 and Space, numpad 1 and 3
  - its module has a table for each. OpenRGB uses the frame one for both, so its static mode has those the wrong way round
- OpenRGB sends the size high byte first from firmware 1.16 on. Nothing in Swarm does that here (`FUN_005d5a50`), so rockcat doesnt either. If a board stays dark thats the first thing to try
- Stored meanwhile: effect 11, like on the TKL AIMO and in OpenRGB. The old one goes back in afterwards
- That they dim frames by their own brightness is a GUESS from the AIMO boards
- II Mini: OpenRGB also sends a 123 byte `13` report over and over, and says a stored light only sticks with it. Not in Swarm, not in rockcat

## Turtle Beach Vulcan II TKL Pro

- Only the light is known, `11` with 284 bytes: 91 red, 91 green, 91 blue from byte 9
- The number of a light just counts the keys row by row, OpenRGB has the ISO board
  - number 41 is missing there, that its the backslash of an ANSI board is a GUESS
- Keys, Fn and Easy-Shift: nobody knows, rockcat doesnt touch them

## II Max and II Mini

- Max
  - `[ES_ZONE]` is the slot table backwards, entry n = key in slot n
  - the Fn side has a kind `0d` with codes 01 to 1a, no names, kept
  - the palm rest has its own lights (leds 124 to 163), not offered yet
  - the 56 byte `16` report (`smart_key_rgb_data`) isnt offered either
- Mini
  - has no `key_data_mapping.txt`, so
    - Easy-Shift is done like on the Max
    - every key on the picture counts as remappable
    - the 32 Fn keys come from its factory `0a`, matched by HID usage with `06`. One has usage `00` and stays without a key
  - Fn keys are Esc, the number row (F1 to F12), Del Home PgUp PgDn and the ones with functions on them
  - Esc is slot 2 (GUESS), the module says 1 but the factory `06` has it in 2
  - nothing on Easy-Shift out of the box, `[00 00 00 0c]` shows as disabled

## Pyro

- Reports: `06` 134, `07` 11, `0a` 157, `0c` 85, `11` 365
- No M keys
- Fn zone has 19 keys, F1 to Pause and the arrows
- Colours are r g b per led like the Vulcan II
- Defaults have Swarms own names: `GameModeKeys`, `CapsLockKey`, `FunctionKeys`, `EasyZoneKeys`, `BacklightSettings`
- Slots are a GUESS
  - its `key_pos_mapping.txt` (Esc = 17) doesnt fit its own `06` at all
  - that `06` is the Vulcan Pro one with a few keys moved
    - right Win at slot 15
    - Fn, Menu, right Ctrl seven slots earlier
    - some international keys
  - so rockcat takes the Pro slots and moves keys to wherever the HID usage is, every key ended up fine

## Magma, Magma Mini

The membrane ones. Defaults are named like on the Pyro.

Tried on a Magma with firmware 1.06 (the Swarm module has 1.08):

- all sizes, selects and checksums are right, and out of the box it has exactly the defaults of the Swarm module
- `09` is `[09 09 6a 65 64 01 01 00 00]`
- one profile, see above. That the Mini has one too is a GUESS
- `0a`, `0c` and `11` can be written and come back the same
- `0b` is there too: 17 bytes, Ins, Home and PgUp. Swarm doesnt use it
- light from the pc works, one packet per frame, at full brightness. with just one zone lit it looks weaker, the whole board is one big diffusor
- the zones light up about where the table has them, the keys right at the borders werent checked one by one
- changed keys do what they should on all three layers (on the normal one thats F1 to Pause and the arrows, see `0a`)
- effect `0a` (colour wave) goes from right to left, one round takes 12 s at speed 1 (4 in 48 s) and 1.6 s at speed 11 (30 in 48 s). the speeds in between werent measured
- not tried: the other stored effects by eye

### Dont write 06

- a write of `06` (the factory one, right size and checksum, on its own) erased `a1`, reading it gives nothing but `ff` since then
- the new bytes went over the table on `a0`, without erasing that: Scroll Lock was `47`, got `68`, is `40` now (`47 & 68`, thats what flash does)
- status says `01` as if all was well
- writing it again doesnt help
- after replugging `a0` is whole again, right checksum and all, so the keyboard types normally. `a1` stays empty
- typing in game mode still works with `a1` empty, and the left windows key is off like it should be, so the firmware doesnt seem to need it. Not known: if firmware 1.08 does the write right

- `06` is 150 bytes, `[06 96 profile 01]` + 144 slots
  - slot = number in `key_pos_mapping.txt` - 16
- Light is 26 bytes, `[11 1a profile effect speed brightness theme ? ?]`
  - one byte size, so everything is one byte earlier than on the Pro
  - then 5 zones: 5 red, 5 green, 5 blue. For Swarm its a grid of 5 x 1, so they are in one row
  - zones are five columns of the same width, left to right
  - painting one key paints its zone, and the picture in the gui shows the average of a zone like the board does (`share_lights`)
- Zones
  - Magma: Fn 19 keys (157 bytes), Easy-Shift 20
  - Mini: Fn 36 keys (294 bytes, two byte size), Easy-Shift 14 (61 bytes), no F row

## Not done

- macros (kind `07`)
- M keys (`0b`)
- caps report (`07`)
- shortcuts (`a` and `b` of an entry)
- Vulcan II Mini Air (`3aa9`, `6978`)
  - wireless dongle with its own `pre_check_*` handshake (`vulcan2_mini_air_base_c`), doesnt decompile cleanly
  - its own key matrix, `config/vulcan2_mini_air/key_pos_mapping.txt` starts `1=139 2=94`
  - defaults have the Mini sizes except a 333 byte light
