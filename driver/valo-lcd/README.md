# LCD driver for the ROCCAT Valo

The Valo wants the text for its LCD in a way Linux doesnt let any normal program send, so it takes a kernel driver. This one only does the LCD. The rest of the Valo (settings, profiles, macro keys) works without it.

It makes a file `/dev/valo_lcd0` that takes the text and nothing else. Whats on it is up to Rockcat: the LCD tab, or `rockcat-cli lcd`.

## Install

### Debian, Ubuntu and the like

```bash
cd driver/valo-lcd
make deb
sudo apt install ../../dist/rockcat-valo-dkms_*_all.deb
```

DKMS builds it for your kernel and again for every new one, as long as the kernel headers are installed. The udev rule for the LCD is in there too. Off with it: `sudo apt remove rockcat-valo-dkms`.

### Anything else

You need the headers of your kernel, `gcc` and `make`.

```bash
cd driver/valo-lcd
make
sudo make install
sudo cp ../../data/70-rockcat.rules /usr/lib/udev/rules.d/
sudo udevadm control --reload
sudo modprobe rockcat_valo
```

A new kernel needs it built again. With DKMS that happens on its own, instead of the two `make`:

```bash
sudo cp -r . /usr/src/rockcat-valo-1.0
sudo dkms install rockcat-valo/1.0
```

### Either way

It loads by itself when the keyboard is plugged in. The keyboard drops out for a moment while it loads, thats normal.

With Secure Boot on the module has to be signed, DKMS tells you how on most distros.

## Just try it

`sudo insmod rockcat_valo.ko` instead of installing, and its gone after a restart or `sudo rmmod rockcat_valo`.

## Good to know

- The keyboard forgets the text without power, so Rockcat has to run (tray is enough) to put it back and to keep things like the time going
- Nothing gets saved on the keyboard, so updating it every second wears nothing out
