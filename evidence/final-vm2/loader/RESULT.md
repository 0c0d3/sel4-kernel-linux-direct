# RESULT — Loader dinámico F4 integrado al spawn F2 sobre seL4 (QEMU, kernel prístino)

**Meta alcanzada.** Un binario glibc dinámico (`hello_dyn`, ET_DYN + PT_INTERP)
se ejecuta desde la shell BusyBox sobre seL4 **sin kernel Linux**: imprime su
banner y sale con código 42. Un segundo binario dinámico propio (`uname_dyn`)
también pasa (banner + salida 7), y un tercero ET_EXEC dinámico (`hello_nopie`,
`-no-pie`) como robustez extra (banner + 43). Regresión estática F2 en el mismo
boot: `hello`, `uname -a`, respawn de shell. **0 ENOSYS, 0 VMFault,
0 UserException** en el boot final.

- Kernel: `sel4-linux-integration/first-build/kernel-x86_64-pc99` (**prístino, sin parches**), sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.
- Sandbox único de trabajo: `/tmp/opencode/sel4-direct5/loader-int/` (dispatcher integrado en `dispatcher/out/root-task.elf`, rootfs enriquecido en `work/rootfs`, logs crudos en `logs/`; las copias de logs de este directorio son de esos ficheros).
- Código entregado: `src/dynamic-loader/seL4-integration/` (árbol compilable + `f2-dynld-integration.patch` contra F2 + `guest/*.c` + `prepare_rootfs.sh`). `src/personality-dispatcher/` original **no modificado** (verificado por sha256 de sus 8 ficheros contra la copia pristina tomada al inicio de la tarea, antes de cualquier edición).
- `dynamic_loader.{c,h}` de F4 se usa **byte a byte sin cambios** (sha256 `28b58b44…` / `130eae7d…`, idénticos a `src/dynamic-loader/`).

## Cómo quedó integrado (resumen)

- `src/dynld_adapter.{c,h}` (nuevo): implementa `dynld_ops_t` de F4 sobre F2 — `read_file` vía `core_resolve_file` (ramfs), `write/read_mem` vía `gmem_*` (window), `reserve` asigna frames con `vm_map_page_at`. ET_DYN en arena `0x10000000..0x20000000` con gap de heap `brk` de 128 MiB tras el main; `want!=0` (ET_EXEC) mapea en su vaddr. `protect` = no-op logueado (las páginas F2 son RWX, rights 15; mismo criterio que el `mprotect` de F2). `set_fs` guarda `p->fs_base` (en modo LD_SO lo usa ld.so vía `arch_prctl`, aplicado en cada resume). `AT_HWCAP=0`, sin vDSO.
- `plat_exec()` (root_main.c): si el ELF es ET_DYN o ET_EXEC con PT_INTERP → `vm_unmap_all_except_ipc` + `dynld_sel4_load()` en modo `LD_SO`; `brk_base` = fin del span del main; entrada = entry del intérprete con `rdx=0`. El path estático ET_EXEC queda intacto.
- `gen_ramfs.py`: embebe además `bin/hello_dyn`, `bin/uname_dyn`, `bin/hello_nopie`, `lib/x86_64-linux-gnu/libc.so.6`, `lib/x86_64-linux-gnu/ld-linux-x86-64.so.2`, `lib64/ld-linux-x86-64.so.2` (opcionales; si faltan se saltean). **Todos** los ELF reciben el parcheo F2 `syscall→int 0xC8`: libc 565/565 sitios, ld.so 55/55 (x2 rutas), además de los estáticos de F2 — sin este parcheo, los wrappers hoja de glibc/ld.so resumirían con un RSP stale por el fastpath `syscall` de seL4 (causa raíz ya documentada en `evidence/final-vm/RESULT.md`).
- Detalle de diseño: F4 precarga main+interp+clausura DT_NEEDED; ld.so en runtime vuelve a abrir `libc.so.6` por path desde el ramfs y la mapea con sus propios `mmap(MAP_FIXED)` en la región mmap de F2 (`0x30000000..`). Ambas copias conviven (VA disjuntas); la precargada es la que da `AT_PHDR/AT_BASE` y el código de ld.so que arranca.

## Tabla ciclo / error / fix

Ciclo = build + boot QEMU seL4 (kernel prístino + `root-task.elf` como `-initrd`, driver PTY). Total: **3 boots** (máx. ~8).

