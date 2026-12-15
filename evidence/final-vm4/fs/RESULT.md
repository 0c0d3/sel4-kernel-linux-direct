# RESULT — FF-FS: Firefox rootfs desde disco virtio-blk (userspace) sobre seL4

## Veredicto

**PASS.** El guest seL4 leyó `libxul.so` (191 973 944 B) y `dependentlibs.list`
desde un disco virtio-blk read-only servido por el root task en userspace, y
verificó bytes y SHA-256 de los rangos contra verdad del host:

- ELF header (64 B @ 0): `dcdbcdda…4140` ✔
- 1 MiB @ offset 100 MiB: `9fd151eb…f551` ✔
- 777 B desalineados @ 100 MiB + 12345: `e90eef29…98b1` ✔
- `dependentlibs.list` (189 B): `621f575e…d173` ✔, primera línea `libnspr4.so`
- `fstat`/`stat` de libxul: tamaño `191973944` ✔

Serial del boot final: `FFFS PASS`. Sin arrays C gigantes (la imagen de 370 MiB
vive en el disco; en RAM del root task solo está el índice de 134 entradas).
Kernel prístino intacto (`cfefdf28…`). Sin GIF (no se generó ninguno).

## 1. Entorno y comando

- Host: QEMU 8.2.2, gcc 13.3.0, sin sudo/apt/descargas.
- Sandbox: `/tmp/opencode/sel4-direct7/ff-fs` (sin espacios).
- Kernel: `/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99`
  sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.
- Un solo QEMU por corrida; boot timeout 240 s.

```bash
# reproducción completa (build de imagen, guest, root task y boot)
bash src/firefox-bringup/fs/run_qemu_fs.sh
# comando QEMU exacto: evidence/final-vm4/fs/boot-command.txt
```

## 2. Imagen del disco

`build_firefox_img.py` empaqueta `/usr/lib/firefox` completo más la clausura
de 89 objetos de `ldd libxul.so` con paths canónicos (`/usr/lib/firefox/...`,
`/lib/x86_64-linux-gnu/...`).

| Dato | Valor |
|---|---|
| Tamaño | **387 682 304 B (369,7 MiB)**, capacidad virtio 757 192 sectores |
| sha256 | **`bb5d278948587e920c635e0174cb08f45293e069d74b2b3d6e4068c35a79a51e`** |
| Entradas | **134** (58 archivos del árbol Firefox + clausura única) |
| Clausura ldd | **89** objetos |
| data_offset | 69 632 (header 512 + índice 134×512, alineado a 4096) |
| Manifest | `evidence/final-vm4/fs/firefox.manifest.json` (tamaño/sha256/offset por archivo) |

El mismo builder corrido dos veces en directorios distintos produjo el mismo
sha256 de imagen (reproducible). Formato y caps: ver `README.md` del track.

## 3. Driver virtio-blk (userspace, legacy, polling, read-only)

- PCI `1af4:1001` (QEMU `-device virtio-blk-pci,disable-modern=on`), BAR0 I/O
  `0xc001`; se usa el I/O port cap [0xc000,0xc03f] emitido por el root task.
- Virtio legacy 0.9.5: `Queue PFN`, sin IRQ (`used ring` por polling con
  `__sync_synchronize` + barriers), peticiones `VIRTIO_BLK_T_IN` de hasta 7
  sectores, descriptores DMA en páginas RAM del untyped list, PAs vía
  `PageGetAddress`, mapeadas en el root vspace.
- `qsize` que impone el dispositivo: **256**. Layout real:
  `avail = desc + 4096`, `used = align(avail + 6 + 512, 4096) = desc + 8192`
  → **3 páginas físicamente contiguas** (`ff_alloc_queue_pages`).
- Sin IRQ, sin scatter-gather, sin escritura. Dispositivo modern-only
  (`0x1042`) se detecta y se reporta como BLOCKED explícito.

## 4. Capa de archivos

`ff_register_nodes()` materializa un `ramnode` por archivo del índice y
sintetiza los directorios padre (`NODE_DIR 0755`), porque la imagen solo lleva
archivos. `open/read/lseek/stat/fstat` reutilizan el file layer existente;
`read()` de nodos con `ff_id` se redirige a `ff_fs_pread()`.

API para mmap file-backed (no implementado en este track):

```c
int ff_fs_pread(uint32_t id, uint64_t off, void *buf, uint32_t len);
int ff_fs_entry(int i, const char **path, uint64_t *size, uint32_t *mode);
```

El page fault mapearía un frame en la ventana y lo llenaría con
`ff_fs_pread(id, page_off, window, 4096)`. `plat_exec()` de un ejecutable
respaldado por disco hoy devuelve `-2` con log explícito
(`needs file-backed mmap/exec`).

## 5. Salida del guest (boot3, verbatim)

