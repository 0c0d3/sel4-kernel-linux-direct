#!/usr/bin/env python3
"""Generate ramfs_data.h embedding B1 rootfs files for the seL4 root task.

Input rootfs (default B1 /tmp/opencode/sel4-direct/userspace/rootfs).
Output C header with byte arrays + ramnode table matching root_main.c structs.
No external deps. Modes: dirs 0755, executables 0755, other files 0644.
Synthesizes /etc/passwd,/etc/group (absent in B1) so BusyBox id resolves root.
Dev nodes are emitted by dispatcher itself, paths under /dev listed here as DEV.
"""
import os, sys, re, subprocess, struct

# --- guest syscall trampoline patching -------------------------------------
# seL4 x86_64 fast-syscall entry (handle_fastsyscall in traps.S) does NOT save
# the user RSP: the RSP slot of the saved context is never written on that
# path (libsel4 compensates by keeping rsp in rbx around `syscall`). A Linux
# guest does not do that, so the UnknownSyscall fault reports a stale RSP and
# leaf glibc wrappers crash on `ret` after resume.
# Fix: rewrite every genuine `syscall` insn (0f 05) in executable ELF files to
# `int 0xC8` (cd c8, same length). Vector 0xC8 >= int_trap_min (158) with
# DPL=3, so the kernel treats it as an UnknownSyscall via the interrupt path,
# which DOES save the true user RSP/RIP/FLAGS in hardware. Sites are taken
# from `objdump -d` (authoritative disassembly), not a raw byte scan (raw
# 0f 05 occurs inside other instructions/immediates ~17x per binary).
INT_TRAP = b"\xcd\xc8"  # int 0xC8

def elf_load_segments(data):
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2:
        return []
    phoff, = struct.unpack_from("<Q", data, 32)
    phentsize, phnum = struct.unpack_from("<HH", data, 54)
    segs = []
    for i in range(phnum):
        off = phoff + i * phentsize
        p_type, p_flags = struct.unpack_from("<II", data, off)
        p_offset, p_vaddr, _p, p_filesz = struct.unpack_from("<QQQQ", data, off + 8)
        if p_type == 1 and p_filesz:
            segs.append((p_vaddr, p_offset, p_filesz))
    return segs

def patch_guest_syscalls(data, disk_path, label):
    if data[:4] != b"\x7fELF":
        return data, 0
    try:
        out = subprocess.run(["objdump", "-d", disk_path],
                             capture_output=True, text=True, timeout=120).stdout
    except Exception as e:
        print(f"[gen_ramfs] WARN objdump failed for {label}: {e}; leaving syscalls unpatched")
        return data, 0
    sites = [int(m.group(1), 16) for m in re.finditer(
        r"^\s*([0-9a-f]+):\s+0f (05|34)\s+(syscall|sysenter)\b", out, re.M)]
    segs = elf_load_segments(data)
    ba = bytearray(data)
    patched = 0
    for va in sites:
        for (sv, so, sz) in segs:
            if sv <= va < sv + sz:
                fo = so + (va - sv)
                if ba[fo:fo+2] in (b"\x0f\x05", b"\x0f\x34"):
                    ba[fo:fo+2] = INT_TRAP
                    patched += 1
                else:
                    print(f"[gen_ramfs] WARN {label} va={va:x} bytes={ba[fo:fo+2].hex()} not syscall/sysenter, skipped")
                break
        else:
            print(f"[gen_ramfs] WARN {label} va={va:x} not in any PT_LOAD filesz, skipped")
    print(f"[gen_ramfs] patched {label}: {patched}/{len(sites)} syscall sites -> int 0xC8")
    return bytes(ba), patched

ROOTFS = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/sel4-direct/userspace/rootfs"
OUT = sys.argv[2] if len(sys.argv) > 2 else "ramfs_data.h"

FILES = [
    # (ramfs path, source path under rootfs or None for synthesized, mode)
    ("init", "init", 0o755),
    ("bin/hello", "bin/hello", 0o755),
    ("bin/busybox", "bin/busybox", 0o755),
    ("bin/minish", "bin/minish", 0o755),
    ("bin/nettest", "bin/nettest", 0o755),  # W2 guest network test (sandbox rootfs only)
    ("bin/tlstest", "bin/tlstest", 0o755),  # W2 guest TLS test (sandbox rootfs only)
    ("bin/gfx-app", "bin/gfx-app", 0o755),  # W3 payload
    ("etc/os-release", "etc/os-release", 0o644),
    ("etc/hostname", "etc/hostname", 0o644),
    ("README.txt", "README.txt", 0o644),
    # F4 dynamic guests (optional: skipped with a warning if the rootfs
    # does not provide them, so a static-only B1 rootfs still builds).
    # Every ELF below gets the same syscall->int 0xC8 patching as the
    # static binaries: ld.so/libc code runs in the guest, and an
    # unpatched `syscall` there would resume with a stale RSP (see the
    # header comment). hello_dyn has no inline syscall sites itself
    # (all in libc via PLT); libc/ld.so carry the wrappers ld.so uses.
    ("bin/hello_dyn", "bin/hello_dyn", 0o755),
    ("bin/uname_dyn", "bin/uname_dyn", 0o755),
    ("bin/hello_nopie", "bin/hello_nopie", 0o755),
    ("lib/x86_64-linux-gnu/libc.so.6", "lib/x86_64-linux-gnu/libc.so.6", 0o755),
    ("lib/x86_64-linux-gnu/ld-linux-x86-64.so.2", "lib/x86_64-linux-gnu/ld-linux-x86-64.so.2", 0o755),
]
SYNTH = {
    "etc/passwd": b"root:x:0:0:root:/root:/bin/sh\n",
    "etc/group": b"root:x:0:\n",
    # W2: guest DNS via QEMU slirp (serviced by the dispatcher's DNS emu).
    "etc/resolv.conf": b"nameserver 10.0.2.3\n",
    "etc/hosts": b"127.0.0.1 localhost\n10.0.2.2 host.containers.internal host.lan\n",
}
DIRS = ["", "bin", "sbin", "usr", "usr/bin", "usr/lib", "usr/lib/x86_64-linux-gnu",
        "lib", "lib/x86_64-linux-gnu", "lib64",
        "etc", "proc", "sys", "dev", "tmp", "root", "mnt"]
