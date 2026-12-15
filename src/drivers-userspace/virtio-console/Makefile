# virtio-console PCI probe -- Microkit PD build (x86_64 / pc99).
#
# Adapted from the upstream Microkit example example/x86_64_ioport
# (SDK 2.4.0): same variable contract (BUILD_DIR, MICROKIT_SDK,
# MICROKIT_BOARD, MICROKIT_CONFIG), same toolchain and tool invocation,
# plus a host `syntax` target and a `qemu` target that attaches the
# virtio-serial-pci device the probe is looking for.
#
# Nothing here patches, configures or rebuilds the seL4 kernel source:
# MICROKIT_SDK is a prebuilt SDK (kernel image + libmicrokit + tool).

ifeq ($(strip $(BUILD_DIR)),)
$(error BUILD_DIR must be specified)
endif

ifeq ($(strip $(MICROKIT_SDK)),)
$(error MICROKIT_SDK must be specified)
endif

# SDK 2.4.0 board name for the pc99-class x86_64 platform.
MICROKIT_BOARD ?= x86_64_generic
MICROKIT_CONFIG ?= debug

BOARD_DIR := $(MICROKIT_SDK)/board/$(MICROKIT_BOARD)/$(MICROKIT_CONFIG)

ARCH := ${shell grep 'CONFIG_SEL4_ARCH  ' $(BOARD_DIR)/include/kernel/gen_config.h 2>/dev/null | cut -d' ' -f4}

ifeq ($(ARCH),x86_64)
	TOOLCHAIN := x86_64-linux-gnu
	CFLAGS_ARCH := -march=x86-64 -mtune=generic
else
$(error Unsupported ARCH '$(ARCH)' -- check MICROKIT_SDK/$(MICROKIT_BOARD)/$(MICROKIT_CONFIG) board dir)
endif

CC := $(TOOLCHAIN)-gcc
LD := $(TOOLCHAIN)-ld
MICROKIT_TOOL ?= $(MICROKIT_SDK)/bin/microkit

IMAGES := virtio_console_probe.elf
CFLAGS := -nostdlib -ffreestanding -g3 -O3 -I$(BOARD_DIR)/include $(CFLAGS_ARCH)
LDFLAGS := -L$(BOARD_DIR)/lib -z noexecstack
LIBS := -lmicrokit -Tmicrokit.ld

INITIAL_TASK = $(BUILD_DIR)/initialiser.elf
KERNEL = $(BUILD_DIR)/sel4.elf
KERNEL_32B = $(BUILD_DIR)/sel4_32.elf
REPORT = $(BUILD_DIR)/report.txt
SPEC = $(BUILD_DIR)/capdl_spec.json

PD_SOURCES := virtio_console_probe.c virtio_console_probe_core.c

all: $(KERNEL) $(INITIAL_TASK)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/virtio_console_probe.o: virtio_console_probe.c virtio_console_probe_core.h Makefile | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -Wall -Wextra -Werror $< -o $@

$(BUILD_DIR)/virtio_console_probe_core.o: virtio_console_probe_core.c virtio_console_probe_core.h Makefile | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -Wall -Wextra -Werror $< -o $@

$(BUILD_DIR)/virtio_console_probe.elf: $(BUILD_DIR)/virtio_console_probe.o $(BUILD_DIR)/virtio_console_probe_core.o
	$(LD) $(LDFLAGS) $^ $(LIBS) -o $@

$(KERNEL) $(KERNEL_32B) $(INITIAL_TASK): $(addprefix $(BUILD_DIR)/, $(IMAGES)) virtio_console_probe.system
	$(MICROKIT_TOOL) virtio_console_probe.system --search-path $(BUILD_DIR) --board $(MICROKIT_BOARD) --config $(MICROKIT_CONFIG) -o $(INITIAL_TASK) -r $(REPORT) --capdl-json $(SPEC)

# Host syntax check: the portable core must compile with a plain host
# gcc, and the PD frontend with the SDK's own include dir. No SDK
# board/kernel build is needed for the first of these two commands.
# NOTE: the frontend check uses -std=gnu11 (not c11): seL4's headers
# use the asm keyword, which strict -std=c11 rejects.
syntax:
	gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror virtio_console_probe_core.c virtio_console_probe_core.h
	$(CC) -fsyntax-only -std=gnu11 -Wall -Wextra -I$(BOARD_DIR)/include $(CFLAGS_ARCH) virtio_console_probe.c virtio_console_probe_core.c

# Short-boot QEMU run (same loader/harness shape as upstream
# x86_64_ioport). -device virtio-serial-pci is the device under probe
# (legacy device_id 0x1003 on the i440FX pc99 machine). The probe
# lines appear on the serial console (-serial mon:stdio); Ctrl-A x
# quits QEMU.
qemu: $(KERNEL_32B) $(INITIAL_TASK)
	qemu-system-x86_64                      \
			-cpu qemu64,+fsgsbase,+pdpe1gb,+xsaveopt,+xsave \
			-machine pc                     \
			-m "1G"                         \
			-display none                   \
			-serial mon:stdio               \
			-device virtio-serial-pci,id=virtio0 \
		-kernel $(KERNEL_32B) \
		-initrd $(INITIAL_TASK)

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all syntax qemu clean
