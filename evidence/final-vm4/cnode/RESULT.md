# ff-cnode — RESULT: CNode raíz bajo presión (Firefox en la imagen integrada)

Track N sobre la base **ff-assert** (ff-page + ff-plt + ff-assert). Sandbox
exclusivo `/tmp/opencode/sel4-direct7/ff-cnode`. Kernel seL4 **prístino**
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
(`sel4-linux-integration/first-build/kernel-x86_64-pc99`), verificado con
sha256 y no recompilado ni parcheado en ningún boot. Sin sudo/apt/descargas.
Sin GIF: sólo logs seriales completos y screendumps ya existentes de otros
tracks.

## Veredicto

**El agotamiento del CNode raíz desaparece bajo la carga de Firefox y la
evicción deja de hacer ping-pong.** En la base, el boot de Firefox llenaba los
8192 slots (`cursor=8192 free_n=0`), evictaba 121.601 páginas en 30 min con
33 VAs distintos re-elegidos y moría en thrash de swap. Con ff-cnode:

- **0 `alloc_object NO-SLOT`** en los tres boots de Firefox (base: 1251
  líneas de log, ≈320k fallos de allocación).
- **0 evicciones, 0 swap out/in** (base: 121.601 evicciones, ~215k swaps).
- El proceso corre **~31 min** y llega a **tid=144** (base: crash en thrash;
  ciclo intermedio: `MOZ_CRASH(failed to create shared memory)` a los ~20 min).
- Nuevo terminal: **hang de futex** (`tid=144` parkeado en `0x103643874` sin
  wake, 19 min sin log) — un terminal distinto y ya documentado por otros
  tracks (ff-final/ff-deadlock), **no** un fallo de CNode.
- **shm entre dos procesos funciona**: hijo ve `PARENT-MAGIC` escrito por el
  padre y el padre ve `CHILD-WROTE` escrito por el hijo, con un pool de 3 MiB.
- Regresión intacta en el mismo ELF final: `hello_dyn`=42, `shmtest2`,
  `fsmap PASS`, `Mozilla Firefox 162.0 --version`.

## Slots / caps antes y después

| Medición | Base ff-assert | ff-cnode |
|---|---|---|
| CNode raíz | 8192 (`cnode_bits=13`) | 8192 (mismo kernel) |
| Libres al boot | 4897 (`empty=[3295,8192)`) | **6373** (`empty=[1819,8192)`) |
| root-task.elf | 10.199.736 B | 5.204.232 B |
| `.rodata` | 10.012.948 B | 5.009.936 B |
| `.bss` | 2.824.512 B | 1.782.752 B |
| En presión | `npages=20443 holes=15133 swap=1709 large=154 4k(zero=3295 file=148 ipc=1) ptcache=66 cursor=8192 free_n=0` | `npages=9561 holes=8938 swap=0 large=243 4k(zero=39 file=337 ipc=1) ptcache=29 cursor=5711 free_n=852` (ciclo 2) |

Caps de frames en presión: 3598 (154 LargePage + 3443 de 4 KiB) → 620
(243 LargePage + 377 de 4 KiB). Las páginas anónimas de 4 KiB pasan de 3295 a
39: la promoción las colapsa en LargePages (1 cap / 512 páginas).

## Evicciones por minuto y víctimas repetidas

| | Base | ff-cnode |
|---|---|---|
| Evicciones | 121.601 en 30 min ≈ **4053/min** | **0** |
| Víctimas | muestreo 1/256: 476 muestras → 33 VA únicos (top ×56) | sin víctimas |
| Swap out / in | ~215k / ~217k | 0 / 0 |
| Faults anon (último contador) | 231.425 | <1.025 |

## shm compartido entre procesos

`shmtest3` (rootfs de la evidencia): el padre crea `/dev/shm/org.mozilla.ipc.xproc.1`
de 3 MiB (mayor que el viejo pool de 1 MiB), mapea 256 KiB, escribe
`PARENT-MAGIC` y hace `fork`; el hijo abre el mismo archivo y mapea el mismo
rango. Resultado (boot `cnode-reg-4`):

```
child fd2=4 map=0x30610000 errno=0 content=PARENT-MAGIC
child reads parent view: PARENT-MAGIC
parent reads child view: CHILD-WROTE (seen=1)
```

Ambas vistas aliasan los mismos frames físicos (page cache compartida del
dispatcher). El `waitpid` del dispatcher vuelve antes de que corra el hijo
(hallazgo aparte, preexistente); el test usa polling.

## Ciclos (8 boots de un presupuesto de 12)

