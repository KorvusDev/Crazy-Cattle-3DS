#---------------------------------------------------------------------------------
# Crazy Cattle 3D (3DS) - basado en la plantilla de devkitPro, modificado para que
# FUNCIONE CON ESPACIOS EN LA RUTA del proyecto: dentro de la recursion todo son rutas
# relativas (../source, ../romfs...) y no se usa $(CURDIR) ni $(notdir $(CURDIR)).
# Requisitos: devkitARM, libctru, citro3d, tex3ds, picasso  (dkp-pacman -S 3ds-dev)
# Antes de compilar: python tools/build_assets.py RUTA/CrazyCattle3Decomp-main
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Define DEVKITARM en tu entorno: export DEVKITARM=/opt/devkitpro/devkitARM")
endif

include $(DEVKITARM)/3ds_rules

TARGET      := CrazyCattle3D
BUILD       := build_3ds
SOURCES     := source
INCLUDES    := source
ROMFS       := romfs

APP_TITLE       := Crazy Cattle 3D
APP_DESCRIPTION := Unofficial 3DS port
APP_AUTHOR      := Korvus
CIA_VERSION     := 2
APP_ICON        := ../cia/icon.png

ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   = -g -Wall -O2 -mword-relocations -ffunction-sections -fno-math-errno $(ARCH) $(INCLUDE) -D__3DS__ -std=gnu99
CXXFLAGS = $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11
ASFLAGS := -g $(ARCH)
LDFLAGS  = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS    := -lcitro3d -lctru -lm
LIBDIRS := $(CTRULIB) $(PORTLIBS)

ifneq ($(INNER),1)
#------------------------------ nivel exterior: solo crea build_3ds y relanza make dentro
export TOPDIR := ..
.PHONY: all clean cia $(BUILD)

all: $(BUILD)

$(BUILD):
	@mkdir -p $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f ../Makefile INNER=1

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh $(TARGET).cia

# ---- CIA: necesita bannertool y makerom en el PATH y cia/icon.png, cia/banner.png, cia/banner.wav
#      (python tools/make_cia_assets.py los genera). Uso:  make cia
cia: all
	@echo generando $(TARGET).cia ...
	@bannertool makebanner -i cia/banner.png -a cia/banner.wav -o $(BUILD)/banner.bnr
	@makerom -f cia -o $(TARGET).cia -target t -ver $(CIA_VERSION) -exefslogo -elf $(TARGET).elf -rsf cia/app.rsf -icon $(TARGET).smdh -banner $(BUILD)/banner.bnr -DAPP_TITLE="$(APP_TITLE)" -DAPP_ROMFS=$(ROMFS)
	@echo hecho: $(TARGET).cia

else
#------------------------------ nivel interior (cwd = build_3ds, todo relativo)
export OUTPUT  := ../$(TARGET)
export VPATH   := $(foreach dir,$(SOURCES),../$(dir))
export DEPSDIR := .

CFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard ../$(dir)/*.c)))
PICAFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard ../$(dir)/*.v.pica)))
export LD := $(CC)
OFILES_SOURCES := $(CFILES:.c=.o)
OFILES_BIN := $(addsuffix .o,$(PICAFILES:.v.pica=.shbin))
OFILES := $(OFILES_BIN) $(OFILES_SOURCES)
HFILES := $(PICAFILES:.v.pica=_shbin.h)

export INCLUDE := $(foreach dir,$(INCLUDES),-I../$(dir)) $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I.
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export _3DSXFLAGS += --smdh=$(OUTPUT).smdh --romfs=../$(ROMFS)

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).3dsx: $(OUTPUT).elf $(OUTPUT).smdh
$(OUTPUT).smdh: $(APP_ICON)
$(OUTPUT).elf: $(OFILES)
$(OFILES_SOURCES): $(HFILES)

# shader -> vshader_shbin.h / vshader.shbin.o
%.shbin.o %_shbin.h: %.shbin
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)
endif
