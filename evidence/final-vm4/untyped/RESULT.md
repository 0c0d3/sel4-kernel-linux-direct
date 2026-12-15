# ff-untyped - RESULT: untypeds agotados al cargar el segundo Firefox

Track sobre **ff-connect**. Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-untyped` (sin espacios). Kernel seL4
**prístino** en los 10 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/untyped/`
(`ff-untyped.patch` contra ff-connect, aplica limpio y reconstruye el ELF
entregado byte a byte, + README) y este directorio (logs seriales completos
comprimidos por boot, tabla de ciclos, mediciones y hashes).

## Veredicto

**El cap fault del root task al cargar el segundo Firefox era un overflow de
pila en `vm_map_file_page`, no un agotamiento de memoria: está corregido.** El
segundo Firefox ahora carga entero, el pool de untypeds ya no se agota, y la
memoria se recupera cuando los procesos salen. La copia de `fork` del browser
bajó de **535.664 KiB a 355.616 KiB** (33.6%; 176 MiB omitidos por spans
file-backed limpios y 1 MiB por páginas cero), y un segundo fork de ~12k
páginas copia 408.860 KiB con 198 MiB compartidos.

El terminal funcional sigue siendo el hidden frame de `--screenshot`:

```
Failure taking screenshot: TypeError: can't access property "appendChild",
doc.documentElement is null
```

No es memoria ni e10s: el mismo TypeError aparece con e10s encendido y
apagado, y en el momento del error no hay ni un `alloc_object FAILED` ni un
mmap fallido. Firefox sale rc=0, sin PNG. El canal HTTP de la URL sigue sin
crearse (0 sockets TCP de la URL en todos los boots).

## Tabla de ciclos (10 boots usados de un presupuesto de 12)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 1 | `6f7b735397c5` | cota MAX_PIECE=64; best-fit de untypeds; censo; re-find tras swap | Fork browser 535.664 KiB. El 2º Firefox carga entero. Pico 3055 MiB; luego `ex=32/96` y un fork del shell falla (26 `alloc_object FAILED`) | `TypeError`; ff_rc 0 |
| 2 | `f5efd9fb1532` | + skip de páginas cero y file-backed limpias en fork; stack sin mapeo eager; modelo children | Regresión | **PASS** `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0` |
| 3 | `ce6c71bef862` | + contabilidad de retypes directos (swap/arena/DMA); URL, forkserver ON | Fork 353.568 KiB (`shared_spans=88`, `shared_pages=45056`, `shared_p4k=211`); 2º fork 408.836 KiB (shared 198 MiB). Pico 2555 MiB; tras exit 1726 MiB y forks OK | `TypeError`; ff_rc 0; 347 s |
| 4 | `ce6c71bef862` | Matriz de configs con data: URL | Inválido: busybox `timeout` usa vfork -> ENOSYS | sin resultado |
| 5 | `ce6c71bef862` | Matriz B=e10s ON, A=ff-connect, data: URL | B: mismo `TypeError`, ff_rc 0 -> e10s no arregla el hidden frame. A: timeout del driver | B: `TypeError`; A: timeout |
| 6 | `e5c2f76919ce` | + timing TSC; URL, forkserver ON | Fork 355.616 KiB `chk_ms=21130`; 2º fork 410.884 KiB `chk_ms=23649` | `TypeError`; ff_rc 0; 344 s |
| 7 | `3d18b6fc9d75` | + ventana de request virtio de 16 páginas (hasta 127 sectores); URL, forkserver ON | **FALLO**: la status en `+0xF000` solapaba la página 6 del request -> `index parsed 118/134`, `FSMAP MISMATCH`, ff_rc 127 | fallo temprano; 28 s |
| 8 | `cba6ba91824d` | status movida a `+0x18000`; URL, forkserver ON | Gates en el mismo boot PASS. Fork 355.616 KiB `chk_ms=27121`; 2º fork 412.936 KiB `chk_ms=30187` | `TypeError`; ff_rc 0; 384 s |
| 9 | `4dae739a60c7` | span clean-check recorre filemaps (sin 512 búsquedas lineales); URL, forkserver ON | Gates PASS. Fork 355.616 KiB `chk_ms=28014`; 2º fork 408.860 KiB `chk_ms=31252` | `TypeError`; ff_rc 0; 384 s |
| 10 | `4dae739a60c7` | Regresión dedicada del ELF final | `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0` | **PASS**; 51 s |

Los boots 4 y 5 son experimentos de configuración del hidden frame, no del
pool; se documentan para no repetir el camino. `chk_ms` varía con la carga del
host (otros QEMUs en paralelo) y mide tiempo de pared del dispatcher: incluye
los yields de la espera de disco, así que no es una medida de CPU propia.

## Causa raíz del cap fault (robustez)

El terminal de ff-connect (boots 8/10):

```
Caught cap fault in send phase at address 0
while trying to handle:
vm fault on data at address 0x1000 with status 0x4
in thread 0xffffff80bffcb400 "rootserver" at address 0x1000
```

La pila del faulting thread era la del hilo principal del root task y contenía
la dirección de retorno de `call vm_demand_page` en el handler de VMFault.
`vm_map_file_page` recorre un chunk de 2 MiB acumulando piezas de filemap en
arrays locales de 16 elementos; cada `mmap` de biblioteca es una pieza. En la
carga del 2º Firefox ese chunk tenía ~29 piezas contiguas y el bucle escribía
más allá de los arrays. La disposición compilada del ELF previo lo confirma:
`pfoff` está en `0x170(%rsp,%rbx,8)` y con `rbx=25` pisa la dirección de
retorno (`rsp+0x238`); el valor que la pisa es un offset de fichero
(0x1000/0x2000 en los dos boots) y por eso `ip=0x1000/0x2000`. El root task
(con fault endpoint nulo) murió, no un guest.

