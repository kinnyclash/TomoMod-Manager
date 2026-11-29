#---------------------------------------------------------------------------------
# TomoMod Manager - builds .3dsx and .cia
#   make        -> TomoModManager.3dsx
#   make cia    -> TomoModManager.cia   (needs makerom on PATH)
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      :=  TomoModManager
BUILD       :=  build
SOURCES     :=  source lib/quirc
DATA        :=
INCLUDES    :=  include lib/quirc

APP_TITLE       := TomoMod Manager
APP_DESCRIPTION := Install & manage Tomodachi Life mods
APP_AUTHOR      := TomoMod
ICON            := icon.png

ARCH    :=  -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS  :=  -g -Wall -Wno-format-truncation -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS  +=  $(INCLUDE) -D__3DS__
CXXFLAGS:=  $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11
ASFLAGS :=  -g $(ARCH)
LDFLAGS  =  -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS    := -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lctru -lm
LIBDIRS := $(PORTLIBS) $(CTRULIB)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   :=  $(CURDIR)/$(TARGET)
export TOPDIR   :=  $(CURDIR)
export VPATH    :=  $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  :=  $(CURDIR)/$(BUILD)

CFILES      :=  $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
export LD   :=  $(CC)

export OFILES_SOURCES := $(CFILES:.c=.o)
export OFILES   := $(OFILES_SOURCES)
export HFILES   :=
export INCLUDE  :=  $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                    $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                    -I$(CURDIR)/$(BUILD)
export LIBPATHS :=  $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export APP_ICON := $(TOPDIR)/$(ICON)
export _3DSXDEPS := $(OUTPUT).smdh
export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh

.PHONY: all clean cia

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

cia: all
	makerom -f cia -o $(TARGET).cia -target t -elf $(OUTPUT).elf \
		-rsf $(CURDIR)/app.rsf -icon $(OUTPUT).smdh \
		$(if $(wildcard $(BUILD)/banner.bnr),-banner $(BUILD)/banner.bnr,)
	@echo built ... $(TARGET).cia

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).elf $(TARGET).cia

else

DEPENDS :=  $(OFILES:.o=.d)

$(OUTPUT).3dsx  :   $(OUTPUT).elf $(_3DSXDEPS)
$(OFILES_SOURCES) : $(HFILES)
$(OUTPUT).elf   :   $(OFILES)

-include $(DEPENDS)

endif
