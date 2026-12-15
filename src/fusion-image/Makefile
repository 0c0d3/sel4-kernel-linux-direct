# Build the freestanding seL4 root-task dispatcher (x86_64 pc99, pristine kernel).
# No sudo, no package installs. Needs: gcc, python3, qemu-system-x86_64 (run only).
SDK_CPPFLAGS :=
KERNEL ?= /home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99
ROOTFS ?= /tmp/opencode/sel4-direct/userspace/rootfs
CC ?= gcc
CFLAGS := -std=gnu11 -O1 -ffreestanding -nostdlib -nostartfiles -fno-stack-protector \
  -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-builtin -mno-red-zone \
  -Wall -Wno-unused-variable -Wno-unused-function -Wno-implicit-function-declaration \
  -Ibuild -Isrc
LDFLAGS := -T src/linker.ld -static -nostdlib -Wl,--no-dynamic-linker -Wl,-e,_start

all: out/root-task.elf out/MANIFEST.txt

build/ramfs_data.h: src/gen_ramfs.py
	mkdir -p build out
	python3 src/gen_ramfs.py "$(ROOTFS)" build/ramfs_data.h

build/root_main.o: src/root_main.c src/syscall_core.h build/ramfs_data.h
	$(CC) $(CFLAGS) -c src/root_main.c -o $@

build/syscall_core.o: src/syscall_core.c src/syscall_core.h src/syscall_names.h build/ramfs_data.h
	$(CC) $(CFLAGS) -c src/syscall_core.c -o $@

# F4 dynamic loader core (pristine) + seL4 adapter (dynld_ops over F2)
build/dynamic_loader.o: src/dynamic_loader.c src/dynamic_loader.h
	$(CC) $(CFLAGS) -c src/dynamic_loader.c -o $@

build/dynld_adapter.o: src/dynld_adapter.c src/dynld_adapter.h src/dynamic_loader.h src/syscall_core.h
	$(CC) $(CFLAGS) -c src/dynld_adapter.c -o $@

# W2 TLS (optional): F5 tls_client.c + freestanding OpenSSL stubs + host
# libssl/libcrypto.a + embedded CA PEM. FUSION: default OFF (see fusion
# notes) -- the 6MiB OpenSSL arena BSS exhausts the 8192-slot root cnode
# when combined with W1 ramfs + W3 gfx DMA caps; TLS was already blocked
# on the pristine kernel (wrfsbase #UD, W2 RESULT). Enable with
# W2_WITH_TLS=1 F5_CA_PEM=<cert.pem>.
W2_WITH_TLS ?= 0
F5_FIXED_TIME ?= $(shell date +%s)
F5_CA_PEM ?= tls_cert.pem
ifeq ($(W2_WITH_TLS),1)
CFLAGS += -DW2_WITH_TLS=1
endif

# W2: F5 stack objects (copies in src/f5/ from src/network-tls/src/{net,driver}).
F5_SRCS := tcpip_min dns_min net_api virtio_net_legacy
F5_OBJS := $(addprefix build/,$(addsuffix .o,$(F5_SRCS)))

build/%.o: src/f5/%.c src/f5/*.h
	$(CC) $(CFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Isrc/f5 -c $< -o $@

ifeq ($(W2_WITH_TLS),1)
TLS_OBJS := build/tls_client.o build/openssl_freestanding_stubs.o build/tls_ca.o
build:
	mkdir -p build
build/openssl_freestanding_stubs.o: src/f5/openssl_freestanding_stubs.c src/f5/*.h
	$(CC) $(CFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -Isrc/f5 -DF5_FIXED_TIME=$(F5_FIXED_TIME) -c $< -o $@
build/tls_ca.c: $(F5_CA_PEM) gen_ca_c.py | build
	python3 gen_ca_c.py $(F5_CA_PEM) $@
build/tls_ca.o: build/tls_ca.c src/f5/*.h
	$(CC) $(CFLAGS) -c $< -o $@
TLS_LIBS := -Bstatic -L/usr/lib/x86_64-linux-gnu -lssl -lcrypto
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
