# ff-stable - RESULT: estabilizar el arranque de Firefox

Track **Y** sobre **ff-shmcap**. Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-stable` (sin espacios). Kernel seL4 **prístino**
en los 12 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/stable/`
(`ff-stable.patch` contra ff-shmcap + README) y este directorio (logs seriales
completos por boot, tabla de ciclos, hashes).

## Veredicto

**El assert `!buffer.error()` y el cap nulo del teardown quedaron corregidos,
y el arranque es repetible hasta un estado de espera estable del hilo principal
(no se alcanzó el PNG ni un connect a la URL).**

- `!buffer.error()`: causa raíz encontrada con volcado en el crash (no
  asumida): `unlink()` liberaba el slot de un `dynnode` con fds abiertos y el
  slot se reutilizaba para otro fichero con otro `ino`; el segundo mapeo de la
  misma shm quedaba respaldado por las páginas de otro fichero y el SharedMap
  se leía partido. Corregido con ciclo de vida por refcount. Desde el boot 3 no
  vuelve a aparecer.
- Cap nulo en teardown (`decodeInvocation: Attempted to invoke a null cap #0`,
  `WriteRegisters err=2` visto en shmcap boot 11): el fault de un hilo
  reapeado se reanudaba sobre un TCB ya destruido. Ahora se descarta. En estos
  boots el error no se reprodujo (el fix es por construcción; ver Límites).
- Repetibilidad: boots 10 y 11 usan el **mismo ELF final** y terminan en el
  mismo punto con idénticos contadores (y el boot 9, mismo código con el
  volcado de diagnóstico -inerte si no hay fault fatal-, igual). Los 3 gates de
  regresión pasan en todos.
- PNG/URL: no. El hilo principal queda en `poll(-1)` y la captura nunca se
  pide; con la URL sólo hay DNS, ningún connect a `10.0.2.2:18081`.

## Tabla de ciclos (12 boots, presupuesto 12)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 1 | `1badc43020b2` | base `a0c7cfcc` + volcado de SharedMap en el crash + guard de hilo muerto | - | `!buffer.error()` @137 s |
| 2 | `99965145a3b2` | volcado caminando las páginas PG_SHM (path/ino/hash por rango) | 2 mapeos de 0x7c000, `d=28`, ino 100064 parsea limpio (count=11) vs ino 100065 basura (count=1293954863) | `!buffer.error()` @138 s |
| 3 | `9a7d793b69ac` | ciclo de vida de dynnode + masters shm huérfanos | sin crash; el disparador de stall salta a los 281 s (39 parkeados, 9 deadlines) | `ZM_GECKO_STALL_END` (falso positivo) |
| 4 | `953a4e8c2147` | + el stall exige `ndead==0` | FF sigue; muere al crear un bloque de la lista de fuentes | `MOZ_CRASH(failed to create shared memory)` @409 s |
| 5 | `5eed63960718` | + censo de dynnodes/arena en el crash | `POOL FULL used=16142336 size=16777216`; censo `used=68 sumcap=3436544` | ídem @405 s |
| 6 | `caca5179e4f2` | + reciclado de buffers por clase + arena 32 MiB | 1800 s vivo; el dispatcher se cae: pop de free-list con cabeza `0x30347a4c7a6f6d` ("mozLz4") | cap fault del root task |
| 7 | `d3f1784b934a` | + asignación siempre del tamaño de clase | 1800 s; `DOUBLE FREE class=1 ... sz=2`: se liberaba el buffer prestado de otro nodo | timeout, poll idle |
| 8 | `5b835a04f41d` | + flag `owned` + `link()` copia el contenido | 1800 s; sin errores de arena; sin crash | timeout, poll idle |
| 9 | `f144008e7d21` | + timestamps de stat estables | 1800 s; el bucle de la lista de fuentes desaparece (8 remapeos de fontcache vs 51) | timeout, poll idle |
| 10 | `67d65b0f37f7` | **ELF final** (sin instrumentación) | 1800 s; mismo estado que 9; gates OK | timeout, poll idle |
| 11 | `67d65b0f37f7` | **ELF final, repetición** | idéntico a 10 (55 mapeos ipc shm, 8 de fontcache, 37 hilos parkeados, 2 deadlines) | timeout, poll idle |
| 12 | `67d65b0f37f7` | **ELF final, URL** `http://10.0.2.2:18081/` | `[net] LINK ok ip=10.0.2.15 gw=10.0.2.2`; sólo DNS (DGRAM), ningún TCP a 10.0.2.2:18081 | timeout, poll idle |

