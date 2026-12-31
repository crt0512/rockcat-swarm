# Protocols


One file per protocol family. A family is a bunch of devices that talk the same way and only differ in sizes and tables, so one implementation in `src/lib/families/` covers all of them.

| family                                      | devices                                                     | from                          | tested on                       |
|---------------------------------------------|-------------------------------------------------------------|-------------------------------|---------------------------------|
| [kone-aimo](kone-aimo.md)                   | Kone AIMO Remastered                                        | Swarm                         | Remastered                      |
| [kone-aimo-original](kone-aimo-original.md) | Kone AIMO                                                   | Swarm                         | nothing                         |
| [kone-plus](kone-plus.md)                   | Kone[+], Kone XTD, Kone Pure and their variants             | roccat-tools                  | Kone Pure Military              |
| [kone](kone.md)                             | Kone (the first one)                                        | firmware, kernel driver       | Kone                            |
| [kova](kova.md)                             | Kova 2016                                                   | roccat-tools                  | gray, white                     |
| [classic](classic.md)                       | Nyth, Tyon, Kiro, Savu, Kone EMP, Owl-Eye, Leadr, Kova AIMO | roccat-tools, Swarm           | Nyth, Tyon, Kova AIMO, Kone EMP |
| [kain](kain.md)                             | Kain 100, Kain 120 AIMO                                     | Swarm                         | Kain 120                        |
| [kone-xp-air](kone-xp-air.md)               | Kone XP Air and its dock                                    | Swarm                         | both                            |
| [lua](lua.md)                               | Lua                                                         | roccat-tools                  | Lua                             |
| [ryos](ryos.md)                             | Ryos MK FX, MK, MK Glow, MK Pro, TKL, TKL Pro               | roccat-tools                  | MK FX, MK Pro                   |
| [isku](isku.md)                             | Isku, Isku FX                                               | roccat-tools                  | Isku                            |
| [isku-plus](isku-plus.md)                   | Isku+                                                       | Swarm, firmware               | nothing                         |
| [skeltr](skeltr.md)                         | Skeltr, Isku+ Force FX                                      | roccat-tools, Swarm           | Skeltr                          |
| [sova](sova.md)                             | Sova membrane, Sova MK                                      | roccat-tools                  | both (MK: no writes)            |
| [suora](suora.md)                           | Suora, Suora FX                                             | roccat-tools, Swarm, firmware | Suora FX                        |
| [vulcan](vulcan.md)                         | Vulcan 100, 120, TKL AIMO, Vulcan 80, Horde, Horde AIMO     | Swarm, firmware               | 120, Horde AIMO                 |
| [vulcan-pro](vulcan-pro.md)                 | Vulcan Pro, TKL Pro, II, II Max, II Mini, Pyro, Magmas      | Swarm, OpenRGB                | Magma                           |
| [kone-pro](kone-pro.md)                     | Burst Core, Burst Pro, Kone Pro, Kone XP: lights only       | OpenRGB, Swarm                | nothing                         |
| [sense](sense.md)                           | Sense AIMO, Sense AIMO XXL                                  | OpenRGB, Swarm                | Sense AIMO                      |
| [valo](valo.md)                             | Valo                                                        | vendor driver, firmware       | Valo                            |
| [light-only](light-only.md)                 | Elo 7.1 USB, Burst Pro Air, Kone Pro Air, KP7, Torch        | OpenRGB, Swarm (Torch)        | Torch (it takes everything)     |
| [swarm-ident](swarm-ident.md)               | the rest of the Swarm era, nothing gets sent                | Swarm                         | name only                       |

"nothing" means nobody here ever had one, so the doc could be wrong in fun ways. Whats missing or a guess is in the doc of each family.

What all of them have in common (the code for it is `src/lib/reports.cpp`):

- everything goes through HID feature reports, first byte is the report id (except the Valo and the og Kone, the Kone goes through the kernels hid-roccat-kone)
- report `04` is the control report. Writing `[04 a b]` selects what the next read returns, usually `a` = profile and `b` = which kind of data
- after every write you read `04` until byte 1 stops being `3`. `1` = done, `2` = the device didnt like what you sent, `3` = still busy
- most data reports end in a 16 bit checksum, the plain sum of all bytes before it, little endian

How to look at a device thats not in here yet: [../CAPTURES.md](../CAPTURES.md).
