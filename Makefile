# Version from file
VERSION := $(shell cat version.txt)

## Tag this version
.PHONY: tag
tag:
	git tag $(VERSION) && git push origin $(VERSION) && \
	echo "Tagged: $(VERSION)"

# Release: the debug build adds only the serial console and the SWD tools,
# and its larger code leaves less flash for cartridges.
BUILD_TYPE ?= release
PICO_TOOLCHAIN_PATH ?= $(HOME)/opt/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi/bin
# Optional system clock / core voltage override, e.g.
#   make build RP_CLOCK_KHZ=250000 RP_VOLTAGE=VREG_VOLTAGE_1_15
# CPC_ROMS_IN_RAM=1 serves the lower ROM (OS) from RAM instead of flash.
# Phase 0 starts at the other emulators' 250 MHz / 1.15 V; what the CPC
# needs is still to be measured.
RP_CLOCK_KHZ ?= 250000
RP_VOLTAGE ?= VREG_VOLTAGE_1_15
export RP_CLOCK_KHZ RP_VOLTAGE CPC_ROMS_IN_RAM

## Release build of the app itself: its UUID, the clock and voltage the
## emulator needs. release-build leaves dist/$(APP_UUID)-$(VERSION).uf2 and
## dist/$(APP_UUID).json, as the release workflow publishes them (the
## JSON's download link carries the version). release then names the UF2
## as it goes into the SD card's /apps folder: dist/$(APP_UUID).uf2.
APP_UUID = 6a6d47a8-bff2-4cce-bf4c-8a155e1d6c6d
.PHONY: release release-build
release: release-build
	mv dist/$(APP_UUID)-$(VERSION).uf2 dist/$(APP_UUID).uf2

release-build:
	RP_CLOCK_KHZ=250000 RP_VOLTAGE=VREG_VOLTAGE_1_15 \
	PICO_TOOLCHAIN_PATH=$(PICO_TOOLCHAIN_PATH) ./build.sh pico2_w release $(APP_UUID)

## Build dist/$(APP_UUID)-$(VERSION).uf2. There is no Booster on the Pico 2 W:
## copy it to the RP2350 drive (hold BOOTSEL while plugging in USB).
.PHONY: build
build:
	PICO_TOOLCHAIN_PATH=$(PICO_TOOLCHAIN_PATH) ./build.sh pico2_w $(BUILD_TYPE) $(APP_UUID)

## Send the firmware to the Pico 2 W over Wi-Fi: make upload IP=192.168.1.50
## builds it first, make send IP=... sends what dist/ holds. The ST must show
## the setup menu, which shows the address.
.PHONY: upload send
upload: build send
send:
	@test -n "$(IP)" || { echo "Usage: make upload IP=<address>"; exit 1; }
	python3 tools/upload.py $(IP) dist/$(APP_UUID)-$(VERSION).uf2
