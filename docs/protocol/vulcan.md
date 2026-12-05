# Vulcan 100 / 120 AIMO, Vulcan TKL AIMO, Vulcan 80, Horde, Horde AIMO

Vulcan 100 AIMO (`1e7d:307a`) and Vulcan 120/121/122 AIMO (`1e7d:3098`, the three only differ in the palm rest). Code: `src/lib/families/vulcan.cpp`, tables in `vulcan_tables.inc` and `vulcan_keys.inc`, the pretend one in `src/lib/sim_vulcan.h` (`ROCKCAT_SIM=vulcan-120-aimo`).

A Vulcan 120 AIMO is here since 2026-12-01 (firmware 1.31, see below), what was tried on it is in "On a real one" at the end. roccat-tools never heard of it. Everything else below comes out of three places:

- the keyboard firmware that ships in the Swarm module, `VULCAN_AIMO/firmware/VULCAN_AIMO_v1.36.bin` (plain ARM Cortex-M image, loads at `0x2000`, the first 8 KiB are the bootloader). Ghidra: `analyzeHeadless ... -loader BinaryLoader -processor ARM:LE:32:Cortex -loader-baseAddr 0x2000 -postScript FwFix.java`. The switch tables (`__ARM_common_switch8`) dont decompile, they had to be read off the disassembly
- `ROCCAT_Swarm_Monitor.exe` from Swarm 1.9477 (class `vulcan_aimo_device_c` / `vulcan_base_device_c`, all the usb traffic) and its Qt resources under `config/vulcan/` (`VULCAN_AIMO` is a default profile as a QSettings file, every value is a list of five raw reports, one per profile)
- the module `VULCAN_AIMO/VULCAN.dll` v1.0029 (the gui half) and its Qt resources under `vulcan_aimo_config/` (`key_pos_mapping.txt`, `rgb_led_mapping.ini`, `key_data_mapping.txt`, `default.dat`)

`tools/re/qrcfind.py` only finds resource collections with png files in them, the `config/` ones have none. A copy that chains the data offsets instead of looking for png signatures got them out (not in the repo, the trick is: file payloads sit back to back as `[u32 length][bytes]`, so the sorted data offsets of a tree have to chain up).

It is the Ryos generation of the protocol (feature reports, select on `04`, status poll on `04`, 16 bit byte sum at the end of every report, see [README.md](README.md)), with one big difference:

## One setup, not five

The firmware keeps exactly one copy of every report, each in its own 4 KiB page of an external spi flash (`0x75000` light, `0x78000` keys, `0x79000` F keys, `0x7a000` Caps/Fn, `0x7b000` Easy-Shift, `0x71000` report `09`, `0x7d000` the profile record). There are no per profile addresses anywhere. The profile byte in every report is just carried along. Swarm had its five profiles on the pc and wrote the whole set whenever the profile changed.

So rockcat shows this keyboard with ONE profile. `profile_count` is 1, the active profile is always 0, and the number the keyboard has in report `05` (`[05 04 active count]`, Swarms default has `05 04 00 04`) is ignored. Switching profiles on the pc side is a gui feature for later (keep five setups in files, write one).

## Reports

| id | bytes | select | what |
|---|---|---|---|
| `04` | 3 | | `[04 profile request]` selects what the next read returns. Reading it gives the status like on every other device |
| `05` | 4 | | `[05 04 active count]`. Writing it makes the firmware reload everything from flash (`FUN_0000a94c`) |
| `06` | 133 | `a0` | keys: `[06 85 profile]`, then one byte per firmware matrix slot (128), checksum |
| `07` | 95 | `a1` | F1 to Pause, 15 x 3 bytes, then the same 15 with Fn held |
| `09` | 43 | `a3` | `[09 2b profile]` + 12 x 3 bytes + 2 unknown + checksum. Swarm calls the matching things "extend keys" (Ins, Home, PgUp, Del, End, PgDn, FX, volume). Read and written back untouched, not understood |
| `0a` | 8 | `a4` | `[0a 08 profile caps fn]`: what Caps Lock and Fn are, one byte each |
| `0b` | 65 | `a5` | Easy-Shift: `[0b 41 profile]` + 20 keys x 3 bytes + checksum. See below about 294 |
| `0d` | 443 | `b1` | lights, see below |
| `13` | 8 | | light control, Swarm sends it when its own AIMO engine takes over or lets go, see the last part. Not used |

