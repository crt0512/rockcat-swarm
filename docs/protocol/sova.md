# Sova

Membrane `1e7d:2f76` and mechanical (MK) `1e7d:2f94`. Layouts from roccat-tools 5.9.1 (`sova/libroccatsova/`), everything below was read, written back and switched on a real membrane one with firmware 1.27. The MK (firmware 1.23) was read and lit from the pc, nothing written to it yet. Code: `src/lib/families/sova.cpp`, pretend ones `sova-membrane` and `sova-mk`.

It talks like a Ryos (see [ryos.md](ryos.md)): select on `04`, read, poll `04` after a write, same event report on `03`. Interface 1 is the one with the reports (three hidraw nodes, the other two declare nothing). Ready right after a select like the Ryos boards, so 2 ms wait and not 150: a full backup takes 0.7 s instead of 5.

## Reports

| id | bytes | select | what |
|---|---|---|---|
| `05` | 4 | | `[05 04 active count]`, count says 1 on the real one. switching writes it back with the new active profile |
| `06` | 149 | `a0` | primary: a byte per slot, 144 slots |
| `07` | 95 | `a1` | F1 to F12, Print, Insert, Del: 3 bytes each, 15 plain then 15 with Fn held |
| `0a` | 13 | `a4` | byte 3 Caps Lock, the rest unknown and passed through |
| `0b` | 294 | `a5` | two byte size. 40 keys with Easy-Shift held, 3 bytes each, then 168 bytes of what looks like leftovers of a function report |
| `0c` | 6 | `b0` | game mode key mask |
| `0d` | 160 | `b1` | light |
| `0e` | 2002 | profile, slot | one macro, `[0e size16 profile slot loop setname[40] name[32] count16 keys[480 x 4] sum]` |
| `0f` | 8 | | info, byte 2 firmware (`7f` = 1.27) |

## Keys

Input numbers are Swarms, from its `kb_matrix.xml`. For 0 to 143 they are the slot in `06`, checked on both real ones: every slot holds the usage of the key Swarm puts there. roccat-tools has Z, U and Y in the wrong slots (`sova_key_relations.c`), the type of each key (plain, Easy-Shift capable, function, Caps Lock) is still taken from there by key order. Caps Lock is input 225 and lives in `0a`, Fn is 241 and cant be anything else, Esc neither (roccat-tools says so, its slot does have `29` in it).

Layers like the Ryos: 0 normal, 1 Easy-Shift (only the 40 keys of `0b`, each can hold a macro, the macro slot is its place in `0b`), 2 Fn (the second half of `07`).

Factory reports are roccat-tools defaults, they match the real keyboard wherever nobody changed anything.

### MK