| Ciclo | Qué se probó | Resultado | Error → corrección |
|---|---|---|---|
| 0 (host) | `hello_dyn`/`uname_dyn`/`hello_nopie` compilados sin `-static` en rootfs enriquecido (`prepare_rootfs.sh`); libc/ld.so del host copiados | Host: banner + exit 42 / 7 / 43 | — (base sana antes de tocar seL4) |
| 1 (`qemu-boot1.log`, 4 941 904 B) | Primer build integrado (arena con gap brk 64 MiB). Desde shell: `hello_dyn` primero, `uname_dyn`, `hello` estático, `exit`/respawn | ✅ **PASS a la primera**: `hello from dynamic glibc binary on seL4 personality loader` + `status_hello=42` (`exit_group(42)`); `dyn-uname: Linux sel4-guest sel4-1.0-personality #1 SMP seL4 personality x86_64` + `status_uname=7`; estático y respawn OK. 0 ENOSYS/VMFault | Sin error de boot. Riesgos conjurados *antes* del ciclo (no observados en él): parcheo `int 0xC8` también en libc/ld.so (si no, RSP stale en wrappers hoja de ld.so), arena disjunta de stack/mmap/IPC/window de F2, gap tras el main para que el heap `brk` de glibc no pise la copia precargada del intérprete, `protect` no-op coherente con páginas RWX |
| 2 (`qemu-boot2.log`, 6 672 134 B) | Idem + tercer guest ET_EXEC dinámico `hello_nopie` (`gcc -no-pie`, PT_INTERP en 0x400000) | ✅ PASS: banner no-pie + `status_nopie=43`; hello_dyn 42 y uname_dyn 7 re-verificados | Sin error. Valida la rama `reserve(want!=0)` del adaptador (main en su vaddr, bias 0, interp/libc en arena) |
| 3 (`qemu-loader-boot.log`, 7 054 475 B) **final** | Endurecimiento menor sin cambio funcional esperado: gap brk principal 64→128 MiB, guarda `argc==0` en el adaptador. Comando final vía el `src/drive_pty.py` entregable: `hello_dyn`, `uname_dyn`, `hello_nopie`, `hello`, `uname -a`, `exit`/respawn | ✅ PASS todo (ver tabla criterio). 0 `[enosys]`, 0 VMFault, 0 UserException | Sin error. El endurecimiento no era corrección de un fallo observado: queda registrado como tal |

Verificación extra sin boot: el `f2-dynld-integration.patch` aplicado a una
copia limpia de F2 reproduce el árbol integrado (`diff -r` limpio) y al
compilarlo produce un `root-task.elf` **byte-idéntico** al del boot final
(sha256 `0b92c2a3…`, abajo).

## Tabla criterio (boot final, verbatim del log serial)

| Comando | Resultado | Evidencia |
|---|---|---|
| `hello_dyn` | OK | `hello from dynamic glibc binary on seL4 personality loader` → `[disp] pid=3 exit_group(42) exe=/bin/hello_dyn` → `status_hello=42` |
| `uname_dyn` | OK | `dyn-uname: Linux sel4-guest sel4-1.0-personality #1 SMP seL4 personality x86_64` → `status_uname=7` |
| `hello_nopie` (extra ET_EXEC) | OK | `hello from dynamic no-pie glibc binary on seL4 personality loader` → `status_nopie=43` |
| `hello` (estático F2) | OK | `hello from ubuntu-direct userspace` |
| `uname -a` (estático) | OK | `Linux sel4-guest sel4-1.0-personality #1 SMP seL4 personality x86_64 GNU/Linux` |
| `exit` + respawn | OK | shell pid 2 sale, init respawnea (pid 8), `back-from-respawn` |

Líneas clave del loader en el boot final (pid 3):

```
[disp] exec DYNAMIC pid=3 /bin/hello_dyn type=3 -> F4 LD_SO loader
[dynld] load /bin/hello_dyn type=ET_DYN bias=0x10000000 entry=0x100010b0 span=0x5000 interp=/lib64/ld-linux-x86-64.so.2
[dynld] load /lib64/ld-linux-x86-64.so.2 type=ET_DYN bias=0x18005000 entry=0x18024530 span=0x3a000 interp=(none)
[dynld] load /lib/x86_64-linux-gnu/libc.so.6 type=ET_DYN bias=0x1843f000 … span=0x212000
[dynld] stack … sp=0x18c50e30 argc=1 envc=5 phdr=0x10000040 base(interp)=0x18005000 entry(main)=0x100010b0
[dynld-sel4] RESULT pid=3 entry=18024530 main_entry=100010b0 sp=18c50e30 main_bias=10000000 interp_bias=18005000 brk=10005000 objs=3 errors=0
hello from dynamic glibc binary on seL4 personality loader
[disp] pid=3 exit_group(42) exe=/bin/hello_dyn
```

