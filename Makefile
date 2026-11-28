ifeq ($(strip $(DEVKITARM)),)
$(error Set DEVKITARM using devkitPro)
endif
include $(DEVKITARM)/3ds_rules
TARGET := TomoModManager
ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS := -g -Wall -O2 $(ARCH) -I$(DEVKITPRO)/libctru/include -D__3DS__
LDFLAGS := -specs=3dsx.specs $(ARCH) -L$(DEVKITPRO)/libctru/lib
.PHONY: all clean
all: $(TARGET).3dsx $(TARGET).cia
$(TARGET).elf: source/main.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -lctru -lm -o $@
$(TARGET).3dsx: $(TARGET).elf
	3dsxtool $< $@
clean:
	rm -f $(TARGET).smdh $(TARGET).cia cia/icon_*.png
	rm -f $(TARGET).elf $(TARGET).3dsx
TITLE := TomoModManager
DESC := Experimental mod manager (placeholder build)
AUTHOR := TomoMod

$(TARGET).smdh: cia/icon_large.png cia/icon_small.png
	smdhtool --create "$(TITLE)" "$(DESC)" "$(AUTHOR)" cia/icon_large.png $@

cia/icon_large.png cia/icon_small.png: cia/make_banner.py
	python3 cia/make_banner.py cia

$(TARGET).cia: $(TARGET).3dsx $(TARGET).smdh
	makerom -f cia -o $@ -target t -elf $(TARGET).elf -icon $(TARGET).smdh -rsf cia/TomoModManager.rsf -DAPP_TITLE="$(TITLE)" -DAPP_PRODUCT_CODE=CTR-P-TMM -DAPP_UNIQUE_ID=0xF7A10 -DAPP_SYSTEM_MODE=64MB -DAPP_SYSTEM_MODE_EXT=Legacy