The MK has the same reports with the keys in other slots: column by column from the left like the Ryos (F1 0, Esc 1, ` 2, 1 3, Tab 4, Caps Lock 5, ...). Swarms MK table numbers them that way, all 95 keys of it hold their own usage on the real one. So the MK has a key table and a factory `06` of its own, everything else (`07`, `0a`, `0b`, `0c`, `0d`) matched the membrane factory reports. The other reports list their keys in the same order as on the membrane, only the inputs differ:

| | membrane | MK |
|---|---|---|
| Esc | 120 | 1 |
| Caps Lock | 225, outside the slots | 5, its slot holds `39`, the key is still byte 3 of `0a` |
| Fn | 241, outside the slots | 71, its slot holds `e7` |
| `07` (F1 to F12, Print, Insert, Del) | 72 17 25 50 43 32 24 16 73 41 49 64 96 80 81 | 0 8 17 16 24 32 40 49 48 56 64 72 80 88 89 |

Swarms MK xml calls Insert and Del "Scroll" and "Break", the slots hold Insert and Delete, the generated table uses those names. The 2 ms select wait works on the MK too.

## Light

Membrane: one backlight for the whole board. `0d`: byte 4 effect (0 off, 1 fully lit, 2 blinking, 3 breathing, 4 heartbeat, 5 impulse, 6 heatmap), 5 speed 0 to 2 (rockcat says 1 to 3), 11 brightness 0 to 5, 13 minutes until it sleeps. Bytes 6 to 9 are what it does when switched on, going to sleep, waking up and on a profile switch, passed through, nothing in the api for them.

Light from the pc on the membrane: its descriptor is the MK one (`13` with 8 bytes, `18` with 161), and it takes the MK way too. `[13 08 01 ...]`, then `18` frames with the same level in every slot faded the whole backlight softly on the real one (firmware 1.27), 144 frames a second went through, `13` byte 6 said 1 (taken) every time, `[13 08 00 ...]` gave it back. rockcat sends it as one light: the effects engine draws the equalizer (the backlight pulsing with the music), a flame and scripts on it, with the settings a mouse gets, minus everything about colours (it has none) and about single keys (it is one light: no sparks off a key, no idle animation that goes key by key or squeezes the picture into a line). Going idle and waking up do work, the keyboard says when keys go down. The keyboard has "fully lit" stored meanwhile.

MK: a white led under every key, with a brightness of its own. Its descriptor is the Ryos one with other sizes (`05` 4, `06` 149, `0a` 13, `0d` 160, `0e` 2002, `17` 253, `18` 161), so the light from the pc works like on the Ryos (see [ryos.md](ryos.md)): `[13 08 01 ...]` takes the leds, `18` is a frame, `13` byte 6 says whether it was taken, `[13 08 00 ...]` gives them back. A frame, out of Swarms monitor (the function that writes `18 a1`) and lit like that on the real one:

| offset | bytes | what |
|---|---|---|
| 0 | 2 | `18 a1` |
| 2 | 15 | a bit per led (key number), 1 = on |
| 17 | 142 | brightness per led, 0 to 255. Swarm fills 0 to 95, the MK keys are 0 to 95 |
| 159 | 2 | checksum |

Swarm has a `v / 255 * 63` scale next to the frame code, but that is not the range of these bytes: blocks of keys at 4, 63, 64 and 255 came out dim, a quarter, a quarter and fully lit, so it is the whole byte and not 6 bits. The keyboards own brightness setting (`0d` byte 11, Fn + F11) does not dim frames from the pc. 53 frames a second went through, none refused. A frame with every key on and the brightness going up from left to right showed exactly that. Giving the leds back (`13 08 00`, which `13` then reads back) did not end it: the profile was on heatmap (6), and in that mode the MK keeps showing the last frame from the pc and did not react to typing, so heatmap is probably drawn by the pc on the MK, like on the Ryos. Switching to another profile and back cleared it. rockcat sends these from its lighting engine: a key is as bright as the brightest channel of its colour times its alpha, the engine dims by the profile brightness itself. Wave, ripple, heatmap, equalizer, fire and drip are drawn by the pc, the keyboard has "fully lit" stored meanwhile. In use the engine on the MK is a bit finicky (2026-12-05), not as smooth as on the Ryos boards. What exactly goes wrong is not pinned down yet. Switching to another profile and back cleared the stuck frame in the heatmap case above. Heatmap is among them even though the MK has a number for it: with that number stored it only kept the last frame from the pc and did not react to typing.

The MK keeps no light per key in its profiles. Its firmware (`Sova_Mechanical_V1.23.bin`, Cortex-M at `0x2000`) has five `0d` reports at `0x75000`, builds them with zeros from byte 14 on (`FUN_000065e8`), and only ever reads bytes 3 to 13 of them (`FUN_00008eec` copies them into the light engine, `FUN_000024f4` saves the brightness byte 11 after Fn + F11). Swarms monitor writes `0d` (160 bytes per profile, `FUN_004f10e0` of `sova_mechanical_device_c`) and never `17`. So the 144 bytes after the header are unused, `17` is not used on this keyboard (the Ryos select `b3` is refused anyway), and a light per key only exists while the pc sends frames. Swarm drew two effects itself from key presses: 6 (heatmap, `FUN_00452600`) and 7 (`FUN_00455840` with the key and the speed, probably ripple), `FUN_004ef960` in the monitor.

Not looked at yet: whether bit off and brightness 0 look the same.

### After a write

The first select after a write is answered with status 4 (busy, busy, then 4) and the read that follows gets whatever was selected before. rockcat sends a select again when it ends in 4.

## Not tried on the real one

- writing a macro (the pretend one round trips it, the layout is the same as the Ryos one in one piece)
- the Fn layer and Easy-Shift writes (the reports came back the same after writing them back unchanged)
