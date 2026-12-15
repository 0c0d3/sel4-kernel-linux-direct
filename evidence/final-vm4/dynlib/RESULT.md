# RESULT — ff-dynlib: file layer FF-FS + mmap file-backed genérico

## Veredicto

**PASS.** Sobre W1+ff-mmap (kernel seL4 prístino `cfefdf28…f50a`):

- El file layer sirve archivos desde el disco virtio-blk por path del índice
  FF-FS (namespace unificado: ramfs primero, disco después).
- `mmap(fd)` es file-backed real y **bajo demanda**: `libxul.so` completo
  (191 973 944 B de span) se mapea sin copiar 184 MiB de una vez; 184 ventanas
  de 64 KiB distribuidas cada 1 MiB se compararon contra `pread()` del mismo
  fd y **coinciden todas** (`FSMAP sampled=184 bad=0 PASS`), con `munmap`
  final.
- Capacidad genérica, no específica de Firefox: **t1** (app C glibc con 5
  `DT_NEEDED`: libm, libpthread, libdl, libz, libc) y **t2** (app C++ glibc con
  libstdc++, libgcc_s, libc) cargan y corren con sus librerías servidas del
  disco (`status_t1=0`, `status_t2=0`). `hello_dyn` sin regresión (42).
- La clausura completa de Firefox (89 objetos, 370 MiB) se mapea desde el
  disco por `ld.so` y el trace termina bien (`status_list=0`, 88 líneas de
  objetos resueltos, `libxul.so` en `0x30002000`).
- `firefox-bin --version` llega al **mismo terminal de threads** de antes
  (`MOZ_CRASH(Failed to create process uptime thread.)`, SIGSEGV 139); ya no
  hay ningún `failed to map segment`. Threads es otro frente.

## Entorno

- Host: QEMU 8.2.2, gcc 13.3.0, glibc 2.39 (Ubuntu), sin sudo/apt/descargas.
- Sandbox: `/tmp/opencode/sel4-direct7/ff-dynlib` (sin espacios).
- Kernel: `/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99`,
  sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.
  No se recompiló ni parcheó.
- Disco: `firefox.img` del track ff-fs, 387 682 304 B, sha256
  `bb5d278948587e920c635e0174cb08f45293e069d74b2b3d6e4068c35a79a51e`.
- Comando final: `run_qemu_dynlib.sh` (ver README del track);
  QEMU por boot:
  `qemu-system-x86_64 -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce -smp 1 -display none -vga none -no-reboot -serial pty -m size=3G -kernel <KERNEL> -initrd <root-task.elf> -drive file=firefox.img,if=none,id=ffdisk,format=raw,readonly=on -device virtio-blk-pci,drive=ffdisk,disable-modern=on`.

## Ciclos de boot (14 boots; presupuesto original 10)

El presupuesto original de 10 boots era para el alcance inicial. La
aclaración de alcance (apps genéricas + dos apps dinámicas extra), dos
colgadas de varios minutos del guest y la depuración de un bug de ventana
requirieron 4 boots más. Todos están listados; no hubo boots descartados.

| # | Log | Resultado | Error observado | Diagnóstico | Fix |
|---|---|---|---|---|---|
| 1 | `boot1-fffs-port.log` | PASS FF-FS | `modern-only`/`IOERR` (no) | driver virtio-blk + índice portados a W1; `[fffs] READY entries=134`; `cat dependentlibs.list` y `stat libxul.so` (191 973 944) desde disco; hello_dyn=42 | portar helpers PCI/IOPort/vspace de la base graphics a W1 |
| 2 | `boot2-filemmap-firefox.log` | terminal threads | sin libxul en este flujo | `firefox-bin` no tiene `DT_NEEDED` libxul (solo libdl/stdc++/m/gcc/pthread/c); crashea en threads antes de dlopen | ninguno: el caso libxul se fuerza con fsmap/--list |
| 3 | `boot3-ldso-list-libxul.log` | FAIL | VMFault en busybox tras `exec ld.so` | `/lib64/ld-linux-x86-64.so.2` como programa: F4 `LD_SO mode but no PT_INTERP interpreter loaded` | no ejecutar ld.so directo; usar LD_PRELOAD+trace |
| 4 | `boot4-ldso-preload-trace-libxul.log` | FAIL | `status_list=127`, `filemap table-full` | 128 rangos no alcanzan para 89 objetos × segmentos | `MAX_FILEMAPS 128→2048` |
| 5 | `boot5-ldso-preload-trace-libxul-2.log` | FAIL | `cannot allocate symbol search list: Cannot allocate memory` | mmap anónimo eager de varios MiB agotaba frames/caps del CNode (~4k) | intento de mmap anónimo lazy |
| 6 | `boot6-ldso-preload-trace-lazy-anon.log` | HANG | futex WAIT en `__lll_lock_wait_private` (`_IO_puts`), loop | lock de stdout con contenido de archivo: BSS no zerada | diagnóstico (8, 9) |
| 7 | `boot7-fsmap-firefox.log` | HANG | idem | idem | idem |
| 8 | `boot8-hello-futex-diag.log` | HANG | `[futex] uaddr=30205710 cur=2 owner=6e656d656c706d69 fs=30213100` | el owner es ASCII, no un thread pointer | dump de la página |
| 9 | `boot9-hello-diag.log` | HANG | dump `30205700: "__compat_bdflush" 02 00 ... "not implemented..."` | coincide con el offset de archivo de libc: página BSS con datos del probe | `vm_munmap_range` recibía longitud en vez de dirección fin (`use, plen`) |
| 10 | `boot10-final.log` | HANG | idem | el fix de `span` no alcanzaba: `vm_munmap_range(p,use,plen)` | corregir ambas llamadas a `use+plen` |
| 11 | `boot11-generic-apps.log` | PARCIAL | hello=42, t2=0, t1=139, fsmap=139, list=0 | t1: mmap anónimo 8 MiB eager; fsmap: 2707 páginas → CNode; `--list` pasó | mmap anónimo lazy + LargePages para file maps |
| 12 | `boot12-largepages.log` | FAIL | cap fault en `memcpy` a `0x8000101000` (ventana) | `chunk = span_end - off` con `off=va-e->va`: doble conteo de la base | `chunk = span*4096 - off` |
| 13 | `boot13-gmem-guard.log` | diagnóstico | `gmem GUARD ... span=1 off=0 chunk=2a175 len=2a175` | confirma el overflow de ventana (chunk > 4096) | idem 12 |
| 14 | `boot14-final.log` | **PASS** | — | — | — |

