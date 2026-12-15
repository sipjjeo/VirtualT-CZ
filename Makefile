# VirtualT for CardputerZero
#
#   make host        headless / terminal frontend for a development machine
#   make cardputer   fbdev + evdev frontend (build this ON the device)
#   make stage       lay the cardputer build out in APPLaunch layout under build/applaunch
#   make install     copy it into /usr/share/APPLaunch and restart APPLaunch
#   make deb         wrap the staged tree in a .deb
#   make dist        build the .deb and drop it in dist/ (what gets attached to a release)
#   make clean
#
# Cross building a package for the device (from an x86_64 host):
#   make dist CROSS=aarch64-linux-gnu- ARCH=arm64
#
# Excluding the built-in ROM images (needed for a public release, see NOTICE.md):
#   make dist INCLUDE_ROMS=0
#
# The emulation core is unmodified upstream VirtualT except where marked
# "port:" in the source.  Only m100emu.c keeps its own main(), renamed here
# so the frontend can provide one.

CROSS   ?=
ARCH    ?= $(shell dpkg --print-architecture 2>/dev/null || echo amd64)
CC      ?= $(CROSS)gcc
CFLAGS  ?= -O2 -fsigned-char
CFLAGS  += -Wall -Icore -Iport
LDLIBS  ?= -lpthread

APP_ROOT     ?= /usr/share/APPLaunch
APP_SLUG     ?= virtualt
APP_TITLE    ?= VirtualT
APP_VER      ?= 1.0.6
APP_REV      ?= m5stack1
INCLUDE_ROMS ?= 1

CORE = core/memory.c core/io.c core/doins.c core/romstrings.c core/strcase.c \
       core/intelhex.c core/genwrap.c \
       core/m100rom.c core/m10rom.c core/m200rom.c core/kc85rom.c \
       core/n8201rom.c core/n8300rom.c

PORT = port/vt_display.c port/vt_clock.c port/vt_stubs.c port/vt_keys.c port/vt_core.c \
       port/vt_scriptkeys.c port/vt_menusig.c port/vt_text.c

OBJDIR = build/obj
STAGE  = build/applaunch
DEB    = build/$(APP_SLUG)_$(APP_VER)-$(APP_REV)_$(ARCH).deb

CORE_OBJS = $(patsubst %.c,$(OBJDIR)/%.o,$(CORE)) $(OBJDIR)/core/m100emu.o
PORT_OBJS = $(patsubst %.c,$(OBJDIR)/%.o,$(PORT))

all: host

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# the emulation loop lives in m100emu.c and brings its own main()
$(OBJDIR)/core/m100emu.o: core/m100emu.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Dmain=vt_orig_main -c $< -o $@

host: $(CORE_OBJS) $(PORT_OBJS) $(OBJDIR)/frontends/host/main_host.o
	$(CC) $(CFLAGS) -o build/vtz-host $^ $(LDLIBS)

cardputer: $(CORE_OBJS) $(PORT_OBJS) $(OBJDIR)/frontends/fbdev/main_fbdev.o
	$(CC) $(CFLAGS) -o build/vtz-fbdev $^ $(LDLIBS)

stage: cardputer
	rm -rf $(STAGE)
	mkdir -p $(STAGE)/bin $(STAGE)/applications \
	         $(STAGE)/share/images $(STAGE)/share/$(APP_SLUG)/roms
	cp build/vtz-fbdev $(STAGE)/bin/
	cp asset/run-$(APP_SLUG) $(STAGE)/bin/
	cp asset/$(APP_SLUG).desktop $(STAGE)/applications/
	cp asset/$(APP_SLUG).png $(STAGE)/share/images/
	cp asset/$(APP_SLUG).conf $(STAGE)/share/$(APP_SLUG)/
	@if [ "$(INCLUDE_ROMS)" != "1" ]; then \
		echo "stage: INCLUDE_ROMS=0 - ROM images left out"; \
	elif [ -d roms ] && [ -n "$$(ls -A roms 2>/dev/null)" ]; then \
		cp -a roms/. $(STAGE)/share/$(APP_SLUG)/roms/ ; \
		rm -f $(STAGE)/share/$(APP_SLUG)/roms/README.md ; \
	else \
		echo "stage: no roms/ directory - the emulator will start without a ROM"; \
	fi
	chmod 755 $(STAGE)/bin/*

install: stage
	sudo mkdir -p $(APP_ROOT)/bin $(APP_ROOT)/applications $(APP_ROOT)/share/images
	sudo cp -a $(STAGE)/bin/. $(APP_ROOT)/bin/
	sudo cp -a $(STAGE)/applications/. $(APP_ROOT)/applications/
	sudo cp -a $(STAGE)/share/. $(APP_ROOT)/share/
	sudo sh asset/postinst

deb: stage
	rm -rf build/deb
	mkdir -p build/deb/DEBIAN build/deb$(APP_ROOT)
	printf '%s\n' \
		"Package: $(APP_SLUG)" \
		"Version: $(APP_VER)" \
		"Architecture: $(ARCH)" \
		"Maintainer: Michael He <sipjjeo@users.noreply.github.com>" \
		"Section: APPLaunch" \
		"Priority: optional" \
		"Depends: libc6 (>= 2.34)" \
		"Installed-Size: $(shell du -sk $(STAGE) | cut -f1)" \
		"Homepage: https://cardputerzero.github.io" \
		"Description: $(APP_TITLE) - TRS-80 Model 100 family emulator" \
		" Framebuffer frontend for the VirtualT emulation core, packaged for" \
		" the CardputerZero APPLaunch launcher." \
		> build/deb/DEBIAN/control
	cp asset/postinst build/deb/DEBIAN/postinst
	chmod 755 build/deb/DEBIAN/postinst
	printf '%s\n' \
		'#!/bin/sh' \
		'# Stop a running instance before its binary disappears.' \
		'pkill -f vtz-fbdev 2>/dev/null || true' \
		'exit 0' \
		> build/deb/DEBIAN/prerm
	chmod 755 build/deb/DEBIAN/prerm
	cp -a $(STAGE)/. build/deb$(APP_ROOT)/
	dpkg-deb --build --root-owner-group build/deb $(DEB)

dist: deb
	mkdir -p dist
	cp $(DEB) dist/
	@echo "dist: $$(ls -l dist/*.deb | awk '{print $$9, $$5" bytes"}')"

clean:
	rm -rf $(OBJDIR) build/vtz-host build/vtz-fbdev build/applaunch build/deb build/*.deb

.PHONY: all host cardputer stage install deb dist clean