# ff-gecko - RESULT

Track **W** sobre **ff-clock**. Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-gecko` (sin espacios). Kernel seL4 **prístino**
en los 9 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/gecko/`
(`ff-gecko.patch` contra ff-clock, sha256 `cc2aae0c…eca2`, + README) y este
directorio (logs seriales completos comprimidos por boot, driver logs, ledger y
hashes).

## Veredicto

**El deadlock de arranque Gecko/GLib está roto.** Antes, Firefox quedaba idle
con los 41 hilos parkeados y el hilo principal esperando para siempre una
condvar (`main` tid=4, `FUTEX_WAIT` sobre `0x534385f8`, B0
`__pthread_cond_wait_common` <- B1
`mozilla::detail::ConditionVariableImpl::wait_for`). Ahora Firefox avanza más
allá de ese punto en todos los boots 7/8/9 y muere en un terminal **nuevo y
distinto**: `MOZ_CRASH(failed to map shared memory)` por agotamiento de slots
del CNode raíz (8192, fijado por el kernel prístino). **No se produjo el PNG**;
la URL tampoco se llega a pedir porque el crash ocurre durante el arranque.

La causa raíz del deadlock quedó identificada y corregida con dos bugs
encadenados de `epoll` (ver abajo), confirmados cruzando el dump del guest con
una corrida de referencia del **mismo binario en el host** (método de
diagnóstico, no evidencia seL4).

## Causa raíz del deadlock (evidencia)

| # | Bug | Evidencia en el guest | Fix |
|---|---|---|---|
| 1 | `core_park_service` caso epoll llamaba `epoll_scan(p,id,0,0)` y el bucle `for (...; count < maxev; ...)` no se ejecuta nunca con `maxev=0`: un hilo parkeado en `epoll_wait` **jamás** podía ser despertado por readiness, sólo por timeout. | boot 3, volcado `[G]`: `T tid=106 pk=7 fd=0 ... dl=4295006172165998` (~50 días de timeout), mientras `[G] G epoll=0 n=1 fd18=1`, `[G] G pipe=3 ... count=11`: el fd 18 (extremo lectura del pipe 3) tenía 11 bytes y el hilo epoll seguía parkeado. | `epoll_scan`: si `evptr==0` (sonda de readiness) se escanea el conjunto completo (`maxev = epolls[id].n`). |
| 2 | El evento de `epoll_wait` se escribía con layout equivocado: 16 bytes por evento y `data` en +8. Linux usa `struct epoll_event` **packed**: 12 bytes, `events`@0 y `data`@4. | boot 4: con (1) corregido, el hilo epoll despierta pero gira: historial `h0 nr=232 a1=f ret=1` (`epoll_wait` devuelve 1) y vuelve a `epoll_wait` sin leer fd 18 ni despachar nada. El guest leía `data=0` y no sabía qué fd tenía el evento. | Escribir 12 bytes packed: `events`@0, `data`@4, stride 12. |

Encadenamiento causal: el hilo epoll es el que, en una corrida sana,
señaliza la condvar donde espera `main`. En la corrida de referencia del host
(mismo `libxul.so`, verificado por sha256) el que hace
`pthread_cond_signal` sobre esa condvar es un hilo con la cadena
`__condvar_quiesce_and_switch_g1 <- pthread_cond_signal <-
ConditionVariableImpl::notify_one <- libxul+0x630532e <- libxul+0x507f380
<- libxul+0x3a4a282 <- libxul+0x592ffa7 <- libxul+0x592fdf7 <- start_thread`.
Los offsets `0x592ffa7/0x592fdf7/0x3a4a282` son exactamente los del hilo epoll
parkeado del guest (`T tid=106`, stack). Con el evento ilegible, ese hilo
nunca procesa la cola y `main` nunca recibe la señal.

## Tabla de ciclos (9 boots, presupuesto 10)

