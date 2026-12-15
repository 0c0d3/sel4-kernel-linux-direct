# F5 network-tls build.
#
# Targets:
#   host        host end-to-end (real http.server, peer.py)   -> run_host_test.sh
#   host-tls    host TLS end-to-end (real https.server, CA verify)
#   syntax      freestanding syntax check of the PD sources (host gcc)
#   pd          Microkit PD build (needs MICROKIT_SDK, see below)
#   qemu        boot PD in QEMU vs usernet (needs host http.server running:
#               use host/run_qemu_http.sh which does the whole dance)
#
# PD build (pattern copied from the sibling virtio-console probe):
#   make pd BUILD_DIR=/path/no-spaces/build MICROKIT_SDK=/path/to/microkit-sdk-2.4.0
# NOTE: paths with spaces break make/make-tool target names; build from a
# copy of the sources in a path without spaces (run_qemu_http.sh does this).

# HERE is relative on purpose: the checkout path contains spaces, and absolute
# paths in recipes/targets break make (see sibling virtio-console README).
HERE := .

ifeq ($(BUILD_DIR),)
BUILD_DIR := build-pd
endif
MICROKIT_SDK ?= /tmp/opencode/sel4-direct2/driver-userspace/microkit-sdk-2.4.0
MICROKIT_BOARD ?= x86_64_generic
MICROKIT_CONFIG ?= debug
BOARD_DIR := $(MICROKIT_SDK)/board/$(MICROKIT_BOARD)/$(MICROKIT_CONFIG)
TOOLCHAIN := x86_64-linux-gnu
CC := $(TOOLCHAIN)-gcc
LD := $(TOOLCHAIN)-ld

# F5_HTTP_PORT / F5_WITH_TLS may be overridden on the command line.
F5_HTTP_PORT ?= 18080
F5_TLS_PORT ?= 18443
# Unix time baked into the PD for X.509 date checks (no RTC in PD).
F5_FIXED_TIME ?= $(shell date +%s)
F5_CA_PEM ?= $(HERE)/host/tls_cert.pem
PD_CFLAGS_EXTRA ?= -DF5_HTTP_PORT=$(F5_HTTP_PORT) -DF5_TLS_PORT=$(F5_TLS_PORT) -DF5_FIXED_TIME=$(F5_FIXED_TIME)
ifeq ($(F5_WITH_TLS),1)
PD_CFLAGS_EXTRA += -DF5_WITH_TLS=1 -DF5_TLS_DEBUG_LOG=1
endif

CFLAGS := -nostdlib -ffreestanding -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -g3 -O3 -I$(BOARD_DIR)/include \
          -march=x86-64 -mtune=generic -Wall -Wextra \
          -I$(HERE)/src/net -I$(HERE)/src/tls -I$(HERE)/src/driver \
          $(PD_CFLAGS_EXTRA)
LDFLAGS := -L$(BOARD_DIR)/lib -z noexecstack
LIBS := -lmicrokit -Tmicrokit.ld

PD_SOURCES := $(HERE)/pd/net_pd.c $(HERE)/pd/minilibc.c \
              $(HERE)/src/net/tcpip_min.c $(HERE)/src/net/dns_min.c \
              $(HERE)/src/net/http_get.c $(HERE)/src/net/net_api.c \
              $(HERE)/src/driver/virtio_net_legacy.c $(HERE)/src/tls/tls_stub.c
ifeq ($(F5_WITH_TLS),1)
PD_SOURCES += $(HERE)/src/tls/tls_client.c $(HERE)/src/tls/openssl_freestanding_stubs.c
TLS_CA_OBJ := $(BUILD_DIR)/tls_ca.o
endif

OBJS := $(addprefix $(BUILD_DIR)/,$(notdir $(PD_SOURCES:.c=.o))) $(TLS_CA_OBJ)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: $(HERE)/pd/%.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -fno-builtin $< -o $@

$(BUILD_DIR)/%.o: $(HERE)/src/net/%.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o: $(HERE)/src/driver/%.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o: $(HERE)/src/tls/%.c | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@

# Embedded CA PEM (generated C array; F5_CA_PEM must exist for TLS builds).
$(BUILD_DIR)/tls_ca.c: | $(BUILD_DIR)
	python3 $(HERE)/host/gen_ca_c.py $(F5_CA_PEM) $@

$(BUILD_DIR)/tls_ca.o: $(BUILD_DIR)/tls_ca.c
	$(CC) -c $(CFLAGS) $< -o $@

$(BUILD_DIR)/net_pd.elf: $(OBJS)
ifeq ($(F5_WITH_TLS),1)
	$(LD) $(LDFLAGS) -Bstatic $(OBJS) -L/usr/lib/x86_64-linux-gnu -lssl -lcrypto $(LIBS) -o $@
else
	$(LD) $(LDFLAGS) $(OBJS) $(LIBS) -o $@
endif

pd: $(BUILD_DIR)/sel4_32.elf $(BUILD_DIR)/initialiser.elf

$(BUILD_DIR)/sel4_32.elf $(BUILD_DIR)/sel4.elf $(BUILD_DIR)/initialiser.elf: $(BUILD_DIR)/net_pd.elf $(HERE)/pd/net_pd.system
	$(MICROKIT_SDK)/bin/microkit $(HERE)/pd/net_pd.system --search-path $(BUILD_DIR) \
	  --board $(MICROKIT_BOARD) --config $(MICROKIT_CONFIG) \
	  -o $(BUILD_DIR)/initialiser.elf -r $(BUILD_DIR)/report.txt --capdl-json $(BUILD_DIR)/capdl_spec.json

syntax:
	gcc -fsyntax-only -std=c11 -Wall -Wextra -I$(HERE)/src/net -I$(HERE)/src/tls \
	  $(HERE)/src/net/tcpip_min.c $(HERE)/src/net/dns_min.c $(HERE)/src/net/http_get.c \
	  $(HERE)/src/net/net_api.c $(HERE)/src/driver/virtio_net_legacy.c \
	  $(HERE)/src/tls/tls_client.c
	$(CC) -fsyntax-only -std=gnu11 -Wall -Wextra -I$(BOARD_DIR)/include \
	  -I$(HERE)/src/net -I$(HERE)/src/tls -I$(HERE)/src/driver \
	  -DF5_TLS_NO_OPENSSL $(HERE)/pd/net_pd.c

host:
	bash $(HERE)/host/run_host_test.sh

host-tls:
	bash $(HERE)/host/run_tls_test.sh verify

qemu:
	bash $(HERE)/host/run_qemu_http.sh

qemu-tls:
	bash $(HERE)/host/run_qemu_tls.sh

clean:
	rm -rf $(BUILD_DIR)

.PHONY: pd syntax host host-tls qemu qemu-tls clean