The select values are the ones the firmware's SET_REPORT handler accepts for `04` (`FUN_0000acfc`, case `04`: `a0 a1 a3 a4 a5 b1` and `f0`). After a select it checks the checksum of what it has stored for that request and answers status `4` when the stored copy is broken (rockcat treats that like ready). What a GET_REPORT returns was NOT traced in the firmware, that it hands out the stored report is a guess from how the Ryos does it. Swarm itself only ever reads `0d` back (`FUN_0056f450(0xb1, profile)` in the monitor), everything else it writes from its own copy.

The sizes are the ones the firmware checks on SET_REPORT (`FUN_0000acfc` calls the checksum check `FUN_00007380` with `0x85`, `0x5f`, `0x2b`, `8`, `0x41`, `0x1bb`, and copies that many bytes). `08` (Ryos: macro keys) and `0e` (Ryos: macros) have no handler at all, so this keyboard has no macros in hardware. Swarm did them from the pc.

Report `0b` is odd. The firmware takes 65 bytes (and its own factory default, `FUN_00008130`, builds `[0b 41 00]` + 20 entries). Swarms default profile has a 294 byte one instead, `[0b 26 01 profile]` + 96 entries like the Ryos, with only the first 20 used. Could be a newer firmware, could be Swarm sending more than needed. rockcat reads with room for 294 and uses whatever the keyboard answers with (byte 1 `41` = short, `26 01` = long), and writes it back in the same size.

## Keys

Keys are numbered the way Swarm numbers them in `kb_matrix.xml` (1 to 113, Esc = 1, F1 = 2, ... FX = 112, volume wheel = 113). That is the input number in rockcat and the led number too, same idea as the Ryos. The key tables (`vulcan_keys.inc`) are generated from Swarms `Assets/Vulcan_120_121_122_AIMO/keyboard/base/kb_matrix.xml` with `tools/assets/kbmatrix.py` (US and DE regions, picture space 680x370). The Vulcan 100 has the same xml byte for byte.

Where the bytes of a key are:

| key | normal | Easy-Shift | Fn |
|---|---|---|---|
| most keys | 1 byte in `06`, slot from `key_pos_mapping.txt` | | |
| F1 to Pause (2 to 16) | 3 bytes in `07`, first half | | 3 bytes in `07`, second half |
| Caps Lock ("Left+", 62) | byte 3 of `0a` | | |
| Fn (104) | byte 4 of `0a` | | |
| 1 to 5, Q to T, A to G, Z to B (US names) | 1 byte in `06` | 3 bytes in `0b`, in that order | |
| FX, volume (112, 113) | nothing I understand | | |

The slot table (`KEY_SLOT`) is the module's `vulcan_aimo_config/key_pos_mapping.txt` ("left value is default key pos, right value is firmware key mapping array index"). Checked against Swarms default `06`: every key lands on its own HID usage (Esc on `29`, A on `04`, numpad 0 on `62`, ...). The monitor has its own `config/vulcan/key_pos_mapping.txt` with a different numbering (it has room for five media keys after Pause), dont mix them up.

The Easy-Shift keys and their order are `[EASY_KEY]` in the module's `key_data_mapping.txt`, the F keys `[F_KEY]` (items 0 to 14 normal, 15 to 29 with Fn).

The bytes mean what they mean on the Ryos as far as anyone can tell: below `0x73` a HID usage, `f1` Fn, `ff` Easy-Shift, `b3`..`b6` on Fn + F1..F4 (Ryos: profile 1..4), `c0`..`c3` and `cc`..`cf` media and app keys, `b8` shortcut. rockcat names them with the Ryos table. Two things that dont fit: the left Windows key is `00` in Swarms default (`00` is "disabled" on a Ryos, here it is probably "do what the key does", GUESS), and Fn + Scroll Lock is `fc`, which nobody has a name for.

Factory layout (`reset-buttons`) is Swarms default profile, `FACTORY_*` in `vulcan_tables.inc`. Out of the box Easy-Shift does nothing (every one of the 20 keys is itself).

## Lights, report `0d`

