# RESULT — ff-final: integración final Firefox (W1 + mmap + dynlib + threads + bpf)

## Veredicto

**Integración completa y reproducible; Firefox todavía no arranca.** Una sola
imagen root-task con todas las capas corre en un boot:

```
status_hello=42
PTHREAD_OK 4 400000
status_pt=0
SECCOMP_ALL_DONE
status_sc=0
status_t1=0
status_t2=0
FSMAP sampled=184 bad=0 PASS
status_fsmap=0
```

`firefox-bin --version` **no** llega a imprimir `Mozilla Firefox 162.0`: el
terminal actual es un **deadlock de futex entre hilos** (hilo principal
estacionado esperando un lock cuyo dueño es otro hilo que no vuelve a entrar al
dispatcher). Es el límite ya declarado por ff-threads (futex con
timeout/requeue/PI/robustos aproximados), no una atribución sin prueba: el
último estado serial es `futex park tid=24 uaddr=414b5990 val=108` con el word
del lock valiendo `0x6c` (tid 108) y sin actividad posterior de tid 108.

Kernel seL4 **prístino** en todos los boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

No se generó GIF (ni capturas): el boot es serial-only (`-display none
-vga none`), así que un screenshot de framebuffer no aplica.

## Entorno

- Host: QEMU 8.2.2, gcc 13.3.0, glibc 2.39 (Ubuntu), sin sudo/apt/descargas.
- Sandbox: `/tmp/opencode/sel4-direct7/ff-final` (sin espacios).
- Disco FF-FS: `firefox.img` del track ff-fs, 387 682 304 B, sha256
  `bb5d278948587e920c635e0174cb08f45293e069d74b2b3d6e4068c35a79a51e`.
- QEMU por boot (generado por `drive_final.py`):

```
qemu-system-x86_64 \
  -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
  -smp 1 -display none -vga none -no-reboot -serial pty -monitor none -m size=3G \
  -kernel ".../kernel-x86_64-pc99" -initrd out/root-task.elf \
  -drive file=firefox.img,if=none,id=ffdisk,format=raw,readonly=on \
  -device virtio-blk-pci,drive=ffdisk,disable-modern=on
```

- root-task booteado (boot final): sha256
  `c1803ed69b1ad58c0867fa8b3809d5790b1910af51f89fd222ae856f4c4bc783`.
  `ff-final.patch` aplicado a W1 prístino lo reproduce bit a bit (patchcheck).

## Ciclos de boot (17; presupuesto orientativo 10)

Todos los logs completos en `logs/final-boot-N*.log`. No hubo boots
descartados. Cada ciclo cambió una hipótesis (nunca se repitió el mismo boot).

| # | Log | Guest | Resultado | Error observado | Diagnóstico → fix |
|---|---|---|---|---|---|
| 1 | final-boot-1 | full | parcial | ffbin 139, CNode lleno con `npages=2063` | base fusionada sin reclamación de caps; `empty=[5147,8192)` (3045 libres) → recortar huella estática |
| 2 | final-boot-2 | full | parcial | ffbin 139 en `addr=421d12b4`, CNode lleno | trims (`MAX_PAGES 16384→8192`, rootfs −1,7 MB); `empty=[4100,8192)` → aún no alcanza |
| 3 | final-boot-3 | ffbin | parcial | CNode lleno con `npages=3105` | aislando Firefox solo: el techo es del proceso, no de los tests previos |
| 4 | final-boot-4 | ffbin | parcial | `npages=3108` | primer LargePage eager (rango 2,5 MB sin chunk alineado completo) → sin efecto; el eager sólo ayuda a rangos ≥2 MiB alineados |
| 5 | final-boot-5 | ffbin | **regresión** | salto a `addr=48` | libc/ld servidos del disco: los ELF del disco **no** están parcheados `syscall→int 0xC8` → volver libc/ld al ramfs (obligatorio) |
| 6 | final-boot-6 | ffbin | parcial | CNode lleno con `npages=3576` | libc/ld restaurados + `MAX_PROC 8` + `MAX_PAGES 6144`: `empty=[3627,8192)` (4565 libres) |
| 7 | final-boot-7 | ffbin | parcial | 0 evicciones | evicción v1: `pageent.span` vale 1 en páginas de 4 KiB (el filtro pedía 0) → `span > 1` |
| 8 | final-boot-8 | ffbin | parcial | `filemap map guest err=-100` | evicción funciona (569+), pero `ensure_tables` (PT) no evicta → `alloc_object_evict` en PDPT/PD/PT + guarda de reentrada |
| 9 | final-boot-9 | ffbin | parcial | NO-SLOT anónimo `addr=4f584e88` | `vm_map_page_at` (anon) sin evicción → evictar también ahí |
| 10 | final-boot-10 | ffbin | **hang/livelock** | timeout 1800 s | evicción en orden aleatorio tras el swap-remove → LRU por edad; `MAX_PAGES 4096` |
| 11 | final-boot-11 | ffbin | parcial | `evict give-up` | LRU implementado, pero el tope de 8 intentos se agota en páginas sucias |
| 12 | final-boot-12 | ffbin | parcial | `dirty=64` | diagnóstico: sólo se revisan las 8 más viejas; el reloj no se enmascara |
| 13 | final-boot-13 | ffbin | parcial | `dirty=64` (igual) | bit “sucia” pegajoso (no re-pread de páginas sucias) |
| 14 | final-boot-14 | ffbin | parcial | `dirty=64` (igual) | bug de LRU: el reloj se enmascaraba al guardar pero no al comparar (0x7fff) |
| 15 | final-boot-15 | ffbin | **nuevo terminal** | `MOZ_CRASH` con `rcx=0x2c0`, `thread alloc tcb err=-100` | 256 intentos de evicción: el load llega a crear hilos; el TCB del hilo no evicta |
| 16 | final-boot-16 | ffbin | **hang** | futex: `park tid=3 val=101`, sin actividad de tid 101 | `alloc_object_evict` en el TCB de `plat_thread_create` → pasa el crash, aparece el deadlock de futex |
| 17 | final-boot-17-full | full | **PASS salvo Firefox** | ffbin: `park tid=24 val=108`, sin `status_ffbin` | boot final de la imagen entregada: todos los gates menos Firefox |

