# Isku, Isku FX

`1e7d:319c` and `1e7d:3264`, the keyboards from before the Ryos.

- Code: `src/lib/families/isku.cpp`, pretend ones `isku` and `isku-fx`
- From roccat-tools 5.9.1 (`isku/libroccatisku/`, `iskufx/libroccatiskufx/`)
- Isku: read, written and restored on a real one (firmware 1.25)
- Isku FX: never seen a real one

## Reports

- Same conversation as the Ryos: select `[04 profile request]`, read, poll `04` after a write
- Only the keys around the edges can be set, each group has its own report
- Key reports are column wise: all types, all modifiers, all keys, checksum

| id   | select             | bytes     | what                           |
|------|--------------------|-----------|--------------------------------|
| `05` |                    | 3         | `[05 03 profile]`              |
| `07` | `50`               | 6         | game mode key mask             |
| `08` | `60`               | 41        | F1 to F12                      |
| `09` | `b0`               | 65        | Easy-Shift zone, 20 keys       |
| `0a` | `c0`               | 29        | 8 media keys                   |
| `0b` | `d0`               | 23        | T1 to T3, then with Easy-Shift |
| `0d` | `a0`               | 35        | M1 to M5, then with Easy-Shift |
| `0e` | profile, key index | 2083      | a macro                        |
| `0f` |                    | 6         | firmware in byte 2             |
| `10` | `70`               | 10, FX 16 | light                          |
| `13` | `90`               | 6         | Caps Lock, one type byte       |

- Easy-Shift zone: 1 to 5, Q to T, A to G, Z to B, `09` is what they do with Easy-Shift held
- Macro: `[0e size16 profile index type loop talk[24] set[24] name[24] count16 keys[500 x 4] sum]`
  - an empty slot answers all `ff`, the report id too

## Keys

Inputs are the roccat-tools key indices.

| keys            | index        |
|-----------------|--------------|
| M1 to M5        | `00` to `04` |
| Easy-Shift zone | `0a` to `1d` |
| T1 to T3        | `1e` to `20` |
| F1 to F12       | `24` to `2f` |
| media           | `30` to `37` |
| Caps Lock       | `38`         |

- M and T keys have a second index with Easy-Shift (M1 `05`, T1 `21`), their macros are filed under that
- Only keys below F1 can have macros
- A key that does what is printed on it has its own HID usage as type (F1 `3a`, Q `14`)
  - Note : the `ef` ("standard") of roccat-tools is only for its profile files, the keyboard never shows it
- The key table (`src/lib/keyboards/isku.inc`) is the Isku+ one from Swarm with these numbers
  - the media keys arent on that picture

Out of the box, read off a used one:

| keys            | normal                    | with Easy-Shift   |
|-----------------|---------------------------|-------------------|
| M1 to M5        | `d3` to `d7`              | `d8` to `dc`      |
| T1 to T3        | `b1 dd b0`                | `b8 cb c0`        |
| Easy-Shift zone |                           | its own HID usage |
| F1 to F12       | their own HID usage       |                   |
| media           | `a0 a2 a1 a4 a5 a6 a8 a9` |                   |
| Caps Lock       | `ff`                      |                   |

- M keys: shift+1 to 5, with Easy-Shift ctrl+1 to 5
- T keys
  - normal: profile down, open driver, profile up
  - Easy-Shift: Caps Lock (shortcut with key `39`), open player, email
- Caps Lock is Easy-Shift

## Light

- Isku: `[10 0a profile ? ? brightness dim minutes sum]`
  - brightness and dim 0 to 5
  - the real one had `[10 0a profile 03 00 brightness dim 0f sum]`
- Isku FX: `[10 10 profile on breathing colourtype index r g b brightness dim minutes talkfx sum]`
  - colour type 0 palette, 1 own colour, 3 colour flow
- Timing on the real Isku
  - writing the light: 93 ms every time, so thats a flash write
  - switching profile: 5 ms
- No following music on the Isku
  - there is no way to set the light without storing it, that would be 10 flash writes a second, no bueno
  - the talk report `16` only knows Easy-Shift

## Not done

- events on `03`
- talk fx (`17` on the FX)
- light from the pc