| offset | bytes | what |
|---|---|---|
| 0 | 3 | `0d bb 01` (the size is two bytes, `0x1bb`) |
| 3 | 1 | profile |
| 4 | 1 | effect |
| 5 | 1 | speed. The firmware drops the whole report when this is 0 or above 11 |
| 6 | 1 | unknown, 5 in both defaults (brightness 0-5 like the Ryos? GUESS, kept as it is) |
| 7 | 1 | brightness step, 1 to 69, the firmware drops the report for 0 or anything above 69. Swarm maps it through a table in the monitor (`0x827780`: 0, 0, 48, 51, ... 250, 255) |
| 8 | 1 | AIMO colour theme, bit 7 a flag (Swarm `0x80`, firmware default 0), low bits the theme (`FUN_005719f0` in the monitor hands both to its AIMO engine) |
| 9 | 432 | colours, 12 blocks of 36 bytes: 12 red, 12 green, 12 blue |
| 441 | 2 | checksum |

Which led slot a key has is `rgb_led_mapping.ini` from the module: per key the byte position of red, green and blue in the 436 byte frame of the direct light stream (below), which is `4 + 36 * (slot / 12) + slot % 12` and +12, +24 for green and blue. Every one of the 111 keys fits that formula, so the 9 byte header of `0d` and the 4 byte header of the stream sit in front of the same layout. Swarms default profile is a rainbow from left to right and comes out as one when decoded this way, which is the only check this got.

Effects: the monitor treats 1 as "fully lit" and 9 as "AIMO, drawn by the pc" (`FUN_00571b70`), the module stores 9 when you pick AIMO. utility.dll's list of effects (the function around `0x65e675b2`, it is shared with the mice) has the values 0, 1, 2, 3, 4, 6, 7, 8, 10, 11, 0x11 and 0x12 next to pictures for AIMO, Colorwave, Colour cycle, Snake, Fully lit, Heartbeat, Breathing, Blinking, Fade FX and Ripple FX, but which number belongs to which picture was not untangled. rockcat offers 1 to 4 (fully lit, blinking, breathing, heartbeat, the numbers every Swarm device has) and shows any other byte as it is.

`set_led` with "off" writes black, there is no per key on/off bit. There is one brightness for the board, so the alpha of a colour goes into the colour.

## Lights from the pc

Swarm streams frames to a second interface, the one whose top collection is usage page 1 / usage 0 (`FUN_0042b900(0x1e7d, pid, 0, 1, -1)` in the monitor, `hid_open` matches usage page and usage). A frame is 436 bytes: `a1 01 01 b4` and the 432 colour bytes laid out like in `0d`, sent as 7 output reports of 64 bytes with report id 0 (`hid_write(dev, buf, 0x41)`, 1 ms apart, the last one padded with zeros). The firmware side is `FUN_00003698` (collects packets that start with `a1 01 01 b4` until it has `0x1b4` bytes). Around that Swarm sends report `13` on the control interface, `[13 08 a profile b level 00 00]`, with `a` and `b` flipping between 0 and 1 depending on who owns the leds (`FUN_0056f2b0`, `FUN_00571b70`), `level` is its brightness as a step of the table above. Which combination means what was not worked out.

rockcat does this for the 100 / 120 AIMO (`direct_frame` in vulcan.cpp): it finds interface 3 of the same usb device through sysfs (`hid_sibling`), keeps at least 25 ms between frames (see "On a real one") and writes `05` back to end it. The engine draws wave, ripple, heatmap, equalizer, fire and drip on it, with fully lit stored meanwhile. The other Vulcans are left out until somebody tries one.

## Events

Report `03` on the control interface, like the Ryos. A key: `[03 00 fb n 01]` down, `[03 00 fb n 00]` up, n = its slot in `06` + 16 (seen on a real Vulcan 120 AIMO: Esc `11`, slot 1; A `1c`, slot 12). They come without asking, no engine or Swarm needed. The rest, from the same keyboard:

