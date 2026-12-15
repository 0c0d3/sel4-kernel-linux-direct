# Build the freestanding seL4 root-task dispatcher (x86_64 pc99, pristine kernel).
# No sudo, no package installs. Needs: gcc, python3, qemu-system-x86_64 (run only).
SDK_CPPFLAGS :=
KERNEL ?= /home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99
ROOTFS ?= /tmp/opencode/sel4-direct/userspace/rootfs
CC ?= gcc
CFLAGS := -std=gnu11 -O1 -ffreestanding -nostdlib -nostartfiles -fno-stack-protector -ffunction-sections -fdata-sections \
  -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-builtin -mno-red-zone \
  -Wall -Wno-unused-variable -Wno-unused-function -Wno-implicit-function-declaration \
  -Ibuild -Isrc
LDFLAGS := -T src/linker.ld -static -nostdlib -Wl,--no-dynamic-linker -Wl,-e,_start -Wl,--gc-sections

all: out/root-task.elf out/MANIFEST.txt

# always regenerate: rootfs contents change without touching gen_ramfs.py
build/ramfs_data.h: src/gen_ramfs.py FORCE
	mkdir -p build out
	python3 src/gen_ramfs.py "$(ROOTFS)" build/ramfs_data.h
FORCE:

build/root_main.o: src/root_main.c src/syscall_core.h build/ramfs_data.h
	$(CC) $(CFLAGS) -c src/root_main.c -o $@

build/syscall_core.o: src/syscall_core.c src/syscall_core.h src/syscall_names.h build/ramfs_data.h
	$(CC) $(CFLAGS) -c src/syscall_core.c -o $@

# F4 dynamic loader core (pristine) + seL4 adapter (dynld_ops over F2)
build/dynamic_loader.o: src/dynamic_loader.c src/dynamic_loader.h
	$(CC) $(CFLAGS) -c src/dynamic_loader.c -o $@

build/dynld_adapter.o: src/dynld_adapter.c src/dynld_adapter.h src/dynamic_loader.h src/syscall_core.h
	$(CC) $(CFLAGS) -c src/dynld_adapter.c -o $@

# W2 TLS: F5 tls_client.c + freestanding OpenSSL stubs + OpenSSL static
# libssl/libcrypto.a rebuilt with -fno-stack-protector (see tls-unlock
# README: pristine kernel has FSGSBASE_INST off, so %fs:0x28 with fs_base=0
# faults; the rebuilt libs contain no canary accesses) + embedded CA PEM.
# FUSION-TLS: default ON. OPENSSL_DIR must contain include/ and lib64/ from
# that rebuild (build_openssl.sh creates it under a sandbox work dir; run.sh
# passes it in):
#   make OPENSSL_DIR=/path/to/openssl-install
W2_WITH_TLS ?= 1
# fixed epoch (2027-01-01Z) for reproducible ELFs; the test CA is valid to
# 2036. Override with F5_FIXED_TIME=$(date +%s) for a wall-clock build.
F5_FIXED_TIME ?= 1798761600
F5_CA_PEM ?= test-certs/tls_cert.pem
OPENSSL_DIR ?= $(CURDIR)/openssl-install
ifeq ($(W2_WITH_TLS),1)
CFLAGS += -DW2_WITH_TLS=1
endif

# W2: F5 stack objects (copies in src/f5/ from src/network-tls/src/{net,driver}).
F5_SRCS := tcpip_min dns_min net_api virtio_net_legacy
F5_OBJS := $(addprefix build/,$(addsuffix .o,$(F5_SRCS)))

build/%.o: src/f5/%.c src/f5/*.h
	$(CC) $(CFLAGS) -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Isrc/f5 -I$(OPENSSL_DIR)/include -c $< -o $@

ifeq ($(W2_WITH_TLS),1)
TLS_OBJS := build/tls_client.o build/openssl_freestanding_stubs.o build/tls_ca.o
build:
	mkdir -p build
build/openssl_freestanding_stubs.o: src/f5/openssl_freestanding_stubs.c src/f5/*.h
	$(CC) $(CFLAGS) -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Isrc/f5 -I$(OPENSSL_DIR)/include -DF5_FIXED_TIME=$(F5_FIXED_TIME) -c $< -o $@
build/tls_ca.c: $(F5_CA_PEM) gen_ca_c.py | build
	python3 gen_ca_c.py $(F5_CA_PEM) $@
build/tls_ca.o: build/tls_ca.c src/f5/*.h
	$(CC) $(CFLAGS) -fno-stack-protector -c $< -o $@
TLS_LIBS := -Bstatic $(OPENSSL_DIR)/lib64/libssl.a $(OPENSSL_DIR)/lib64/libcrypto.a
else
TLS_OBJS :=
TLS_LIBS :=
endif

out/root-task.elf: build/root_main.o build/syscall_core.o build/dynamic_loader.o build/dynld_adapter.o $(F5_OBJS) $(TLS_OBJS) src/linker.ld
	mkdir -p out
	$(CC) $(LDFLAGS) build/root_main.o build/syscall_core.o build/dynamic_loader.o build/dynld_adapter.o $(F5_OBJS) $(TLS_OBJS) $(TLS_LIBS) -o $@
	ls -l $@; file $@

out/MANIFEST.txt: out/root-task.elf
	{ echo "root-task=$$(pwd)/out/root-task.elf"; sha256sum out/root-task.elf "$(KERNEL)"; file out/root-task.elf "$(KERNEL)"; } > $@

run: out/root-task.elf
	mkdir -p out
	timeout -k 5 90 qemu-system-x86_64 \
	  -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
	  -smp 1 -nographic -serial mon:stdio -m size=3G \
	  -kernel "$(KERNEL)" -initrd out/root-task.elf 2>&1 | tee out/qemu-hello.log

clean:
	rm -rf build out