# symlink farm: every symlink under rootfs/bin (target busybox) + sh
def collect_symlinks():
    out = []
    bindir = os.path.join(ROOTFS, "bin")
    for name in sorted(os.listdir(bindir)):
        p = os.path.join(bindir, name)
        if os.path.islink(p):
            out.append(("bin/" + name, os.readlink(p)))
    return out

def cbytes(name, data):
    lines = [f"static const unsigned char {name}[] = {{"]
    for i in range(0, len(data), 20):
        chunk = ",".join(str(b) for b in data[i:i+20])
        lines.append(chunk + ",")
    lines.append("};")
    return "\n".join(lines)

def esc(s):
    return s.replace("\\", "\\\\").replace('"', '\\"')

nodes = []  # (path, type, data_name_or_None, len, target, maj, min, mode)
datas = []
ino = 2
for d in DIRS:
    nodes.append((d, "DIR", None, 0, "", 0, 0, 0o755, ino)); ino += 1
for i, (rp, sp, mode) in enumerate(FILES):
    disk_path = os.path.join(ROOTFS, sp)
    if not os.path.isfile(disk_path):
        print(f"[gen_ramfs] SKIP missing optional file {rp} ({disk_path})")
        continue
    data, _np = patch_guest_syscalls(open(disk_path, "rb").read(), disk_path, rp)
    nm = f"ramfs_file_{i}"
    datas.append(cbytes(nm, data))
    nodes.append((rp, "FILE", nm, len(data), "", 0, 0, mode, ino)); ino += 1
for j, (rp, data) in enumerate(sorted(SYNTH.items())):
    nm = f"ramfs_file_synth_{j}"
    datas.append(cbytes(nm, data))
    nodes.append((rp, "FILE", nm, len(data), "", 0, 0, 0o644, ino)); ino += 1
for name, tgt in collect_symlinks():
    if any(n[0] == name for n in nodes):
        continue
    nodes.append((name, "SYMLINK", None, len(tgt), tgt, 0, 0, 0o777, ino)); ino += 1
# FUSION-TLS cnode budget: one physical ld-linux copy; lib64 path is a symlink
_tgt = "../lib/x86_64-linux-gnu/ld-linux-x86-64.so.2"
nodes.append(("lib64/ld-linux-x86-64.so.2", "SYMLINK", None, len(_tgt), _tgt, 0, 0, 0o777, ino)); ino += 1
# dev nodes (dispatcher special-cases anyway, listed for ls/stat)
for name, maj, minor in [("console", 5, 1), ("null", 1, 3), ("zero", 1, 5), ("tty", 5, 0), ("ttyS0", 4, 64), ("fb0", 29, 0)]:
    nodes.append((f"dev/{name}", "DEV", None, 0, "", maj, minor, 0o666, ino)); ino += 1
# /usr/bin/ubuntu-direct in B1 is a script? include if regular small
p = os.path.join(ROOTFS, "usr/bin/ubuntu-direct")
if os.path.isfile(p) and not os.path.islink(p):
    data = open(p, "rb").read()
    if len(data) < 65536:
        data, _np = patch_guest_syscalls(data, p, "usr/bin/ubuntu-direct")
        nm = "ramfs_file_usrbin"
        datas.append(cbytes(nm, data))
        nodes.append(("usr/bin/ubuntu-direct", "FILE", nm, len(data), "", 0, 0, 0o755, ino)); ino += 1

with open(OUT, "w") as f:
    f.write("/* generated by gen_ramfs.py -- do not edit. Source rootfs: %s */\n" % ROOTFS)
    f.write("\n".join(datas))
    f.write("\nstatic const struct ramnode ramfs_nodes[] = {\n")
    for (path, typ, dn, ln, tgt, maj, minor, mode, ino_) in nodes:
        f.write(' { "%s", %s, %s, %u, "%s", %d, %d, 0%o, %sULL },\n' % (
            esc(path), "NODE_" + typ, dn if dn else "0", ln, esc(tgt), maj, minor, mode, ino_))
    f.write("};\nstatic const unsigned ramfs_nodes_count = %d;\n" % len(nodes))
print(f"wrote {OUT}: {len(nodes)} nodes, rootfs={ROOTFS}")