## Syscalls ejercidos por los guests dinámicos

Unión de nrs distintos en pids 3/4/5 del boot final (detalle y conteos en
`enosys-report.txt`): **0 read, 1 write, 3 close, 5 fstat, 9 mmap, 10 mprotect,
12 brk, 13 rt_sigaction, 16 ioctl, 17 pread64, 21 access, 59 execve,
63 uname, 158 arch_prctl, 218 set_tid_address, 231 exit_group, 257 openat,
262 newfstatat, 273 set_robust_list, 302 prlimit64, 318 getrandom, 334 rseq**.
Es decir: el arranque completo de ld.so+glibc (aperturas de libc por path,
`pread64` de cabeceras ELF, reservas `mmap`, RELRO `mprotect`, heap `brk`,
TLS `arch_prctl(SET_FS)`, `prlimit64`, `getrandom`, `rseq` registrado con
éxito) lo sirve el dispatcher F2 **sin agregar ni un caso nuevo** — los
cambios fueron solo de carga de imagen (spawn), no de syscalls. El nr 59 en
cada pid dinámico es el `execve` de la shell que creó ese proceso.

**ENOSYS ejercidos: 0** (`[enosys]` = 0 en los 3 boots; `enosys_ret()` loguea
los 3 primeros por nr). `uname` devuelve el utsname F2 (`Linux sel4-guest
sel4-1.0-personality … x86_64`), por eso `uname_dyn` imprime esos valores.

## Relocaciones (tally F4 en modo LD_SO, boot final)

3 objetos precargados, **161 relocs RELA/JMPREL contadas, 0 no soportadas**:
`hello_dyn` 11, `ld-linux-x86-64.so.2` 3, `libc.so.6` 147 (`[dynld] … relocs
total=N unsupported=0`). En este modo las aplica ld.so en runtime (no F4);
el tally de F4 solo valida el parseo. Débiles indefinidos resueltos a 0
(semántica ELF, los 3 del main): `_ITM_deregisterTMCloneTable`,
`__gmon_start__`, `_ITM_registerTMCloneTable`.

## Residuales exactos (no fingidos)

**ENOSYS por construcción** (ninguno ejercido por hello_dyn/uname_dyn/hello_nopie;
todo nr sin `case` en `syscall_dispatch()` —175 etiquetas de caso— devuelve
`-ENOSYS` vía `enosys_ret()`; subcasos explícitos que también van a
`enosys_ret`): `rt_sigreturn` (15, inalcanzable sin entrega de señal),
`getdents` viejo (78), `set_thread_area`/`get_thread_area` (205/211),
familia splice (275–278), `fcntl` con comando no cubierto, `futex` con op no
cubierta, `mremap` que crece sin `MREMAP_MAYMOVE`, y `clone`/`clone3` con
flags fuera de la lista permitida de F2 (en particular **`CLONE_THREAD` →
ENOSYS: un guest dinámico con pthreads no corre**), más cualquier nr futuro
de glibc (p. ej. `clone3` con stack, `pidfd_*`, `openat2`/`mount_setattr`
nuevos…) hasta que F2 lo implemente.

**Relocaciones**: `DT_RELR` (relocs empaquetadas) no la parsea el núcleo F4 —
en modo LD_SO la aplica ld.so en runtime y funciona (verificado); en modo
`SELF_RELOC` (no usado en esta integración ni probado sobre seL4) seguirían
sin soporte `DT_RELR`, `DTPMOD64`/`DTPOFF64`/`TLSDESC`, y los símbolos
versionados se resuelven por nombre ignorando versión. Símbolo débil
indefinido → 0, por diseño.

**Otras limitaciones funcionales (verificadas o por construcción)**:

- Solo están embebidas en el ramfs `libc.so.6` y `ld-linux-x86-64.so.2` (en
  `/lib/x86_64-linux-gnu` y `/lib64`). Otro `DT_NEEDED` no presente → F4 falla
  la precarga con `DYNL_ERR_FILE_NOT_FOUND` y el `execve` devuelve `ENOENT`
  (falla honesta, sin éxito fingido). Sin `/etc/ld.so.cache`: ld.so cae a los
  directorios trusted, que es donde está la copia embebida.
- `protect`/`mprotect` son no-op: texto/RELRO quedan escribibles (RWX). No
  hay enforcement de permisos de página en toda la personality F2.
- `AT_HWCAP=0` y sin vDSO (`AT_SYSINFO_EHDR` ausente): glibc usa ifuncs
  baseline y wrappers `syscall` (parcheados a `int 0xC8`); correcto, no óptimo.
