# FF-FS — Firefox root filesystem desde disco virtio-blk en userspace

Track B: servir la clausura completa de Firefox (335 MiB de `/usr/lib/firefox`
+ las 89 librerías de `ldd libxul.so`) desde un disco virtio-blk read-only,
con un formato de imagen indexado simple y un driver en userspace dentro del
root task de seL4. Sin arrays C gigantes.

Resultado en este árbol: el guest seL4 lee `libxul.so` (191 973 944 B) y
`dependentlibs.list` del disco y verifica bytes/hashes contra verdad del
host. Evidencia: `evidence/final-vm4/fs/RESULT.md`.

## Contenido

| Archivo | Qué es |
|---|---|
| `ff-fs.patch` | Integración sobre `src/graphics-app/seL4-integration/dispatcher` (base booteada y verificada) |
| `ff-fs-fusion.patch` | La misma integración sobre `src/fusion-image/src` (aplica limpio y compila; no booteado) |
| `build_firefox_img.py` | Builder de `firefox.img` + manifest JSON + header C de verdad esperada |
| `run_qemu_fs.sh` | Build + boot QEMU (kernel prístino + virtio-blk) + verificación `FFFS PASS` |
| `guest/ffread.c` | Test estático del guest: open/read/lseek/fstat/stat + SHA-256 |
| `guest/sha256.c/.h` | SHA-256 mínimo sin dependencias |

## Formato de imagen (FF-FS v1)

Little endian, offsets absolutos en la imagen raw:

```text
0x000  header (512 B)
       magic[8]="FFFSIMG1" u32 version=1 u32 entry_size=512 u32 count
       u32 flags(bit0: payloads 4096-aligned) u64 index_offset=512
       u64 data_offset u64 image_size  (resto reservado a 0)
0x200  entry[count] (512 B c/u)
       char path[384]  (absoluto, NUL-padded)
       u64 offset  u64 size  u32 mode  u32 type=1(FILE)  u32 reserved
       u8 sha256[32]  (reservado hasta completar 512)
data_offset  payloads, cada archivo alineado a 4096 B
```

Caps del formato: 512 entradas máximo, paths de hasta 384 B en disco (el
dispatcher resuelve hasta 160 B), tamaño de archivo u32 (max 4 GiB).
`ff_fs.h` define las estructuras (con `_Static_assert` de tamaños) y la API
que `syscall_core.c` consume.

## Driver virtio-blk (legacy PCI, polling, read-only)

- Virtio 0.9.5 legacy: BAR0 I/O, `Queue PFN` (offset 0x08), sin IRQ: se
  sondea el *used ring*. QEMU: `-device virtio-blk-pci,disable-modern=on`
  (vendor `0x1af4`, device `0x1001`). Un dispositivo modern-only (`0x1042`,
  BAR de memoria) se detecta y se reporta como BLOCKED explícito.
- Descriptores DMA en frames RAM retypeados del untyped list del bootinfo,
  mapeados en el root vspace; direcciones físicas vía `PageGetAddress`.
- Layout del anillo: `avail = desc + 16*qsize`,
  `used = align(avail + 6 + 2*qsize, 4096)`. El dispositivo impone
  `qsize=256`, así que hacen falta **3 páginas físicamente contiguas**
  (desc/avail/used). `ff_alloc_queue_pages()` retypea páginas hasta hallar
  la corrida contigua.
- Peticiones de hasta 7 sectores (3584 B de payload por request, entran en
  una página junto al header de 16 B y el status byte).
- Sin IRQ, sin scatter-gather, sin escritura: solo `VIRTIO_BLK_T_IN`.

## Capa de archivos del dispatcher

`ff_register_nodes()` materializa un `ramnode` por archivo del índice (más
directorios padre sintetizados, porque la imagen solo lleva archivos). El
resto del file layer reutiliza los caminos existentes: `open/read/lseek/
stat/fstat` funcionan sin cambios; `read()` de un nodo con `ff_id` se
redirige a `ff_fs_pread()` en vez de leer de arrays embebidos.

### API para una integración mmap file-backed

```c
int ff_fs_ready(void);
int ff_fs_count(void);
int ff_fs_entry(int i, const char **path, uint64_t *size, uint32_t *mode);
int ff_fs_pread(uint32_t id, uint64_t off, void *buf, uint32_t len); /* id 0-based */
```

Para mmap file-backed (track ff-mmap): resolver el path con
`core_resolve_file()` → `node->ff_id - 1` → en el page fault, mapear un frame
en la ventana y llenarlo con `ff_fs_pread(id, page_off, window, 4096)`.
`plat_exec()` hoy rechaza ejecutables respaldados por disco con un log
explícito (`needs file-backed mmap/exec`) y devuelve `-2`.

## Build y reproducción

```bash
# en este repo (kernel prístino, sin sudo, sin descargas)
bash src/firefox-bringup/fs/run_qemu_fs.sh
```

Overrides: `WORK` (sandbox sin espacios, default
`/tmp/opencode/sel4-direct7/ff-fs`), `KERNEL`, `BASE_SRC`, `ROOTFS_SRC`,
`SKIP_BUILD=1`, `SKIP_IMG=1`, `TIMEOUT`.

El script: construye `firefox.img` → copia la base del dispatcher al sandbox →
aplica `ff-fs.patch` → compila el guest estático como `/init` → `make` el root
task → bootea QEMU con el disco read-only → espera `FFFS PASS`.

Kernel: `/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99`
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
(prístino, no se recompila ni parchea).

## Límites declarados

- El disco es de solo lectura; no hay bloques de escritura.
- El índice vive en RAM del root task (512 entradas máx.); los payloads,
  nunca.
- Solo legacy PCI. Modern-only no está implementado (se documenta el
  bloqueo con BAR/device id).
- `ff_fs_pread` es síncrono y hace polling; sin IRQ no hay solapamiento.
- La integración en W1 requiere además el bloque de helpers PCI/IOPort y
  vspace que W1 no tiene (ver abajo).