| # | ELF sha256 (12) | Hipótesis / cambio | Medición y terminal |
|---|---|---|---|
| 1 | `94582a766195` | reproducir el estado con volcado completo | ABORTADO a los 17 s: el patrón de fin coincidió con la línea de comando ecoada; QEMU muerto antes de correr Firefox |
| 2 | `94582a766195` | ídem | STALL reproducido: 41/41 hilos parkeados, `main` en `pthread_cond_wait` <- `ConditionVariableImpl::wait_for`; `loop=22380` |
| 3 | `ac1fda023ee5` | volcado ampliado: objetos ±256 B, tabla de fds, pipes/eventfd/epoll, historial | idéntico; `epoll 0 fd18 listo` con `pipe 3 count=11` y el hilo epoll parkeado con timeout de ~50 días |
| 4 | `0482feafb1d0` | **FIX 1**: readiness de epoll | el hilo epoll ya no queda parkeado; gira en `epoll_wait` sin consumir fd 18. Deadlock persiste (40 parkeados + 1 girando) |
| 5 | `830fed34b11b` | volcado profundo: registros, stacks, historial de todos los hilos | confirma que `main` espera la condvar con mutex libre y sin ningún otro hilo que la referencie; costo de serial alto |
| 6 | `3d89ee80e26c` | disparador exigiendo ≥5 hilos de pid>2 | FALSO POSITIVO: el disparador saltó en el arranque del shell (spin de lectura serial) |
| 7 | `d52045c2403b` | **FIX 2**: `epoll_event` packed | **DEADLOCK ROTO**: Firefox avanza y muere con `MOZ_CRASH(failed to map shared memory)`; rc=139 |
| 8 | `325d1c862a6c` | censo de caps + MADV_DONTNEED real (descartado de la entrega: mismo terminal, sin beneficio medido) | mismo terminal; censo: `pagecaps=5320 ptcaps=55 tcbcaps=42 proccaps=16 shm=534 untyped=96 cursor=8192 free_n=0` |
| 9 | `08d7b9e5145f` | **validación final del ELF entregado** (patch final): `hello_dyn` + intento de screenshot de la URL | `hello_rc_is_42`; `MOZ_CRASH(failed to map shared memory)` otra vez; la URL nunca se pide |

## Tabla de hilos parkeados (stall prístino, boot 3)

41 hilos vivos, 41 parkeados: 36 `futex`, 1 pipe-read, 1 poll, 1 epoll_wait,
2 wait4 (init y shell). Regiones de uaddr: `0x534xxxxx` ×15, `0xf9exxxxx` ×11,
`0x398xxxxx` ×4, `0xf9exxxxx`… (detalle completo abajo). Todos los waiters de
futex tienen `val == cur` (correctamente parkeados para el estado de memoria
actual). Ningún hilo tiene `never-ran`.

| tid | pk | uaddr | val/cur | nw | deadline | quién debería despertarlo |
|---|---|---|---|---|---|---|
| 4 (main) | futex | 534385f8 (boot 3) / 53437338 (boot 5) | 0/0 | 125 | - | `pthread_cond_signal` de la condvar (`cond=53437310`, mutex asociado `534372e0` **libre**, medido en boot 5); nadie la señaló jamás; el señalizador esperado es el hilo epoll |
| 101 | pipe-read | - (pipe 0, fd 6) | - | 0 | - | escritura en pipe 0 (fd 7 abierto); ningún hilo corre |
| 102 | futex | 398299d0 | 7/7 | 7 | - | `g_async_queue`/`g_thread_join` de GLib |
| 103 | poll | - (pipe 1) | - | 0 | - | evento en pipe/eventfd del GMainContext |
| 106 | epoll | - (epoll 0, fd18) | - | 0 | 4295006172165998 | fd 18 listo (pipe 3 con 11 bytes) — **bug 1/2 lo impedían** |
| 105 | futex | 39828e48 | ffffffff/ffffffff | 0 | - | unlock del RWLock/mutex en estado write-locked |
| 135-141 | futex | f9ecb0xx-f9ecb5xx | ffffffff/ffffffff | 0-1 | - | unlock de 7 RWLock en estado `0xffffffff` (write-locked + readers/writers waiting); dueño no legible en el word |
| 109,111,112,119,121-126,128-134,142-148 | futex | 5349xxxx / f9exxxxx / 101xxxxx | 0/0 o 8/8 | 0-216 | algunos | condvars/arenas de worker threads; sin waker identificable en el dump |
| 107,108,120,145,146 | futex | varias | 0/0 | - | sí | esperas con deadline (timeout real); 120 reintenta cada 1 s |
| 1, 2 | wait4 | - | - | 0 | - | zombie hijo (shell/init) |