```text
[fffs] PCI 03:00 vendor=1af4 device=1001 class=010000 BAR0=0000c001
[fffs] queue0 device size=256 (legacy: read-only)
[fffs] queue qsize=256 pages=3 desc pa=105000 va=9500001000 avail_off=4096 used_off=8192 used pa=107000 va=9500003000
[fffs] capacity sectors=757192 bytes=387682304
[fffs] image header magic=FFFSIMG1 version=1 entry_size=512 count=134 flags=1 index_off=512 data_off=69632 size=387682304
[fffs] index parsed: 134/134 files, 387341445 payload bytes
[fffs] READY (legacy virtio-blk, polling, read-only) entries=134 image=387682304 bytes
[core] ff nodes=134 (disk-backed files + synthesized dirs, no embedded arrays)
FFFS open  /usr/lib/firefox/libxul.so fd=3
FFFS OK   libxul.fstat.size      191973944
FFFS OK   libxul.elfhdr bytes match host truth
FFFS OK   libxul.elfhdr sha256 matches host truth
FFFS libxul.1M  off=104857600 len=1048576 sha256=9fd151eb50666363fd1c547ad43dfa5c577bba0c5f6d3c1e4e14932f0aeff551
FFFS OK   libxul.1M  sha256 matches host truth
FFFS libxul.unalign off=104869945 len=777 sha256=e90eef294c98f173dc864d036f4144c17c9e832f5cceec6b5131366b7b6f98b1
FFFS OK   libxul.unalign sha256 matches host truth
FFFS OK   libxul.stat.size       191973944
FFFS open  /usr/lib/firefox/dependentlibs.list fd=3
FFFS OK   deplist.size           189
FFFS deplist    off=0 len=189 sha256=621f575eaaf819dd0b18976c6a8a94d1caae95a9c748f4c9058a052395a4d173
FFFS OK   deplist    sha256 matches host truth
FFFS deplist.firstline libnspr4.so
FFFS PASS
```

## 6. Ciclos de boot y tabla error → fix (5 de 10 usados)

| # | Log | Resultado | Error | Diagnóstico | Fix |
|---|---|---|---|---|---|
| 1 | `boot1-ioerr-ring-layout.log` | FAIL | `virtio request error sector=0 nsec=1 status=01`; `BLOCKED: cannot read image header` | qsize legacy=256: `used` está en `desc+8192`, pero el driver asumía 2 páginas y usaba `desc+4096`, que además era la página de request → IOERR | `ff_alloc_queue_pages()` con corrida contigua de `f(qsize)` páginas; `used = desc + align(16*qsize+6+2*qsize, 4096)`; no escribir `QueueNum` (read-only en legacy) |
| 1-2 | idem | ruido | spam `Untyped Retype: Insufficient memory` | `alloc_object` reintentaba untyped llenos en cada allocación | flag `exhausted` + segunda pasada global al agotar todos |
| 2 | `boot2-enoent-missing-dirs.log` | FAIL | `open(/usr/lib/firefox/libxul.so) errno=2` con índice parseado 134/134 | `resolve_rec` exige directorios padre; la imagen solo lleva archivos y `usr/lib/firefox` no existía como nodo | `ff_register_nodes()` sintetiza directorios padre `NODE_DIR 0755` |
| 3 | `boot3-pass.log` | **PASS** | — | — | — |
| 4 | `boot4-repro-pass.log` | **PASS** | — | rebuild limpio desde `ff-fs.patch` sobre el dispatcher base en sandbox nuevo | verifica que el parche entregado es completo y reproducible |
| 5 | `boot5-delivered-script-pass.log` | **PASS** | — | `bash src/firefox-bringup/fs/run_qemu_fs.sh` desde el repo, sandbox nuevo (build completo + boot) | valida el entregable exacto (5 de 10 boots) |

Portabilidad: `ff-fs-fusion.patch` aplica limpio sobre `src/fusion-image/src`
(`patch --dry-run`, rc=0) y compila el root task de fusión en sandbox
(`root-task.elf` 9 553 312 B); **no se booteó** en fusión. En W1 el parche no
aplica directo porque ese dispatcher no trae los helpers PCI/IOPort/vspace
(`issue_ioport_range`, `io_*c`, `page_get_addr`, `pci_*`): hay que portarlos
junto con el driver (ver README y §8).

## 7. Hashes

Todos en `evidence/final-vm4/fs/hashes.txt`. Clave:

- kernel: `cfefdf28…f50a` (prístino, sin cambios)
- `firefox.img`: `bb5d2789…a51e` (387 682 304 B)
- `libxul.so` host: `6e13445d…01f4` (sha256 completo en el índice/manifest; **no** se verifica entero en cada lectura)
- `dependentlibs.list` host: `621f575e…d173`
- root task boot3: `daae9f85…4ab1`; rebuild limpio boot4: `af1ff106…cc14`
- `ff-fs.patch`: `66b2665a…e280`

## 8. Límites declarados

- Solo virtio legacy PCI (modern-only no implementado; se reporta device/BAR).
- Disco read-only; polling sin IRQ; una petición en vuelo.
- Índice en RAM: máx. 512 entradas; paths resueltos ≤160 B; tamaño de archivo u32.
- El sha256 por archivo está en el índice/manifest pero el driver no lo valida
  en cada lectura (el guest valida los rangos que lee).
- mmap/exec file-backed queda para el track ff-mmap (interfaz documentada).
- Port a W1: el dispatcher de W1 no trae el bloque de helpers PCI/IOPort y
  vspace (`issue_ioport_range`, `io_*c`, `page_get_addr`, `pci_*`); hay que
  llevarlo junto con el driver. Fusión ya los tiene.