- Easy-Shift (Caps Lock out of the box): the Ryos events, `[03 00 0a ff 00]` down / `[.. 0a ff 01]` up and `[03 00 fd 01 00]` / `[.. fd 00 00]`
- volume wheel: `[03 00 cc 01 m]` a notch up, `[03 00 cc ff m]` down, m = what the wheel does (0 volume, 1 FX). The wheel does not click
- in volume mode each notch is followed by the consumer report `[02 e9 00 00]` / `[02 ea 00 00]` (volume up / down) and `[02 00 00 00]`
- in FX mode each notch is followed by `[03 00 0c step 00]`: the new brightness step of the keyboard, 1 to 69 like byte 7 of `0d` (seen from `15` to `45`). It dims frames from the pc too (a running wave got darker), so rockcat leaves the brightness of engine frames to the keyboard on these (`dims_frames`). Whether the new step ends up in `0d` was not checked
- mute key: only the consumer report `[02 e2 00 00]`
- FX and the speaker icon next to it pick what the wheel does (FX: brightness, speaker: volume, the speaker key is lit in volume mode). Both are handled inside the keyboard and send nothing on any of the four interfaces

## Firmware version

There is no info report I know of. rockcat shows bcdDevice, that it is the firmware version is a GUESS.

## Vulcan TKL AIMO

`1e7d:2fee`. Same code again (`MODELS[]`, tables in `vulcan_tkl_tables.inc` and `vulcan_tkl_keys.inc`), pretend one `ROCKCAT_SIM=vulcan-tkl-aimo`. NOBODY HERE HAS ONE. Out of the `VULCAN` module Turtle Beach still served for it (`vulcan-tkl_220`, `VULCAN.dll` v1.0012, `data/VULCAN_TKL`), which carries the full size board and the TKL side by side: the TKL default profile (compressed Qt resource) and its `key_pos_mapping.txt`, `rgb_led_mapping.ini` and `key_data_mapping.txt` (uncompressed in the dll). The firmware next to it (`FW_V1.16.bin`, loads at `0x2000`) copies `06` 133, `07` 143, `09` 43, `0b` 65 and `0d` 443 bytes on SET_REPORT, so those are the sizes.

Everything is the 100 / 120 one except:

- keys are numbered the way this newer module does it, 1 to 123 (the Vulcan Pro numbering): Esc 1, F1 to F12 2 to 13, `1` is 23, Caps Lock 67, Fn 116. Its `kb_matrix.xml` (the module one and `assets/roccat/keyboards/2fee/` are the same file) has US, DE and JP. The slot table is the full size one, rockcat only takes the keys the picture has
- `07` is 143 bytes: `[07 8f profile]`, 23 keys x 3 bytes, the same 23 again with Fn held, checksum. The 23 are F1 to F12, Ins Home PgUp Del End PgDn, the arrows and right Ctrl (`[F_KEY]` in `key_data_mapping.txt`). Out of the box Fn puts Print Screen, Scroll Lock and Pause on Ins, Home and PgUp, media keys on F9 to F12, and codes nobody has names for on the rest (`9c 9e fc a4 fe 8e fd 9a`, probably the light and volume functions)
- Easy-Shift: the same 20 keys under their new numbers (23 to 27, 46 to 50, 68 to 72, 88 to 92)
- key 14 (`MUTE` in the picture) sits where Print Screen is on the full size board and has `46` (Print Screen) in `06` out of the box. What the knob does was not looked at
- the colour slots come from `rgb_led_mapping.ini` with the same formula as the big one (every key checked)

A backup of a Vulcan holds its reports back to back, each as long as that board has it, so the 100 / 120 ones still have their old size.

## Vulcan 80

`1e7d:305c`, the board with blue keys and no palm rest. Same code (`MODELS[]` in `vulcan.cpp`, tables in `vulcan_80_tables.inc` and `vulcan_80_keys.inc`), pretend one `ROCKCAT_SIM=vulcan-80`. NOBODY HERE HAS ONE either. Where it comes from:

- the module `VULCAN_80/vulcan_80.dll` v1.0027: its default profile (Qt resource, compressed, `tools/re/qrcblobs.py` gets it), `vulcan_config/key_pos_mapping.txt`, `led_mapping.ini`, `key_data_mapping.txt` and `kb_matrix.xml` (those sit uncompressed in the dll as `[u32 length][text]`), and the decompile of `vulcan_80.dll` for which byte of `0d` is what
- the firmware `VULCAN_80/firmware/VULCAN_80_V1.19.bin` (Cortex-M, loads at `0x2000` like the AIMO one) for the light report and the effects
- `ROCCAT_Swarm_Monitor.exe` 1.9477, class `vulcan_device_c` (vtable `0x8ca26c`, one colour, `config/vulcan/led_mapping.ini`): writes `0d` with 156 bytes (`FUN_0057b980`)

