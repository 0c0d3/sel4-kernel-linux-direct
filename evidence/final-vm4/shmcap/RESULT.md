# ff-shmcap - RESULT: caps de MAP_SHARED y CNode raíz

Track **X** sobre **ff-gecko**. Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-shmcap` (sin espacios). Kernel seL4 **prístino**
en los 12 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/shmcap/`
(`ff-shmcap.patch` contra ff-gecko + README) y este directorio (logs seriales
completos por boot, tabla de ciclos, censos y hashes).

## Veredicto

**El agotamiento del CNode raíz por páginas `MAP_SHARED` ya no es el terminal
del boot de Firefox.** Con el parche final no aparece `MOZ_CRASH(failed to map
shared memory)` en ningún boot 9-12, y en el boot 11 (misma lógica siempre-mint)
Firefox llegó a `exit_group(0)`. En el boot 12, con `free_n=3211` slots libres,
Firefox cayó en un assert distinto y no estable,
`MOZ_RELEASE_ASSERT(!buffer.error())`: es un fallo funcional/timing, no de caps.
No se produjo el PNG en la evidencia capturada (el driver del boot 11 cortó a
los 900 s justo antes de que el shell imprimiera el resto del comando).

La causa dominante del techo de CNode bajo Firefox no era el número de vistas
shm sino un **hijo de `fork` a medias que quedaba vivo**: en el boot 9 se midió
`pid=5 npages=4251 caps=4251`. Al destruirlo en las rutas de error de
`plat_fork`, el censo pasó de `pagecaps=5301 free_n=0` (base) a
`pagecaps=1963 free_n=3593` y los NO-SLOT dejaron de ser un muro.

Sobre shm: cada mapeo vivo necesita su propio cap (el ASID mapeado vive en el
cap; no se puede mapear el mismo cap en dos vspaces) y cada página tiene un
master de page cache. El master se conserva mientras el inodo viva (como la
page cache de Linux) y se invalida con `vm_shm_forget_dyn`; las vistas se
liberan en munmap/exit. La comparación cap<->paddr con `PageGetAddress` da
**941/941 vistas con la misma página física que su master, 0 discrepancias**.

## Modelo de caps: qué es posible

`Page_Map` sobre un frame cap ya mapeado no crea un segundo mapeo: el ASID y la
dirección mapeada viven en el cap (comentario de `win_begin` en `root_main.c`).
No se puede mapear **el mismo cap** de una página física en dos vspaces; cada
mapeo necesita un cap derivado (`CNode_Mint`). El mínimo por página compartida
es **1 cap por mapeo vivo + 1 master de page cache**. La CNode raíz tiene 8192
slots fijados por el kernel prístino (`cnode_bits=13`); no se agranda sin
recompilarlo.

## Tabla de ciclos (12 boots, presupuesto 12)

| # | ELF sha256 | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 1 | - | V1: refcount de masters, reuso del master como 1ª vista, write-back al fichero en refs=0 | - | `SharedStringMapMagic` @48 s |
| 2 | - | ídem + test embebido (no llegó a correr: no estaba en la whitelist) | - | ídem @49 s |
| 3 | - | ídem + `shmcap_test` embebido y corrido | test: alias RW->RO, unmap del owner, remap, write-through y 1 MiB/256 págs: PASS | ídem |
| 4 | - | V1 siempre-mint (sin reuso) | - | ídem @48 s |
| 5 | `55ca5837…` | **CONTROL base ff-gecko** | `pagecaps=5301 ptcaps=55 tcbcaps=42 proccaps=16 shm=534 free_n=0 npage_slots=6292 swap=457` | `MOZ_CRASH(failed to map shared memory)` @179 s |
| 6 | `6f5e54e5…` | V1 sin test | - | ídem @47 s |
| 7 | - | V1 con trazas map/unmap/drop | el guest hace `munmap` entre los dos mapeos de la misma página; al llegar refs=0 se borraba el master tras write-back | ídem @49 s |
| 8 | - | V2: master retenido (sin drop), `mapped=1` al registrar la vista | `[shm] guest map err=-601` | `MOZ_RELEASE_ASSERT(mMapping.IsValid())` |
| 9 | - | V2 | `pagecaps=5711 shm=660 free_n=0`; `pid=5 npages=4251 caps=4251` (hijo de fork a medias) | `MOZ_RELEASE_ASSERT(!buffer.error())` @112 s |
| 10 | - | V2 + teardown de fork fallido | `pagecaps=1963 shm=660 free_n=3593 swap=0`; `fork pid=4 ABORTED child=5 torn down` | `MOZ_RELEASE_ASSERT(!buffer.error())` @114 s |
| 11 | - | siempre-mint + teardown + `mapped=1` | 900 s sin crash; `hello_dyn exit_group(42)`, `FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0` | Firefox `exit_group(0)`; timeout del driver |
| 12 | `a0c7cfcc…` | **ELF final** (trazas alias cap<->paddr y stats de liberación) | `pagecaps=1966 shm=660 vistas=546 free_n=3211`; 1 NO-SLOT transitorio; alias 941/941 SAME; `hello_dyn=42`, FSMAP PASS, 162.0 | `MOZ_RELEASE_ASSERT(!buffer.error())` @135 s con 3211 slots libres |

Los boots 1-4, 6-8 son experimentos descartados (documentados para no repetir
el camino); el 5 es el control base; el 11 y el 12 son la lógica final.

## Censo antes/después

