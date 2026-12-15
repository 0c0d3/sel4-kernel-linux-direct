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

out/root-task.elf: build/root_main.o build/syscall_core.o build/dynamic_loader.o build/dynld_adapter.o src/linker.ld
	mkdir -p out
	$(CC) $(LDFLAGS) build/root_main.o build/syscall_core.o build/dynamic_loader.o build/dynld_adapter.o -o $@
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
