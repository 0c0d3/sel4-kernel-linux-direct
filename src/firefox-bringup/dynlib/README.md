# ff-dynlib — file layer FF-FS + mmap file-backed genérico

Track E: el file layer del dispatcher sirve archivos desde el disco
virtio-blk (índice FF-FS) y el `mmap` del guest es file-backed real
(páginas bajo demanda desde el disco). El objetivo es **genérico**: cualquier
binario dinámico glibc (ET_DYN o ET_EXEC+PT_INTERP) con su clausura de
librerías en el disco se carga igual. Firefox (`libxul.so`, 184 MiB, 49
`DT_NEEDED`) es solo el caso de estrés.

Base: W1 (`src/dynamic-loader/seL4-integration/`) + el fix `ff-mmap.patch`
(precarga mínima en LD_SO). `ff-dynlib.patch` aplica limpio sobre esa base y
recompila byte-idéntico (sha256 del `root-task.elf` verificado).

## Contenido

| Archivo | Qué es |
|---|---|
| `ff-dynlib.patch` | Integración completa sobre W1+ff-mmap (5 archivos: `ff_fs.h` nuevo, `root_main.c`, `syscall_core.{c,h}`, `gen_ramfs.py`) |
| `fsmap.c` | Test estático del guest: mapea `libxul.so` entero (184 MiB) con `mmap(fd)`, compara 64 KiB cada 1 MiB contra `pread()` del mismo fd (ambos del disco) y `munmap`. Imprime `FSMAP sampled=N bad=0 PASS` |
| `t1.c` | App glibc genérica: 5 `DT_NEEDED` (libm, libpthread, libdl, libz, libc), todas servidas del disco |
| `t2.cpp` | App C++ glibc genérica: libstdc++, libgcc_s, libc (del disco) |
| `drive_dynlib.py` | Driver de la shell por PTY serie (QEMU con disco virtio-blk) |
| `run_qemu_dynlib.sh` | Build + boot + verificación de la milestone |

## Diseño

### Namespace unificado
`node_lookup_raw()` busca primero en el ramfs embebido y después en los nodos
FF-FS (materializados uno por archivo del índice al boot; los directorios
padre se sintetizan). `open/stat/lseek/read` no cambian: `read()` de un nodo
con `ff_id` se redirige a `ff_fs_pread()`.

### mmap file-backed
- `mmap(fd)` de un archivo FF-FS registra un **rango** `[start,end)` con
  `(ff_id, file_off)` en `p->filemaps[]`; no asigna frames.
- En el fault, `vm_map_file_page()` lee el offset de imagen con
  `ff_fs_pread()` dentro de un frame nuevo y lo mapea.
- Chunks de 2 MiB completamente cubiertos por un rango usan un **LargePage**
  de seL4 (1 cap por 512 páginas). Bordes y rangos partidos usan páginas de
  4 KiB.
- `munmap` recorta/parte rangos y desmapea. Si un `munmap` parte un
  LargePage, se **demota**: se copia su contenido a páginas de 4 KiB de las
  partes que siguen mapeadas (conserva escrituras privadas del guest).
- `MAP_FIXED` primero desmapea el rango pedido.
- `fork` copia los rangos y las páginas (un LargePage se copia en 4 KiB al
  hijo; correcto, no óptimo).

### Límites

| Límite | Antes (W1+ff-mmap) | Ahora | Nota |
|---|---|---|---|
| `MMAP_REGION_HIGH` | `0x38000000` (128 MiB desde `0x30000000`) | `0x70000000` (1 GiB) | la clausura de libxul es 370 MiB |
| `MAX_PAGES` (registro por proceso) | 8192 | 16384 | 24 B/entrada = 384 KiB/proc |
| `MAX_PTCACHE` | 256 | 1024 | 16 B/entrada = 16 KiB/proc |
| `MAX_FILEMAPS` | — | 2048 | 32 B/rango = 64 KiB/proc |
| `struct pageent` | 20 B | 24 B (`span`) | |
| BSS del root task | ~4 MiB | 8,4 MiB | 12 procesos |

El tope real de frames residentes por proceso sigue siendo el CNode del root
task (~4k slots libres): los LargePage multiplican ×512 la capacidad de un
mapeo bien alineado. Es un límite del kernel prístino, no del file layer.

### Disco

`firefox.img` (FF-FS v1, 387 682 304 B, sha256 `bb5d2789…a51e`) se genera con
`../fs/build_firefox_img.py` del track ff-fs. QEMU:

```text
-drive file=firefox.img,if=none,id=ffdisk,format=raw,readonly=on
-device virtio-blk-pci,drive=ffdisk,disable-modern=on
```

Kernel: `/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99`
(prístino, sha256 `cfefdf28…f50a`).

## Build y run

```bash
bash src/firefox-bringup/dynlib/run_qemu_dynlib.sh
```

Overrides: `WORK` (sandbox sin espacios, default
`/tmp/opencode/sel4-direct7/ff-dynlib`), `KERNEL`, `BASE_SRC`, `B1_ROOTFS`,
`FF_IMG`, `TIMEOUT`, `SKIP_BUILD=1`, `SKIP_ROOTFS=1`.

Resultado del boot final (evidencia completa en
`evidence/final-vm4/dynlib/RESULT.md`):

```text
status_hello=42
T1 multi-lib app: sqrt(144)=12 dlopen(libm)=0x1803eaa0   status_t1=0
T2 C++ app: sum=6 sqrt(16)=4                             status_t2=0
FSMAP sampled=184 bad=0 PASS                             status_fsmap=0
firefox-bin --version                                    status_ffbin=139 (threads)
ld.so trace de libxul + clausura                          status_list=0
```

## Límites declarados

- Disco de solo lectura; sin IRQ (polling); una petición virtio en vuelo.
- Solo virtio-blk legacy PCI (`disable-modern=on`).
- El registro de páginas y los frames viven en el root task; sin swap.
- `fork` de un mapeo LargePage se degrada a 4 KiB (correcto, caro).
- Sin `mremap`/`madvise`/`msync` (el mmap es MAP_PRIVATE, nunca se escribe
  al disco).
