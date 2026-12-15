# ff-assert — RESULT: `PT_Map` bloqueado por una LargePage anónima (assert de libxul al arrancar Firefox)

## Veredicto

**Causa raíz identificada, corregida y validada.** El terminal heredado de
ff-plt (`MOZ_RELEASE_ASSERT(result.isOk())` en libxul, `ip=0x51270e7a`) era el
fallo del mapeo `MAP_SHARED` de `/dev/shm/org.mozilla.ipc.4.1`: el dispatcher no
podía instalar la PageTable (PT) en `0x100e00000` porque ese PD slot ya estaba
ocupado por una **LargePage anónima de 2 MiB** que el propio dispatcher había
promovido al primer fault de un stack de thread en ese chunk. seL4 devuelve
`seL4_DeleteFirst` (8) al mapear un objeto menor sobre uno mayor ya mapeado.

Con el fix (demotar la LargePage y reintentar la PT dentro de `ensure_tables`),
el mapeo del shm sucede y **el assert desaparece en los boots 2 y 3**. Boot 2
(sonda): Firefox corre 30 min sin crash hasta el timeout del driver. Boot 3
(artefacto exacto): shm mapeado, 0 errores `PT_Map`, y un crash **posterior y
distinto** en la fase de thrash de swap (techo estructural de CNode ya
documentado), no relacionado con este camino.

## Terminal heredado (reproducido, boot 1)

```
[open] pid=4 path=/dev/shm/org.mozilla.ipc.4.1 -> 27
[open] pid=4 path=/dev/shm/org.mozilla.ipc.4.1 -> 29
[mmap-t] pid=4 addr=0 len=b6 prot=3 flags=1 fd=27 off=0
[disp] PT_Map err=8 pt=4890 pd=4688 vaddr=100e00000 va=100efd000 npt=59
[shm] guest map err=4294966788 va=100efd000
[disp] VMFault pid=4 tid=4 ip=51270e7a addr=0 prefetch=0 fsr=6 ...
[disp] MOZ_CRASH reason (pid=4): MOZ_RELEASE_ASSERT(result.isOk())
[disp] pid=4 killed by VMFault addr=0 class=unmapped-data-or-fetch
ff-rc=139
```

## Ubicación exacta del assert

- `ip=0x51270e7a`; bias de libxul `0x4c800000` (del filemap
  `a=4c800000 b=b7bd000 off=0 file=usr/lib/firefox/libxul.so`) →
  **vaddr `0x4a70e7a`**.
- Instrucción: `4a70e7a: 48 89 08 mov %rcx,(%rax)` con `rax=0` (write nulo
  intencional del `MOZ_CRASH`); antes guarda el puntero del mensaje en el
  global `0xb61cdb0`.
- Cadena en `.rodata` `0xd3349d`: `MOZ_RELEASE_ASSERT(result.isOk())`.
  Vecinas en la misma función (FDE `0x4a6f250..0x4a71187`):
  `0xed6ecb` `MOZ_RELEASE_ASSERT(GetHeader().mMagic == kSharedStringMapMagic)`
  y `0xd1214d` `MOZ_RELEASE_ASSERT(mapping.IsValid())`: es el mapeo de la
  memoria compartida del `SharedStringMap`, no un assert de datos.
- El libxul del guest es byte a byte el del host
  (`sha256 6e13445d8c5dd1844f529318ecaac5ab79846dfd519dfebf3b36cb02bc7d01f4`,
  verificado contra `firefox.manifest.json`).

## Causa raíz (con evidencia del boot 1)

Sonda pasiva en `ensure_tables` (log `assert-boot-1-ptprobe.log`):

```
[disp] anon LARGE pid=4 va=100e00000 (n=38)
...
[disp] PT_Map err=8 pt=4890 pd=4688 vaddr=100e00000 va=100efd000 npt=59
[pt] occupant va=100e00000 span=512 kind=6 mapped=1 cap=5864 age=171
[pt] near i=55 key=100000800 cap=4689 used=1
[pt] near i=56 key=100000801 cap=4829 used=1
[pt] near i=57 key=100000803 cap=5070 used=1
[pt] near i=58 key=100000804 cap=5653 used=1
[shm] guest map err=4294966788 va=100efd000
```

- `kind=6` = `PG_ZERO` (anónima), `span=512`, `mapped=1`: la LargePage cubre los
  2 MiB del chunk, incluida `0x100efd000` pedida por la vista shm.
- El `ptcache` no perdió nada: nunca hubo PT para `pd_idx=7` (las cercanas son
  `pd_idx` 0,1,3,4). El chunk se promovió antes de cualquier mapeo 4K allí.
- `-508` = `-500 - 8`: el error de `ensure_tables` propagado por
  `page_map_guest` hasta `vm_mmap_shared_shm`.
- seL4: `X86PageTable_Map` sobre un PD slot ocupado devuelve
  `seL4_DeleteFirst`; la semántica está confirmada por la suite seL4 del
  proyecto (`second-build/src/tests/pagetables.c`: `Page_Map` de una sección
  sobre una supersección → `seL4_DeleteFirst`) y por el string del kernel
  `X86PageTable: Page table is already mapped to a page directory.`

