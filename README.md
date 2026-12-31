# rockcat-swarm

ROCCAT Swarm, but open source and on linux, because Turtle Beach kinda killed Swarm and you cant even download it and its modules anymore without extracting links from their CDN.

<p align="center"><img src="data/rockcat-swarm.svg" alt="rockcat-swarm icon" width="128"></p>

![alt text](docs/images/screenshot.png)

This was a fork of [rossat-swarm](https://github.com/TheElevatedOne/rossat-swarm) by TheElevatedOne, who reverse engineered Swarm 1.9482 to get his Kone AIMO Remastered (mostly) working and then (fair enough) called it a day. 

The goal here is bigger: every device Swarm supported plus older ones it never did, in a UI that doesn't make you want to throw the mouse then bash your keyboard.

**Context :**
Things like "me", "I", "my" etc. reffer to crt0512 on Github (just incase someone forks this)

**On Windows?**

You don't need this most likely, this is for Linux, the original drivers still work fine (up to a certain version). Working versions of drivers and Swarm can be found here : [512mb Archive/Software/Roccat](https://dsl.512mb.net/Software/Roccat/).

## What works

TLDR: 75 devices, 41 of them supported (Same Hardware/Firmware as tested ones), 26 of them tested on real hardware here so far. The full list is in [MODULES.md](MODULES.md), sorted into how well their supported.

**Tested on a real hardware :**

- Ryos MK FX (`1e7d:2fda`)
- Ryos MK Pro (`1e7d:3232`)
- Kova 2016, gray (`1e7d:2cee`) and white (`1e7d:2cef`) -> black (`1e7d:2cf0`) is supported too, same mouse
- Kova AIMO, black (`1e7d:2cf1`) -> white (`1e7d:2cf3`) is supported too, same mouse
- Sova, membrane (`1e7d:2f76`)
- Sova MK (`1e7d:2f94`)
- Vulcan 120 AIMO (`1e7d:3098`)
- Lua (`1e7d:2c2e`)
- Nyth, black (`1e7d:2e7c`) -> white (`1e7d:2e7d`) is supported too, same mouse
- Isku (`1e7d:319c`)
- Skeltr (`1e7d:2fc6`)
- Horde AIMO (`1e7d:303e`)
- Kone AIMO Remastered (`1e7d:2e2c`) -> Makros were slightly Broken in Upstream (fixed here)
- Tyon, black (`1e7d:2e4a`) -> white (`1e7d:2e4b`) is supported too, same mouse
- Kone Pure Military (`1e7d:2dbf`) -> the Kone Pure, Pure Color and Pure Optical (and Optical Black) talk the same, so they probably work too
- Kone EMP (`1e7d:2e24`)
- Suora FX (`1e7d:3246`)
- Kone, the first one from 2007/2008 (`1e7d:2ced`) -> needs you to be in the `input` group.
- Kain 120 AIMO (`1e7d:2d5c`) -> no macros yet, the Kain 100 should work too
- Kone XP Air, on its dongle (`1e7d:2cb6`), on the cable and on bluetooth (both `1e7d:2cb2`), and its dock (`1e7d:2cb8`) -> macros on profile 5 need a newer firmware than 0.030, thats a bug in the mouse
- Sense AIMO (`1e7d:343a`) -> the XXL (`1e7d:343b`) should work too, Swarm runs both with the same code
- Torch, the microphone (`1e7d:3a56`) -> effects from the pc are a bit chuggy like on the Kone XP Air, blame the hardware
- Valo, their first keyboard from 2009 (`1e7d:3201`) -> For Makros Rockcat has to be running. Text on the LCD works too (time, date, CPU, RAM or whatever you type) but you need a [small kernel driver](driver/valo-lcd/README.md)
- Magma (`1e7d:3124`) -> letters and digits can only be changed on the Easy-Shift layer, F1 to Pause and the arrows on all of them. No macros yet

**Soon to be tested/supported** (I made VERY bad financial decissions) **:**
- Mice
    - Leadr
    - Kone AIMO (not the remaster, want to make sure it talks 1:1 the same as the remaster)
- Keyboards
    - Arvo (The cheapo small one)
- Other
    - Khan AIMO (USB Headset with lights)
    - ELO 7.1 Air (Wireless Headset with lights)

Devices on here might disappear and not be tested if they arrive broken beyond what I can fix or if they dont show up at all.

## Building

You need CMake 3.16 or newer, a C++17 compiler, `hidapi` 0.14 or newer, GTK 3, `libwebp` (the device pictures) and `glib-compile-resources`. `libayatana-appindicator3` is optional and gets you the tray icon, `libsystemd` is too and gets you bluetooth (see below what to do if you are a systemd hater).

For runnint it wants the SVG loader of librsvg (`librsvg2-common` on Debian, `librsvg` on Arch), GTK desktops have that one anyway: the logo is an SVG, and so are all device pictures in a build with the free set (`-DROCKCAT_ROCCAT_ASSETS=OFF`).

Debian (like me) :

```bash
sudo apt install build-essential cmake pkg-config libhidapi-dev libsystemd-dev libgtk-3-dev libwebp-dev libayatana-appindicator3-dev
```

For the "I use Arch btw" people:

```bash
sudo pacman -S cmake hidapi gtk3 libwebp libayatana-appindicator
```

Gentoo/LFS or whatever you use: you know what to do.

Theres a Makefile so nobody has to remember the cmake incantations:

```bash
make
```

```bash
sudo make install
```

If you would rather talk to cmake yourself thats fine too, the Makefile doesnt do anything magic. The switches are `-DROCKCAT_BUILD_GUI=OFF`, `-DROCKCAT_BUILD_CLI=OFF`, `-DROCKCAT_BUILD_TESTS=OFF` and `-DROCKCAT_SYSTEMD=OFF`.

No systemd? `-DROCKCAT_SYSTEMD=OFF` builds without `libsystemd` and leaves out the user service.

- `libelogind` or `basu` get used instead if one of them is there, bluetooth works the same with those
- With none of the three everything still works, only the Kone XP Air on bluetooth then needs BlueZ 5.85 or newer

### Packages

Installing through the package manager is nicer than `make install` because it can be removed cleanly again and the udev rule gets reloaded for you. Both of these drop the package into `dist/`.

Based Debian :

```bash
make deb
```

```bash
sudo apt install ./dist/rockcat-swarm_*.deb
```

The same without any of ROCCATs artwork in it, only my own drawings (`assets/free`):

```bash
make deb FREE=1
```

```bash
sudo apt install ./dist/rockcat-swarm_*-free.deb
```

Its the same package to apt either way, installing one replaces the other.

Arch btw:

```bash
make arch
```

```bash
sudo pacman -U dist/rockcat-swarm-*.pkg.tar.zst
```

## Permissions

Before complaining that it cant find your mouse please read!

The devices are talked to through `/dev/hidraw*`, which normal users are not allowed to open. The udev rule fixes that. `cmake --install` puts it into `<prefix>/lib/udev/rules.d`, if you didnt install then copy it yourself:

```bash
sudo cp data/70-rockcat.rules /etc/udev/rules.d/
```

```bash
sudo udevadm control --reload
```

```bash
sudo udevadm trigger
```

If it still says no: UNPLUG THE MOUSE AND PLUG IT BACK IN.

The Kone XP Air on bluetooth shows up but nothing can be read from it? Have a look at `ExportClaimedServices` in `/etc/bluetooth/main.conf`. It has to be `read-only` (thats the default) or `read-write`, with `no` BlueZ hides the mouse from rockcat.

## CLI

```bash
rockcat-cli list                         # whats plugged in, with a number in front
rockcat-cli --device 2 info              # more than one device? pick it by that number (or by product id, 2e2c)
rockcat-cli info                         # firmware + active profile
rockcat-cli profile 2                    # switch to profile 2
rockcat-cli show -p 1                    # dump profile 1 settings
rockcat-cli set dpi1=800 dpi2=1600x1200 dpi-active=2 polling=1000
rockcat-cli set effect=fully-lit brightness=200 led=all:#65c3f7 led=wheel:#ff0000
rockcat-cli buttons                      # button assignment of the active profile
rockcat-cli bind 9 shortcut ctrl+c       # thumb backward -> Ctrl+C
rockcat-cli bind shift+11 volume-up
rockcat-cli bind 8 brightness-up         # thumb forward: brightness step up (engine)
rockcat-cli macro -b 8 --text "gg wp"    # store a text macro on thumb forward
rockcat-cli set effect=aimo theme=3      # AIMO uses theme colours, not per led colours
rockcat-cli set effect=breathing render=engine
rockcat-cli shift-light on '#ff0000' pulse  # Easy-Shift colour (engine rendered profiles)
rockcat-cli engine                       # draw AIMO / Heartbeat / *-2.0 effects (Ctrl+C stops)
rockcat-cli calibrate                    # TDCU calibration for your surface
rockcat-cli backup my.rswb               # all 5 profiles, `restore my.rswb` writes them back
rockcat-cli direct '#00ff00'           # host controlled colour, `direct off` to undo
rockcat-cli dump                         # raw hex of the reports
```

For devices that arent supported yet theres a raw mode that talks reports directly, and everything can be recorded:

```bash
rockcat-cli raw list                             # every ROCCAT hidraw node and the report ids it has
rockcat-cli --device /dev/hidraw4 raw get 0f 8   # read feature report 0f, 8 bytes
rockcat-cli capture mine.cap info                # run a command and write down everything that went over the wire
```

How recordings work and how to make one of YOUR device (please do and send here, thats how devices I cant impulse buy get support through me): [docs/CAPTURES.md](docs/CAPTURES.md).


## Lighting engine

Many of the peripherals built in effects are a bit meh but I mean thats fine by me, if you want more dedicated effects they need to be sent by the PC and require Rockcat Swarm to stay running, close to tray in GUI or if you dont want to start it each time tick "Start on login" in the settings (the menu button in the header, Settings). It then sits in the tray from login on and draws on all your devices.

If you dont want the GUI running theres a user service too, that one only does the Kone AIMOs though :

```bash
systemctl --user enable --now rockcat-engine.service
```

The macro keys of the Valo are played by the PC as well, so the same goes for them. Without the GUI: `rockcat-cli --device 3201 engine`. It types through `/dev/uinput`, the udev rules allow that (install them again if yours are older).

Note : I don't recommend running more than 4 devices with data heavy effects per USB Controller. In my testing I ran out of USB Ports with different controllers trying to run 12 devices at once before the App even showed the slightest signs of crapping out.

## Known meh

- many devices are untested (see [MODULES.md](MODULES.md)).
  - Own an untested one of them? 
    - Back it up (`rockcat-cli --device PID backup my.rswb`).
    - Try making a recording of it (`rockcat-cli capture mine.cap backup x.rswb`
    - Send file as Issue or PR
    - For more details see [docs/CAPTURES.md](docs/CAPTURES.md)
- computer controlled lights for Sova Membrane and Lua are very hacky and finicky.
  - On the lua PWM is used to fake brightness, can cause bandwidth issues at maximum mouse polling rate!
- firmware updates are not implemented.
- Issues with certain AIMO devices
  - Some wont respect the fallback you set when using computer driven effects
  - AIMO Effect selection and visualisation on computer might be wrong/broken.
- Macro implementation is there for most devices but still a bit rough even for the ones that support it.
- No prebuilt releases
  - Well be created once im done drawing em devices well enough
- No Support for any of the audio gear yet (dont have any)
- Legacy Kone Mice's LEDs seem very dim? Not sure if hardware issue or software issue will check again once I have more of them.
- Probably many many typos in docs.


## Transparency


Upstream Codebase (rossat-swarm) which this project is originally based on was made using Claude, this Fork (rockcat-swarm) also uses quiet a bit of assistance by Agentic LLMs since my C++ skills only cover writing/modifying code for embedded network devices and properly learning everything used in this side-project that got out of hand is not in my time budget.

To give you a better perspective heres a rundown of my dedication in regards to this project :
- Purchasing alot of different models of whatever Roccat peripherals I am able to find
  - I don't want to ship garbage, I dont trust my own spaghetti code and trust generated one even less, hence why I put great effort into testing against real hardware. (see list above)
- Sanity checking new code and changes (both mine and generated ones)
  - Reading a language you dont know doesnt bring the ability to understand it, since I do have some prior experience coding in C++ I would consider myself capable of judgine new code and changes fairly well. 
  - I try my best at making sure code doesnt look trash before commiting with the usual occasional exceptions where I might only skimp over code briefly such as : 
    - 3 AM Bug fix Commits that drove me insane
    - Things directly tested against hardware
    - Basic repepetitive work that was automated
- Handdrawing Replacements for the none GPL Roccat device Icon/Image Assets
  - All assets in assets/free (around 135 unique ones in the end) are fully hand drawn by me 
  - Once they cover all devices somewhat decently the Roccat assets folder will be removed from the project and archived on my roccat archive.
  -  [Showcase of my own art](assets/free/SHOWCASE.md)

I hope this gives clarity as to what kind of quality you'll get code wise and whether you are okay with running this code.

Just remember : 
Even though Roccat might have died, its cat still has eight lives left. So dont waste them and take care of your peripherals!

If you need help with repairs feel free to reach out, most of mine needed some care to live again.

## Credits and legal stuff

- [TheElevatedOne](https://github.com/TheElevatedOne/rossat-swarm) wrote the original rossat-swarm, which this is forked from. The whole Kone AIMO Remastered protocol work is his (with exception of some fixes by me in regards to Macros)
- Not affiliated with ROCCAT or Turtle Beach in any way. No ROCCAT code is in here, the Swarm layout is rebuilt in GTK and the app icon is an original drawing.
- The device pictures in `assets/roccat/` ARE ROCCATs, taken from Swarm, and they are not under the GPL like the rest. Where each one came from and how to build without them (`-DROCKCAT_ROCCAT_ASSETS=OFF`) is in [assets/roccat/ATTRIBUTION.md](assets/roccat/ATTRIBUTION.md). Rights holder and unhappy about it? Open an issue, they get removed.
- License: [GPL-3.0-only](LICENSE) for everything except `assets/roccat/`.
