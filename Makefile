# Stack analysis build for the Linux binary of the ESP32 Minecraft server.
#
# Usage:
#   make            build binary + .su/.ci files into build/
#   make top        print the 20 biggest stack frames in the terminal
#   make dynamic    list functions with dynamic stack usage (VLA/alloca)
#   make analyze    start the puncover web UI (http://localhost:5000)
#   make clean
#
#   TODO test binary sizes (because maybe globals arent garbage collected):
#   -ffunction-sections -fdata-sections in CFLAGS and -Wl,--gc-sections in LDFLAGS
#   test with: (and similar)
#   nm -S --size-sort -t d build/bareiron | grep -iE ' [bBdD] .*chest'

# ---- adjust these to your project -------------------------------------
SRC_DIR   := main
BUILD_DIR := mbuild
TARGET    := $(BUILD_DIR)/bareiron
INCLUDES  := -Iinclude -I$(SRC_DIR)
EXTRA_CFLAGS  :=
EXTRA_LDFLAGS :=

# Toolchain prefix for nm/objdump/addr2line. Empty = native tools.
TOOLS_BASE :=
PORT       := 5000
# -----------------------------------------------------------------------

CC     := gcc
# Use the same optimization level as your ESP32 build (-Os is typical).
CFLAGS := -O2 -g -fno-pie -fstack-usage -fcallgraph-info=su \
          -MMD -MP $(INCLUDES) $(EXTRA_CFLAGS)
LDFLAGS := -no-pie $(EXTRA_LDFLAGS)

SRCS := $(wildcard $(SRC_DIR)/*.c)
OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)
FORMATFLAGS = --style="file:.clang-format" -i

.PHONY: all top dynamic analyze clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) $(OBJS) -o $@

# -fstack-usage writes build/<name>.su, -fcallgraph-info writes build/<name>.ci
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $@

# Top 20 stack frames: size, function, qualifier
top: all
	@echo "bytes	function	qualifier"
	@cat $(BUILD_DIR)/*.su | awk -F'\t' '{ split($$1, a, ":"); print $$2 "\t" a[4] " (" a[1] ":" a[2] ")\t" $$3 }' \
		| sort -rn | head -20

# Functions whose stack size is not known at compile time
dynamic: all
	@cat $(BUILD_DIR)/*.su | awk -F'\t' '$$3 ~ /dynamic/ { print $$1 "\t" $$2 "\t" $$3 }' \
		| sort -t'	' -k2 -rn

analyze: all
	puncover --elf_file $(TARGET) --build_dir $(BUILD_DIR) \
		--src_root . --port $(PORT) \
		$(if $(TOOLS_BASE),--gcc_tools_base=$(TOOLS_BASE),)

clean:
	rm -rf $(BUILD_DIR)

format:
	clang-format $(FORMATFLAGS) $$(find . -name '*.c' -o -name '*.h')

-include $(DEPS)