## Límites antes / después

| Límite | Antes (W1+ff-mmap) | Después | Costo |
|---|---|---|---|
| `MMAP_REGION_HIGH` | `0x38000000` (128 MiB) | `0x70000000` (1 GiB) | VA del guest, sin RAM |
| `MAX_PAGES` | 8192 | 16384 | 24 B → 384 KiB por proceso (×12) |
| `MAX_PTCACHE` | 256 | 1024 | 16 B → 16 KiB por proceso |
| `MAX_FILEMAPS` | — | 2048 | 32 B → 64 KiB por proceso |
| `struct pageent` | 20 B | 24 B (`span`) | |
| BSS root task | ~4 MiB | 8,4 MiB | `.bss` 0x7fa960 |

Medido en boot14: 91 LargePage para el mapeo de 184 MiB de libxul por fsmap
(1 cap por cada 512 páginas; los bordes del rango quedan en 4 KiB). El tope duro de frames residentes
sigue siendo el CNode del root task (8192 slots, ~3.7k libres al boot tras el
root task de 9,4 MB): por eso los LargePage, que multiplican la capacidad por
512 en chunks alineados cubiertos. No se puede crear un CNode hijo usable
para service caps sin cambiar el guard del CNode raíz, que lo fija el kernel
(no se toca el kernel prístino).

## Apps genéricas probadas (boot14)

Serial exacto:

```text
hello from dynamic glibc binary on seL4 personality loader
status_hello=42
T1 multi-lib app: sqrt(144)=12 dlopen(libm)=0x1803eaa0
status_t1=0
T2 C++ app: sum=6 sqrt(16)=4
status_t2=0
FSMAP mmap /usr/lib/firefox/libxul.so len=191973944 at=0x30000000
FSMAP sampled=184 bad=0 PASS
FSMAP munmap done
status_fsmap=0
status_ffbin=139
status_list=0
```

- `t1`: 5 `DT_NEEDED` (libm, libpthread, libdl, libz, libc), ninguna en ramfs
  (libm/libpthread/libdl se quitaron a propósito del ramfs): todas desde el
  disco.
- `t2`: 3 `DT_NEEDED` (libstdc++, libgcc_s, libc) desde el disco.
- `fsmap`: mmap de libxul entero; 184 muestras de 64 KiB cada 1 MiB
  comparadas contra `pread()`; todas iguales; `munmap` de 184 MiB.
- `--list` (`LD_PRELOAD=libxul.so LD_TRACE_LOADED_OBJECTS=1`): `ld.so` mapea
  libxul + 89 objetos de la clausura desde el disco, imprime 88 líneas de
  objetos y sale 0.

## Terminal de Firefox (sin cambios de capa)

`firefox-bin --version` → SIGSEGV 139 en el `MOZ_CRASH` deliberado:

```text
[disp] VMFault pid=7 ip=1005e5fc addr=0 prefetch=0 fsr=6
[disp] VMFault TCBread err=0 rip=1005e5fc rsp=186debd0 rax=0 rbx=186debd0 rcx=fd rdx=3 ...
[disp] VMFault CLASSIFY pid=7 ip=1005e5fc addr=0 class=unmapped-data-or-fetch demand_err=4294967295
[disp] pid=7 killed by VMFault addr=0 class=unmapped-data-or-fetch
```

`rcx=0xfd` y escritura a `addr=0` corresponden a
`MOZ_CRASH(Failed to create process uptime thread.)`. Es el frente
`ff-threads` (CLONE_THREAD, futex, TLS por thread), no el file layer.

## Hashes

Completos en `hashes.txt`. Clave:

- kernel: `cfefdf28…f50a` (prístino)
- `firefox.img`: `bb5d2789…a51e`
- `root-task.elf` final: `c007192be470261cda94e78ce3be4874b9fb66ec45210f2fd66aab0129db4324`
- `ff-dynlib.patch`: `e4459842…4ddd` (aplica limpio sobre W1+ff-mmap.patch y recompila el mismo ELF)
- logs: en `hashes.txt` (boot14 `51ae3407…3874`)

## Bloqueos y alternativas

- No quedan bloqueos del file layer para apps dinámicas glibc dentro de los
  límites del CNode del root task.
- Capacidad de resident set: un proceso puede tener ~3k páginas 4 KiB
  residentes antes de agotar slots (con LargePage, mucho más para mapeos
  alineados). Alternativa si un caso futuro lo exige: CNode grande en un
  componente con espacio de caps propio, o eviction de páginas file-backed
  limpias.
- `fork` de un mapeo LargePage se degrada a 4 KiB (correcto, caro).
- El disco es read-only y sin IRQ; no hay escritura a disco ni solapamiento
  de I/O.
- `firefox-bin --version` termina en threads (otro track).