| # | Boot | ELF | Cambio | Medición | Terminal |
|---|---|---|---|---|---|
| 1 | cnode-boot-1 | v1 (sha no capturado) | promoción de chunks + LRU con toque + mmap sin solape | promote ok=15 absorbed=1608, 0 NO-SLOT, npages=7406 | **regresión**: VMFault `ip=3a420a50 addr=1000 rax=1000` |
| 2 | cnode-boot-2 | `e2043d5a…` | + rellenar desde el filemap las páginas saltadas por un demote | 0 NO-SLOT, promote 54/54 absorbed=2269, `npages=9561 large=243 4k(zero=39 file=337 ipc=1) swap=0 free_n=852`, ~20 min | **nuevo terminal**: `MOZ_CRASH(failed to create shared memory)`; `fallocate ret=-ENOSPC` (dyn_pool 1 MiB) |
| 3 | cnode-reg-1 | `a84dc8a3…` | ramfs deflate + dyn_pool en arena (parcial: gates no embebidos) | `empty=[1751,8192)`; shmtest2 PASS | cortado por el operador (comandos inválidos) |
| 4 | cnode-reg-2 | `b6412940…` | gates en el ramfs | hello_dyn=139, shmtest3 `not ELF64-LE` | cortado: `ad_read_file` usaba `node->data` crudo |
| 5 | cnode-reg-3 | `1be456af…` | `core_node_data` en el adapter | hello_dyn=42, shmtest2 PASS, fsmap PASS, `Mozilla Firefox 162.0` | PASS salvo dirección inversa del shm (waitpid) |
| 6 | cnode-reg-4 | `4c88a181…` | shmtest3 con polling + pool 3 MiB | `empty=[1819,8192)`; hello_dyn=42, shmtest2, **shm cross-proceso en ambas direcciones**, fsmap PASS, Firefox 162.0 | **PASS (todos los gates)** |
| 7 | cnode-boot-3 | `4c88a181…` | boot Firefox completo | 0 NO-SLOT, 0 evicciones, 25 min (corte del driver) | sin crash; timeout del driver |
| 8 | cnode-boot-4 | `4c88a181…` | boot Firefox largo (60 min) | 0 NO-SLOT, 0 evicciones, hasta tid=144, ~31 min activo | **hang de futex** `tid=144 uaddr=103643874` (19 min sin log) |

## Tabla error → fix

| Error observado | Causa raíz | Fix |
|---|---|---|
| `VMFault ip=3a420a50 addr=1000` con `rax=1000` tras promover | `vm_demote_large` deja páginas file-backed limpias *sin* pageent; la promoción las cubría con ceros | rellenar desde el filemap toda página sin entrada antes de instalar la LargePage |
| ping-pong de evicción | `page_age` no se refrescaba en el re-fault: la víctima recién mapeada seguía siendo la más vieja | `touch_page` en cada fault/remap/swap-in, preservando el bit dirty |
| `nptcache` tope y PT_Map -300 | el cache de PT/PD/PDPT sólo añadía | `ptcache_put` reutiliza entradas `used=0` |
| `fallocate ret=-ENOSPC` | `dyn_pool` fijo de 1 MiB para todos los archivos dinámicos | `dyn_pool` de 16 MiB en arena LargePage |
| `not ELF64-LE` en exec dinámico | `ad_read_file` devolvía `node->data` crudo (comprimido) | `core_node_data(node)` |

## Qué recurso fija ahora el techo

1. **CNode**: ya no bajo esta carga (6373 libres al boot; ningún NO-SLOT). No
   se puede agrandar: el kernel prístino fija `cnode_bits=13` y el guard del
   CNode raíz impide direccionar caps de un CNode hijo como service cap
   (documentado en `evidence/final-vm4/final/RESULT.md`; sin
   `CNode_SetGuard` en este kernel).
2. **Futex entre hilos**: el nuevo terminal (park sin wake). Es el límite
   documentado por ff-final/ff-deadlock, ajeno a este track.
3. Arena de swap (512 MiB) y páginas sucias fijas: sin presión en estos boots.

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/cnode-boot-{1..4}.log` | logs seriales completos de los boots de Firefox |
| `logs/cnode-reg-{1..4}.log` | logs seriales de los boots de regresión |
| `logs/*.driver.log`, `logs/*.time` | comandos exactos / duración por boot |
| `logs/boot-ledger.txt` | ELF sha256 por boot |
| `hashes.txt` | sha256 de todo |
| `../../src/firefox-bringup/cnode/ff-cnode.patch` | parche (contra ff-assert) |
| `../../src/firefox-bringup/cnode/README.md` | mecanismos, mediciones, límites |