## Fix (`ff-assert.patch`, contra ff-page+ff-plt)

En `ensure_tables()`: si `PT_Map` devuelve `DeleteFirst` y `find_page()` da una
entrada con `span > 1` que cubre la dirección, demotar la LargePage con
`vm_demote_large()` (el mismo mecanismo que usa `munmap`) y reintentar la PT.
Si el demote no pudo continuar (presión de ventana/slots), se restaura la
LargePage y se propaga el error original, sin degradar el chunk. Si el demote
ya instaló la PT a través de sus propios page maps, se reutiliza la entrada del
`ptcache` y se libera la PT redundante.

El demote materializa solo páginas no cero (las cero quedan como huecos):
en el boot 2, `kept=9 skipped=0 holes=503`.

## Tabla ciclo / hipótesis / fix / terminal

| # | log | hipótesis | fix | terminal |
|---|---|---|---|---|
| 1 | `assert-boot-1-ptprobe.log` | reproducir el terminal heredado y averiguar el ocupante del PD slot | sonda pasiva (ocupante de `find_page`, entradas `ptcache` cercanas, cada `anon LARGE`/`PT MAP`) | mismo `ip=51270e7a`; `PT_Map err=8`; ocupante = LargePage anónima `span=512 kind=6 mapped=1` en `0x100e00000` |
| 2 | `assert-boot-2-ptdemote.log` | si se demota la LargePage antes de instalar la PT, la vista shm se mapea y el assert desaparece | demote + retry en `ensure_tables` | **sin crash**: `PT_Map blocked ... demoting`, `filemap demote base=100e00000 kept=9 holes=503`, `[mmap] SHARED ... -> 100efd000/100efe000`; corre 30 min (21109 líneas) hasta el timeout del driver, vivo en thrash de swap |
| 3 | `assert-boot-3-cleanfix.log` | validar el artefacto exacto entregado (fix sin sonda) | ninguna (build `cleanfix` = fuente idéntica al patch) | shm mapeado (líneas 9257/9259), **0 `PT_Map err`**; crash posterior en thrash: `ip=ffe2a4c0 addr=0 tid=122` (razón vacía), `npages=20443 swap=1709 free_n=0` |

Hipótesis descartadas con evidencia:

| Hipótesis | Predicción falsable | Resultado |
|---|---|---|
| PT perdida del `ptcache` | habría entrada `key=100000807` o una PT huérfana | **Descartada**: el ocupante es una LargePage (`span=512`); no hay entrada 807; las PTs cercanas son `pd_idx` 0,1,3,4 |
| Falta `/dev/shm` o falla el `open` | `open`/`mmap` fallarían antes | **Descartada**: `open` OK (fd 27/29), `mmap-t` OK; falla el mapeo de la vista (`PT_Map`) |
| `errno`/retorno de syscall mal devuelto | el guest vería un errno raro | **Descartada**: el fallo es interno del dispatcher (`ensure_tables`) durante `mmap(SHARED)`; el guest ni llega a verlo (assert antes) |
| seccomp/unshare/TLS/fonts/perfil | correlación con syscalls previas al assert | **Descartada**: las últimas syscalls son `open`/`mmap` del shm del crash reporter; el assert es de mapeo (`mapping.IsValid()`/`result.isOk()` en la misma función) |

## Entorno

- Kernel seL4 prístino `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
  (no recompilado ni parcheado; verificado con sha256).
- Host: QEMU 8.2.2, gcc 13.3.0, glibc 2.39 (Ubuntu 24.04).
- Sandbox: `/tmp/opencode/sel4-direct7/ff-assert` (sin espacios), un QEMU por vez.
- Base: `ff-page.patch` (`b21e3120…`) + `ff-plt.patch` (`30c6ce15…`).
- Imagen del guest: `/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img`
  (virtio-blk `readonly=on`).
- Sin sudo/apt/descargas/reboot; sin GIF.

## Artefactos

- `src/firefox-bringup/assert/ff-assert.patch` — fix mínimo contra
  ff-page+ff-plt (aplica limpio verificado; compila; reconstruye exactamente
  la fuente del boot 3).
- `src/firefox-bringup/assert/README.md`.
- `evidence/final-vm4/assert/` — este RESULT, `hashes.txt` y los logs
  completos de los 3 boots.

## Limitaciones

- El swap arena es de RAM (512 MiB); el techo estructural sigue siendo el
  CNode raíz de 13 bits (boot 3 muere en thrash con `alloc_object NO-SLOT` /
  `free_n=0`, crash posterior ajeno al mapeo PT y no reproducido en el boot 2).
- Caso latente no tocado: un fault de archivo dentro de un chunk cubierto por
  una LargePage anónima devuelve el contenido de la LargePage (ceros) en vez de
  leer el archivo. Este track solo corrige el conflicto de mapeo que dispara el
  assert.