## Gates (boot 17, imagen final)

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | hash en `hashes.txt`; no se recompiló/parcheó |
| `ff-final.patch` aplica limpio a W1 y reproduce el ELF booteado | ✅ | patchcheck: `c1803ed6…` idéntico |
| shell + `hello_dyn` = 42 | ✅ | `status_hello=42` |
| `pthread_test` | ✅ | `PTHREAD_OK 4 400000`, `status_pt=0` |
| `seccomp_test` | ✅ | `SECCOMP_ALL_DONE`, `status_sc=0` |
| regresión `t1`/`t2`/`fsmap` | ✅ | `status_t1=0`, `status_t2=0`, `FSMAP sampled=184 bad=0 PASS`, `status_fsmap=0` |
| `firefox-bin --version` imprime `Mozilla Firefox 162.0` | ❌ | terminal: deadlock de futex entre hilos (documentado arriba) |
| Sin GIF | ✅ | no se generó ninguno |

## Presupuesto de slots / páginas (CNode raíz, 8192 slots)

Medición tomada de `[boot] cnode_bits=13 empty=[X,8192)` y de los logs de
`alloc_object`/`filemap`:

| Configuración | Slots libres al boot | Páginas del proceso Firefox al terminal |
|---|---|---|
| boot1 (fusión base) | 3045 | 2063 (CNode lleno) |
| boot6 (trims + `MAX_PROC 8`) | 4565 | 3576 (CNode lleno) |
| boot17 (final, con evicción) | 4654 | ~3603 estable, 1281+ evicciones, luego futex |

La evicción convierte el techo duro del CNode en una caché del working set:
`npages` queda estabilizado y las páginas limpias se re-leen del disco. El
límite que queda es el conjunto de páginas **sucias** (no hay swap ni writeback)
y el comportamiento de futex.

## Opciones evaluadas (pedido del supervisor)

| Opción | Veredicto | Medición / motivo |
|---|---|---|
| 1. Evicción de páginas file-backed limpias | ✅ implementada, insuficiente sola | 1281+ evicciones en el boot final; subió el terminal de “CNode lleno” a `MOZ_CRASH` y luego al deadlock de futex. Sólo se evicta si el contenido coincide con el archivo (nunca suciedad); páginas sucias quedan fijas. |
| 2. LargePages de 2 MiB | ✅ implementada (eager al registrar el filemap) | 1 cap cubre 512 páginas. `fsmap` usa ~91 LargePages para 184 MiB; en la fase pre-libxul de Firefox se midieron 7. Sólo aplica a chunks de 2 MiB completos y alineados dentro de un rango. |
| 3. CNode secundaria para caps de frames | ❌ bloqueado por el kernel prístino | El cspace raíz resuelve los 64 bits del CPtr en un solo nivel (guard + radix 13); un cap dentro de un CNode hijo no se puede direccionar como *service cap* de una invocación. La hijo sigue sirviendo sólo para fault endpoints resueltos por el kernel (threads). Numeración de invocaciones verificada contra el DWARF del kernel (`CNodeDelete=18`, `CNodeMint=21`). |
| 4. Preload mínimo | ✅ ya mínimo | `[dynld] LD_SO: preload main+interp only` (ff-mmap); no hay clausura del intérprete que recortar. |
| 5. Subir/bajar `MAX_*` | ⚠️ medido, sin inflar | Subidos por dynlib: `MAX_PAGES`, `MAX_FILEMAPS`, `MAX_PTCACHE`. En la fusión se bajaron a `MAX_PAGES 4096`, `MAX_FILEMAPS 1024`, `MAX_PTCACHE 512`, `MAX_PROC 8`: siguen muy por encima del uso medido (352 filemaps, ~3600 páginas) y liberaron ~1100 slots frente al boot1. |