Los boots 1-9 son iteraciones de diagnóstico; 10-12 son el ELF final. El log
del boot 1 se perdió: el script de la URL reutilizó el nombre
`stable-boot-1.log` y lo sobreescribió (el resto de los logs están completos).

## Repetibilidad (ELF final `67d65b0f`)

| Corrida | Boot | Terminal | Estado final |
|---|---|---|---|
| A | 10 | timeout 1800 s | main `tid=7` en `poll(-1)` pipe=8; 37 hilos parkeados, 2 con deadline |
| B | 11 | timeout 1800 s | idéntico |

Contadores idénticos en A y B: 55 mapeos `SHARED dev/shm/org.mozilla.ipc.7.*`,
8 mapeos de `fontcache`, 0 eventos de error (`MOZ_CRASH`, `DOUBLE FREE`,
`CORRUPT`, `POOL FULL`, `NO SLOT`, cap fault), `FSMAP sampled=184 bad=0 PASS`,
`hello_dyn=42`, `Mozilla Firefox 162.0`.

El hilo principal queda en la cola de eventos: el timer de rescan de
fontconfig (~31 s) lo despierta periódicamente, pero ninguna tarea pendiente
completa la captura. No es un deadlock del dispatcher (todos los hilos
parkeados tienen dueño/timer o esperan en la cola) y no se resolvió dentro de
los 1800 s.

## Diagnóstico 1: `!buffer.error()` (SharedMap)

En el boot 12 de ff-shmcap el crash era `MOZ_RELEASE_ASSERT(!buffer.error())`
(dom/ipc/SharedMap.cpp:225) al parsear el header de un mapeo read-only de
`dev/shm/org.mozilla.ipc.*`. Un volcado en el VMFault fatal (boot 2) mostró:

```
[sm] range tmp/ffab/prefs.js va=104880000 len=7c000 d=28 ino=100064 ...
[sm] parse va=104880000 len=7c000 count=11           -> limpio
[sm] range tmp/ffab/prefs.js va=1048fc000 len=7c000 d=28 ino=100065 ...
[sm] parse va=1048fc000 len=7c000 count=1293954863
[sm] entry 0: past dump window nl=31343 cur=6
```

Dos mapeos del **mismo** shm (`dyn_id=28`) con `ino` distinto: entre ambos, el
`dynnode` fue desmapeado por `unlink()` y reutilizado (dos veces: startupCache
y prefs.js). `shm_find(dyn_id, ino, poff)` no encuentra los masters originales
(ino viejo) y crea masters nuevos inicializados con los datos del fichero que
hoy ocupa el slot. El primer mapeo conserva el contenido real; el segundo es
basura ajena. `InputBuffer::checkCapacity` falla al recorrer las entradas y
salta el assert de corrupción.

Fix: `unlink()` marca `unlinked` y el slot se libera en `of_release()` del
último openfile; `link()` copia en vez de compartir el buffer.

## Diagnóstico 2: `MOZ_CRASH(failed to create shared memory)`

`SharedFontList::AppendShmBlock` necesita 1 MiB y `CreateFreezable` falla. El
censo del boot 5 mostró la arena de ficheros dinámicos al tope:

```
[dyn] POOL FULL path=dev/shm/org.mozilla.ipc.7.31 need=1048576 used=16142336 size=16777216
[dyn] census used=68 sumcap=3436544 pool_used=16142336 pool_size=16777216
```

16 MiB consumidos con sólo 3,4 MiB de caps vivos: la arena era bump-only y cada
ftruncate/fallocate perdía su buffer. Fix: reciclado por clases de tamaño +
arena de 32 MiB. Los boots 6-7 encontraron dos bugs del reciclado mismo
(bloques no potencia de dos y liberación de buffers prestados) que quedaron
corregidos en el boot 8.