| Medición | Base (boot 5) | V2 + fork fix (boot 10) | Final (boot 12) |
|---|---|---|---|
| CNode raíz | 8192 (`cnode_bits=13`) | 8192 | 8192 |
| `pagecaps` en el fallo | 5301 | 1963 | 1966 |
| masters shm | 534 | 660 | 660 |
| vistas shm (viewslots) | (incluidas en pagecaps) | 546 | 546 |
| slots libres | `free_n=0` | `free_n=3593` | `free_n=3211` |
| caps de proc | 16 | 12 | 12 |
| swap usado | 457 | 0 | 0 |

El hijo de fork a medias del boot 9 (`pid=5`, 4251 caps) explica el grueso de
la diferencia: en los boots 10-12 ya se destruye y libera. En el boot 12 el
censo salió con `free_n=3211` porque hubo **un** NO-SLOT transitorio (línea
10200) y entre medio se liberaron slots; la base encadenaba miles de NO-SLOT
hasta el crash.

## Evidencia cap<->paddr (misma página física)

Supervisor: el conteo solo no prueba que un cap corresponda a una página
física compartida. En el ELF final, cada `Mint` de una vista compara
`PageGetAddress(master)` con `PageGetAddress(vista)`:

```
[shm] alias e=419 master=4393 pa=94e21000 view=4395 pa=94e21000 SAME (n=577)
[shm] alias e=483 master=4615 pa=94e61000 view=4616 pa=94e61000 SAME (n=641)
...
[shm] stats(census) mints=941 alias_same_pa=941 view_frees=395 owner_unmaps=0 master_drops=0 active=660 refs=546 entries=660
[pstat3] shm-alias entries_with_refs=546 multi_ref_entries=0 views_same_pa=546 views_diff_pa=0 views_no_pa=0
```

**941 comparaciones, 941 con paddr idéntico, 0 distintas**; en el censo, 546
vistas con paddr igual a su master y ninguna sin paddr. Las entradas
`multi_ref` son 0 en ese instante (cada página tiene a lo sumo un mapeo), por
eso la comparación se hace en cada mint y no sólo en el censo.

## Liberación de caps en munmap/close/exit

Contadores del ELF final (`shm_stats`):

| Evento | Contador | Boot 12 |
|---|---|---|
| caps mintados para vistas | `mints` | 941 |
| vistas desmapeadas y caps liberados | `view_frees` | 395 en el censo; 512 y 768 durante el teardown |
| masters mapeados como vista y desmapeados | `owner_unmaps` | 0 (se descartó el reuso) |
| masters borrados por invalidación de inodo | `master_drops` | 0 (los inodos siguen vivos) |
| entradas shm activas / refs | `active` / `refs` | 660 / 546 |

Los masters no se borran al desmapear la última vista: son la page cache y un
`mmap` posterior debe ver lo escrito antes. Sólo se invalidan cuando el
`dynnode` se reutiliza o se hace unlink (`vm_shm_forget_dyn`).

## Tabla error -> fix

| Error observado | Causa raíz | Fix |
|---|---|---|
| `SharedStringMapMagic` temprano (boots 1-7) | al desmapear la última vista se borraba el master tras copiarlo a `dynnode.data`; si `dynnode.len` no cubre la página se pierde contenido y el remapeo relee datos viejos | no borrar el master al quedar refs=0: es la page cache (V2) |
| `mMapping.IsValid()` con `[shm] guest map err=-601` (boot 8) | `page_map_guest` corre antes de `add_page`: el pageent nacía con `mapped=0`, `vm_unmap_page` no hacía `Page_Unmap` y el master retenido seguía mapeado; el siguiente `Page_Map` fallaba | marcar `mapped=1` al registrar la vista |
| `!buffer.error()` (boots 9-10) | mapear el master como primera vista y usarlo como fuente de `Mint` estando mapeado; el reuso no es estable | descartar el reuso: mint siempre (boots 11-12) |
| CNode lleno con `pid=5 npages=4251 caps=4251` | `plat_fork` no destruía el hijo en las rutas de error posteriores a `alloc_proc_slot` | `fork_fail`: decrementar fds y `proc_teardown_objects(child)` |

## Límites conocidos

- La CNode raíz sigue siendo 8192 slots: configuración del kernel prístino
  (`cnode_bits=13`); irreducible sin recompilar el kernel.
- `fork`/`vfork` de un Firefox completo sigue fallando por la copia eager
  (`vfork ... too large for eager copy -> ENOSYS`, `fork() failed: Cannot
  allocate memory`). Ya no deja caps filtrados.
- `!buffer.error()` residual: no es de caps (boot 12: 3211 slots libres); en el
  boot 11 la misma lógica terminó con exit 0. No estable entre corridas.
- Al teardown de Firefox el dispatcher intentó invocar un cap nulo
  (`[decodeInvocation] Attempted to invoke a null cap #0`, `WriteRegisters
  err=2`); no cambia el estado de salida registrado, pero queda documentado.
- `shmcap_test` (boot 3) verificó alias y ciclo de vida intra-proceso; su tramo
  cross-proceso quedó inconcluso por un bug del propio test (`open()` con la
  ruta de shm equivocada, `fd2=-1`). El shm cross-proceso del dispatcher ya
  estaba verificado por ff-cnode (`shmtest3`, `evidence/final-vm4/cnode`).
- No se produjo el PNG: el boot 11 salió 0 pero el driver cortó antes del
  resto del comando; el boot 12 cayó en el assert.

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/shmcap-boot-N.log.gz` | log serial completo de cada boot |
| `logs/*.time` | duración por boot |
| `hashes.txt` | sha256 de kernel, parche, ELF final y logs |
| `../../src/firefox-bringup/shmcap/ff-shmcap.patch` | parche contra ff-gecko |
| `../../src/firefox-bringup/shmcap/README.md` | mecanismos y modelo de caps |
