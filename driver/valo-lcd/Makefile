obj-m := rockcat_valo.o

KDIR ?= /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

install:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules_install
	depmod -a

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

# a package that brings the source and lets dkms build it, so it survives kernel updates. needs no root and no kernel headers
VERSION = $(shell sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' dkms.conf)
DIST ?= ../../dist
TREE = $(DIST)/rockcat-valo-dkms_$(VERSION)

deb:
	install -d -m 755 $(TREE) $(TREE)/DEBIAN
	install -D -m 644 -t $(TREE)/usr/src/rockcat-valo-$(VERSION) rockcat_valo.c Makefile dkms.conf
	install -D -m 644 -t $(TREE)/usr/lib/udev/rules.d deb/71-rockcat-valo-lcd.rules
	install -D -m 644 -t $(TREE)/usr/share/doc/rockcat-valo-dkms README.md deb/copyright
	for f in control postinst prerm; do sed 's/@VERSION@/$(VERSION)/g' deb/$$f > $(TREE)/DEBIAN/$$f || exit 1; done
	chmod 644 $(TREE)/DEBIAN/control
	chmod 755 $(TREE)/DEBIAN/postinst $(TREE)/DEBIAN/prerm
	dpkg-deb --root-owner-group --build $(TREE) $(DIST)/rockcat-valo-dkms_$(VERSION)_all.deb

.PHONY: all install clean deb
