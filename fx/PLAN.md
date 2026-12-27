# rockcat-swarm-fx, the rough plan

Status: 2026-12-27, nothing built yet. Rough on purpose, it gets changed once reality disagrees with it.

What we all wished ROCCATs Talk FX was: every rgb thing you own on one canvas, laid out like its on your desk, with zones you throw effects on. As an optional plugin for rockcat-swarm, so people who only want to set the dpi and some basic ligth effects on their Kone dont have to carry it around.

## Decided

- lives in this repo in `fx/`, but its own package (`rockcat-swarm-fx`). While i figure stuff out both sides change all the time, two repos would be a pain
- GTK3 like the rest, a plugin cant bring its own GTK anyway
- roccat devices go through librockcat, it knows those better than anything else does
- everything else goes through a running OpenRGB over its network protocol (`127.0.0.1:6742`). I bundle zero drivers and fx never touches the SMBus itself
- no OpenRGB running = only the roccat stuff shows up, thats fine and not an error -> Option to autostart openrgb headless should however exist.
- my silly hacked kolink controller needs [openrgb-fx](https://github.com/crt0512/openrgb-fx), for everything else the normal OpenRGB does it

```
rockcat-swarm  --loads-->  fx plugin  --librockcat-->  roccat devices
                               |
                               '-----socket 6742---->  OpenRGB  -->  everything else
```

## Rules

- only stream to OpenRGB devices that have a `Direct` mode. The others can get a static colour once, some of them save to flash on every change and 60 fps would eat that alive
- one slow device doesnt get to slow down the rest. Everyone gets their own thread and skips frames if it cant keep up
- a device has ONE boss: swarms own engine, fx or OpenRGB. Never two, otherwise its a strobe disco
- roccat devices that show up in OpenRGB too get hidden in fx with a warning to disable them in openrgb if we support them. The README has to tell people to turn them off in OpenRGBs detection list as well, would be cool if that can be done automatically if we are the ones starting it.
- what gets detected (RAM, mainboard, all the scary SMBus stuff) stays OpenRGBs business
- if fx (aka our advanced effect engine) dies or gets closed, the roccat devices go back to what their profile says, if the entire swarm effect engine dies too fallback to device effect set.

## What swarm needs first

- a way to load plugins: look into a folder, dlopen whats there, check the version of the interface, no plugin = nothing changes at all
- a small C interface for them. NOT `app_state`, that one is the whole gui in one struct and every change to it would break the plugin. Roughly: add an FX button to the header, open a window, use swarms widgets and colours, know when devices come and go, tell swarm to let go of one
- the button in the header is there because the tabs get rebuilt for whatever device is connected, and fx is about all of them at once
- a "controlled by fx" switch per device, so the engine in `src/lib/engine.cpp` keeps its fingers off. Theres a lock per engine already, but fx has to work with that and not around it. The user service (`rockcat-engine.service`) has to know about it too
- the effects out of the internals: `kb_effects` already draws on x/y positions from 0 to 1, it just isnt public and thinks in keyboards and profiles

## Steps

Each one ends with something you can look at.

### 1. empty window

Plugin loading, the interface, a header button and a window that says hi. Second package in `make deb`.

- done when: with the package theres a button, without it swarm is the same as before

### 2. who is there

OpenRGB client and a list with all devices from both sides.

- ask for the protocol version and take the lower one, OpenRGB 1.1 speaks 6
- needs: device list, device data, set mode, set leds, resize a zone, and the "list changed" message
- reconnects by itself if OpenRGB comes later or gets restarted
- the parser gets tests with recorded answers, so nobody needs the hardware for them
- done when: the kolink and a roccat keyboard are in the same list, and unplugging one doesnt kill anything

### 3. one rainbow for everyone

No canvas yet, just devices in a row and one rainbow running through all of them, with an fps number per device.

- done when: fans and keyboard look like one thing, and it runs for an hour without anything freezing

THIS IS THE POINT WHERE I DECIDE. Looks good -> go on. Looks bad -> i lost a weekend or so and no drivers.

### 4. the canvas

- drag, turn and scale devices, snap to stuff, zoom
- shapes for things where OpenRGB only knows "strip with 16 leds": line, ring, grid. Fans with two rings that are wired in parallel are a thing too
- keyboards come with their real key positions, the roccat ones from swarm and the others from the matrix OpenRGB has
- led count per zone, so nobody has to open OpenRGB for that
- gets saved and survives a reboot, a device that isnt plugged in keeps its place

### 5. zones and effects

- draw a zone on the canvas, put effects on it, stack them with a blend mode
- the effects swarm has, plus lua scripts
- per device tweaks: brightness, colour correction, max fps
- profiles for all of that

## Later, maybe

- my own OpenRGB service without Qt. Tried it on 2026-12-27: all of its linux drivers build without Qt and it found the kolink, so it works in theory. Speaks the same protocol, fx wouldnt notice
- running without the window, like the engine service does
- reacting to key presses across devices (press a key, the fans do a ripple)

## Dont know yet

- how a device gets recognised again after a reboot. Two of the same thing without a serial are going to be annoying
- if swarms engine should end up as just another effect source in fx, so theres only one engine and not two
- does the light on a wireless mouse keep up, and what does that do to its battery
- how many devices one usb controller takes, swarm already ran out of juice there with 12 of them
- 15 files in OpenRGB are GPL-2.0-only and swarm is GPL-3.0-only, so never copy or link their drivers in here. Talking over a socket should be fine, not a lawyer though
