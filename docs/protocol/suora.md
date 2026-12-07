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

`1e7d:3246`, pretend one `ROCKCAT_SIM=suora-fx`, same code (`MODELS[]` in `suora.cpp`). NOBODY HERE HAS ONE and its not in roccat-tools.

- Where it comes from
  - `ROCCAT_Swarm_Monitor.exe`, `suora_fx_device_c`, vtable `0x8ccd88`
    - `FUN_004e2d10` reading, `FUN_004e1fc0` writing
    - `FUN_004df060` keys, `FUN_004dfe60` macros
  - firmware `SUORA_FX/firmware/Suora_fx_V3.00.bin` (plain ARM, loads at 0), command handler `FUN_00005344`

Same conversation as the Suora, except:

- Checksum: byte sum xor `ff`, the firmware drops commands with a wrong one
- Profiles: none, Swarm kept five on the pc. rockcat shows one
- Keys: 126 slots in 8 packets (504 bytes + 8 spare)
  - slot = index in `kb_matrix.xml`, 0 to 125, Esc is 5
  - types
    - `00` a key and its modifiers
    - `01` goes through a table from Swarms config, kept
    - `03` consumer usage (GUESS, read like on the Suora)
    - `04` macro
  - factory keys are unknown, so no "reset keys"
- Macros: request `11`, 3 packets each, up to 35
- Light: rgb per key, rockcat leaves it alone for now
  - Swarm sends `08 01 ...` (stop), colours as `12` with 8 packets, `04`, keys, macros, `08 02 ...` (apply)
  - the bytes of `08` and the layout of the 512 colour bytes arent worked out
  - Swarm never reads the colours back
- The keyboard can change its light itself with Fn (`FUN_00003430`)
  - effect 1 to 10, speed up to 50 in steps of 5, brightness 0 to 10
- Firmware version is bcdDevice, no info request found