Fix: cota `np >= MAX_PIECE` al comienzo del bucle (se cae al camino de 4 KiB)
y `MAX_PIECE=64`. Además `vm_demand_page` ya no desreferencia un `proc` nulo,
re-busca el `pageent` después de `vm_map_page_at` (que puede evictar y
reordenar el registro), y el bucle de faults ignora threads con `proc` nulo.

## Untypeds antes/después

| Medición | ff-connect (boot 10, ELF `098514c35f01`) | ff-untyped (boot 9, ELF `4dae739a60c7`) |
|---|---|---|
| Fork del browser | 10704 entradas, `free_n=1`, luego OOM de untypeds | 10406 entradas, **355.616 KiB copiados** (88 spans/176 MiB compartidos) |
| 2º fork (~12k páginas) | no llegaba: cap fault del root | 408.860 KiB copiados, **198 MiB compartidos** |
| Pico del pool | agotado (~3.0 GiB) | 2563 MiB usados de ~3061 |
| `alloc_object FAILED` en el boot | sí (OOM) | **0** |
| Tras exit de Firefox | sin recuperación | ~1740 MiB y forks OK |
| Terminal | cap fault del root (muerte) | `TypeError` del hidden frame, root vivo |

El "antes" sale del log del boot 10 entregado por ff-connect; el "después",
del boot 9 de este track. Los valores `used` del modelo son cotas superiores:
nunca sobreestima la memoria libre.

## Qué reduce el consumo

1. **Best-fit de untypeds + modelo de children/watermark** (`slot_owner`):
   las peticiones pequeñas quedan en untypeds pequeños, cuyos hijos mueren
   juntos y permiten el reset del `capFreeIndex`; los grandes quedan
   contiguos para LargePages. Al liberar el último hijo, el modelo resetea el
   offset y el untyped entero vuelve a usarse.
2. **Evicción ante `-101`**: una página file-backed limpia se devuelve al
   filemap y una anónima a la arena de swap; el frame y su cap vuelven al
   pool. Antes sólo se evictaba ante CNode lleno (`-100`).
3. **Fork**: páginas cero -> hole; páginas/spans file-backed cuyo contenido
   coincide con el fichero -> no se copian (el hijo los re-faulta desde el
   filemap). El disco del guest es read-only, así que la comparación contra el
   fichero es una prueba, no una heurística; ante cualquier duda se copia.
4. **Stack inicial**: 256 KiB por exec dejan de mapearse eager (crece bajo
   demanda).
5. **Ventana de request del disco**: hasta 127 sectores por petición virtio en
   vez de 7 (menos round trips en cargas y comparaciones).

## Tabla error -> fix

| Error observado | Causa raíz | Fix |
|---|---|---|
| cap fault del root, `ip=0x1000/0x2000`, "deref nulo en vm_demand_page" | overflow de `pstart/pend/pfoff/pid_` en `vm_map_file_page` (>16 filemaps contiguos por chunk de 2 MiB) que pisaba la dirección de retorno | cota y MAX_PIECE=64 |
| `ex` colgante tras restaurar de swap | `vm_map_page_at` evicta y hace swap-remove del registro | re-buscar `pageent` tras la llamada |
| `Untyped Retype: Insufficient memory` con cientos de MiB de páginas evictables | `alloc_object_evict` no evictaba ante `-101` | evictar también ante `-101` |
| untyped "lleno" para siempre tras liberar sus objetos | el watermark del kernel no se reflejaba al liberar | `slot_owner` + `children`; reset a 0 al quedar sin hijos |
| fork del browser carísimo | copia eager de todo el espacio | skip de ceros y de file pages limpias verificadas |
| `index parsed 118/134`, `FSMAP MISMATCH` (boot 7) | la página de status en `+0xF000` se mapeó encima de la página 6 de un run de request de 8 páginas | status en `+0x18000`, fuera de la ventana |

## Límites conocidos

- El hidden frame de `--screenshot` (`doc.documentElement is null`) no es de
  memoria ni de e10s: se reproduce igual con e10s ON/OFF y sin fallos de
  allocación. Es una limitación de la integración Firefox/personalidad
  (IPC AF_UNIX, socketpair aproximado a pipes unidireccionales, shm), fuera
  del alcance de este track.
- El canal HTTP de la URL no llega a crearse; sólo hubo DNS UDP y conexiones
  TCP del chequeo de conectividad de Firefox.
- `MSG_PEEK` en recvfrom/recvmsg devuelve ENOSYS (Firefox lo usa en el chequeo
  de conectividad).
- La CNode raíz sigue siendo de 8192 slots (fijada por el kernel prístino).

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/connect-boot-{1,3,5,6,7,8,9}.log.gz` | log serial completo por boot |
| `logs/regress-boot-{2,10}.log.gz` | regresiones |
| `logs/*.driver.log.gz`, `logs/*.log.time` | comandos exactos y duración |
| `boot-ledger.txt` | ELF sha256 y terminal por boot |
| `hashes.txt` | sha256 de kernel, parche base, parche entregado, ELFs y logs |
| `run_connect.sh`, `run_regress.sh`, `run_matrix.sh`, `run_gecko.py`, `run_matrix.py`, `analyze.py` | drivers usados |
| `../../src/firefox-bringup/untyped/ff-untyped.patch` | parche contra ff-connect |
| `../../src/firefox-bringup/untyped/README.md` | mecanismos y verificación |
