# PhasmoHook-Rewind Vulkan overlay layer.
#
#   make            build build/libphasmovk_overlay.so
#   make clean
#
# The layer is loaded by libvulkan inside the game (see README).

CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -fPIC -Wall -Wextra
CPPFLAGS += -Iinclude -Isrc/game -Isrc/hooks -Isrc/render
LDFLAGS ?=
LDLIBS  += -ldl -lpthread -lm

BUILD   := build
SRC_C   := $(wildcard src/*.c src/*/*.c)
OBJ     := $(patsubst src/%.c,$(BUILD)/%.o,$(SRC_C))
OBJ     += $(BUILD)/winabi.o $(BUILD)/camera_hook.o

TARGET  := $(BUILD)/libphasmovk_overlay.so

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) -shared -o $@ $^ $(LDFLAGS) $(LDLIBS)

$(BUILD)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(BUILD)/winabi.o: arch/winabi.S
	@mkdir -p $(BUILD)
	$(CC) -fPIC -c $< -o $@

$(BUILD)/camera_hook.o: arch/camera_hook.S
	@mkdir -p $(BUILD)
	$(CC) -fPIC -c $< -o $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean
