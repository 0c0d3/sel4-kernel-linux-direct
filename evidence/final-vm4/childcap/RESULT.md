# ff-childcap - RESULT: presupuesto de caps del proceso hijo

Track sobre **ff-marionette** (`src/firefox-bringup/marionette/ff-marionette.patch`,
a su vez sobre ff-untyped). Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-childcap` (sin espacios). Un QEMU por boot,
logs únicos. Kernel seL4 **prístino** en los 7 boots:

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/childcap/`
(`ff-childcap.patch` contra ff-marionette + README) y este directorio (logs
seriales completos por boot, censo, tabla de ciclos, hashes).

## Veredicto

**El CNode raíz no era el límite del proceso hijo.** El hijo del browser
moría por un bug del dispatcher: `plat_exec` borraba `fs_base` antes de
resolver el path y, cuando el exec fallaba (binarios auxiliares que sólo
existen en la imagen FF-FS: gfxtest, crashreporter --ping-cleanup), el proceso
seguía con `fs_base=0`; la escritura de `errno` de libc
(`mov %eax,%fs:(%rcx)`, `rcx=-0xd8`) faultaba en `0xffffffffffffff28` y
terminaba en `MOZ_CRASH`. El fix (restaurar la TLS en los caminos de fallo)
hace que el hijo salga con 127 como en Linux, sin VMFault.

La premisa `free_n=1 = CNode lleno` no se sostiene: `free_n` es el tamaño de
la free-list; los slots disponibles son `(empty.end - cursor) + free_n` =
**2748** en el fork del browser (el agotamiento real de otros tracks era con
`cursor=8192`). El censo del hijo en ese fork era 1078 caps (1042 frames + 32
tablas + TCB/CNode/PML4). Con el ataque (d), copia perezosa por snapshot en
swap, el hijo arranca con **531 caps** y sólo materializa un frame cuando toca
la página: slots disponibles 1960 -> 2748.

`NewSession` sigue sin responder. Marionette queda en
`DEBUG Waiting for initial application window`
(`browser-idle-startup-tasks-finished`), el hilo principal del browser sigue
vivo ciclando futexes y Firefox nunca lanza el proceso de contenido (no hay
fork de proceso de contenido en ningún boot). **No hay PNG.**

Regresión OK en los 7 boots: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

## Tabla de ciclos (7 boots de un presupuesto de 12)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 1 | `a1af7dd5aeee` | CONTROL + censo `[caps]` por proceso (reproducir) | hijo forkeado: 1078 caps; `free_n=1` con cursor=6233 (1960 disponibles); `[exec] enter pid=10 path=gfxtest fs=31400780` -> VMFault `ip=30eeed4d addr=ffffffffffffff28 fs=0` | `MOZ_CRASH` del hijo; NewSession sin respuesta; timeout 1520 s |
| 2 | `67ab0c127ed4` | `fs_base/gs_base/tid_addr` se restauran si el exec falla | `[exec] fail pid=10 ... err=-2 fs_after=31400780`; `pid=10 exit_group(127)`; crashreporter ídem | sin VMFault; NewSession esperando; timeout |
| 3 | `fee7224b9d5e` | ataque (d): fork perezoso con snapshot en swap | hijo: 523 perezosas, 325 eager (shm), caps 1078 -> 531; totales `pagecaps` 3408 -> 2662; disponibles 1960 -> 2748 | NewSession esperando; timeout |
| 4 | `fee7224b9d5e` | mismo ELF; `services.settings.server=""` + `MOZ_DISABLE_NONLOCAL_CONNECTIONS=1` (¿tarea idle colgada en red?) | sin cambio de estado: `Waiting for initial application window` | timeout; sin NewSession |
| 5 | `cfe40a266f84` | diagnóstico: stackwalk del hilo principal del browser en cada dump periódico | cadena de retornos libxul resuelta (TimeStamp/startup timeline); NewSession esperando | timeout; sin NewSession |
| 6 | `cfe40a266f84` | mismo ELF; prefs newtab/startup mínimos (`browser.newtab.preload=false`, `browser.newtabpage.enabled=false`, `browser.startup.page=0`) | sin cambio: `Waiting for initial application window` | timeout; sin NewSession |
| 7 | `0e3b1e145f83` | plazo del park de poll infinito 5 ms -> 100 ms (¿el tick constante impide madurar el idle?) | sin cambio: NewSession esperando; menos líneas de log | timeout; sin NewSession (ciclo descartado: no se incluye en el parche final) |
| 8 | `cfe40a266f84` | ELF final, timeout largo 2700 s (¿es lentitud o cuelgue?) | 45 min, 570k+ líneas de actividad, `Waiting for initial application window` sin avanzar | timeout 2720 s; sin NewSession |

Los boots 4 y 6 cambian sólo el entorno/prefs sobre el mismo ELF que 3 y 5
respectivamente; cada uno prueba una hipótesis distinta y ninguna se repite.
El boot 8 confirma que en 45 min no se desbloquea: no distingue cuelgue de
lentitud extrema, pero descarta que el plazo normal de 25 min sea el único
límite.

## Censo del hijo (antes/después)

`[caps]` cuenta por proceso todos los caps del CNode raíz: 1 por frame
mapeado (un span LargePage cuenta 1), 1 por tabla de páginas cacheada, 1 TCB
por hilo vivo y los objetos del proceso (TCB/CNode/PML4; el frame de IPC ya
está contado como frame mapeado).

