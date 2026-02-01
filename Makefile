# VitaFlix (C++) - VitaSDK Makefile
# - Compila fontes .cpp com g++
# - Compila cJSON (C) com gcc
# - Link final SEMPRE com g++ (evita __gxx_personality_v0 / runtime C++)

TITLE_ID   := FLIX00001
TITLE      := VitaFlix

TARGET     := vitaflix
BUILD_DIR  := build
SFO_DIR    := $(BUILD_DIR)/sce_sys
SFO        := $(SFO_DIR)/param.sfo
VPK        := $(TARGET).vpk

VITASDK ?= $(shell echo $$VITASDK)

# ---- Toolchain ----
PREFIX := arm-vita-eabi
CC  := $(PREFIX)-gcc
CXX := $(PREFIX)-g++
AR  := $(PREFIX)-ar

# ---- Sources ----
SRCDIR := src

CPP_SRCS := \
	$(SRCDIR)/vita_memory.cpp \
	$(SRCDIR)/main.cpp \
	$(SRCDIR)/ui.cpp \
	$(SRCDIR)/net.cpp \
	$(SRCDIR)/tmdb.cpp \
	$(SRCDIR)/provider.cpp \
	$(SRCDIR)/player.cpp \
	$(SRCDIR)/util.cpp \
	$(SRCDIR)/osk.cpp \
	$(SRCDIR)/bgdl.cpp \
	$(SRCDIR)/app_config.cpp

# cJSON fica em C
C_SRCS := \
	$(SRCDIR)/cjson/cJSON.c

# ---- Objects (em build/) ----
CPP_OBJS := $(patsubst $(SRCDIR)/%.cpp,$(BUILD_DIR)/%.o,$(CPP_SRCS))
C_OBJS   := $(patsubst $(SRCDIR)/%.c,$(BUILD_DIR)/%.o,$(C_SRCS))
OBJS     := $(CPP_OBJS) $(C_OBJS)

DEPS := $(OBJS:.o=.d)

# ---- Includes ----
INCLUDES := \
	-I$(SRCDIR) \
	-I$(SRCDIR)/cjson \
	-I. \
	-I$(VITASDK)/arm-vita-eabi/include

# ---- Flags ----
COMMON_FLAGS := -Wall -Wextra -O3 -g -D__VITA__ -D__PSP2__ -Wl,-q
CFLAGS   := $(COMMON_FLAGS) -std=gnu11 -MMD -MP $(INCLUDES)
CXXFLAGS := $(COMMON_FLAGS) -std=gnu++17 -fno-exceptions -fno-rtti -MMD -MP $(INCLUDES)

# ---- Libs ----
# Dica: se seu libcurl exigir libs extras (mbedtls/z/etc), adicione em CURL_LIBS.
CURL_LIBS ?= -lcurl

LIBS      := -lvita2d -lcurl -lssl -lcrypto -lScePgf_stub -lScePvf_stub \
             -lSceCtrl_stub -lSceTouch_stub -lSceDisplay_stub -lSceGxm_stub -lSceSysmodule_stub \
             -lSceNet_stub -lSceNetCtl_stub -lSceHttp_stub -lSceSsl_stub \
             -lSceIofilemgr_stub -lSceCommonDialog_stub -lSceIme_stub -lSceAppMgr_stub -lSceAppUtil_stub \
             -lpng -ljpeg -lm -lz -lSceAvPlayer_stub -lSceAudio_stub -lSceKernelThreadMgr_stub \
			 -lScePower_stub -ltaihen_stub -lSceAvPlayerWebMAF_stub

# ---- Targets ----
.PHONY: all clean vpk

all: $(VPK)

vpk: $(VPK)

$(TARGET).velf: $(TARGET).elf
	vita-elf-create $< $@

eboot.bin: $(TARGET).velf
	vita-make-fself -s $< $@

CXXFLAGS += -std=gnu++17 -fno-exceptions -fno-rtti
LDFLAGS  += -Wl,-q,-z,nocopyreloc

$(TARGET).elf: $(OBJS)
	arm-vita-eabi-g++ $(OBJS) $(LDFLAGS) $(LIBS) -o $@

# param.sfo
$(SFO): | $(SFO_DIR)
	vita-mksfoex -s TITLE_ID=$(TITLE_ID) "$(TITLE)" $@

$(SFO_DIR):
	mkdir -p $(SFO_DIR)

# VPK (adicione mais assets se quiser)
$(VPK): eboot.bin $(SFO)
	vita-pack-vpk -s $(SFO) -b eboot.bin \
		-a resources/cacert.pem=cacert.pem \
		$@

# Compile rules (cria a pasta do objeto automaticamente)
$(BUILD_DIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(SRCDIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR) $(TARGET).elf eboot.bin vitaflix.velf $(VPK)

-include $(DEPS)