Key reports: exactly the AIMO ones. Same ids, sizes and selects (the firmware copies 133, 95, 8, 65, 43 bytes for `06 07 0a 0b 09`, `FUN_00002cb0`), the same one setup instead of five (one flash page per report), and the same slot table for keys 1 to 111. The four keys above the numpad are new: Mute (112), Volume down (113), Volume up (114) and the light key (115), one byte each in `06` (slots 96, 104, 112, 120, out of the box `d2 d1 d0 aa`). The module's `kb_matrix.xml` numbers keys 1 to 115 and that is what rockcat uses. The `kb_matrix.xml` under `assets/roccat/keyboards/305c/` is the one of a later Swarm with the 1 to 123 numbering of the Vulcan Pro, dont mix them up. `aa` on the light key has no name in the Ryos table rockcat borrows, it shows as whatever the Ryos calls it.

Lights, report `0d`, 156 bytes:

| offset | what |
|---|---|
| 0 | `0d 9c` |
| 2 | profile (the module writes it here, not at 3) |
| 3 | unknown, 0 |
| 4 | effect |
| 5 | speed 0 to 11, bigger is faster. rockcat stays with 1 to 11 like on the AIMO |
| 6 | 5 out of the box. the firmware multiplies the brightness by it and divides by 5 (`FUN_00008194`), kept |
| 7 to 10 | 0, 10 is where the firmware keeps the pwm value it worked out |
| 11 | brightness step 0 to 9, through the table `00 0f 1e 32 46 64 82 a0 c8 ff` (firmware `0xa682`). The keyboard writes its own step back here when it was changed on the keyboard (`FUN_000022e4`, saved to flash after a while) |
| 12, 13 | `01 0f`, unknown, kept |
| 14 to 139 | one brightness per key, 126 of them: byte 14 + the keys slot in `06` (`FUN_00003318` copies them to the leds through its own table) |
| 140 to 153 | `ff` then zeros, unknown |
| 154 | checksum |

The module writes a key's byte at `13 + pos - (pos > 64)` with `pos` out of `led_mapping.ini`. That `pos` is the slot + 1 below 64 and the slot + 2 from there on, so it all comes out as 14 + slot. One line of the ini breaks the rule: the US `\` (key 53) has the `pos` of End. Looks like a typo, rockcat goes by the rule.

The colour can't be chosen, how bright every key is can. rockcat shows a key as the blue every one-colour board gets with its byte as alpha. Painting LIGHT ON gives 255, LIGHT OFF 0, the api takes any alpha (the brightest channel times alpha is what gets stored).

Effects, as the firmware does them (`FUN_00008788` starts one, `FUN_00002144` runs it): 0 off, 1 the bytes per key as they are, 7 a band of light running across the board and back, 8 the board filling up column by column and emptying again with a pause, `0x11` keys light up when pressed and fade out. Anything else turns into 7. Swarms shared effect list (see the AIMO part above) has 7 as breathing and 8 as heartbeat, so rockcat calls them that, `0x11` is Fade FX. The monitor draws every other number from the pc (`FUN_0057beb0`: 1, 7, 8 and `0x11` are the keyboards own), which is how Swarm did Ripple and the like. That part is not done.

## Horde, Horde AIMO

`1e7d:300c` and `1e7d:303e`, pretend ones `ROCKCAT_SIM=horde`, `horde-aimo`. More `MODELS[]` in `vulcan.cpp`, tables in `horde_tables.inc`, key picture `horde_keys.inc`. NOBODY HERE HAS ONE. Out of their modules (`HORDE` v1.0032, `HORDE_AIMO` v1.0136): the default profile and `key_data_mapping.txt`.

The AIMO generation of reports with other sizes:

| id | select | bytes | what |
|---|---|---|---|
| `06` | `a0` | 149 | `[06 95 profile]` + 144 slots + checksum. The key number (Swarms `kb_matrix.xml` index) IS the slot: Esc 127, A 120, F1 15, Fn 69 ... every key looked at has its own usage there |
| `07` | `a1` | 95 | F1 to F12, Print, Scroll, Pause (keys 15 23 31 39 14 22 30 38 13 21 29 37 55 62 111) and the same with Fn |
| `08` | `a2` | 35 | the M keys M1 to M5 (125 133 143 142 141), then the same with Easy-Shift. Out of the box the Ryos `d3` to `d7` and `d8` to `dc` |
| `0a` | `a4` | 8 | Caps Lock (key 258, it has no slot) and Fn |
| `0b` | `a5` | 294 / 65 | Easy-Shift for 1 to 5, Q to T, A to G, Z to B |
| `0d` | `b1` | 58 | light, see below. rockcat reads it and writes it back as it is |

