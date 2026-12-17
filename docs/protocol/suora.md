# Suora, Suora FX

`1e7d:2fa8`. NOBODY HERE HAS ONE.

- Code: `src/lib/families/suora.cpp`, factory keys in `suora_tables.inc`, picture in `suora_keys.inc`
- Pretend one: `ROCKCAT_SIM=suora`
- From roccat-tools 5.9.1 (`suora/libroccatsuora`)
  - Swarm (`SUORA/suora.dll`) only added that the index in `kb_matrix.xml` is the key slot

## Conversation

No feature reports at all, this one is special.

- **Output reports without a report id** to interface 2, answers are input reports on the same one
  - no ids to find it by, so rockcat goes by `device_desc::interface_number`
- A command is 8 bytes: `[action payload(6) checksum]`
  - action = the request, bit 7 set to ask for something
  - checksum = byte sum of the first 7, xor `8b`
- Asking
  - drop whatever input is queued
  - send, wait 100 ms
  - read 8 bytes, same shape, action `00` = refused

| request | what                                         |
|---------|----------------------------------------------|
| `00`    | info, `[major minor ...]` of the firmware    |
| `02`    | game mode, `[on ...]`                        |
| `08`    | [light](#light)                              |
| `0d`    | keys, 10 packets of 64 bytes                 |
| `11`    | macros, 6 of them, 2 packets each (not done) |
| `12`    | factory reset, write only (not used)         |

- Keys and macros start with a declaration, `[01 00 packets 00 00 00]` for the keys
  - read: ask `8d` with it, get it back with the packet count in byte 2, then that many 64 byte input reports
  - write: `0d` with the count filled in, then 64 byte output reports

## Keys

160 slots of 4 bytes: `[type modifier1 key modifier2]`

- slot = key number in rockcat
- one layer, one profile, no Easy-Shift

| type | what                                | rockcat shows                |
|------|-------------------------------------|------------------------------|
| `00` | a key, HID usage in `key`           | the key or a shortcut        |
| `02` | system: 1 shutdown, 2 sleep, 4 wake | Ryos `81 82 83`              |
| `03` | consumer usage                      | Ryos media / app / www names |
| `05` | unknown, Vol+ has it                | `kept`                       |
| `0d` | macro, index in `key`               | `kept`                       |
| `10` | "the key itself", or Fn             | that key or fn               |

- `00`: up to two modifier keys (`e0` to `e3`) in the modifier bytes
- `03`: low byte of the usage in `key`, high byte in `modifier2`
- `10`: `[10 01 n 00]` is a key by number, `[10 00 00 00]` is Fn
  - F keys, Print Screen, Scroll Lock, Pause, the six above the arrows, two arrows, right Alt, right Ctrl
  - those slots dont take anything else ("does not support NORMAL"), so rockcat doesnt let you change them
  - except right Alt and right Ctrl, Swarm writes them as plain keys
- `kept` = no name for it, goes back unchanged

## Light

`[? effect ? brightness ? ?]`, one backlight for the whole board.

- effect: 0 off, 1 fully lit, 2 breathing
- brightness: 0 to 10, `0b` while breathing

## Not done

- macros
- game mode, only read to see if the keyboard answers
- reset
- key events

## Suora FX

`1e7d:3246`, pretend one `ROCKCAT_SIM=suora-fx`. Tested on a real one, firmware 3.00, ISO.

- Code: `src/lib/families/suora_fx.cpp`, factory keys in `suora_fx_tables.inc`
- Where it comes from
  - firmware `SUORA_FX/firmware/Suora_fx_V3.00.bin`, loads at `2c00`
  - `suora_fx.dll` for the names of the effects and functions
  - `ROCCAT_Swarm_Monitor.exe`, `suora_fx_device_c`
  - factory keys and colours read off the real one

Talks a bit like the Suora but not through the same door.

- Interface 3 (usage page `ff01`), interface 2 has no way in
- Commands are an 8 byte feature report without a report id: `[request payload(6) checksum]`
  - checksum = `ff` minus the byte sum of the first 7, a wrong one is dropped
  - bit 7 of the request = ask, the answer is the next feature report you get
- Bulk data goes in 64 byte packets
  - reading: input reports (endpoint `85`)
  - writing: output reports (endpoint `06`)
  - rockcat reads everything back after a write and tries up to 3 times

| request | what                                                          |
|---------|---------------------------------------------------------------|
| `00`    | info, `[major minor]`. bcdDevice always says 1.00             |
| `01`    | one byte, no idea                                             |
| `04`    | one byte, no idea. Swarm sends it between colours and keys    |
| `08`    | [light](#light-of-the-fx)                                     |
| `09`    | game mode, 0 to 2                                             |
| `0d`    | keys, `[01 00 08]` then 8 packets                             |
| `0e`    | 21 bytes, no idea                                             |
| `11`    | macros, `[0 index 3]` then 3 packets, 35 of them              |
| `12`    | colours, `[0 set 8 0]` then 8 packets, 5 sets                 |
| `13`    | `ff` = factory reset (not used)                               |
| `14`    | palette, `[0 index r g b]`, the [pc light](#light-from-the-pc)|
| `17`    | region                                                        |
| `18`    | ISO, swaps key slots 80 and 81                                |

- Question and answer share one buffer, so two programs asking at once wipe each others answer
  - rockcat waits 1 ms and asks again after a random pause

### Keys of the FX

126 slots of 4 bytes, slot = index in `kb_matrix.xml`. Esc is 5.

- They ONLY count in game mode (Mode key). Outside of it every key is just itself
- Win and Menu are off in game mode, thats the firmware
- One layer, no profiles, Swarm kept five on the pc

| type | what                                                     |
|------|----------------------------------------------------------|
| `00` | a key and its modifiers                                  |
| `01` | system (power, sleep, wake)                              |
| `02` | Fn                                                       |
| `03` | consumer usage                                           |
| `04` | macro, `[04 mode index 00]`                              |
| `06` | light                                                    |
| `08` | game mode                                                |
| `0a` | event for the pc                                         |
| `0b` | mouse                                                    |

- Macro mode
  - 1 = play it as often as it says, pressing again stops it
  - 2 = as long as the key is held
- Cant be changed
  - Fn (60) and Mode (125), otherwise ya might not get back out
  - 80 and 81 on an ISO board, the firmware takes those from its factory table
- Swarm also locks F1 to F12, Print, Scroll, Pause and the media keys, the firmware has no problem with them

### Macros of the FX

96 words of 2 bytes, high byte first.

- word 0: how often to play it
- then the events
  - bit 15: release
  - bits 8 to 14: ms BEFORE the event, `7f` = the next word has it
  - low byte: HID usage
- `0000` ends it
  - so a delay of 0 is a bad idea, rockcat never goes below 10 ms

### Light of the FX

`08` is `[what effect speed brightness colour direction]`

- what: 0 set, 1 stop, 2 carry on
- speed: 1 fast to 10 slow, rockcat turns it around
- brightness: 0 to 50 in steps of 5
- colour: 1 to 7 out of the palette, 8 = all of them in turn
  - red, green, yellow, `0064ff`, cyan, magenta, white
- direction: 1 right, 2 left, 3 up, 4 down

| effect       | what                                  |
|--------------|---------------------------------------|
| 1            | fully lit                             |
| 2            | breathing                             |
| 3            | wave                                  |
| 4            | fade                                  |
| 5            | snake                                 |
| 6            | ripple                                |
| 7, 9         | variants Swarm has no button for      |
| 8            | all colours in turn                   |
| 10           | rain                                  |
| 11           | snail                                 |
| 12           | scanning                              |
| 13           | radar                                 |
| `32`         | a light show recorded on the keyboard |
| `33` to `37` | colour set 1 to 5, rgb per key        |

- A colour set is 126 times `[00 r g b]`, same slots as the keys
- The keyboard can change its light by itself with Fn

### Light from the pc

One colour for the whole board, per key doesnt work.

- fully lit looks up its palette entry on every pass, so changing that entry changes the light
  - rockcat sets effect 1 with colour 6 and then only sends `[14 0 5 r g b]`
  - 137 to 250 frames a second
- entries 0 to 5 only live in RAM, unplugging brings the old one back
  - index 6 writes all of them to the flash, so rockcat never sends that
  - `94` reads one back
- `08` writes to the flash every time, so only once at the start and once at the end
- the light from before is kept in `light_before_pc` in `3246.ini`, so `rockcat-cli direct off` gets it back even after a crash
- Why not per key
  - the colour sets get drawn out of the flash
  - `12` with byte 4 set only goes to RAM nobody reads
  - the recording mode doesnt show what its sent either

### Still open on the FX

- Read back but not looked at: what the effects look like, if direction and speed go the right way round, which light is under Enter and # (80, 81)
- Macros in game mode, the plain key assignments there are checked
- requests `01`, `04`, `0e`
