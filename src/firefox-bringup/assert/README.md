# ff-assert — PT_Map bloqueado por una LargePage anónima (arranque de Firefox)

Track sobre **ff-plt**: con el fix del GOT swapeado, Firefox llega a
`MOZ_RELEASE_ASSERT(result.isOk())` en libxul al crear el `SharedStringMap`
del crash reporter. Este track determina la causa y la corrige en el
dispatcher.

## Síntoma

Terminal heredado (ff-plt boot 5, reproducido en este sandbox en el boot 1):

```
[open] pid=4 path=/dev/shm/org.mozilla.ipc.4.1 -> 27
[open] pid=4 path=/dev/shm/org.mozilla.ipc.4.1 -> 29
[mmap-t] pid=4 addr=0 len=b6 prot=3 flags=1 fd=27 off=0
[disp] PT_Map err=8 pt=4890 pd=4688 vaddr=100e00000 va=100efd000 npt=59
[shm] guest map err=4294966788 va=100efd000
[disp] VMFault pid=4 tid=4 ip=51270e7a addr=0 ...
[disp] MOZ_CRASH reason (pid=4): MOZ_RELEASE_ASSERT(result.isOk())
[disp] pid=4 killed by VMFault addr=0 class=unmapped-data-or-fetch
ff-rc=139
```

`ip=0x51270e7a` con bias de libxul `0x4c800000` → vaddr `0x4a70e7a`; ahí el
código guarda el puntero del mensaje en el global de crash y hace un write nulo
intencional. La cadena en `.rodata` `0xd3349d` es exactamente
`MOZ_RELEASE_ASSERT(result.isOk())`, vecina de
`MOZ_RELEASE_ASSERT(GetHeader().mMagic == kSharedStringMapMagic)` y
`MOZ_RELEASE_ASSERT(mapping.IsValid())` (misma función, FDE
`0x4a6f250..0x4a71187`): es el fallo de mapeo de la memoria compartida, no un
assert de datos.

## Causa raíz (con evidencia)

`ensure_tables()` intenta instalar una PageTable (PT) en el PD slot de
`0x100e00000` para mapear la vista `MAP_SHARED` de
`/dev/shm/org.mozilla.ipc.4.1` en `0x100efd000`. El PD slot ya está ocupado
por una **LargePage anónima de 2 MiB** que el propio dispatcher promovió al
primer fault de un stack de thread en ese chunk. seL4 devuelve
`seL4_DeleteFirst` (8) cuando se mapea un objeto menor sobre uno mayor ya
mapeado (confirmado con la suite seL4 del proyecto,
`second-build/src/tests/pagetables.c`, y con el string del kernel
`X86PageTable: Page table is already mapped to a page directory.`).

Evidencia de la sonda (boot 1, `assert-boot-1-ptprobe.log`):

```
[disp] anon LARGE pid=4 va=100e00000 (n=38)          <- promoción del chunk
...
[disp] PT_Map err=8 pt=4890 pd=4688 vaddr=100e00000 va=100efd000 npt=59
[pt] occupant va=100e00000 span=512 kind=6 mapped=1 cap=5864 age=171
[pt] near i=55 key=100000800 ...                       <- PTs de pd_idx 0,1,3,4
[pt] near i=56 key=100000801 ...
[pt] near i=57 key=100000803 ...
[pt] near i=58 key=100000804 ...                       <- NO hay key=100000807
```

`kind=6` es `PG_ZERO` (anónima), `span=512`, `mapped=1`: la LargePage cubre
todo el chunk, incluida la dirección pedida por el shm. No es una PT perdida
del `ptcache`: el ocupante es una LargePage y el `ptcache` nunca tuvo entrada
para `pd_idx=7` (el chunk se promovió antes de cualquier mapeo 4K allí).

## Fix

En `ensure_tables()`: si `PT_Map` devuelve `DeleteFirst` y hay una entrada de
página con `span > 1` cubriendo la dirección, demotar la LargePage con el
mecanismo existente (`vm_demote_large`, el mismo que usa `munmap`) y reintentar
la PT. Si el demote no pudo continuar (presión de ventana/slots), se restaura
la LargePage y se propaga el error original, sin degradar el chunk. Si el
demote ya instaló la PT a través de sus propios page maps, se reutiliza la
entrada del `ptcache` y se libera la PT redundante.

El demote materializa solo páginas no cero (las cero quedan como huecos):
en el boot 2, `kept=9 skipped=0 holes=503`.

## Resultado

- Boot 1 (base ff-page+ff-plt): reproduce `ip=51270e7a`; la sonda identifica la
  LargePage anónima en `0x100e00000` como ocupante del PD slot.
- Boot 2 (fix + sonda): la vista shm se mapea (`[mmap] SHARED ... ->
  100efd000/100efe000`), el assert desaparece y Firefox corre 30 min sin crash
  hasta el timeout del driver (thrash de swap por el techo de CNode).
- Boot 3 (artefacto exacto, sin sonda): mismo resultado; shm mapeado, sin
  assert.

Detalle completo, tabla de ciclos e hipótesis descartadas:
`evidence/final-vm4/assert/RESULT.md`.

## Build / run

Igual que la base (kernel seL4 prístino, root-task propio):

```sh
SAND=/tmp/opencode/sel4-direct7/ff-assert
cd "$SAND/proj"          # o el árbol con ff-page.patch + ff-plt.patch + ff-assert.patch
make ROOTFS="$SAND/rootfs" -j3
./run_ff.sh "$SAND/logs/assert-boot-N.log"
```

## Límites

- El demote materializa a 4 KiB las páginas no cero del chunk (las cero quedan
  como huecos): bajo agotamiento de CNode cada página puede disparar una
  eviction/swap; es lento pero acotado a 512 páginas.
- El swap arena es de RAM (512 MiB) y el techo estructural sigue siendo el
  CNode raíz de 13 bits.
- Queda un caso latente no tocado: un fault de archivo dentro de un chunk
  cubierto por LargePage anónima devuelve el contenido de la LargePage
  (ceros) en vez de leer el archivo. Este track solo corrige el conflicto de
  mapeo que dispara el assert.