- Región `mmap` del guest fija (`0x30000000..0x38000000`, cursor monotónico,
  `munmap` no lo retrocede): un proceso dinámico longevo con muchos
  `mmap/munmap` la agota → `ENOMEM`. `mmap` de fichero más allá de EOF se
  rellena con ceros en vez de `SIGBUS`.
- `brk`: tope F2 `brk_base+256MiB`; el gap de arena tras el main ET_DYN es de
  128 MiB (un heap `brk` mayor que eso pisaría la copia precargada contigua).
  La pila dinámica reservada es de 2 MiB (`prlimit64` reporta 8 MiB, como en
  F2); el crecimiento de pila se demanda pagina en la arena.
- No probado: `fork` de un proceso dinámico sin `exec` posterior, `execve`
  *desde* un proceso dinámico pescando otro dinámico, señales con entrega
  real (`rt_sigreturn`), hilos. El camino probado es el de la tarea:
  shell estática → `fork` → `execve` dinámico → banner → `exit_group`.
- `set_robust_list` (273) devuelve 0 con un log espurio preexistente de F2;
  `rseq` (334) se registra devolviendo 0 y `cpu_id=0` (1 CPU: suficiente para
  glibc, que arrancó y corrió).

## Artefactos y hashes (sha256)

| Artefacto | Ruta | Tamaño | sha256 |
|---|---|---|---|
| root-task integrado (boot final) | `/tmp/opencode/sel4-direct5/loader-int/dispatcher/out/root-task.elf` | 7850784 | `0b92c2a3b35038d9c2143d3a5e35e935ae93c5fe2e69cfa4827a1de7527eb349` |
| kernel seL4 prístino | `sel4-linux-integration/first-build/kernel-x86_64-pc99` | 1166352 | `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a` |
| log final | este dir., `qemu-loader-boot.log` (= sandbox `logs/boot3-final.log`) | 7054475 | `1b5564496c4a4a88a6cb8e795a1e356b19b0bbd78796e6d049a6c18ae722f320` |
| log ciclo 1 | este dir., `qemu-boot1.log` | 4941904 | `9068ac7cbd6f58748c7d204238ff699b5a4f76a1868cb939004eef5d8e7d1a40` |
| log ciclo 2 | este dir., `qemu-boot2.log` | 6672134 | `490a48f41aff7b4d13f0c9cb7ca2813ea453bfdd28b359d860c1216b2019bf63` |
| parche F2→integrado | `src/dynamic-loader/seL4-integration/f2-dynld-integration.patch` | 67230 | `667239e19ef0238835cf1d2c3e5a086589ab8a3cc9ec96a10812b3a283e1f494` |
| `hello_dyn` en rootfs | `/tmp/opencode/sel4-direct5/loader-int/work/rootfs/bin/hello_dyn` | 16048 | `5cc30b5f351e2a779caf549c22d88532164fe58560003c03f97caf6987dd99a9` |
| `uname_dyn` en rootfs | `…/work/rootfs/bin/uname_dyn` | 16152 | `74ae60e62a36a1384da680121ee2090f60cd2baef53dc4fc03d09e7d3d0ae9f2` |
| `hello_nopie` en rootfs | `…/work/rootfs/bin/hello_nopie` | 15968 | `9b90b5f995df45cdf51c74e5cead10187e5d7b86fc9f0e869d1b63a853316b80` |
| `libc.so.6` en rootfs | `…/work/rootfs/lib/x86_64-linux-gnu/libc.so.6` | 2125328 | `097407f53c91508039447fce0de01efeb60360abaa6508a47ec9023ff1d63514` |
| `ld-linux-x86-64.so.2` en rootfs | `…/work/rootfs/lib64/ld-linux-x86-64.so.2` | 236616 | `bc3a160bc03c5b3d03f8eefada00cc99cb9dee5b0c1057565551b667e087df64` |

Detalle completo (fuentes entregadas, logs, resultados de este archivo) en
`MANIFEST.txt` de este directorio. Logs de build por ciclo: `build1.log`
(ciclo 1), `build2.log` (ciclo 2), `build3.log` (final; solo recompiló el
adaptador). Comando de boot final (equivale a `make run` con PTY interactiva):

```sh
make -C src/dynamic-loader/seL4-integration ROOTFS=/tmp/opencode/sel4-direct5/loader-int/work/rootfs
python3 src/dynamic-loader/seL4-integration/src/drive_pty.py qemu-loader-boot.log
#  QEMU: -cpu Nehalem,-vme,+pdpe1gb,-xsave,…,-fsgsbase,…,enforce -smp 1 -m 3G
#        -kernel <kernel prístino> -initrd out/root-task.elf -serial pty
```
