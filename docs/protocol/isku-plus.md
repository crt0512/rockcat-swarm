# Isku+

`1e7d:31e2`. NOBODY HERE HAS ONE and roccat-tools doesnt know it either.

- Code: `src/lib/families/isku_plus.cpp`, factory reports in `isku_plus_tables.inc`, pretend one `isku-plus`
- Where it comes from
  - `ROCCAT_Swarm_Monitor.exe` 1.9477, `isku_plus_device_c` (vtable `0x8cd630`, found with `tools/re/rtti.py`)
    - `FUN_004c05b0` reads a whole profile, selects `a1 a4 a3 a5 a2 a0` and `b1`
    - the sizes are from the reads: `FUN_0050b100` 95, `FUN_0050b300` 8, `FUN_0050c310` 23, `FUN_0050c180` 35, `FUN_004ea6b0` 149, `FUN_004eaac0` 65, `FUN_004bfdc0` 18
    - `FUN_004ea6b0` is shared with the Skeltr (select `40` there)
  - the default profile in `isku+.dll`, a plain text QSettings file
    - has the report ids and key lists `[F_KEY]`, `[M_KEY]`, `[T_KEY]`, `[EASY_KEY]`
  - the firmware `ISKU+_V1.24.bin` for the light

## Reports

| id   | select        | bytes | what                                  |
|------|---------------|-------|---------------------------------------|
| `06` | `a0`          | 149   | primary, a byte per slot, 144 slots   |
| `07` | `a1`          | 95    | F1 to Pause, 15 plain then 15 with Fn |
| `08` | `a2`          | 35    | M1 to M5, then with Easy-Shift        |
| `09` | `a3`          | 23    | T1 to T3, then with Easy-Shift        |
| `0a` | `a4`          | 8     | Caps Lock, Fn                         |
| `0b` | `a5`          | 65    | Easy-Shift zone, 20 keys x 3 bytes    |
| `0d` | `b1`          | 18    | [light](#light)                       |
| `0e` | profile, slot | 2002  | macros                                |

- Easy-Shift zone: 1 to 5, Q to T, A to G, Z to B
  - Note : Swarm keeps it in a 294 byte buffer (`[KEYS]` is the order of that), over the wire its 65
  - the shared read uses id `09` for the Skeltr and `0b` for everything else
- Inputs are Swarms key numbers = the slots of `06`, same as the Skeltr
  - T1 to T3 255 to 257, Caps Lock 258, Fn 2
- GUESSES
  - profile report is the Ryos one (`[05 03 xy]`)
  - firmware in byte 2 of `0f`
  - macro layout is the Ryos / Sova one, the only hint is `0x7d2` showing up in the class
  - macro numbers like the Ryos: M keys 0 to 9, thumb keys 10 to 15, Easy-Shift zone from 16

## Light

The Sova light report ([sova.md](sova.md)) without its 142 spare bytes.

| byte    | what                    |
|---------|-------------------------|
| 4       | effect, 0 to 5          |
| 5       | speed, 0 to 2           |
| 6 to 10 | passed through          |
| 11      | brightness, 0 to 5      |
| 12      | passed through          |
| 13      | minutes until it sleeps |

- Effects: 0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat, 5 impulse
- Speed is 1 to 3 in rockcat
- Byte 6 is `04` here, `02` on the Sova
- Factory: `[0d 12 profile] 00 03 01 04 01 01 03 00 03 01 0f 00 00` and the checksum
- Effect numbers and speed range are assumed from the Sova, the firmware only confirms that 5 is special
- In the firmware (Cortex-M, loads at `0x2000`)
  - `FUN_0000c4b0` select handler
  - `FUN_000081e4` builds the factory light for all five profiles, kept at `0x77000`
  - `FUN_0000be68` hands bytes 3 to 13 to the light engine
