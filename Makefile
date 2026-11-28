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
# Placeholder CIA with makerom default settings (no RSF). Requires makerom on PATH.
$(TARGET).cia: $(TARGET).elf
	makerom -f cia -o $@ -target t -elf $(TARGET).elf
clean:
	rm -f $(TARGET).elf $(TARGET).3dsx $(TARGET).cia
