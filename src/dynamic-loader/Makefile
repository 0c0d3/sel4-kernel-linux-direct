# Makefile -- F4 dynamic loader (host-verifiable; seL4 target is gated on F2)
#
#   make test       build + run loader_test (parse glibc hello_dyn)
#   make selftest   SELF_RELOC unit test + executed hello_self (no interp)
#   make run        dynld_run ./hello_dyn on the host (LD_SO mode)
#   make scaffold   initramfs + QEMU boot with a HOST LINUX bzImage used
#                   strictly as bring-up scaffolding for the loader logic
#                   (NOT seL4 -- see RESULT.md). Kernel overridable.
#   make sel4-boot  boot pristine seL4 + prebuilt sel4test driver (baseline
#                   sanity only; guest spawn needs F2 + a workspace)
#   make all        test + selftest + run
#
# No sudo, no package installs.  musl-gcc is optional (absent on this host:
# only the glibc variant is built; see RESULT.md).

CC      ?= gcc
CFLAGS  ?= -O1 -g -Wall -Wextra
WORK    ?= work
KERNEL_LINUX ?= /boot/vmlinuz-6.14.0-37-generic
SEL4_KERNEL ?= ../../sel4-linux-integration/first-build/kernel-x86_64-pc99
SEL4_DRIVER ?= ../../sel4-linux-integration/first-build/sel4test-driver-image-x86_64-pc99
QEMU    ?= qemu-system-x86_64
TIMEOUT ?= 60

all: test selftest run

$(WORK):
	mkdir -p $(WORK)/selftest/rootfs/lib

hello_dyn: hello.c | $(WORK)
	$(CC) -O2 -o $@ hello.c
	@file $@; ldd $@; readelf -l $@ | grep INTERP

$(WORK)/loader_test: dynamic_loader.c loader_test.c dynamic_loader.h | $(WORK)
	$(CC) $(CFLAGS) -o $@ dynamic_loader.c loader_test.c

$(WORK)/dynld_run: dynamic_loader.c loader_host.c dynamic_loader.h | $(WORK)
	$(CC) $(CFLAGS) -static -nostdlib -ffreestanding -fno-stack-protector \
	    -o $@ dynamic_loader.c loader_host.c

test: $(WORK)/loader_test hello_dyn
	./$(WORK)/loader_test parse ./hello_dyn

run: $(WORK)/dynld_run hello_dyn
	timeout 10 ./$(WORK)/dynld_run ./hello_dyn; test $$? -eq 42

# -- self-reloc test fixtures (no PT_INTERP binary + its library) ----------
$(WORK)/selftest/rootfs/lib/libfoo.so: selftest/libfoo.c | $(WORK)
	mkdir -p $(WORK)/selftest/rootfs/lib
	$(CC) -shared -fPIC -ftls-model=initial-exec -o $@ $<

$(WORK)/selftest/hello_self: selftest/hello_self.c $(WORK)/selftest/rootfs/lib/libfoo.so
	$(CC) -nostdlib -fno-stack-protector -o $@ $< \
	    -L$(WORK)/selftest/rootfs/lib -lfoo -Wl,--no-dynamic-linker

selftest: $(WORK)/loader_test $(WORK)/dynld_run $(WORK)/selftest/hello_self
	ROOTFS=$(WORK)/selftest/rootfs \
	    ./$(WORK)/loader_test selftest $(WORK)/selftest/hello_self foo
	DYNL_ROOTFS=$(WORK)/selftest/rootfs \
	    timeout 10 ./$(WORK)/dynld_run --self-reloc $(WORK)/selftest/hello_self; \
	    test $$? -eq 7

$(WORK)/initramfs.cpio: $(WORK)/dynld_run hello_dyn gen_initramfs.py
	python3 gen_initramfs.py $@ $(WORK)/dynld_run ./hello_dyn \
	    /lib/x86_64-linux-gnu/libc.so.6 /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2

# SCAFFOLD ONLY: host Linux kernel as bring-up scaffolding (not seL4).
scaffold: $(WORK)/initramfs.cpio
	timeout $(TIMEOUT) $(QEMU) -kernel $(KERNEL_LINUX) -initrd $(WORK)/initramfs.cpio \
	    -append "console=ttyS0 panic=-1" -m 512M -display none -monitor none \
	    -serial file:$(WORK)/scaffold-boot.log -no-reboot
	grep -a "hello from dynamic glibc" $(WORK)/scaffold-boot.log

# Pristine-seL4 baseline sanity (kernel untouched; does NOT spawn the guest:
# that needs F2's dispatcher + a sel4test workspace -- see INTERFACE.md §6).
sel4-boot:
	timeout 200 $(QEMU) -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
	    -smp 1 -display none -monitor none -serial file:$(WORK)/sel4-boot.log \
	    -m size=3G -kernel $(SEL4_KERNEL) -initrd $(SEL4_DRIVER) || true
	grep -a -E "Test suite|All is well|tests passed" $(WORK)/sel4-boot.log || true

clean:
	rm -rf $(WORK) hello_dyn

.PHONY: all test run selftest scaffold sel4-boot clean