No `09`. The dial (259) has no byte I know of.

From the Horde firmware (`HORDE_V1.28.bin`, Cortex-M at `0x2000`):

- it keeps FIVE copies of everything, not one setup like the Vulcan AIMO: at boot `FUN_00006c58` checks 5 x `06` (149), 5 x `07` (95), 5 x `0b` (65), 5 x `0d` (58), 5 x `0a` (8) and 5 x a 6 byte one (`0c`?). rockcat still shows it with one profile, that needs looking at on a real one (what `05` and the profile byte of a select do)
- the five lights sit together in one flash page (`0x75000`, `0x122` bytes). The factory ones (`FUN_0000735c`): `[0d 3a p] 00 e 06 05 00 02 01 00 13 01 02`, then six times `00 ff 00 00 00`, then 12 zeros, checksum. e is 3 on the first profile and 1 on the others
- byte 4 is the effect and byte 5 the speed, 1 to 11 (`FUN_00008b6c` switches on byte 4 and times it with `11 - byte 5`). Effects 1 and 2 tick every `(11 - speed) x 100 + 200` ms
- bit 0 of byte 3 switches between two routines in `FUN_00002c04`, probably the light on and off
- the keyboard changes bytes 4, 5 and 11 itself (the FX keys, `FUN_000028f4`), so 11 is probably the brightness (`13` = 19 out of the box)
- bytes 14 to 43 are six blocks of 5 bytes, probably the zones (`00 ff 00 00 00` each out of the box). Which byte is what was not found yet The Horde AIMO has the same keys and the same `06 07 0a 0b`, only its factory M keys and light differ (Swarms file had a wrong checksum on its `08`, the factory table has it summed again).

A backup keeps the parts in the old order with `08` last, so the AIMO boards backups keep their size.

## Not done, and what is known about the neighbours

- Vulcan Pro / TKL Pro / II / II Max / II Mini: a different report set altogether (`backlit_default_data`, `es_zone_default_data`, `game_mode_default_data`, `caps_default_data`, the monitor calls the class `core_kb_base_device_c` for some of them). See [swarm-ident.md](swarm-ident.md)

## On a real one

A Vulcan 120 AIMO (`1e7d:3098`, bcdDevice `0100`), 2026-12-01:

- every read works with the selects above and answers with the sizes above, status `01` after each select. `0b` comes back with 294 bytes, the 65 byte form at the front
- `06`, `07`, `0a` and `0b` were byte for byte Swarms default profile, so the slot table and the factory reports are right. `0d` was the firmwares own default: effect 1, speed 6, byte 6 `00`, brightness 69, theme `00`, every colour black (the board was dark)
- writing `0d` works: every key in one colour, then W A S D red and Esc and Enter green on a dim blue, all of it showed on the right keys in the right colours, and read back the same
- `0f` answers `[0f 08 83 66 00 01 09 0a]`. Byte 2 is the firmware on the Ryos, `83` would be 1.31 (Swarm ships 1.36). Not checked in the firmware yet. bcdDevice is not the firmware
- `13` reads `[13 08 00 ...]` and the stream below did not change it
- the light stream works as described above, on interface 3 (`hidraw` with usage page 1 / usage 0, 64 byte input and output reports without a report id, so a write is a `00` and the 64 bytes). One frame turned the board red, no `13` needed before it. Writing `05` with what it already holds (`05 04 00 01`) brings the stored lights back
- the keyboard needs time to take a frame in. Sent back to back (7 writes of 64 bytes 1 ms apart, 71 frames a second) the first two or three rows were right and the rest flashed wildly, so the later packets of a frame get lost or land in the wrong place. With 10 ms between frames (42 a second) it flickered at the start and then ran clean, with 30 ms (23 a second) it was clean all the time. A frame every 33 ms (the engine) is fine, faster is asking for trouble

