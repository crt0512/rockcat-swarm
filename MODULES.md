# ROCCAT Swarm device modules

Every device module that ROCCAT Swarm 1.9482 can download, as returned by the official update server (`POST https://acpv.prod.turtlebeach.com/swarm1/autoupdate/SWARM`) when queried with each USB product ID listed in the bundled `settings.xml`. Module versions are as of 2026-10-21 and are the ones of the Swarm plugin on the pc, not of the firmware on the device. Where I know the firmware its behind "tested". `tools/re/allmods.py` regenerates the list from the update server. Devices from before Swarm never had a module, they say "no Swarm module" and come out of [roccat-tools](https://sourceforge.net/projects/roccat/) (GPL), which documented them years ago.

The list is sorted by how much I trust the support:

- **Tested and Working**: checked on a real one, with the firmware it had
- **Assumed to Work**: basically guaranteed to work, same firmware or same device but different color.
- **Might Work**: support written though either roccat-tools or by decompiling the swarm modules/firmware of the device to check on how it works and what it talks.
- **Basics might Work**: the same, but only the basics (mostly the keys), the rest is still missing
- **Todo**: known by name (they show up in `rockcat-cli list` and the gui with "not supported yet"), only show up, cant do nothin.

If you own one of the untested ones PLEASE try it and tell in issues of the repo if it works, make sure to take a backup of your device first though! : (`rockcat-cli --device PID backup FILE`)

Semi-Disorganized Protocol notes per family: [docs/protocol/](docs/protocol/)

## Tested and Working

### Mouse

- [x] **Kova** - `1E7D:2CEE`, module `KOVA` v1.2123 (3.7 MB) - tested, firmware 1.18 (gray)
- [x] **Kova** - `1E7D:2CEF`, module `KOVA` v1.2123 (3.7 MB) - tested, same as above (white)
- [x] **Kova AIMO** - `1E7D:2CF1`, module `KOVA_AIMO` v1.0017 (1.5 MB) - tested, firmware 1.03 (black)
- [x] **Kone AIMO Remastered** - `1E7D:2E2C`, module `KONE_AIMO` v1.0009 (1.4 MB) - tested, firmware 1.05 (by upstream, and here since the fork: macros were broken until then)
- [x] **Lua** - `1E7D:2C2E`, no Swarm module - settings get through on a real one, the mouse cant be read afaik, does what it should when configured from PC though.
- [x] **Nyth** - `1E7D:2E7C`, module `NYTH` v1.7124 (6.2 MB) - tested, firmware 1.38 (black)
- [x] **Tyon** - `1E7D:2E4A`, no Swarm module - tested, firmware 1.33 (black)
- [x] **Kone Pure Military** - `1E7D:2DBF`, no Swarm module - tested, firmware 1.12. (green)
- [x] **Kone EMP** - `1E7D:2E24`, module `KONE_EMP` v1.0624 (3.2 MB) - tested, firmware 1.17. All 4 LEDs can be controlled when saving them to the mouse, lighting engine can only do one color per side live, would need firmware mod to fix.
- [x] **Kone** (the first one) - `1E7D:2CED`, no Swarm module - tested, firmware 1.41. goes through the kernels `hid-roccat-kone`, you have to be in the `input` group
- [x] **Kain 120 AIMO** - `1E7D:2D5C`, module `KAIN` v1.0015 (2.4 MB) - tested, firmware 1.15 (gray) - no macros yet
- [x] **Kone XP Air** (dongle) - `1E7D:2CB6`, module `KONE_XP_AIR` v1.0019 (9.1 MB) - tested, firmware 0.030, macros on profile 5 need a newer one
- [x] **Kone XP Air** (on the cable or bluetooth) - `1E7D:2CB2`, module `KONE_XP_AIR` v1.0019 (9.1 MB) - tested, the same mouse
    - In regards to Bluetooth: BlueZ has a bug that makes every request to the mouse hang for 5 seconds. Debian 13 has 5.82, Fixed supposedly in 5.85. If you dont have `libsystemd`, `libelogind` or `basu` you will need the newer BlueZ version!
    - In regards to Lighting Effect engine : Mouse seems kinda crippled in regards actually following the frames sent no matter if via Dongle, USB Cable or Bluetooth, Faster Lighting Effects might feel chuggy, I blame hardware until someone proofs me otherwise.
- [x] **Kone XP Air Dock** (charging dock) - `1E7D:2CB8`, module `KONE_XP_AIR_DOCK` v1.0019 (9.1 MB) - tested, firmware 1.09, its lights are all it has

### Keyboard

- [x] **Ryos MK FX** - `1E7D:2FDA`, module `RYOS_MK_FX` v1.2128 (4.7 MB) - tested, firmware 1.31
- [x] **Ryos MK Pro** - `1E7D:3232`, no Swarm module - tested, firmware 1.26
- [x] **Sova** - `1E7D:2F76`, module `SOVA_MEMBRANE` v1.1128 (4.9 MB) - tested, firmware 1.27 (membrane)
- [x] **Vulcan 120/121/122 AIMO** - `1E7D:3098`, module `VULCAN` v1.0036 (6.1 MB) - tested, firmware 1.31 (a 120). per key colours and pc effects work too.
- [x] **Sova MK** - `1E7D:2F94`, module `SOVA_MECHANICAL` v1.1128 (4.9 MB) - tested, firmware 1.23. per key light with a brightness per key, the effects drawn by the pc work.
- [x] **Isku** - `1E7D:319C`, no Swarm module - tested, firmware 1.25 (no talk fx yet obviously)
- [x] **Skeltr** - `1E7D:2FC6`, module `SKELTR` v1.2128 (6.1 MB) - tested, firmware 1.25. keys, macros, lights and yes even the silly bluetooth and smart communications stuff. (Detection for calls might be possible not known yet)
- [x] **Horde AIMO** - `1E7D:303E`, module `HORDE_AIMO` v1.0136 (4.6 MB) - tested, firmware 1.28. 5 profiles, keys on three layers, M keys, six light strips and pc effects. what the dial does cant be changed yet
- [x] **Suora FX** - `1E7D:3246`, module `SUORA_FX` v1.0128 (5.9 MB) - tested, firmware 3.00. static per key controll possible, engine can only do one color for the whole board as per key would require writting to keyboards flash -> If someone figures out how to get around that please tell me!
- [x] **Valo** - `1E7D:3201`, no Swarm module - tested, firmware 1.93. brightness of keys, logo and LCD, contrast, when the keys go dark, dead keys, the Esc switch, switching profiles, backups, all 41 macro keys on 4 layers in every profile
- [x] **Magma** - `1E7D:3124`, module `MAGMA` v1.0009 (5.1 MB) - tested, firmware 1.06. one profile, the 5 colour zones, effects from the pc, keys on three layers. letters, digits and the like only on Easy-Shift, writing the normal ones erases the table for game mode. no macros
    - The one with the LCD Screen, kinda rare and strange layout choices ahoi.
    - The macros live on the pc and Rockcat types them, so it has to be running (tray is enough). Tested on a real one, works as it should
    - The text on the LCD needs a small kernel driver, see [driver/valo-lcd](driver/valo-lcd/README.md). Too long ones scroll, short ones can sit in the middle

### Other

- [x] **Sense AIMO *(no module on server)*** - `1E7D:343A`, module `AIMO_PAD` - tested, firmware 1.16. 5 profiles, both lights, effects from the pc
- [x] **Torch** (microphone) - `1E7D:3A56`, module `TORCH` v1.0005 (0.4 MB) - tested, the light of the logo (Swarm cant do more either), effects from the pc. nothing can be read back, so rockcat remembers what it set. the sound part is a normal usb sound card and needs nothing
    - In regards to Lighting Effect engine : a bit chuggy, same story as the Kone XP Air, I blame hardware here too.

## Assumed to Work

### Mouse

- [x] **Kova** - `1E7D:2CF0`, module `KOVA` v1.2123 (3.7 MB) - untested, same mouse as the tested gray one in black

- [x] **Kova AIMO** - `1E7D:2CF3`, module `KOVA_AIMO` v1.0017 (1.5 MB) - untested, another colour of the tested black one
- [x] **Kone AIMO** - `1E7D:2E27`, module `KONE_AIMO` v1.0135 (3.5 MB) - untested, the original of the Remastered
- [x] **Nyth** - `1E7D:2E7D`, module `NYTH` v1.7124 (6.2 MB) - untested, same mouse as the tested black one in white
- [x] **Tyon** - `1E7D:2E4B`, no Swarm module - untested, same mouse as the tested black one in white
- [x] **Kone Pure** - `1E7D:2DBE`, no Swarm module - untested, sibling of the tested Military, same reports (only the settings layout is shuffled a bit). the Kone Pure Color is this one in other colours, same id
- [x] **Kone Pure Optical** - `1E7D:2DB4`, no Swarm module - untested, same reports as the tested Military, the dpi is seven fixed steps
- [x] **Kone Pure Optical Black** - `1E7D:2DC2`, no Swarm module - untested, roccat-tools runs it with the Military code so its the tested one as far as the reports go
- [x] **Kain 100 AIMO** - `1E7D:2D00`, module `KAIN` v1.0016 (2.4 MB) - untested, same class in the Swarm monitor as the tested 120, only the dpi goes through the table the monitor has for its sensor (200 to 8500)

### Keyboard

- [x] **Ryos MK** - `1E7D:3138`, no Swarm module - untested, the MK FX / MK Pro reports
- [x] **Ryos MK Glow** - `1E7D:31CE`, no Swarm module - untested, the MK FX / MK Pro reports
- [x] **Ryos TKL** - `1E7D:3106`, no Swarm module - untested, the MK FX / MK Pro reports. no light settings, id need a real one to figure out how its backlight works
- [x] **Ryos TKL Pro** - `1E7D:316A`, no Swarm module - untested, the MK Pro reports
- [x] **Isku FX** - `1E7D:3264`, no Swarm module - untested, keys and macros are the same reports as the tested Isku, only the colour light is from roccat-tools alone
- [x] **Vulcan 100 AIMO** - `1E7D:307A`, module `VULCAN` v1.0036 (6.1 MB) - untested, the tested 120 without the palm rest: same reports, same key table, same light from the pc

## Might Work

### Mouse

- [x] **Kiro** - `1E7D:2C38`, module `KIRO` v1.2123 (3.3 MB) - untested
- [x] **Kone Pure Owl-Eye** - `1E7D:2DCD`, module `KONE_PURE_OWL-EYE` v1.0127 (2.7 MB) - untested, from the Swarm monitor and module, no factory buttons
- [x] **Leadr** - `1E7D:2E4C`, module `LEADR` v1.0122 (1.9 MB) - untested, from the Swarm monitor and module (a Tyon without the cable), no factory buttons, nothing wireless
- [x] **Leadr** - `1E7D:2E4E`, module `LEADR` v1.0122 (1.9 MB) - untested, from the Swarm monitor and module (a Tyon without the cable), no factory buttons, nothing wireless
- [x] **Kone[+]** - `1E7D:2D51`, no Swarm module - untested
- [x] **Kone XTD** - `1E7D:2E22`, no Swarm module - untested
- [x] **Kone XTD Optical** - `1E7D:2E23`, no Swarm module - untested
- [x] **Savu** - `1E7D:2D5A`, no Swarm module - untested, no macros yet

### Keyboard

- [x] **Magma Mini** - `1E7D:69A0`, module `MAGMA_MINI` v1.0000 (2.3 MB) - untested, from the Swarm monitor and module (the Vulcan Pro family): one profile (a guess from the Magma), keys on the Fn and Easy-Shift layer, the 5 colour zones (which key is in which zone is a guess), effects
- [x] **Pyro** - `1E7D:314C`, module `PYRO` v1.0009 (5.1 MB) - untested, from the Swarm monitor and module (the Vulcan Pro family): 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros
- [x] **Suora** - `1E7D:2FA8`, module `SUORA` v1.3124 (6.2 MB) - untested, from roccat-tools: keys (one layer), the backlight and its effects. no macros
- [x] **Vulcan TKL AIMO** - `1E7D:2FEE`, module `VULCAN` v1.0012 (5.6 MB) - untested, keys and lights like the 100 / 120, effects from the pc through OpenRGBs notes
- [x] **Turtle Beach Vulcan II TKL** - `10F5:5023`, no Swarm module - untested, a Vulcan TKL AIMO with another usb id according to OpenRGB
- [x] **Turtle Beach Vulcan II** - `10F5:501B`, no Swarm module - untested, a Vulcan II with another usb id according to OpenRGB
- [x] **Vulcan 80** - `1E7D:305C`, module `VULCAN_80` v1.0027 (4.7 MB) - untested, from the Swarm module and firmware: keys, the blue light per key, its five effects. no effects from the pc
- [x] **Vulcan Pro** - `1E7D:30F7`, module `VULCAN_PRO` v1.0013 (6.2 MB) - untested, from the Swarm monitor and module: 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros, no game mode keys
- [x] **Vulcan TKL Pro** - `1E7D:311A`, module `VULCAN_PRO` v1.0016 (6.5 MB) - untested, from the Swarm monitor and module: 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros, no game mode keys
- [x] **Vulcan TKL Pro** - `1E7D:3167`, module `VULCAN_PRO` v1.0016 (6.5 MB) - untested, from the Swarm monitor and module: 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros, no game mode keys
- [x] **Vulcan II** - `1E7D:2F4E`, module `VULCAN_II` v1.0002 (7.2 MB) - untested, from the Swarm monitor and module: 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros, no game mode keys
- [x] **Vulcan II Max** - `1E7D:2EE2`, module `VULCAN_II_MAX` v1.0012 (7.6 MB) - untested, from the Swarm monitor and module: 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros, no game mode keys, palm rest lights not yet
- [x] **Vulcan II Mini** - `1E7D:2F09`, module `VULCAN_II_MINI` v1.0014 (3.2 MB) - untested, from the Swarm monitor and module: 5 profiles, keys on three layers (letters and the like cant be changed), per key colour, effects. no macros, no game mode keys
- [x] **Isku+** - `1E7D:31E2`, module `ISKU+` v1.0126 (2.9 MB) - untested, keys and macros, the light out of its firmware (one backlight, its six effects)

## Basics might Work

### Mouse

- [x] **Burst Core** - `1E7D:2DE6`, module `BURST` v1.0006 (1.7 MB) - untested, from OpenRGB: the light on 5 profiles, effects from the pc. no buttons, no dpi
- [x] **Burst Pro** - `1E7D:2DE1`, module `BURST` v1.0011 (2.4 MB) - untested, from OpenRGB: the light on 5 profiles, effects from the pc. no buttons, no dpi
- [x] **Burst Pro Air** - `1E7D:2CA6`, module `BURST_PRO_AIR` v1.0014 (6.7 MB) - untested, from OpenRGB: the lights, effects from the pc. nothing can be read back, so rockcat remembers what it set. no buttons, no dpi
- [x] **Kone Pro** - `1E7D:2C88`, module `2C88` v1.0010 (2.0 MB) - untested, from OpenRGB: the light on 5 profiles, effects from the pc. no buttons, no dpi
- [x] **Kone Pro Air** - `1E7D:2C8E`, module `2C8E` v1.0018 (2.6 MB) - untested, from OpenRGB: the lights, effects from the pc. nothing can be read back, so rockcat remembers what it set. no buttons, no dpi
- [x] **Kone Pro Air** - `1E7D:2C92`, module `2C92` v1.0018 (2.6 MB) - untested, from OpenRGB: the lights, effects from the pc. nothing can be read back, so rockcat remembers what it set. no buttons, no dpi
- [x] **Kone XP** - `1E7D:2C8B`, module `KONE_XP` v1.0006 (2.5 MB) - untested, from OpenRGB: the light on 5 profiles, effects from the pc. no buttons, no dpi

### Keyboard

- [x] **Turtle Beach Vulcan II TKL Pro** - `10F5:5001`, no Swarm module - untested, from OpenRGB: per key colour, effects, also from the pc. no keys
- [x] **Horde** - `1E7D:300C`, module `HORDE` v1.0132 (3.7 MB) - untested, from the Swarm module: keys on three layers, M keys. the light not yet
- [x] **Isku+ Force FX** - `1E7D:3214`, module `ISKU+_FORCE_FX` v1.0129 (4.6 MB) - untested, keys and macros from the Swarm monitor and module, the light not yet, analog Input ? Keep dreaming! (need one for that)

### Other

- [x] **Elo 7.1 USB** - `1E7D:3A34`, module `KHAN_AIMO` v1.0022 (12.3 MB) - untested, from OpenRGB: its one light, effects from the pc. nothing can be read back, so rockcat remembers what it set. no sound settings
    - Funny name, no wireless hell, might buy if I can buy cheaply locally.
- [x] **Sense AIMO XXL** - `1E7D:343B`, module `AIMO_PAD_WIDE` v1.0013 (2.2 MB) - untested, the same reports as the tested smaller one: 5 profiles, both lights, effects from the pc
- [x] **Turtle Beach Command Series KP7** (keypad) - `10F5:503A`, no Swarm module - untested, from OpenRGB: every light, but only while the gui or the engine runs. no keys

## Todo 

### Mouse
- [ ] **Kova[+]** - `1E7D:2D50`, no Swarm module, The Kova but without any of the features the Kova series has lol
- [ ] **Pyra** - `1E7D:2C24` (wired), `1E7D:2CF6` (wireless), no Swarm module, Will buy if I find a cheap one for auction just to be able to test what it can do.

### Keyboard
- [ ] **Arvo** - `1E7D:30D4`, no Swarm module
    - The cheap tiny one, Might buy but tbh who uses one of those as their main keyboard os of today.

### Headsets and Mics
- [ ] **Khan AIMO** - `1E7D:39D0`, module `KHAN_AIMO` v1.0052 (13.5 MB)
    - Looks sexy


## Todo Someday
Most in here are of the very new ish types of devices made by Roccat in cooperation with Turtlebeach. Some have encrypted firmware afaik which makes it a huge pain to figure out how they work. Unless they show up in Part lots of Peripherals I buy I'll only add support for these through donations of the mice (wont bankrupt myself over them)

### Mouse

- [ ] **Burst Pro Air** - `1E7D:2CAB`, module `BURST_PRO_AIR` v1.0014 (6.7 MB)
- [ ] **Kain 200 AIMO** - `1E7D:2D5F`, module `KAIN_200` v1.0018 (2.0 MB)
- [ ] **Kain 200 AIMO** - `1E7D:2D60`, module `KAIN_200` v1.0018 (2.0 MB)
- [ ] **Kone Air** - `1E7D:AFC9`, module `KONE_AIR` v1.0005 (0.4 MB)
- [ ] **Kone Air** - `1E7D:AFCA`, module `KONE_AIR` v1.0005 (0.4 MB)
- [ ] **Kone Pure SE** - `1E7D:2DCA`, module `KONE_PURE_SE` v1.0123 (1.5 MB)
- [ ] **Kone Pure SEL** - `1E7D:2DCB`, module `KONE_PURE_SEL` v1.0014 (1.5 MB)
- [ ] **Kone Pure Ultra** - `1E7D:2DD2`, module `2DD2` v1.0013 (1.8 MB)
- [ ] **Kone Pure Ultra iCafe** - `1E7D:2DD7`, module `2DD7` v1.0006 (1.1 MB)
- [ ] **Pure Air** - `1E7D:2CCC`, module `PURE_AIR` v1.0007 (2.1 MB)
- [ ] **Pure Air** - `1E7D:3C6E`, module `PURE_AIR` v1.0007 (2.1 MB)
- [ ] **Pure SEL** - `1E7D:2CC8`, module `PURE_SEL` v1.0006 (1.7 MB)

### Keyboard

- [ ] **Vulcan II Mini Air** - `1E7D:3AA9`, module `VULCAN_II_MINI_AIR` v1.0014 (24.8 MB)
- [ ] **Vulcan II Mini Air** - `1E7D:6978`, module `VULCAN_II_MINI_AIR` v1.0014 (24.8 MB)
    - Both Vulcan II Mini Air Keyboards use a wireless DoNgLe, Too much effort for me for something I cant even test, if you want this supported send me one of these boards lol.

### Headset

- [ ] **Elo 7.1 Air** - `1E7D:3A37`, module `3A37` v1.0019 (14.0 MB)
- [ ] **Elo 7.1 Air** - `1E7D:3A39`, module `3A39` v1.0019 (14.0 MB)
- [ ] **Syn Pro Air *(no module on server)*** - `1E7D:3A3D`, module `SYN_SERIES`
- [ ] **Syn Max Air** - `1E7D:3A3F`, module `SYN_SERIES` v1.0016 (3.1 MB)
- [ ] **Syn Max Air** - `1E7D:3A41`, module `SYN_SERIES` v1.0016 (3.1 MB)
- [ ] **Syn Pro Air** - `1E7D:3A3B`, module `SYN_SERIES` v1.0004 (3.0 MB)

## Software module replacements

- [ ] **ROCCAT Talk FX** - id `2712`, v1.2895
- [ ] **Alienware AlienFX** - id `2713`, v1.02
- [ ] **Swarm Connect** - id `0004`, v1.3114
- [ ] **Swarm Waves Driver** - id `2714`, v1.0010
- [ ] **AIMO Stuff** - idk