Fork del browser (pid 8 -> hijo):

| Medición | Boot 2 (eager) | Boot 3 (lazy, ataque d) |
|---|---|---|
| páginas del padre | 12067 | 13071 |
| spans copiados | 191 (97792 pág.) | 189 (96768 pág.) |
| páginas 4 KiB copiadas | 847 | 325 |
| páginas 4 KiB **perezosas** | 0 | **523** |
| file-backed compartidas por re-fault | 98 spans + 214 4k | 98 spans + 214 4k |
| ceros -> hueco | 258 | 255 |
| caps del hijo (frames+PT+obj) | 1042+32+4 = **1078** | 515+12+4 = **531** |
| `pagecaps` totales tras el fork | 3408 | 2662 |
| `ptcaps`/`tcbcaps`/`objcaps` | 108/42/18 | 67/42/15 |
| `cursor` / `free_n` | 6233 / 1 | 5444 / 1 |
| **slots disponibles** | 1960 | 2748 |

En el hijo del boot 3: 326 frames 4 KiB + 189 LargePage + 12 tablas + TCB +
CNode + PML4. Los 325 4 KiB que siguen eager son vistas `PG_SHM`
(MAP_SHARED), que se dejan como estaban para no cambiar su contabilidad.

## Modelo de caps (qué es posible)

- **Un mapeo vivo = un cap**: en seL4 x86-64 el cap de frame mapeado lleva el
  ASID (`cap_vm_attributes`), así que el mismo cap no puede mapearse en dos
  vspaces. Cada mapeo en otro vspace exige un cap derivado (`CNode_Mint`).
  COW no ahorra slots (sólo frames físicos); lo que ahorra es no mapear
  (ataque d) o compartir el vspace entero (CLONE_VM/vfork).
- **CNode hijo (ataque c)**: el CNode raíz tiene radix 13 y guard 51
  (`64-13`); guard+radix consumen los 64 bits del CPtr, así que no se puede
  descender a un CNode hijo para usarlo como *service cap*. `CNode_SetGuard`
  no existe en este kernel; `CNode_Mint` copia guard/radix; `TCBConfigure`
  sólo cambia el guard del cspace root del TCB. Sí sirve para caps que
  resuelve el kernel (fault endpoints): CNode hijo radix 10 + guard 10 del TCB
  -> CPtr `slot << 44`; 38 hilos de pid 8 = 38 slots ahorrados por 1.
- **Padre (ataque b)**: el padre vive con 38 hilos y 1605 caps de página; no
  hay un estado seguro para revocarlas. La evicción ya reclama páginas
  file-backed limpias bajo presión.
- **CNode raíz**: 8192 slots fijados por el kernel prístino
  (`cnode_bits=13`), irreductible sin recompilarlo.

## Por qué el hijo no llegaba: evidencia

1. `[exec] enter pid=10 tid=10 path=/usr/lib/firefox/gfxtest fs=31400780`
   seguido de `[disp] exec ... FF-FS disk file ... needs file-backed
   mmap/exec` y `VMFault ... ip=30eeed4d addr=ffffffffffffff28 fs=0`.
2. `libc.so.6` del guest, `execve+0x1d`: `mov 0x1140ad(%rip),%rcx` (errno TLS
   offset) `neg %eax` `mov %eax,%fs:(%rcx)`; `rcx=-0xd8`, `fs_base=0`.
3. En el host (mismo Firefox 162), gfxtest y crashreporter --ping-cleanup se
   executan normalmente en el arranque: el exec fallido no es un crash de
   Firefox, es un binario que no está en el ramfs.
4. Tras el fix, el mismo hijo termina con `exit_group(127)`.

## Censo final

En el fork del browser (boot 3, ELF final), CNode raíz:

```
[caps] fork-post pid=8  npages=13071 pagecaps=1605 (4k=1318 large=287 large_cover=146944) pt=41 tcbs=38 obj=3
[caps] fork-post pid=11 npages=12759 pagecaps=515  (4k=326  large=189 large_cover=96768)  pt=12 tcbs=1  obj=3 swap=523
[caps] fork-post TOTAL procs=5 pagecaps=2662 ptcaps=67 tcbcaps=42 objcaps=15 cursor=5444 free_n=1
```

Es decir: de los 8192 slots, 1923 están fijos desde el boot (untyped, arenas
swap/ramfs/pages, ventanas, tablas del vspace raíz, imagen del root task),
2786 son de los procesos (2662 frames + 67 tablas + 42 TCB + 15 objetos),
~692 son masters de shm del page cache y **2749 están vírgenes** (más el
slot de la free-list). El CNode raíz no está agotado en este caso.

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/childcap-boot-{1..7}.log.gz` | log serial completo de cada boot |
| `logs/*.log.time` | inicio/fin de cada boot |
| `logs/boot-N.driver.log` | salida del driver de cada boot |
| `boot-ledger.txt` | ELF sha256, configuración y terminal por boot |
| `hashes.txt` | sha256 de kernel, parche base, parche entregado, ELFs y logs |
| `run_guest.sh`, `run_marionette.py` | driver de boot usado |
| `mkpatch.sh`, `dis.py`, `decode.py`, `refs.py` | generación/verificación del parche y análisis offline |
| `../../src/firefox-bringup/childcap/ff-childcap.patch` | parche contra ff-marionette |
| `../../src/firefox-bringup/childcap/README.md` | mecanismos, mediciones, límites |