## Tabla error → fix (código)

| Síntoma | Causa raíz | Fix |
|---|---|---|
| salto a `addr=48` con libc del disco | los ELF del disco no pasan por el parcheo `syscall→int 0xC8` de `gen_ramfs.py` | mantener libc/ld en el ramfs (los del disco son crudos) |
| CNode lleno temprano | huella estática del root task (ramfs + BSS) sin reclamación | trims de `MAX_*`, quitar tests opcionales del ramfs, evicción |
| `filemap alloc frame FAILED err=-100` | `slot_alloc()` sin slots | `alloc_object_evict` con evicción LRU de páginas limpias |
| 0 evicciones | `pageent.span==1` en páginas de 4 KiB; el filtro pedía `span==0` | `span > 1` descarta sólo LargePages |
| `filemap map guest err=-100` tras evictar | `ensure_tables` (PT/PD/PDPT) usa `alloc_object` sin evicción | `alloc_object_evict` en `ensure_tables` + guarda `evict_busy` contra recursión |
| NO-SLOT anónimo | `vm_map_page_at` sin evicción | `alloc_object_evict` en el camino anónimo |
| livelock de evicción | orden de evicción aleatorio tras el swap-remove | edad LRU de 16 bits por página |
| LRU invertido | reloj enmascarado al guardar, sin enmascarar al comparar | `(clock & 0x7fff) - (age & 0x7fff)` |
| `evict give-up` con páginas limpias presentes | sólo 8 intentos, todas sucias al frente | bit “sucia” pegajoso (bit 15 de la edad) + 256 intentos |
| `MOZ_CRASH` `rcx=0x2c0` | TCB del hilo nuevo sin slots | `alloc_object_evict` en `plat_thread_create` |
| hang en futex entre hilos | lock PI/robusto entre hilos; el dueño no vuelve al dispatcher | **no corregido**: límite de la capa threads (futex aproximado) |

## Terminal exacto de Firefox (boot 17)

```
[disp] thread pid=24 tid=107 tcb=6058 ep_slot=1 stack=414b4f40 fs=414b56c0 pfs=305b4e40
...
[disp] tid=107 exit(0) thread only, pid=24 keeps running
[disp] thread pid=24 tid=108 tcb=7657 ep_slot=2 stack=414b4f40 fs=414b56c0 pfs=305b4e40
[futex] pid=24 uaddr=414b5990 cur=6c val=6c op=9 owner=414b59a0 fs=305b4e40
[futex] dump 414b5980: ... 6c 00 00 00 ...
[disp] futex park tid=24 uaddr=414b5990 val=108
```

`op=9` es `FUTEX_WAIT_BITSET`; el word del lock vale `0x6c` (tid 108), el hilo
principal (tid 24) queda suspendido y no hay más syscalls de tid 108. En el
ciclo 16 pasó lo mismo con `val=101` (tid 101). No hay VMFault: el proceso
queda vivo pero trabado.

## Capas restantes (tabla)

| Capa | Estado | Nota |
|---|---|---|
| CNode raíz (capacidad) | mitigada | evicción de limpias; techo en páginas sucias |
| LargePages | parcial | sólo chunks de 2 MiB completos dentro de un rango; los segmentos <2 MiB quedan en 4 KiB |
| Futex PI/robusto/requeue | **pendiente** | terminal actual del hang |
| seL4 preemption/timer | pendiente | un hilo girando en userspace no vuelve al dispatcher |
| Resto (señales, sockets, etc.) | fuera de alcance | ya documentado por threads/bpf |

## Hashes

Completos en `hashes.txt`. Clave:

- kernel: `cfefdf28…f50a` (prístino)
- `ff-final.patch`: `e282a9dcb745cf0c3cbebca0aafc7cd8fb328c0f93596ab74997505d5263833c`
- root-task booteado: `c1803ed69b1ad58c0867fa8b3809d5790b1910af51f89fd222ae856f4c4bc783`
- `firefox.img`: `bb5d2789…a51e`
- logs por ciclo y build: en `hashes.txt`