## Diagnóstico 3: bucle infinito de la lista de fuentes

`fill_stat144()` devolvía la hora actual como mtime de todos los ficheros. El
timer de fontconfig (`FcInitBringUptoDate`, ~31 s) creía que la config había
cambiado en cada vuelta y `gfxFcPlatformFontList::CheckFontUpdates` reconstruía
la lista de fuentes completa (nuevo bloque shm de 1 MiB por vuelta). Con
timestamps fijos por boot: 8 remapeos de fontcache en el boot 9 vs 51 en el 8.

## Teardown: cap nulo

En shmcap boot 11, tras `exit_group(0)` de Firefox:

```
[decodeInvocation] Attempted to invoke a null cap #0
[disp] WriteRegisters err=2 pid=7 tid=103 nr=131
```

El hilo 103 (ya reapeado, TCB borrado) entregaba un fault encolado
(`sigaltstack`) y el dispatcher intentaba escribirle registros. El guard
comprueba `used/state/tcb_cap` antes de reanudar y descarta el fault (borrar el
TCB ya canceló el reply). En los 12 boots de este track no se reprodujo el
evento; el guard no saltó (`resume-skip` = 0 líneas) porque el escenario no se
dio.

## PNG / URL

- PNG: **no**. No hay ningún open/write de `/tmp/ab.png` en ningún boot (sólo
  la línea de comando ecoada). La captura no se llega a pedir.
- URL: **no**. Boot 12: `[net] LINK ok ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3`,
  consultas DNS por DGRAM a 10.0.2.3 y **ningún** connect TCP a
  `10.0.2.2:18081`. Igual que los intentos de ff-clock/ff-lastmile.

## Regresión

En todos los boots del ELF final (10-12):

```
hello_rc_is_42
FSMAP sampled=184 bad=0 PASS
Mozilla Firefox 162.0
```

## Tabla error -> fix

| Error observado | Causa raíz | Fix |
|---|---|---|
| `MOZ_RELEASE_ASSERT(!buffer.error())` | `unlink()` liberaba un dynnode con fds abiertos; el slot se reutilizaba con otro ino y el 2º mapeo shm veía otro fichero | refcount de openfiles + `unlinked`; liberar en el último `of_release` |
| `MOZ_CRASH(failed to create shared memory)` | arena dyn bump-only agotada (16 MiB) con 3,4 MiB vivos | reciclado por clases de tamaño + 32 MiB |
| cap fault del root task en free-list (`%r12`="mozLz4") | bloques asignados con tamaño no potencia de dos y buffers prestados liberados | asignar siempre el tamaño de clase; flag `owned`; `link()` copia |
| stall falso a los 281 s | `idle>=20000` con hilos parkeados que tienen deadline | volcar sólo si `ndead==0` |
| lista de fuentes reconstruida sin fin | `stat` devolvía mtime=ahora | timestamp fijo por boot |
| `WriteRegisters err=2` / null cap #0 | fault encolado de un hilo cuyo TCB ya se había reapeado | descartar el fault si el hilo no está vivo |

## Límites conocidos

- El hilo principal queda esperando en la cola de eventos y no se alcanza
  `exit` ni la captura. Las 3 corridas finales son idénticas; no es un
  deadlock del dispatcher sino una tarea de Gecko que no completa.
- El cap nulo de teardown no se reprodujo en estas corridas: el fix está
  justificado por el error observado en shmcap boot 11 y el camino de código
  cubierto, no por una corrida propia con el guard disparado.
- La log del boot 1 se perdió por sobreescritura del nombre (los demás logs
  están completos).
- La CNode raíz sigue siendo 8192 slots (configuración del kernel prístino).

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/stable-boot-N.log.gz` | log serial completo de cada boot (N=2..11) |
| `logs/stable-url-boot-1.log.gz` | log completo del intento de URL |
| `logs/*.log.time` | duración por boot |
| `hashes.txt` | sha256 de kernel, parches base, parche entregado, ELF final y logs |
| `../../src/firefox-bringup/stable/ff-stable.patch` | parche contra ff-shmcap |
| `../../src/firefox-bringup/stable/README.md` | mecanismos |