El volcado completo de los 41 hilos (registros, cadena rbp, stack scan,
palabras de stack, objetos futex, tabla de filemaps, anillo de futex, tabla de
fds) está en `logs/gecko-boot-5.log.gz` y el resumen simbolizado en
`logs/boot-5.symbolized-dump.txt.gz`.

## Terminal exacto

Antes (boot 3, reproducido en 2 y 5):

```
[G] T tid=4 pk=1 ... ua=534385f8 val=0 cur=0 gr=4 ... nw=125
[G]   B tid=4 0 ret=30e9b5bd fm=4294967295+0    (__pthread_cond_wait_common)
[G]   B tid=4 1 ret=10093f13 fm=4294967295+0    (ConditionVariableImpl::wait_for)
```

Después (boot 9, ELF entregado):

```
[disp] MOZ_CRASH reason (pid=5): MOZ_CRASH(failed to map shared memory)
[disp] pid=5 killed by VMFault addr=0 class=unmapped-data-or-fetch
[pstat] npages=... cursor=8192 free_n=0 ...
```

## Capas restantes (nuevo terminal)

1. **Techo de slots del CNode raíz** (8192, fijado por la config del kernel
   prístino). El censo del boot 8 muestra que el grueso son caps de páginas
   (`pagecaps=5320`) y masters de shm (`shm=534`); las vistas de `MAP_SHARED`
   se mintean una por mapeo y no son evictables. Al mapear 1 MiB compartido
   falla `alloc_object NO-SLOT` y Firefox hace `MOZ_CRASH`.
2. `posix_spawn`/vfork con `CLONE_VM`: el spawn de `gfxtest` sigue dando
   ENOSYS (`vfork pid=4 npages=7045 too large for eager copy`).
3. Señales sin entrega real (no es la causa del deadlock: la referencia del
   host con **todas** las señales suprimidas por gdb también produce el PNG).
4. Símbolos: `libxul.so` está stripped (sólo `.dynsym`, `.gnu_debuglink` a
   `libxul.so.dbg` ausente en el host), por eso las cadenas internas de
   libxul quedan como offset.

## Gates

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | no se tocó en los 9 boots |
| `ff-gecko.patch` aplica limpio a ff-clock | ✅ | `patch -p1` sobre copia limpia de `ff-clock/proj` |
| El patch reconstruye el ELF entregado | ✅ | build clean-room `08d7b9e5…9204` == `proj/out/root-task.elf` |
| Deadlock de arranque roto | ✅ | boots 7/8/9 avanzan más allá del stall; el terminal viejo ya no aparece |
| PNG producido por Firefox | ❌ | nuevo terminal: agotamiento de CNode |
| URL local pedida | ❌ | el crash ocurre antes de la red |
| Regresión `hello_dyn` = 42 | ✅ | boot 9: `hello_rc_is_42` |
| Sin GIF | ✅ | no se generó ninguno |

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/gecko-boot-N.log.gz` | log serial completo de cada boot |
| `logs/boot-N.driver.log`, `*.log.time` | comandos exactos y duración |
| `logs/boot-5.symbolized-dump.txt.gz` | volcado profundo simbolizado |
| `boot-ledger.txt` | ELF sha256 y resultado por boot |
| `hashes.txt` | sha256 de kernel, patch, ELF y logs |
| `tools/` | driver, scripts de simbolización y los gdb scripts usados en la referencia del host |
| `../../src/firefox-bringup/gecko/ff-gecko.patch` | parche contra ff-clock |
| `../../src/firefox-bringup/gecko/README.md` | mecanismos, límites y verificación |
