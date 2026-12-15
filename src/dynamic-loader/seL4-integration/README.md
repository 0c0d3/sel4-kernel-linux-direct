# seL4-integration — loader dinámico F4 integrado al spawn F2 (seL4)

Integración del loader dinámico F4 (`src/dynamic-loader/dynamic_loader.{c,h}`,
**sin cambios**: sha256 idénticos a los originales) en el spawn del
dispatcher F2 sobre seL4 prístino. Al `execve` de un guest ET_DYN —o
ET_EXEC con PT_INTERP— el dispatcher ahora:

1. precarga con F4 en modo `LD_SO` el programa principal, el intérprete
   PT_INTERP (`/lib64/ld-linux-x86-64.so.2`) y la clausura DT_NEEDED
   (`libc.so.6` vía `/lib/x86_64-linux-gnu`) desde el ramfs embebido,
   con la pila Linux (argc/argv/envp/auxv: AT_PHDR, AT_BASE, AT_ENTRY,
   AT_RANDOM…) que construye F4;
2. transfiere el control al entry del intérprete (`_dl_start`) con
   `rip=entry, rsp=stack_top, rdx=0` (igual que un execve Linux);
3. ld.so/glibc ejecutan entonces su arranque normal: se relocalizan a
   sí mismos, abren los .so por path desde el ramfs (`openat`/`pread`/
   `mmap` del dispatcher), montan TLS vía `arch_prctl(SET_FS)`, y corren
   el programa. Todo `syscall` del guest llega parcheado a `int 0xC8`
   en build-time (mismo mecanismo F2, aplicado también a
   `libc.so.6` 565 sitios y `ld-linux-x86-64.so.2` 55 sitios).

Kernel seL4 **prístino** (`sel4-linux-integration/first-build/kernel-x86_64-pc99`),
sin parches. `src/personality-dispatcher/` original **no fue modificado**.

## Contenido

| Archivo | Qué es |
|---|---|
| `f2-dynld-integration.patch` | Diff unificado contra F2 (layout de build: `Makefile` en la raíz del dispatcher, fuentes en `src/`). Aplicar con `patch -p1` dentro de una copia F2 en ese layout. Verificado: el árbol parcheado compilado produce un `root-task.elf` byte-idéntico (mismo sha256) al del boot final. |
| `Makefile`, `src/` | Árbol completo y compilable (el mismo contenido que el parche produce). `syscall_core.{c,h}`, `syscall_names.h`, `linker.ld` son copia sin cambios de F2; `dynamic_loader.{c,h}` copia sin cambios de F4. |
| `src/dynld_adapter.{c,h}` | **Nuevo**: implementa `dynld_ops_t` de F4 sobre primitivas F2 (ramfs vía `core_resolve_file`, memoria guest vía `gmem_*`/window, frames vía `vm_map_page_at`). Arena ET_DYN `0x10000000..0x20000000`, gap de heap `brk` de 128 MiB tras el main, `protect` no-op (las páginas F2 ya son RWX). |
| `src/root_main.c` | Modificado: `plat_exec()` bifurca ET_DYN/PT_INTERP → `dynld_sel4_load()` (resto del path estático intacto); `vm_demand_page()` acepta la arena dinámica. |
| `src/gen_ramfs.py` | Modificado: embebe además `bin/hello_dyn`, `bin/uname_dyn`, `bin/hello_nopie`, `lib/x86_64-linux-gnu/{libc.so.6,ld-linux-x86-64.so.2}`, `lib64/ld-linux-x86-64.so.2` (opcionales: si faltan en el rootfs se saltean con aviso) y los directorios `lib*`. Todos los ELF reciben el parcheo `syscall→int 0xC8` de F2. |
| `src/drive_pty.py` | Modificado: `INITRD`/`KERNEL`/`CMDS_CSV` por entorno y comando final = `hello_dyn` primero → `uname_dyn` → `hello_nopie` → regresión estática → `exit`/respawn. |
| `guest/*.c`, `prepare_rootfs.sh` | Fuentes de los guests dinámicos y script para enriquecer un rootfs B1. |

Nota de layout: en el proyecto, F2 vive plano en
`src/personality-dispatcher/` pero su `Makefile` espera una raíz de
dispatcher con las fuentes bajo `src/` (así se compiló F2 en su sandbox).
Este directorio replica ese layout de build; el parche se aplica dentro
de una copia F2 reordenada así (o se usa este árbol directamente).

## Uso

```sh
# 1) rootfs enriquecido (B1 estático + guests dinámicos + glibc)
sh prepare_rootfs.sh /tmp/opencode/sel4-direct/userspace/rootfs /tmp/mi-rootfs

# 2) build del dispatcher integrado (este directorio es la raíz)
make -C src/dynamic-loader/seL4-integration ROOTFS=/tmp/mi-rootfs

# 3) boot QEMU seL4 prístino + shell interactiva por PTY
python3 src/dynamic-loader/seL4-integration/src/drive_pty.py /tmp/boot.log
#    (INITRD=out/root-task.elf por defecto, relativo a la raíz del dispatcher;
#     en el shell:  hello_dyn   → banner + status 42
#                   uname_dyn   → dyn-uname: Linux sel4-guest ... + status 7)
```

Evidencia de los boots (ciclos, ENOSYS/relocs residuales, hashes):
`../../../evidence/final-vm2/loader/RESULT.md` (+ logs serial completos).
