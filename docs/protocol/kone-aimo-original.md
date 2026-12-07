# Kone AIMO (the original one)

`1e7d:2e27`, Swarm product type 26 (`0x1a`), module `KONE_AIMO`. Nobody here has one, none of this was ever sent to a real mouse.

- Code: `src/lib/families/kone_aimo_original.cpp`, pretend one `ROCKCAT_SIM=kone-aimo`
- Its the Remastered ([kone-aimo.md](kone-aimo.md)) with a shorter settings report
- Shared with the Remastered
  - buttons `07` (75 bytes, same slots and factory layout)
  - macros `08`, active profile `05`, info `09`
  - direct lighting `0d` + `0e`, events
- How I know
  - `ROCCAT_Swarm_Monitor.exe` 1.9477 uses `kone_aimo_base_device_c` for both
    - `FUN_0051ea60` reads `0x69` bytes of settings for type `0x1a`, `0x7e` otherwise
    - buttons (`0x4b`) and direct colours (`0x2e`) are the same size
  - `KONE_AIMO.dll` v1.0135 has every setter twice, `0x7e * profile + x` and `0x69 * profile + y`
  - the dpi box is capped at 12000 here, 16000 on the Remastered (`QSpinBox::setMaximum`)

## Settings, report `06`, 105 bytes

Select `[04 profile 80]`, then read 105 bytes. The second column is where the Remastered has it.

| offset | Remastered     | bytes | what                            |
|--------|----------------|-------|---------------------------------|
| `0x00` | `0x00`         | 2     | `06 69`                         |
| `0x02` | `0x02`         | 1     | profile                         |
| `0x03` | `0x03`         | 1     | unknown                         |
| `0x04` | `0x04`         | 1     | dpi levels on, factory `1f`     |
| `0x05` | `0x06`, `0x10` | 5     | dpi per level, x 50             |
| `0x0a` | `0x05`         | 1     | active dpi level                |
| `0x0b` | `0x1a`         | 1     | polling, 0-3                    |
| `0x0c` | `0x1b`         | 1     | angle snapping                  |
| `0x0d` | `0x1c`         | 1     | unknown                         |
| `0x0e` | `0x1d`         | 1     | debounce ms, factory 8          |
| `0x0f` | `0x1e`         | 2     | leds on, 11 bits (GUESS)        |
| `0x11` | `0x20`         | 1     | unknown                         |
| `0x12` | `0x21`         | 1     | effect                          |
| `0x13` | `0x22`         | 1     | effect speed                    |
| `0x14` | `0x23`         | 1     | brightness                      |
| `0x15` | `0x24`         | 25    | unknown                         |
| `0x2e` | `0x3d`         | 55    | 11 leds x `[a r g b amber]`     |
| `0x65` | `0x74`         | 1     | AIMO colour theme, bit 7 a flag |
| `0x66` | `0x75`         | 1     | unknown                         |
| `0x67` | `0x7c`         | 2     | checksum                        |

- Dpi is one byte per level (100 to 12000), the Remastered has x and y as words
- The Remastered has 6 more unknown bytes at `0x76`
- Where to look in the dll
  - dpi: `FUN_6a4133c0` (levels on), `FUN_6a412ec0` (values), `FUN_6a412d40` (active level)
  - polling `FUN_6a41e890`
  - resets of polling, angle snapping and debounce: `FUN_6a41f3a0`
  - effect: `FUN_6a450fe0`, `FUN_6a451410`
  - speed: `FUN_6a450e50`, `FUN_6a45a040`
  - brightness: `FUN_6a4515a0`, `FUN_6a45b660`
  - theme: `FUN_6a45a390`
  - colours: `param_3 * 5 + 0x2e + param_2 * 0x69`

## What is a guess

- where the led mask is, it just follows from the bytes around it
- that the pc draws effects 4, 7, 8 and 9 like on the Remastered
- that the 11 leds sit in the same places (same shell, same `Led_N.png`)
- that the Easy-Shift colour and amber behave the same

## Try first

- `rockcat-cli --device 2e27 backup FILE`
- `show` on every profile, compare with Swarm
  - dpi looks like garbage? then the dpi bytes are elsewhere, `show` doesnt write anything so no harm done
