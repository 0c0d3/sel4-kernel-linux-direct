# rootcause - bug hunt del código y causa raíz del bloqueo de Firefox

Base: **ff-childcap** (`src/firefox-bringup/childcap/ff-childcap.patch`).
Kernel seL4 **prístino** en todos los boots
(`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`), sin
recompilar ni parchear. Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-rootcause`. Sin sudo/apt/descargas. Sin GIF.

Entregables: este parche (`ff-rootcause.patch` contra ff-childcap) y
`evidence/final-vm4/rootcause/` (logs seriales completos por boot, tabla de
ciclos, hashes).

## Veredicto

**No se produjo el PNG.** Se corrigieron bugs reales de la personalidad y se
localizó el punto exacto del bloqueo con instrumentación propia del browser
(hitos en JS dentro de la imagen FF-FS, sin recompilar Firefox): la primera
ventana se crea (`Services.ww.openWindow` retorna, igual que en el host) pero
el documento XUL `browser.xhtml` nunca llega a parsearse (0 de 59 marcas
insertadas ejecutadas; `global-scripts.js` y `browser.js` tampoco corren), así
que Marionette queda esperando `browser-idle-startup-tasks-finished` y
`WebDriver:NewSession` no responde. El hilo principal sigue vivo en su loop de
eventos (no hay deadlock de futex observable: todos los parks tienen
wake/resume), y no se crea ningún proceso de contenido (no existe el hilo
`IPC Launch`).

## Tabla de ciclos

| # | ELF sha256 (12) | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 1 | `a22b94018fcc` | diagnóstico: nombre de cada hilo (`prctl PR_SET_NAME`), fds del poll del hilo principal | 41 hilos, sin `IPC Launch`; el poll del principal siempre vuelve "ready" (fd 8 y 27, tmo=0); `gmain` gira en poll (5 ms) | `Waiting for initial application window`, sin sesión |
| 2 | `a9b6feb85c16` | censo `[cen]` por hilo + contadores de poll + `console` a stdout | consola: fallos de SQLite (`places.sqlite`, `formhistory.sqlite`, NS_ERROR_STORAGE_IOERR) y error de PlacesUtils; recursos NO agotados (hilos 42/48, pipes 15/32, fd máx 41) | ídem |
| 3 | `0fb91574e253` | logs de agotamiento de tablas + forzar `promiseAllWindowsRestored` en la imagen del browser | la sesión tampoco aparece aunque se saltee la espera de session restore | ídem |
| 4 | `11d3f2d51225` | fix `fsync`/`fdatasync`/`flock`/`msync` + hitos JS en el browser | 7 hitos `browser-before-ui-startup`, después nada; los errores de SQLite siguen | ídem |
| 5 | `7916ca3bfb70` | subir tablas fijas (MAX_FD 64→256, hilos 48→96, ...), `socketpair` duplex, timeout de epoll con signo, wake multi-fd | `places.sqlite` ya abre (fd 68 > 64 era el límite); sigue sin sesión; 7 hitos y nada más | ídem |
| 6 | `7916ca3bfb70` | hitos dentro de `browser-main.js` y fases `onBeforeInitialXULLayout`/`onDOMContentLoaded`/`onLoad`/`_delayedStartup` | 7 hitos `browser-before-ui-startup`; **ningún** hito de `global-scripts.js` ni de fases | ídem |
| 7 | `7916ca3bfb70` | marcas dentro de `browser.xhtml` (cada 25 elementos) | 7 hitos y **0 marcas xhtml**: el parser no ejecuta ni el primer `<script>` | ídem |
| 8 | `7916ca3bfb70` | marcas en `BrowserWindowTracker.openWindow` + listeners del documento | `ww before openWindow`, `ww after openWindow`; **ninguno** de los eventos del documento | ídem |
| 9 | `d89696692a12` | traza de lecturas del JAR | descartado: con el host cargado no llegó a la ventana antes del timeout | sin datos |
| 10 | `d89696692a12` | watchdog JS tras `openWindow` | `[fffs] virtio TIMEOUT sector=486040` → `filemap large pread FAILED` → `VMFault` en libxul → `MOZ_CRASH` del browser | browser muerto (bug del driver, corregido) |
| 11 | `343fd30f39ca` | fix del driver virtio-blk + marcas en `openWindow` | el browser sobrevive bajo carga; `win href0=about:blank ready0=complete` (igual que el host) y después nada: ni `MozBeforeInitialXULLayout`, ni `DOMContentLoaded`, ni `load` | sin sesión |
| 12 | `9b34de821dc2` | wakeup perdido: todo park de futex sin timeout lleva deadline blando de 1 s que despierta con retorno 0 (spurious wakeup legal) | mismo terminal (NewSession sin respuesta): la hipótesis no se confirma; el cambio se descarta y **no** está en el parche final | sin sesión |

Las imágenes del browser usadas en los boots 4-8/11 son diagnósticas (omni.ja
repackado como zip estándar con `dump()`); no forman parte del parche de la
personalidad y se describen en `evidence/final-vm4/rootcause/`.

## Parte A - bugs de implementación corregidos

| Error observado | Causa raíz | Fix |
|---|---|---|
| `fsync`/`fdatasync` → ENOSYS (en el host con shim: SQLite "disk I/O error"; en el guest: `NS_ERROR_STORAGE_IOERR`) | los syscalls de durabilidad no estaban implementados | `fsync`/`fdatasync` devuelven 0 para archivo/dir/devnull y EINVAL para pipes/sockets/tty, como Linux; `flock`/`msync`/`syncfs` aceptados |
| `fcntl` con números de comando cruzados | `F_GETLK(5)`/`F_SETLK(6)` se trataban como `F_GETOWN`/`F_SETOWN` (que son 9/8); `F_GETLK` no escribía el `struct flock` | `F_GETLK` escribe `l_type=F_UNLCK`/`l_pid=0`; `F_SETLK(W)` advisory OK; `F_SETOWN`/`F_GETOWN`/`F_SETSIG`/`F_GETSIG` OK |
| `epoll_wait(-1)` registrado como tmo=4294967295 (49 días) | el argumento `int` no se sign-extendía | cast a `int32_t` antes de `int64_t` |
| pollers multi-fd no se despertaban por fds distintos del último | `park_pipe` guardaba un solo pipe y `plat_pipe_wake` filtraba por él | `plat_pipe_wake` re-evalúa `plat_poll_ready` (todo el set) para cualquier poller |
| `socketpair` medio dúplex (un pipe, no dos direcciones) | se aproximaba un socketpair como un único pipe | par de pipes con dos `FD_LOOP` (lectura de uno, escritura del otro), como el loopback TCP existente |
| `MAX_FD=64` con el browser necesitando fd 68+ | tabla de fds fija demasiado chica (el host usa ~100 fds; en el guest `places.sqlite` fallaba y con la tabla más grande abre) | MAX_FD 64→256, MAX_OPENFILES 256→1024, MAX_THREADS 48→96, MAX_PIPES 32→64, MAX_EVENTFDS 32→64 |
| `envp`/`argv` truncados a 32 entradas | Firefox lanza hijos con ~91 variables de entorno | 256 entradas |
| `VMFault` fatal tras `[fffs] virtio TIMEOUT` (browser muerto) | el driver virtio-blk abandonaba el request a los ~tens de ms de spin; el DMA viejo se reusaba para el request siguiente (corrupción) y la falla de página file-demand mataba el proceso | esperar en tiempo de guest (60 s) con yields; si de verdad no responde, marcar el device muerto para no reusar el DMA |
| `exec` que falla después de desmapear el espacio viejo deja el proceso inconsistente | el camino de error vuelve al guest con la imagen ya destruida | sentinel `ERR_EXEC_FATAL`: el proceso se mata (SIGKILL) y el hilo sale, como Linux |

## Parte B - causa raíz

Cadena medida hito a hito (sin recompilar Firefox; los hitos se agregaron a
`omni.ja`, repackado como zip estándar, y se sirvieron desde una copia de la
imagen FF-FS):

1. Marionette está activo y espera `browser-idle-startup-tasks-finished`.
2. `BrowserGlue._beforeUIStartup` termina (7 consumidores
   `browser-before-ui-startup`).
3. La primera ventana se crea: `BrowserWindowTracker.openWindow` llama a
   `Services.ww.openWindow(...)` y **retorna** el objeto window. El documento
   inicial es `about:blank` completo, exactamente igual que en el host.
4. `browser.xhtml` **nunca** ejecuta su primer `<script>`: de 59 marcas
   insertadas (cada 25 elementos, más `<head>`, `<body>` y el primer script),
   **0** se ejecutaron. `global-scripts.js` y `browser.js` tampoco se cargan.
5. Por eso nunca se dispara `MozBeforeInitialXULLayout` ni se crea el tab, no
   nace ningún proceso de contenido (no hay hilo `IPC Launch`), session
   restore no termina, no se agendan las idle tasks por ventana y
   `WebDriver:NewSession` no responde.

El hilo principal sigue vivo en su loop de eventos: el wait-graph de futexes
del log no muestra ningún park sin wake/resume, así que el bloqueo no es un
mutex retenido por un hilo muerto. Se probó además la clase "wakeup perdido"
(boot 12: despertar todo park de futex sin timeout cada 1 s con retorno 0,
spurious wakeup legal de POSIX) y **no** cambió el terminal, así que se
descarta y no está en el parche final. La causa exacta del no-parseo de
`browser.xhtml` queda abierta; lo medido acota el problema a la cadena
`nsWindowWatcher.LoadURI -> nsJARChannel` (el worker `StreamTransport` no
llega a abrir/map el JAR en el guest, a diferencia del host).

## Límites conocidos

- `AF_UNIX socket()` sigue sin implementarse (sólo `socketpair`).
- Las señales con handler nunca se entregan (`kill` las descarta): `SIGCHLD`
  no se genera al morir un hijo, los zombies no se reapean por esa vía.
- `select`/`pselect6` no bloquean de verdad (timeout con puntero → 0
  inmediato; NULL → EINTR inmediato).
- Un `exec` que falla después de desmapear el espacio viejo se documenta y se
  convierte en salida forzada del hilo.

---

# Continuación (segunda sesión, 2026-12-17)

Presupuesto de boots de esta sesión: 16 (13..28, el 15 se abortó sin QEMU y no
cuenta). Kernel seL4 prístino en todos:
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.
Logs nuevos en `logs-continuation/`, ledger en `boot-ledger.txt` (continuación).

## Veredicto de la continuación

Se encontraron y corrigieron **dos causas raíz más**, ambas en la personalidad
(no en el kernel), y el browser pasó de "0 de 59 marcas de browser.xhtml" a
**parsear browser.xhtml completo y crear el tab browser**:

1. **Reserva de 16 GiB que no cabía en la región mmap de 16 GiB** ->
   `NS_ERROR_OUT_OF_MEMORY` al cargar cualquier documento chrome XUL.
2. **`arch_prctl` con los códigos de GS cruzados** -> el runtime wasm (RLBox)
   abortaba el proceso principal (`wasm_rt_syscall_set_segue_base: EINVAL`).

Con ambas corregidas, Firefox llega a `onDOMContentLoaded`, `Tabbrowser.create`,
lanza el proceso de contenido (`exec firefox-bin`) y Marionette recibe
`WebDriver:NewSession`. **No se produjo el PNG**: NewSession todavía no
responde (tareas idle sin terminar y un crash del proceso de contenido).

## Causa 1: reserva de 16 GiB > techo de la región mmap

Medición (boots 16-17, imagen con progress listener):

```
MILESTONE wp state=110001 status=0 name=jar:...browser.xhtml
MILESTONE ob chrome-document-global-created data=null
MILESTONE wp state=10010 status=2147942414 name=jar:...browser.xhtml   <- 0x8007000E OOM
```
justo antes, 10 intentos fallidos:
```
[jt] mmap_pick FAIL pid=8 use=105219000 plen=400000000 cursor=105219000
```
`0x400000000` = 16 GiB, `PROT_NONE`, `MAP_PRIVATE|MAP_ANONYMOUS` (el primero
además `MAP_NORESERVE`). La región era `[0x30000000, 0x400000000)` = 15.25 GiB.

Confirmación en el host sin boot (`bigmmap.c`, sólo falla mmap >= 16 GiB):
el mismo Firefox del host imprime los mismos 10 hitos y no llega a
`bm browser-init.js`. Es decir, la reserva fallida por sí sola explica el
terminal.

Fix (`syscall_core.h`): `MMAP_REGION_HIGH` `0x400000000` -> `0x400000000000`
(64 TiB). Las reservas son dispersas y las páginas se mapean bajo demanda.

Verificación guest (boot 18): `[disp] anon mmap pid=8 use=103204000
plen=400000000 flags=4022` (éxito), y en boots 19-21 ya no aparece el evento
`status=2147942414`.

## Causa 2: arch_prctl ARCH_SET_GS/GET_GS con números equivocados

Medición (boot 26, `MOZ_LOG=nsDocShell:5,LoadGroup:4,nsJarProtocol:5`): el
canal JAR de browser.xhtml entrega `OnStartRequest` y un `OnDataAvailable`, y
acto seguido:

```
wasm_rt_syscall_set_segue_base error: Invalid argument
Redirecting call to abort() to mozalloc_abort
[disp] VMFault pid=8 tid=8 ip=10053931 addr=0 ...
[disp] MOZ_CRASH reason (pid=8): Redirecting call to abort() to mozalloc_abort
```

`wasm-rt-impl.c` hace `syscall(SYS_arch_prctl, ARCH_SET_GS, base)`; en Linux
`ARCH_SET_GS=0x1001` (`SET_FS=0x1002`, `GET_FS=0x1003`, `GET_GS=0x1004`). La
personalidad trataba `0x1004` como SET_GS e inventaba `0x1005` GET_GS, así que
`0x1001` caía en EINVAL y wasm2c abortaba.

Fix (`syscall_core.c` caso 158): `0x1001`=SET_GS, `0x1002`=SET_FS,
`0x1003`=GET_FS, `0x1004`=GET_GS.

Verificación guest (boot 27, mismo ELF que boot 26 + fix):
`MILESTONE phase onBeforeInitialXULLayout`, `MILESTONE phase
onDOMContentLoaded`, 21 marcas `bm`, `browser-window-domcontentloaded-tabbrowser
Tabbrowser.create`, etc. (en el boot 11 anterior: 0 marcas y ninguna fase).

## Siguiente límite medido: memoria para el proceso de contenido

Boot 27 (3 GB QEMU), al lanzar el proceso de contenido:
```
[u] fork-pre used<=2820MiB free>=240MiB ex=31/96 live_objs=2755
[disp] alloc_object FAILED type=9 sizebits=21 slots_used_cursor=5905 free_n=449
[disp] fork large alloc err=4294967195 va=f8800000     (-101)
[caps] fork-abort ...
```
Boot 28 con `MEM=size=6G` (sólo QEMU; kernel intacto): el fork del contenido
completa, `[exec] enter pid=12/13 path=/usr/lib/firefox/firefox-bin`,
corren las tareas `browser-idle-startup`, y Marionette registra
`0 -> [0,1,"WebDriver:NewSession",{}]`. Aun así NewSession no responde:
el proceso de contenido pid=12 muere con `VMFault ip=5141b040 addr=0`
(lectura NULL) y las idle tasks no terminan.

## Próximos pasos concretos

1. El `VMFault addr=0` del proceso de contenido (boot 28): volcar su stack con
   el mismo mecanismo `[G]`/`[diag]` y comparar con el host; es el bloqueo
   actual de `browser-idle-startup-tasks-finished` (lo que Marionette espera).
2. Revisar las idle tasks pendientes con la imagen mil (`browser-idle-startup`
   fue la última tanda) y el estado de session restore.
3. Mantener `MEM=size=6G` para las corridas: con 3 GB el fork del contenido ya
   no entra (arriba queda medido).

---

# Continuación 2 (tercera sesión, 2026-12-17)

Kernel seL4 prístino `cfefdf28…f50a` antes y después de cada boot. Logs en
`logs-continuation/` (boots 29-33), ledger en `boot-ledger.txt`. ELF final del
parche: `437f298aa7ac5449d03f5120da09bfb6bc26950bbe7b76ac4860e7e910e918e0`
(parche `957cd354…`, verificado por `mkpatch_rc.sh` contra `ff-childcap`).

## Veredicto

**No se produjo el PNG.** Se corrigieron tres bugs más de la personalidad (dos
de ellos medidos en el canal IPC browser<->contenido) y el canal ya no muere.
El bloqueo restante es un salto corrupto en el hilo principal de los procesos
hijo (pid 12/13), que termina en `VMFault`.

## Bugs corregidos

### 1. `sendmsg`/`recvmsg` sin `FD_LOOP` ni `SCM_RIGHTS`
El canal es un `socketpair` (`[disp-note] pid=8 socketpair-duplex a=44 b=45`,
`FD_LOOP`). `sendmsg`/`recvmsg` sólo aceptaban `FD_SOCK` -> `ENOTSOCK`
(`pipe error: Socket operation on non-socket`, `ipc_channel_posix.cc:645`) ->
`Exiting due to channel error`. Fix: sendmsg/recvmsg sobre `FD_LOOP` con cola de
fds `SCM_RIGHTS` por pipe, etiquetada con el offset de escritura del mensaje;
`recvmsg` los instala al consumir el primer byte del mensaje, con
`MSG_CMSG_CLOEXEC`/`MSG_CTRUNC` y cierre de los fds que no caben.

### 2. Buffer fijo de 4 KiB en `sendmsg`
`pipe error: No space left on device` en el padre (boot 30) cuando un mensaje
IPC superaba 4096 B. Cadena medida con `[lp]`: `close pid=8 fd=44 of=37 ref=1`
-> `hup pid=12 fd=6 of=38 … rd=16(r=1 w=0)`. Refcounts correctos (3->2->1).
Fix: streaming por iov.

### 3. `epoll_ctl` con ops invertidas
`DEL(2)` se trataba como ADD/MOD. Fix: 1=ADD, 3=MOD, 2=DEL.

## Evidencia del bloqueo restante

- pid=13 determinista entre boots: `ip=48e7a59c` (libxul+0x3e7959c),
  `addr=264a9000289f18`, `rax=264a9000264a90`, `rcx=4a90`, `r14=464cab60`.
- `r14 = libxul_base+0x14cab60` es una tabla de constantes SIMD en rodata:
  `o[c0]` y `o[d4]` del "objeto" coinciden exactamente con el fichero en ese
  offset (dos comprobaciones independientes). El volcado `o[]` del boot 32
  muestra la tabla cruda repetida (`42811900428119`, `264a9000264a90`,
  `905e1200905e12`), no un objeto C++.
- La instrucción que falla está en una función de `ipc_channel_posix.cc`
  (FDE 0x3e7a500..0x3e7b37f; strings: `Too many file descriptors!`,
  `pipe error: `, `MOZ_RELEASE_ASSERT(mData < mDataEnd)`).
- El marco en `[rsp+0x2438]` es todo cero (boot 33): el prólogo no se ejecutó;
  el hilo saltó a mitad de función con `r14` ya cargado. El fault es
  consecuencia, no causa.
- Justo antes en el hilo principal: `sendmsg(fd=5, 112 B)=112`, `gettid`.
- Boot 31: el primer fault del hijo fue un salto no canónico
  (`ip=addr=63852f0ee18cb00`), misma clase.

## Próximos pasos

1. Volcar `[rsp-8]` y la cadena de retornos para ubicar el origen del salto.
2. Revisar la restauración de contexto al volver de syscall
   (`root_main.c:5195/5219`) y el ajuste especial `at273` del rsp guardado.
3. Entrega real de `SIGSEGV` (rt_sigframe/ucontext/sigaltstack) para que el
   crash handler de Firefox dé la razón (hoy `plat_thread_group_exit`).
4. Revisar las idle tasks restantes con el canal sano (boot 29 llegó a
   `browser-window-sessionstore-initialized`).

---

# Continuación 3 (cuarta sesión, 2026-12-17)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `77c30d1ea003b864023ac370a284d053c5b1b7a7e4431425a6d544f948e61e54`;
el árbol parcheado reconstruye byte a byte el ELF entregado
`12d570dabff79a596ee7035bb2e47e9700f40eeef6cab46ff6c81e6e8d012826`
(boot 40) vía `mkpatch_rc.sh` sobre `ff-childcap`. Logs nuevos en
`logs-continuation/` (boots 35-40; el 34 se abortó por timeout del arnés antes
de llegar al fallo y no cuenta), hashes en `hashes-continuation3.txt`, ledger en
`boot-ledger.txt`.

## Veredicto

**No se produjo el PNG.** Pero esta sesión encontró y corrigió la causa de la
muerte de los procesos hijo (pid 12/13), que era el bloqueo del arranque:
después de siete correcciones medidas, en el boot 40 **ningún proceso muere**
(0 `VMFault`, 0 `MOZ_CRASH`) y Marionette recibe `WebDriver:NewSession`; queda
en `Waiting for initial application window`. La ventana se crea y
`browser.xhtml` parsea (`onDOMContentLoaded`, `Tabbrowser.create`), pero las
idle tasks no terminan. Sin ventana lista no hay navegación ni captura.

## Tabla de ciclos (continuación 3)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 34 | `d60d106d7442` | dump profundo (canaria, saved regs, stkscan), verificación ctx read-back, detección fastpath | abortado por timeout del arnés a los 10 min | sin datos (no cuenta) |
| 35 | `487ccbce0fe6` | + entrega real de SIGSEGV (rt_sigframe/ucontext/sigaltstack/rt_sigreturn) | `FASTPATH` gettid en pid=12/13; pid=12: `#GP` en `movdqa` con rsp≡8 (mod 16) tras el fast path; pid=13: VMFault, marco con canaria coincidente | sin sesión |
| 36 | `aa54c56d2b71` | FIX: parchear `0f 05`→`cd c8` en el contenido FF-FS materializado (794 sitios) | `FASTPATH=0`, sin `#GP`, pid=13 sobrevive; pid=12: MOZ_CRASH legible "Shared memory PlatformHandle is not safe to map" | sin sesión |
| 37 | `a15edc6916e8` | FIX: `F_ADD_SEALS`/`F_GET_SEALS` en fcntl (estado por dynnode) | mismo MOZ_CRASH; sin `[seal] GET` | sin sesión |
| 38 | `b97a9fd60035` | diag: logs de memfd/sellos/shm-mmap | memfd sólo para el test (`mozilla-ipc-test`); todos los shm son `/dev/shm` con `seals=0` y `len < plen` (p.ej. `0x70800 < 0x71000`) | sin sesión |
| 39 | `228888ac383c` | FIX: crecer el dyn file hasta `off+plen` al mapear MAP_SHARED (invariante de Linux `st_size >= mapping`) | crecimientos aplicados; sigue el abort con evidencia: `[seal] GET pid=12 fd=18 seals=0 dyn=dev/shm/org.mozilla.ipc.8.5` | sin sesión |
| 40 | `12d570dabff7` | FIX: sellar `SHRINK|GROW` al crear la vista MAP_SHARED (el camino shm_open del guest nunca sella el fichero) | `[seal] GET seals=6` en 6 handles; **0 procesos muertos**; Marionette recibe `WebDriver:NewSession` y espera la ventana inicial | sin PNG |

Justificación de cada boot: no hay forma de observar el guest sin bootear; cada
uno verifica el fix anterior y mide el siguiente fallo. Los análisis estáticos
previos a cada boot están abajo.

## Hechos verificados estáticamente (sin boot)

- **El "ajuste `at273`" del rsp no es un bug: descartado.** `set_robust_list`
  se invoca inline en glibc (`mov $0x111,%eax; syscall`; host libc 0x9c5ba y
  `_Fork` 0xedfda), no con un `call`: `[rsp]` es un slot local a cero, no una
  dirección de retorno. No corresponde ajustar nada.
- **Layout de la UnknownSyscall correcto.** DWARF del kernel prístino
  (`seL4_UnknownSyscall_*`): MR0=RAX … MR13=R14, 14=R15, 15=FaultIP, 16=SP,
  17=FLAGS, 18=Syscall, 19=Length; `root_main.c` usa exactamente ese orden.
- **Orden UAPI de TCBRead/WriteRegisters** observado: 0=RIP, 1=RSP, 2=RFLAGS,
  3=RAX … 18=FS, 19=GS; coincide con `ctx_from_uregs`.
- **`0x63852f0ee18cb00` es la canaria de pid=12.** `dynld_adapter.c` siembra el
  RNG de forma determinista (`0x9e3779b97f4a7c15 ^ (pid<<32) ^ 0x2545f4914f6cdd1d`)
  y `AT_RANDOM` sale de ese xorshift; glibc anula el byte bajo. Para pid=12:
  `0x63852f0ee18cb00`; pid=13: `0x8cd346b5ee1ccb00`. Verla en r14/pila es
  desincronización de pila, no un puntero.
- **r14=libxul+0x14cab60 es rodata real.** La personalidad imprime offsets de
  fichero; para el segmento ejecutable vaddr = offset + 0x1000. El contenido
  volcado coincide byte a byte con el fichero.

## Causa raíz 1: `syscall` crudo en librerías de FF-FS (fast path sin RSP)

En el kernel prístino, la entrada de fast-syscall (`LSTAR=0x80805f90`) empieza
con `lea rsp,0xa10000; mov cr3,rsp`: usa RSP como scratch y lo pierde. La
salida rápida termina con `xor rsp,rsp; sysretq` (0x8080910b, 0x8081c7ea,
0x8081cc45). **El fast path no puede preservar el RSP del usuario**: el stub de
libsel4 lo guarda en RBX y lo restaura; un `syscall` crudo no.

El rootfs embebido en root-task se parchea en build (`gen_ramfs.py`:
`0f 05`→`cd c8`), pero las librerías de Firefox vienen de la imagen FF-FS de
sólo lectura. Conteo por objdump: 794 sitios reales en 104 ELF (libxul 167,
libc 565, ld-linux 55, crashhelper 6, libmozsandbox 1).

Medición (boot 35): `FASTPATH ... nr=186` (gettid) en ambos hijos justo antes
de morir; en pid=12, `UserException ip=4a8abee5 num=13` (#GP) en
`movdqa %xmm1,(%rsp)` con `sp=186de0b8` (≡8 mod 16; tras `push r14; push rbx;
sub $0x18` el ABI exige ≡0).

Fix (`root_main.c`): `syscall_patch_file()` reescribe `0f 05`→`cd c8` en todo
contenido FF-FS materializado (filemap 4K y LargePage, relleno de fichero en
promote, comparaciones clean-file de fork/evict/demote), con tabla generada
offline `syscall_patch_table.h` (`gen_syscall_table.py`) y guarda por tamaño de
imagen (`SCPATCH_IMG_SIZE`). Verificación (boot 36): `FASTPATH=0`, sin `#GP`.

## Causa raíz 2: ficheros shm más chicos que su mapping

Boot 39: `[shm] mmap ... path=dev/shm/org.mozilla.ipc.8.5 len=460800 plen=71000`
(0x70800 < 0x71000) y el receptor exige `st_size >= size` antes de mapear. Fix
(`root_main.c vm_mmap_shared_shm`): al crear una vista MAP_SHARED, crecer el dyn
file hasta `off+plen` (lo que en Linux garantiza el `ftruncate` del creador).

## Causa raíz 3: sellos F_SEAL_* ausentes

El receptor (libxul) exige `fcntl(fd, F_GET_SEALS) & F_SEAL_SHRINK` cuando el
test memfd+MFD_ALLOW_SEALING funciona. El camino con nombre de shm_open del
guest nunca agrega sellos al fichero (el `F_ADD_SEALS` de libxul va al memfd).
La personalidad no implementaba 1033/1034. Fix: `F_ADD_SEALS`/`F_GET_SEALS`
(estado por dynnode) y, al crear una vista MAP_SHARED, sellar `SHRINK|GROW`
(una vista compartida no admite cambio de tamaño). Verificación (boot 40):
`[seal] GET ... seals=6` en 6 handles; ningún proceso muere.

## Entrega real de SIGSEGV (implementada, aún no ejercitada end-to-end)

La personalidad ahora construye el `rt_sigframe` de x86-64 ([rsp]=restorer,
`ucontext` con gregs en el orden del kernel, `siginfo`, `sigaltstack` por
hilo, `rt_sigreturn` que restaura el contexto y la máscara, acción
`ACT_SIGRETURN` en el retorno de syscall) para faltas sincrónicas
(SIGSEGV/SIGBUS/SIGILL/SIGFPE). En los boots 35-39 hubo faltas con handler
instalado, pero no llegó a entregarse (los skips no estaban instrumentados en
esas builds); tras el boot 40 ya no hay faltas que entregar. Queda pendiente
un boot con una falta forzada para validarlo end-to-end.

## Estado restante

- Marionette recibe `WebDriver:NewSession` y espera la ventana inicial:
  las idle tasks (`browser-idle-startup-tasks-finished`) no terminan aunque
  los procesos de contenido ya viven. La ventana existe
  (`ww after openWindow`, `onDOMContentLoaded`, `Tabbrowser.create`).
- No hay PNG porque no hubo navegación (marclient no pasó de NewSession).

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final 12d570da
./mkpatch_rc.sh                                # patch 77c30d1e aplica en ff-childcap y reconstruye 12d570da
MEM=size=6G DISK=$PWD/x/firefox-mil7.img TAG=<tag> ./run_guest_rc.sh <n> 1500
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

---

# Continuación 4 (quinta sesión, 2026-12-17/18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `15e183472bfc78b866c4208a0d9a5a416c461e0f6c06e4168f00edeb821b2582`;
el árbol parcheado reconstruye byte a byte el ELF
`ed209a8363ed727cc870a7d7f50f92ebd1fe2f36dd8d6eb13ced968c0f7d9316` (boots 46 y
47, verificado por `mkpatch_rc.sh` sobre `ff-childcap`). Logs nuevos en
`logs-continuation/` (boots 41-47), hashes en `hashes-continuation4.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**No se produjo el PNG.** Se encontró y corrigió la cuarta causa raíz de la
personalidad (despertares espurios de `poll` infinito que impedían madurar las
idle tasks): en los boots 42-45 `browser-idle-startup-tasks-finished` dispara,
Marionette responde `WebDriver:NewSession` y `marclient` envía
`WebDriver:Navigate`. La navegación a `file:///tmp/page.html` queda pendiente:
el proceso de contenido crea el `documentchannel` y dispara `OnStartRequest`,
pero el padre nunca atiende ese canal y el hilo principal del contenido queda
aparcado en `poll` sin despertar.

## Tabla de ciclos (continuación 4)

| # | ELF sha256 (12) | Cambio | Medición | Terminal |
|---|---|---|---|---|
| 41 | `7fdf627d978b` | instrumentación JS de idle tasks (`pw-*`, `sidle-*`, `idle-run-*`, `idle-cb-*`) | `pw-idle-enter` alcanzado; `pw-idle-probe` NUNCA corre; 0/10 `browser-window-idle-tasks`; 0/24 `browser-idle-startup`; gmain: 140178 parks, 0 ready, 100 % por el deadline blando de 5 ms (~420k líneas de serial) | sin notificación |
| 42 | `b62e17a49cd2` | FIX: al vencer el deadline blando de un poll infinito se re-arma en vez de despertar al guest con un timeout falso | gmain duerme (0 resumes espurios); la cola idle drena: `pw-idle-probe`, 10/10 `browser-window-idle-tasks`, `pw-idle-final-cb` y `pw-idle-final-notify`; Marionette responde NewSession; marclient envía Navigate; el browser muere por untyped agotado (6G, `VMFault ... demand_err=-101`) | sin PNG |
| 43 | `b62e17a49cd2` | MEM=size=10G (sólo QEMU; kernel intacto) | idle tasks 10/10 y final-notify; NewSession responde; Navigate enviado; sin respuesta en ~1250 s; el timer de 300 s del Navigate dispara en el Timer thread pero su callback nunca corre en el hilo principal; el hilo principal del contenido queda aparcado en poll | sin PNG |
| 44 | `0fe1747bbcbf` | + censo de fds por proceso y anillo de syscalls al censo | mismo terminal; fd 27/28 = mPipeFDs del appshell (los bytes se escriben y se leen: cnt vuelve a 0); sin bucle anómalo en el anillo del hilo principal | sin PNG |
| 45 | `147328d677cd` | + volcados completos (regs+stackwalk) a ~1250 s y ~1450 s | stack del hilo principal: `nsAppShell::ProcessNextNativeEvent -> g_main_context_iteration -> NativeEventCallback -> NS_ProcessPendingEvents -> ThreadEventQueue::GetEvent::Wait`; sin navdone; contenido a veces congelado en poll | sin PNG |
| 46 | `ed209a8363ed` | + censo de errores de syscall, npages por proceso; `MOZ_LOG=nsDocShell:5,DocumentChannel:3,LoadGroup:4` | el hijo agrega `documentchannel:file:///tmp/page.html` y dispara `OnStartRequest`; el padre no registra nada para ese canal; contadores del canal IPC (FD_LOOP): todos los bytes consumidos en ambas direcciones; hilo principal del contenido congelado en poll (pc=875 durante 16 min); npages estable en ambos procesos (no hay fuga) | sin PNG |
| 47 | `ed209a8363ed` | `MOZ_LOG=DocumentChannel:5,LoadGroup:4` (mismo ELF) | `DocumentChannelChild ctor` para `file:///tmp/page.html` en el hijo; el padre NUNCA registra `DocumentChannelParent ctor` para ese canal (~15 min); antes del Navigate: CNode raíz lleno (`cursor=8192 free_n=0`) y fork de utility process con ENOMEM | sin PNG |

Justificación de cada boot: no hay forma de observar el guest sin bootear;
cada boot verifica el fix anterior y mide el siguiente límite; el análisis
estático entre boots usa la fuente de Firefox disponible en el host.

## Causa raíz 4: `poll` infinito despertado por un deadline blando de 5 ms

En `poll(2)`/`ppoll` con `timeout < 0` la personalidad fijaba
`park_deadline = now + 5 ms`; al vencer, `core_park_service` devolvía 0
(timeout) al guest. Medición (boot 41, hilo `gmain`): 140178 parks,
`poll_ready=0`, cero `poll wake`, cero `svc ready`, 40/40 muestras
`svc expired`. El fd nunca está listo: el hilo se despertaba sólo por el
deadline. Efecto: ~420k líneas de serial (69 % del log del boot 41) y la cola
de idle (`requestIdleCallback`, `ChromeUtils.idleDispatch`) sin servicio.

Evidencia JS (boot 41, imagen instrumentada sin recompilar Firefox):
`pw-idle-enter` se alcanza; las sondas de microtask, mainthread y timeout
corren; `pw-idle-probe` (requestIdleCallback de la ventana) NUNCA corre; las
10 idle tasks por ventana y las 24 de `browser-idle-startup` quedan en 0
ejecutadas.

Fix (`syscall_core.c`, `core_park_service` caso 3): si el poll era infinito
(`park_hard=0`), al vencer el deadline blando se re-arma otro período de 5 ms
y NO se despierta al guest; el chequeo periódico `plat_poll_ready` (que corre
en cada iteración del dispatcher) sigue haciendo de red de seguridad.
Sólo un timeout real del guest devuelve 0.

Verificación (boot 42): cero `park resume tid=105`; `pw-idle-probe` corre;
10/10 idle tasks por ventana y `pw-idle-final-notify`.

## Memoria: 6G no alcanza, 10G sí

Boot 42: con 6G el pool de untyped se agota (primer `[u] fail` con
`used<=6110MiB free>=21MiB`, ~8000 fallos) y en `WebDriver:Navigate` el browser
muere con `VMFault ... addr=2560203000 demand_err=-101` (falla de página sin
memoria). Los boots 43-47 usan `MEM=size=10G` (sólo QEMU; kernel intacto) y no
hay `[u] fail`.

## Estado restante: la navegación

Cadena medida (boots 43-47):

- NewSession responde; `marclient` envía `WebDriver:Navigate`.
- En el proceso de contenido se crea el request
  `documentchannel:file:///tmp/page.html` en su LoadGroup y se dispara
  `OnStartRequest`; el padre no registra ninguna actividad para ese canal.
- Boot 47 (`DocumentChannel:5`): el hijo registra `DocumentChannelChild ctor
  [this=5140f6a0, uri=file:///tmp/page.html]`; el padre nunca registra el
  `DocumentChannelParent ctor` correspondiente en ~15 minutos.
- El timer de 300 s del comando Navigate dispara en el Timer thread (el
  deadline aparece en la cola del thread) pero su callback no corre en el
  hilo principal (`navdone`/`navfinally` nunca se imprimen).
- El hilo principal del contenido queda aparcado en `poll` sobre su
  eventfd+pipe y su contador de polls se congela (boots 43/46: `pc=875`
  durante 16-22 min). El censo npages queda plano en ambos procesos: no hay
  fuga de memoria durante la espera.
- Los contadores del canal IPC browser<->contenido (FD_LOOP, pipe totals)
  muestran que no hay bytes pendientes: todo lo escrito fue leído por el par;
  el último mensaje padre→hijo es posterior al último hijo→padre (boot 46).
- Antes del Navigate el CNode raíz está lleno (`[pstat] ... cursor=8192
  free_n=0`) y el fork de un utility process falla con ENOMEM (boot 47).

Interpretación honesta: el `PDocumentChannel` constructor del contenido al
padre no llega a ejecutarse en el hilo principal del padre. No alcanza la
evidencia para distinguir entre (a) no enviado (canal Necko inutilizable en el
hijo), (b) enviado y no despachado (prioridad/cola del hilo principal) o
(c) despachado y bloqueado en el padre. El agotamiento de caps del CNode raíz
agrava el cuadro: cualquier asignación nueva (hilos, frames, tablas) puede
fallar.

## Próximos pasos concretos

1. Instrumentar el lado hijo del `PNecko` (`CanSend`, estado del canal) y
   `DocumentChannelParent::AsyncOpen` en el padre (`MOZ_LOG=IPC:5` y
   `DocumentChannel:5` ya cubre el segundo).
2. Repetir con `MEM=size=8G`: menos páginas mapeadas → menos caps; el CNode
   raíz tiene 8192 slots fijos del kernel prístino y hoy llega a `free_n=0`.
3. Control de carga sin `DocumentChannel` (about:robots ya cargado, o
   `data:`) para aislar si el problema es el round trip al padre o el canal
   en general.
4. Validar la entrega de SIGSEGV (implementada en la sesión anterior,
   pendiente de ejercitar end-to-end).

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final ed209a83
./mkpatch_rc.sh                                # patch 15e18347 aplica en ff-childcap y reconstruye ed209a83
MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 2400
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

---

# Continuación 5 (sexta sesión, 2026-12-18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `25181ca20ee672b2983b4caf92266321b00d7fdafcfe81bea14337a947fb5a9a`;
el árbol parcheado reconstruye byte a byte el ELF
`4e786cf735b3e28809f03253a9ce0a80e72ef0fb66a794864eda0e91d5488de2`
(boots 49/50, verificado por `mkpatch_rc.sh` sobre `ff-childcap`). Logs nuevos
en `logs-continuation/` (boots 48-50), hashes en `hashes-continuation5.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**Se produjo el PNG** (boot 50): Firefox renderiza `file:///tmp/page.html` y
guarda `/tmp/shot.png` (13619 B, md5 `9e0c32b06810e6d3858f12ab66b26bb5`,
1366x768 RGBA). El PNG se recuperó del serial en base64 y su md5 coincide con
el que imprimió el guest; la imagen muestra la página real (fondo azul,
"Firefox on seL4", párrafo y caja verde). Es el primer render real de Firefox
sobre seL4 en este proyecto.

El camino Marionette sigue sin completar el Navigate: el hilo principal del
padre se traba antes de despachar el constructor del `PDocumentChannel`.

## Tabla de ciclos (continuación 5)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 48 | `ed209a8363ed` | `MOZ_LOG=ipc:5,DocumentChannel:5,LoadGroup:4` (mismo ELF que 47) | tras el `DocumentChannelChild ctor` de file://, `IPC I/O Parent` recibe -85..-91; el hilo principal sólo despacha -83..-88; último despacho del hilo principal: `seqno=14`; el timer de 300 s vence en el Timer thread (`res=-110`) sin callback | sin PNG |
| 49 | `4e786cf735b3` | + traza acotada `[ipc]` de cabeceras IPC en `sendmsg`/`recvmsg` de `FD_LOOP` | el ctor de file:// es `PNecko::Msg_PDocumentChannelConstructor` (type `0x6c000f`, route=control, seqno=-90): el padre lo lee pero nunca despacha -89 ni -90; hilo principal trabado tras `seqno=14` en un ping-pong de futex con `SwComposite` | sin PNG |
| 50 | `4e786cf735b3` | `MODE=shot`: `firefox --headless --screenshot file:///tmp/page.html` | `Screenshot saved to: /tmp/shot.png`, `shot_rc=0`, PNG 13619 B md5 `9e0c32b0…` (recuperado del serial); 0 `DocumentChannel` en el camino `--screenshot` | **PNG** |

Justificación: el punto exacto donde se pierde el mensaje del `PDocumentChannel`
no se puede observar sin bootear; cada boot agrega sólo el log o la
instrumentación necesaria para la siguiente medición. Los análisis estáticos
entre boots se hicieron sobre la fuente de Firefox del host
(`/tmp/opencode/firefox-src/firefox-main`) y la tabla de nombres de mensajes
`StringFromIPCMessageType` del propio libxul del guest (misma build que el host,
sha256 `6e13445d…`).

## Medición

### Boot 48: el canal del contenido deja de despachar en el padre

Mismo ELF que el boot 47; sólo se agrega `MOZ_LOG=ipc:5` (y LoadGroup:4).
Después del `DocumentChannelChild ctor` de `file:///tmp/page.html`
(línea 84908):

- El hilo `IPC I/O Parent` recibe `-85..-91` (líneas 84909-84930).
- El hilo principal despacha sólo `-83..-88` (líneas 84949-84973).
- `-89..-91` no se despachan nunca en el resto del boot.
- Último `DispatchMessage` del hilo principal en todo el boot: `seqno=14`
  (línea 85291), canal del compositor.
- El timer de 300 s del Navigate: `park-timed ... deadline=1504291034228`
  (línea 86565, ≈1504 s de tiempo de guest) y `park resume tid=122 kind=1
  res=-110` (línea 86611, ETIMEDOUT real). Aun así no se imprimen `navdone`
  ni `navfinally`: el runnable del callback no corre en el hilo principal.

### Boot 49: el constructor es PNecko::Msg_PDocumentChannelConstructor

Mismo escenario con una traza acotada `[ipc]` (máx. 6000 líneas) en la
personalidad que decodifica la cabecera IPC de 48 B en cada `sendmsg`/`recvmsg`
sobre `FD_LOOP` y busca la URI en el payload:

- `[ipc] pid=12 dir=W pipe=16/15 len=64 psz=916 type=6c000f
  route=ffffffff seqno=-90` justo después del `DocumentChannelChild ctor`
  (línea 85100). El nombre `0x6c000f` = `PNecko::Msg_PDocumentChannelConstructor`
  sale de la tabla de nombres del propio libxul.
- El padre lo lee: `[ipc] pid=8 dir=R pipe=15/16 len=1120 psz=108
  type=370139 seqno=-89` (línea 85121): la lectura de 1120 B contiene el
  mensaje -89 (156 B) y el -90 (964 B).
- No hay `DispatchMessage: seqno=-90` posterior (sólo dos tempranos de otros
  canales, líneas 25129/28905). Tampoco -89.
- Último `DispatchMessage` del hilo principal: `seqno=14` (línea 85743).
  Después, el hilo principal sigue corriendo (sus contadores de `poll`
  crecen) pero en un ping-pong de futex con `SwComposite`.
- Timer: deadline 1509843922821 (línea 88473, ≈1510 s) y resume con
  `res=-110` (línea 93817); sin `navdone`/`navfinally`.

Conclusión medida: el mensaje del `PDocumentChannel` **se envía y se recibe**;
no es un fallo del canal ni del `sendmsg`. Se queda en la cola del hilo
principal del padre detrás del mensaje -89 (control) porque el hilo principal
nunca vuelve del handler del `seqno=14` (canal del compositor). El CNode
lleno no es la causa de este cuelgue: después del Navigate no hay ni un fallo
de allocación de caps.

### Boot 50: PNG real

`MODE=shot` (`firefox --headless --no-remote --profile /tmp/ffprof
--screenshot /tmp/shot.png file:///tmp/page.html`):

- `Screenshot saved to: /tmp/shot.png` (línea 40443), `shot_rc=0` (47484),
  `-rw-r--r-- ... 13619 /tmp/shot.png` y `md5sum` =
  `9e0c32b06810e6d3858f12ab66b26bb5` (47543-47545).
- `PNG_B64_BEGIN` (47846) .. `PNG_B64_END` (47933): el PNG completo en base64.
  Decodificado en el host: 13619 B, md5 idéntico, PNG 1366x768 RGBA; la imagen
  muestra la página (ver `logs-continuation/shot50.png`).
- Regresión presente en el mismo boot: `hello_rc_is_42`, `FSMAP sampled=184
  bad=0 PASS`, `Mozilla Firefox 162.0`.

En el camino `--screenshot` no aparece ningún `DocumentChannelChild/Parent
ctor`: la carga se resuelve sin el round trip al padre que hoy se traba en el
camino Marionette. El proceso igual termina en un dump de stall después de
tomar la captura, pero el PNG ya está escrito y el shell sigue.

## Estado restante

- Identificar el mensaje `seqno=14` del canal del compositor (mismo método de
  tabla de nombres) y determinar si el cuelgue del hilo principal es un
  wakeup perdido: experimento barato sugerido es habilitar el unpark de
  watchdog de futex (wakeup espurio legal) y ver si el ctor del
  `PDocumentChannel` se despacha.
- CNode raíz lleno en el Navigate (`cursor=8192 free_n=0`): sin fallos de
  allocación después del Navigate; con `MEM=8G` habría más swap (menos caps) o
  habría que mover caps de página a los CNodes hijos.
- Entrega real de SIGSEGV: implementada, aún sin ejercitar end-to-end.

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final 4e786cf7
./mkpatch_rc.sh                                # patch 25181ca2 aplica en ff-childcap y reconstruye 4e786cf7
# PNG (boot 50):
MODE=shot MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=shot ./run_guest_rc.sh 50 900
# Navigate (boots 48/49):
EXTRA_ENV='MOZ_LOG=ipc:5,DocumentChannel:5' MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1600
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.
---

# Continuación 6 (séptima sesión, 2026-12-18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Sin cambios de código finales: los experimentos de watchdog (boots 52/53) se
revirtieron y el ELF final vuelve a ser `4e786cf7…` (el mismo del boot 50,
verificado con `mkpatch_rc.sh`); el parche regenerado es `de5b76e3…` (mismo
árbol => mismo ELF; el texto del parche difiere del `25181ca2…` de la sesión
anterior porque la reversión de los comentarios del experimento no es literal).
Logs nuevos en `logs-continuation/` (boots 51-54), hashes en
`hashes-continuation6.txt`, ledger en `boot-ledger.txt`.

## Veredicto

**No se mostró linuxfoundation.org.** Se probó el URL real por el camino
`--screenshot` (el único que renderiza hoy) en cuatro configuraciones. El DNS
del guest resuelve (`linuxfoundation.org -> 3.131.150.69`) y la fecha del guest
es correcta (2026-12-18), pero la carga **nunca llega a crear un socket TCP**
(0 connects en los cuatro boots): el hilo principal del browser se traba antes,
en un mutex futex de Mozilla (`mozilla::detail::MutexImpl`) que nunca se
libera. Los experimentos de wakeup espurio (futex solo, y después todos los
park kinds) no lo destraban: no es un wakeup perdido de un waiter aparcado.

## Tabla de ciclos (continuación 6)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 51 | `4e786cf735b3` | `MODE=shot https://linuxfoundation.org` + prefs TLS (OCSP off, h2/h3 off, sin speculative) | DNS ok (3.131.150.69), fecha correcta; 0 sockets TCP, 0 connects; 17 stall dumps | sin PNG (TIMEOUT 1200) |
| 52 | `ed20f99e7ce7` | watchdog futex-only + `MOZ_LOG=nsRefreshDriver:5,ipc:5,DocumentChannel:5` | watchdog 12× (35-55 futex despertados) sin efecto; main termina aparcado en `MutexImpl` uaddr=398a0130 val=2 cur=2; vsync aparcado; SwComposite en read de pipe (kind=2, no cubierto); ticks del refresh driver completos y luego 0 transacciones | sin PNG |
| 53 | `d6949a608c8c` | watchdog extendido a todos los park kinds (EINTR pipe/eventfd/wait4, 0 poll/epoll) | 12×: 569 futex + 23 pipe + 37 poll + 24 wait4 + 45 epoll despertados; **sin cambio** | sin PNG |
| 54 | `4e786cf735b3` | `--safe-mode` + `MOZ_FORCE_DISABLE_E10S=1` (sin extensiones ni procesos de contenido) | sin stalls detectados, pero `linuxfoundation.org` nunca se consulta por DNS y no hay ningún socket TCP; el hilo principal queda en un loop de poll (pc 4131→4152) sobre el mismo mutex val=2 | sin PNG |

Justificación de cada boot: no hay forma de observar el guest sin bootear. 51
es el primer intento al URL real sin cambios; 52 y 53 prueban la clase "wakeup
perdido" (legal despertar espurio) en dos niveles; 54 prueba si el wedge está
atado al arranque de extensiones/procesos de contenido. Los análisis estáticos
entre boots usan la fuente de Firefox del host y el propio libxul del guest.

## Análisis del wedge (medido)

- Boot 49 (sesión anterior): tras despachar `seqno=14` del canal del
  compositor, el hilo principal no vuelve a despachar IPC.
- Boot 49, dump "late": el stack del hilo principal contiene
  `nsRefreshDriver::Tick` (identificado resolviendo los FDE con las cadenas que
  referencia: "RefreshDriver tick", "Update the rendering", "Paint"), marcos
  JS y `nsXPCWrappedJS` (Frame JIT trampoline, XPCWrappedJS QueryInterface).
- Boots 49/52/53: el mutex donde se espera es `mozilla::detail::MutexImpl`
  (futex de Mozilla): el return address resuelve a
  `call mozilla::detail::MutexImpl::lock@plt` sobre un global inicializado
  perezosamente. Word observado: 2 (locked con waiters).
- Boot 52: el watchdog futex-only despierta 35-55 waiters 12 veces; sin efecto.
- Boot 53: el watchdog extendido despierta también pipe/poll/wait4/epoll;
  sin efecto. El holder del mutex no está en ningún park que un wakeup espurio
  pueda romper; el patrón es una espera circular lógica (el holder espera algo
  que sólo el hilo principal hará, y el principal espera el mutex).
- `nsRefreshDriver:5` (boot 52): todos los ticks terminan ("done."), el último
  en la línea 41694, y no hay ninguna "Allocating transaction id": no es un
  tick infinito.
- Recursos al final del boot 52: openfiles=70/1024, threads=60/96,
  pipes=30/64 - no es agotamiento de tablas.
- En este sandbox **ningún boot ha establecido jamás una conexión TCP**
  (`connect STREAM` aparece 0 veces en todos los logs): el camino TCP de F5
  no está ejercitado aquí. Aun destrabando el wedge, TLS/HTTP sería el
  siguiente límite a medir.

## Estado restante (honesto)

El wedge sigue sin resolverse. Próximos pasos concretos:

1. Shadow ownership en la personalidad: registrar por uaddr los waiters y el
   último `futex_wake` (liberador) y volcarlo al stall; eso nombra al holder.
2. Reproducir el mismo escenario con el Firefox del host (misma versión, perfil
   y prefs, single-CPU) y usar gdb con la tabla FDE + cadenas para simbolizar
   el stack del hilo trabado.
3. Descartar el subsistema por perfil: `places.history.enabled=false` o un
   perfil sin SQLite (los errores `NS_ERROR_STORAGE_IOERR` de `places.sqlite`
   aparecen en todos los boots y Places usa locks globales).
4. CNode raíz lleno en el Navigate (boots 47-49): límite real, no causa del
   wedge (no hay fallos de allocación después del Navigate).

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final 4e786cf7
./mkpatch_rc.sh                                # el parche aplica en ff-childcap y reconstruye 4e786cf7
# https (boots 51/54):
MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1200
# con arranque magro (boot 54):
MODE=shot SHOTURL=https://linuxfoundation.org SHOTFLAGS='--safe-mode' E10S_OFF=1 MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=sm54 ./run_guest_rc.sh 54 1200
# watchdog (boots 52/53): habilitar lm_watchdog_unpark en root_main.c (ver tabla) y reconstruir
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

---

# Continuación 7 (octava sesión, 2026-12-18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `0c256af85184e55fbedf8d1169ce0e7f60c0664c80b87d39dcfe33fb17ad4867`;
el árbol parcheado reconstruye byte a byte el ELF
`93c6bff65d40bdcdc4592c6a0ce6f99af3cc5b6c2767ec17310ecfafc9ce1758`
(verificado por `mkpatch_rc.sh` sobre `ff-childcap`). Logs nuevos en
`logs-continuation/` (boots 55-62), hashes en `hashes-continuation7.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**No se mostró linuxfoundation.org.** No hay PNG de la página. Pero esta
sesión pasó del "ningún socket TCP en ningún boot" a la **primera conexión
TCP real del proyecto** (SYN/SYN-ACK/ACK completos contra 3.131.150.69:443,
ClientHello de 1897 B enviado, ~4.8 KB de respuesta TLS recibidos) y corrigió
dos bugs de personalidad medidos que impedían que la red funcionara:

1. lectura de fichero dyn vacío -> EIO en vez de EOF (rompía SQLite);
2. ausencia de `/dev/urandom`/`/dev/random` (NSS no inicializaba, sin TLS).

El último bloqueo medido: la conexión a linuxfoundation.org queda en
`CLOSE_WAIT` con datos TLS pendientes en el socket, el cliente no envía su
segundo flight y el socket nunca se drena; además `net_tcp_owner` limita el
guest a una única conexión TCP (las concurrentes reciben EMFILE).

## Tabla de ciclos (continuación 7)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 55 | `b9c33447e25a` | shadow futex (1er intento) | abortado a los ~4 min de guest: bug propio en la tabla (`fxs_get` evictaba entradas usadas en vez de preferir slots libres) | sin datos, no cuenta |
| 56 | `2ae86433eaec` | shadow corregido + censo de fds para todo pid>2, URL https | gates OK; TIMEOUT 1200; 0 TCP; 10 reportes FX; terminal: todos duermen, pipe 8 `cnt=0 wtot=rtot=2724`, eventfd 0 | sin PNG |
| 57 | `2ae86433eaec` | + `MOZ_LOG=DocumentChannel:5,nsHttp:4,nsSocketTransport:4,nsHostResolver:5` | carga https real: canal, DNS 3.131.150.69, `nsSocketTransport::Init`; 0 sockets TCP; crash a 582 s con `MOZ_RELEASE_ASSERT(!cx->realm()->handlingInterrupt())` en `js::RunScript` | SIGSEGV |
| 58 | `2ae86433eaec` | `dom.use_watchdog=false`, `dom.max_script_run_time=0`, `dom.max_chrome_script_run_time=0` | DNS ok; 0 TCP; mismo terminal (main en poll); sin crash | TIMEOUT 1200, sin PNG |
| 59 | `ad4d9bbcf58c` | FIX: lectura de fichero dyn vacío -> 0 (EOF) | `Could not open connection` = 0; gates OK; sigue 0 TCP y el mismo crash a 579 s | SIGSEGV |
| 60 | `ad4d9bbcf58c` | + `MOZ_LOG=nsSocketTransport:5,nsHttp:5` | transport creado/Init/destruido sin conectar; canal `0x804B0033` = UNKNOWN_SOCKET | TIMEOUT 1000 |
| 61 | `93c6bff65d40` | FIX: `/dev/urandom` y `/dev/random` (`FD_RANDOM`, PRNG) | `/dev/urandom` se lee (kind=16, 44 B); NSS ya no bloquea; el primer connect real aborta por `MOZ_DISABLE_NONLOCAL_CONNECTIONS=1` a los 155 s | SIGSEGV (guarda) |
| 62 | `93c6bff65d40` | `MOZ_DISABLE_NONLOCAL_CONNECTIONS=0` + region/speculative connect off | **primer TCP ESTABLISHED** a 3.131.150.69:443; TLS ida y vuelta; FIN del servidor; sin screenshot | TIMEOUT 1200 |

Justificación: no hay forma de observar el guest sin bootear; cada boot mide
una hipótesis distinta o valida un fix. Los análisis entre boots se hacen
sobre la fuente de Firefox del host, el libxul del guest y los logs ya
capturados.

## Instrumentación: shadow futex ownership

Implementada en `root_main.c` (tabla `fxstab[128]`) con hooks en el handler
`futex` (`plat_fxs_wait`) y en todos los caminos de resume (`plat_futex_wake`,
`service_parks`, timeout y watchdog). Por `(pid, uaddr)`:

- waiters actuales: tid, rip del `futex_wait`, valor esperado;
- último `FUTEX_WAKE`: tid emisor, rip, nº pedido, nº despertado, tids
  despertados y distancia en secuencia;
- anillo de 8 eventos (`P` park, `W` wake, `R` resume: 1 wake, 2 timeout,
  3 watchdog, 4 recheck);
- al volcar: palabra actual, cadena waiter -> último despertado -> palabra en
  la que duerme ése -> ... con detección de ciclos, y referencias exactas
  (±8) en registros/pila de cada hilo con su estado de park.

Sólo instrumentación: no cambia ningún park/wake. Se vuelca en cada censo de
2 min (conciso) y en el dump de stall (completo).

Lo medido (boots 56/58): los hilos que esperan lo hacen en condvars privadas
(palabra 0, un solo waiter) o en ping-pong main<->Timer; no aparece ningún
mutex con varios waiters ni un dueño que no libere en el instante del dump.
El estado terminal es el conjunto entero de hilos durmiendo a la espera de un
evento que nadie generará, no un mutex retenido.

## Bug de personalidad 1: lectura de fichero dyn vacío

`read_to_guest` (FD_REG) devolvía `EIO` cuando el fichero tenía longitud 0 y
su buffer todavía no existía (`data == NULL`). Linux devuelve 0 (EOF).
SQLite lee la cabecera de una base recién creada y recibía EIO ->
`SQLITE_IOERR` -> `NS_ERROR_STORAGE_IOERR` (`0x80630002`) para
`places.sqlite` y `formhistory.sqlite` en todos los boots.

Fix: si `!data && total == 0` devolver 0. Verificación: boot 59, cero líneas
`Could not open connection` (boot 58, ELF anterior: 9).

## Bug de personalidad 2: sin `/dev/urandom` no hay NSS ni TLS

Los boots 57/59/60 mostraron que la carga https llega al `HttpChannelParent`
pero ningún `nsSocketTransport` crea un socket TCP y el canal muere con
`0x804B0033`. Ese código es `NS_ERROR_UNKNOWN_SOCKET_TYPE`, que
`nsSocketProviderService::GetSocketProvider` devuelve para `"ssl"` cuando
`EnsureNSSInitializedChromeOrContent()` falla: sin NSS no hay proveedor TLS y
la conexión no se crea.

El guest no tenía `/dev/urandom` ni `/dev/random`
(`[open-fail] pid=8 path=/dev/urandom err=ENOENT`, todos los boots) y NSS
necesita entropía. Reproducción en el host sin boot: con un shim
`LD_PRELOAD` que hace inopenables ambos nodos, el mismo build de Firefox se
cuelga y loguea `channelStatus: 2152398899` (= `0x804B0033`).

Fix: nodos `dev/urandom` (1,9) y `dev/random` (1,8) en `gen_ramfs.py`, nuevo
`FD_RANDOM` en `syscall_core.h` y soporte en open/read/write/lseek/poll/
select/epoll/fstat de `syscall_core.c`. Verificación (boot 61): `/dev/urandom`
se lee con kind=16.

## La guarda de conexiones no-locales

Boot 61: con NSS sano, el primer connect real aborta el browser con
`Attempting to connect to non-local address! opener is [unknown], uri is
[https://location.services.mozilla.com/v1/country…]`. Es la guarda de
automatización: `MOZ_DISABLE_NONLOCAL_CONNECTIONS` (`nsXPConnect.cpp`,
`disabled = s && *s != '0'`). Con `=0` (boot 62) y con la región y los
speculative connects desactivados, la conexión real procede.

## Primera conexión TCP real (boot 62)

- `socket(AF_INET, SOCK_STREAM)` ya aparece (5 veces): NSS/TLS operativo.
- `connect STREAM slot=0 -> 3.131.150.69:443 (ARP+SYN)` y
  `TCP ESTABLISHED slot=0 local_port=49152 rx_frames=2`.
- `[net] send slot=0 len=1897 ok` (ClientHello) y ~4.8 KB de respuesta TLS
  del servidor (`[net] recv slot=0 n=5/1210/…/1448/1240/…`), seguida de FIN
  del servidor (`state=CLOSE_WAIT fin=1`).
- Después el socket queda legible (`rd=1`) y nadie lo drena; no hay segundo
  flight del cliente y no hay screenshot.
- Otra conexión posterior a 151.101.1.91 completó un intercambio TLS/HTTP
  corto (send 208 B, respuesta del servidor, send 93 B, respuesta 202+40 B):
  el stack TCP/TLS funciona en general.
- Límite real: `net_tcp_owner` permite una sola conexión TCP por guest;
  `connect STREAM slot=1 refused EMFILE (single TCP conn, owner=0)`.

## Otras mediciones

- Crash `handlingInterrupt`: en los boots 57/59 el browser murió con
  `MOZ_RELEASE_ASSERT(!cx->realm()->handlingInterrupt())` dentro de
  `js::RunScript` (ip `libxul+0x3a3ed48`; la aserción está en `0x3a3fd30`,
  salta desde `cmpb $0x1,0x4e6(%rax)`). Es reentrada de JS durante un
  interrupt (watchdog de script lento). Con el watchdog apagado (boot 58) no
  hay crash pero el wedge sigue: es un efecto secundario del entorno lento.
- Places no era la causa del wedge: con SQLite arreglado (boot 59) el
  terminal es el mismo; en el host, un shim que hace fallar places.sqlite
  no impide renderizar.
- Estado terminal (boots 56/58): pipe del appshell `cnt=0` con
  `wtot == rtot`, eventfd 0, todos los hilos aparcados, tablas con holgura
  (openfiles 70/1024, pipes 30/64, threads 58/96). No hay bytes pendientes.

## Qué queda descartado

- Wakeup perdido de un waiter aparcado (watchdog futex-only y todos los park
  kinds, boots 52/53).
- Watchdog/interrupt de JS como causa del wedge (boot 58).
- Places/SQLite como causa del wedge (boot 59; shim en el host).
- Bytes pendientes en canales IPC o appshell (censos de fds).
- Falta de entropía, guarda no-local y NSS (corregidas/desactivadas en
  61/62).

## Próximos pasos concretos

1. Stall de TLS de linuxfoundation.org: el servidor manda su flight y FIN, el
   cliente no manda el segundo flight ni drena el socket. Instrumentar
   `SSLDEBUG`/`MOZ_LOG=nsHttp:5` y revisar retransmisión/ACK del stack F5
   (posible segmento ACKeado sin entregar).
2. Más de una conexión TCP (array de stacks F5 en vez de `net_tcp_owner`
   único).
3. EPOLLET real: hoy `epoll` ignora `EPOLLET`; un eventfd sin drenar hace
   girar al hilo AudioIPC RPC (`[epoll] ev … n=100000`).
4. `AF_UNIX socket()` (6 intentos fallan con EAFNOSUPPORT por boot).

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final 93c6bff6
./mkpatch_rc.sh                                # patch 0c256af8 aplica en ff-childcap y reconstruye 93c6bff6
MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1200
# boot 62 (conexión TCP real):
EXTRA_ENV='MOZ_DISABLE_NONLOCAL_CONNECTIONS=0' PREFS3='printf "user_pref(\"browser.region.network.url\", \"\");\nuser_pref(\"network.http.speculative-parallel-limit\", 0);\n" >> /tmp/ffprof/user.js' \
  MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1200
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

# Continuación 8 (novena sesión, 2026-12-18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `b73d2ba0a26aeb7d1163cb1a005cb987fcc0312111f86abe9a93e316f6c7c3d6`;
el árbol parcheado reconstruye byte a byte el ELF
`cff45f9210d6b491be1648fe7a8a1b352c106055cbb988cb91782f46d3477009`
(verificado por `mkpatch_rc.sh` sobre `ff-childcap`). Logs nuevos en
`logs-continuation/` (boots 63-66), hashes en `hashes-continuation8.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**No se mostró linuxfoundation.org** (no hay PNG). Se corrigieron las dos
causas que impedían que la red funcionara (stack TCP por socket en vez de
`net_tcp_owner` único; `send()` permitido tras el FIN del peer) y el browser
llega a cargar `www.linuxfoundation.org` por HTTPS. La carga no termina dentro
del timeout (45 min en el boot 66).

## Tabla de ciclos

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 63 | `cff45f9210d6` | FIX multi-TCP + send en CLOSE_WAIT + rx_buf + instrumentación | abortado a 600 s por el arnés: handshake TLS completa (`send len=64 ok state=CLOSE_WAIT`), 2 conexiones TCP concurrentes | ABORTADO |
| 64 | `cff45f9210d6` | corrida completa (1200 s) | TIMEOUT: DNS de www y descarga TLS real en ESTABLISHED al final, socket drenado | TIMEOUT 1200 |
| 65 | `cff45f9210d6` | 3000 s (lento vs trabado) | TIMEOUT 50 min: 12 conexiones, apex cierra a ~2.3 s, sin llegar a www | TIMEOUT 3000 |
| 66 | `cff45f9210d6` | OCSP/CRLite/pinning off; 2700 s | TIMEOUT 45 min: www.linuxfoundation.org conectado y descargando; StreamTrans en mutex `534107a0`; 0 send FAIL | TIMEOUT 2700 |

## 1. Varias conexiones TCP concurrentes (causa raíz corregida)

Antes: `net_tcp_owner` era un único dueño para todo el guest; `net_st` y
`net_conn` eran globales. Medido en el boot 62:
`connect STREAM slot=1 refused EMFILE (single TCP conn, owner=0)`.

Ahora (`root_main.c`): cada `struct netsock` tiene su propio `tcpip_stack_t`
y `net_conn_t` (16 slots), los puertos efímeros salen de un contador global
(4-tuplas únicas) y `drv_rx` demultiplexa las tramas que llegan mientras se
bombea cualquier socket: TCP por puerto local (o se descarta si no hay dueño),
UDP al stack de DNS, ARP a todos. Verificación (boot 63): slots 0 y 1
conectados simultáneamente a 3.131.150.69:443 (puertos 49152/49153), y en el
mismo boot se reutilizan slots para más conexiones.

## 2. El segundo flight TLS (causa raíz corregida)

Secuencia medida en el boot 62 (conexión a 3.131.150.69:443):
`TCP ESTABLISHED` -> ClientHello 1897 B -> el servidor manda su flight TLS 1.3
completo (ServerHello 1210, CCS 1, EE 36, Certificate 3469, CertVerify 96,
Finished 53, NewSessionTicket 139) -> FIN del servidor (`CLOSE_WAIT`) ->
`[net] send FAIL slot=0 len=64 ... err=queue_send 0 (not established?)`.

`tcpip_tcp_queue_send`/`tcpip_tcp_build_next` exigían `ESTABLISHED`, pero en
`CLOSE_WAIT` el peer sólo cerró su dirección de envío: Linux permite seguir
escribiendo (half close). Fix en `tcpip_min.c` y `plat_net_poll` (escribible
en `CLOSE_WAIT`). Verificación (boot 63): `[net] send slot=0 len=64 ok
state=CLOSE_WAIT`.

## 3. La lectura: bytes entregados vs bytes en el stack (instrumentación)

`[net] recv slot=… n=… buf=<antes>-><después> state=… fin=… hdr=<hex>` y
`[net] send FAIL … state=… tx_len=… rx_avail=…`. En los boots 63-65:
- el backlog máximo del buffer del stack fue 4122 B (capacidad 8192; sin
  desbordes),
- todas las lecturas con `fin=1` drenaron el buffer a 0,
- la cabecera TLS (`170303xxxx` = application data, `1603…` = handshake) se ve
  cuando la app lee 5 bytes,
- no hubo ningún `send FAIL` en los boots 63-65.

También se corrigió la contabilidad del rx_buf: compacta los bytes ya leídos
antes de recibir más y sólo ACKea lo que realmente bufferizó (el resto se
retransmite), en vez de ACKear el segmento completo aunque se hubiera perdido.

## 4. Por qué el apex cierra: verificación de certificado lenta + FIN del servidor

Experimento en el host (sin boot): un cliente TLS que manda el ClientHello y
no contesta al flight del servidor ve el FIN del apex
`linuxfoundation.org` a los ~2.3 s. `www.google.com`, `example.com` y
`www.linuxfoundation.org` no cierran en 8 s. El flight tardío no sirve: el
servidor ya no responde (reproducido con Python/ssl: el handshake local
"completa" tras el FIN pero el servidor no manda nada).

En la fuente de Firefox, `AuthCertificateHook` corre en el hilo de sockets y
despacha la verificación a `gCertVerificationThreadPool`, devolviendo
`SECWouldBlock`: el Finished del cliente no sale hasta que termina la
verificación (ruta de confianza, firma ECDSA, OCSP/CRLite). En la CPU emulada
eso tarda más que los ~2.3 s del servidor. Cuando el handshake del apex llega a
completarse, el browser recibe el redirect a `www.linuxfoundation.org` y sigue
ahí: boot 64, DNS de www -> 199.60.103.225 y descarga TLS real en ESTABLISHED.

## 5. El wedge del hilo principal (revisado, no confirmado como deadlock)

El shadow futex del boot 62 no muestra una espera circular en
`mozilla::detail::MutexImpl`: el hilo principal espera en `0x53414378` (región
anónima de 1 MiB) y el `rip` del park (`30e98d3e`) es `__lll_lock_wait_private`
de libc. Siempre lo despierta otro hilo y el censo lo ve `park=0` con
`pc/pr` crecientes (3509/2562 -> 3557/2606). Los `[FX]` muestran condvars de un
solo waiter con `lastwake` del principal: handoff continuo, sin dueño que no
libere. Conclusión honesta: no hay evidencia de deadlock; el browser avanza y
no termina la carga.

## Límites conocidos (nuevos)

- `recv` en un socket bloqueante devuelve `ETIMEDOUT` tras `idle_rounds`
  (3000 rondas de bombeo) en vez de bloquear: las conexiones ociosas se
  liberan (`release slot=… state=ESTABLISHED was recv idle timeout`, boot 65).
  Correcto para nonblocking, incorrecto para blocking; no se arregló en esta
  sesión.

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final cff45f92
./mkpatch_rc.sh                                # patch b73d2ba0 aplica en ff-childcap y reconstruye cff45f92
EXTRA_ENV='MOZ_DISABLE_NONLOCAL_CONNECTIONS=0' PREFS3='printf "user_pref(\"browser.region.network.url\", \"\");\nuser_pref(\"network.http.speculative-parallel-limit\", 0);\n" >> /tmp/ffprof/user.js' \
  MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1200
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

---

## Continuación 9 (décima sesión, 2026-12-18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `ef9fde9e5414cfb8b757ca8d0d7df4ebcc228a5b9e91ae7a50368e4338b32eb8`;
el árbol parcheado reconstruye byte a byte el ELF
`35249b41aec3d6861ce361b0dfb325e8b1077e0d7a1f8539aa6524a58f261a33` (boots
67-73, `mkpatch_rc.sh` sobre `ff-childcap`). Logs nuevos en
`logs-continuation/` (boots 67-73), hashes en `hashes-continuation9.txt`,
ledger en `boot-ledger.txt`.

### Veredicto

**No se mostró linuxfoundation.org en un PNG.** Se corrigió la causa que hacía
inservible la red del guest (`recv` con busy-wait y ETIMEDOUT incluso en
sockets nonblocking) y se implementó/validó el aparcamiento de la lectura
bloqueante. Con el fix, el mismo ELF pasó de 11 conexiones TCP en 45 min
(boot 66) a 102 conexiones y 4.26 MB recibidos en 25 min (boot 67), y la página
de linuxfoundation.org se descarga de verdad (www.linuxfoundation.org en
199.60.103.225/31 más decenas de recursos de terceros).

El límite que impide terminarla es el CSpace del root task (un único CNode de
8192 slots): a los ~14-27 min el guest emite miles de `alloc_object NO-SLOT`
con `free_n=0`, la evicción ya está al máximo, las fallas de demanda devuelven
ENOMEM (muere un proceso de contenido) y/o falla la creación de un
`SharedStringMap` que dispara `MOZ_RELEASE_ASSERT(result.isOk())` en el
browser. También hubo asserts intermitentes del motor JS
(`!cx->realm()->handlingInterrupt()`) que matan el browser antes.

### Causa raíz corregida: `recv` hacía busy-wait y devolvía ETIMEDOUT

`net_recv()` (f5/net_api.c) bombeaba el dispositivo hasta `idle_rounds` veces
(3000 en sockets) antes de devolver -2 ("idle timeout"). Cada ronda sin tráfico
cuesta hasta 400000 lecturas del anillo virtio en `drv_rx` (root_main.c).
Medición del boot 66: 10 lecturas vacías con `nonblock=1` y
`err=recv idle timeout`, y el release de la conexión ESTABLISHED acto seguido
(NSPR usa O_NONBLOCK + poll; la personalidad las trataba como bloqueantes).

Fix (personalidad):
1. `net_recv()` no espera: devuelve lo que haya, 0 en FIN, -1 en RST y -2
   ("would block") si no hay nada, tras un único pump rápido.
2. `plat_net_recvfrom` traduce "would block" a EAGAIN (nunca ETIMEDOUT). Sin
   O_NONBLOCK el thread se aparca (park kind 8) hasta data/FIN/RST/shutdown.
3. `net_pump_quick`: readiness (poll/epoll/recv) usa 64 spins de RX en vez de
   400000; `drv_rx` lo respeta.
4. Cola de espera por socket: el slot del socket es la clave del park
   (`park_pipe`); `core_park_service` caso 8 re-chequea el socket (bombeando
   RX) y completa la lectura a nombre del thread (read/recvfrom/recvmsg), igual
   que el camino de pipes.

Validación del park (boot 70, `wget http://199.60.103.225/`): lectura
bloqueante aparcada y completada con datos reales:

```
[net] recv would block slot=0 nonblock=0 err=recv would block state=ESTABLISHED buf=0
[net] park tid=5 fd=3 slot=0 op=0 len=4096
[net] recv slot=0 n=408 buf=0->0 state=ESTABLISHED fin=0 hdr=485454502f312e31
[disp] park resume tid=5 kind=8 res=408 we=0 re=0
```

### Tabla de ciclos (continuación 9)

| # | ELF | cambio | medición | terminal |
|---|---|---|---|---|
| 67 | `35249b41aec3` | fix recv | 102 conexiones TCP, 4.26 MB en 25 min (boot 66: 11 en 45 min); www.linuxfoundation.org en dos IPs; 0 send FAIL | TIMEOUT 1500 |
| 68 | `35249b41aec3` | + h2, 3600 | 68 conexiones; muere el contenido; `PT_Map err=2` con free_n=6; browser `MOZ_RELEASE_ASSERT(result.isOk())` (SharedStringMap) | SIGSEGV ~27 min |
| 69 | `35249b41aec3` | + h2 off, RDD off, 3600 | 106 conexiones; mismo assert tras 4353+ `alloc_object NO-SLOT type=8` con free_n=0 | SIGSEGV ~27 min |
| 70 | `35249b41aec3` | validación park: wget | ver arriba: park op=0 -> resume kind=8 res=408 | OK |
| 71 | `35249b41aec3` | + javascript.enabled=false, 3600 | 40 conexiones; VMFault del contenido y después el mismo assert del browser | SIGSEGV ~19 min |
| 72 | `35249b41aec3` | + images off, 3600 | 1 conexión; browser en `MOZ_RELEASE_ASSERT(!cx->realm()->handlingInterrupt())` (js::RunScript) | SIGSEGV ~10 min |
| 73 | `35249b41aec3` | 72 + watchdog/hang-monitor off, 3600 | 22 conexiones; contenido muere en libglib con `demand_err=-12` (sin frame); luego el mismo assert del browser | SIGSEGV ~14 min |

Justificación de cada boot: no hay forma de observar el guest sin bootear. El
67 valida el fix de recv con la carga real; 68/69 prueban si otro conjunto de
recursos evita el muro del CNode; 70 valida el park de lectura bloqueante sin
Firefox (rápido); 71/72/73 prueban si una carga más liviana (sin JS, sin
imágenes) llega a `readyState=complete` antes del muro; 72 midió el assert de
interrupt de JS y 73 lo intenta evitar apagando el watchdog.

### El muro estructural: CNode raíz de 8192 slots

En el boot 69 (h2 off, RDD off): 4353+ fallos
`alloc_object NO-SLOT type=8 sizebits=12 cursor=8192 free_n=0`. La presión se
alivia sólo con evicción (páginas de fichero limpias y anon a swap; `swap_used`
507-875; en el crash el browser tenía ~400 páginas 4K evictables). Al
agotarse, la creación de un `SharedStringMap` (memoria compartida del IPC)
falla y `SharedStringMap::SharedStringMap(SharedStringMapBuilder&&)` revienta
en `MOZ_RELEASE_ASSERT(result.isOk())` (FDE de libxul 0x4a6f250..0x4a71187;
cadena del assert en 0xd3349d; el VMFault addr=0 es el null-write deliberado
del path MOZ_Assert).

Reparto de caps en el censo del crash (boot 69): pagecaps=4102, ptcaps=148,
tcbcaps=59, proccaps=16, shm masters=1369, untyped=115, cursor=8192. Las "shm
views" (1923 en el boot 68) son alias 4K de masters: en seL4 x86-64 un cap de
frame mapeado lleva el ASID en el propio cap, cada mapeo vivo exige un cap
derivado (childcap/README.md, ataque (a)); no se pueden colapsar a LargePage.

Próximo paso estructural concreto: extender el CSpace del root task. Hoy es un
único CNode de 13 bits con guard de 51 bits fijado en el TCB al arrancar; para
direccionar un CNode hijo por CPtr el guard raíz tendría que bajar a 38 (quedan
13 bits para el índice hijo: CPtr = K<<13 | j) y habría que renumerar todas las
referencias a caps (slot_alloc, delete_cap, slot_owner). El análisis ya está en
childcap/README.md, ataque (c): este kernel no tiene `CNode_SetGuard` y
`TCBConfigure` sólo cambia el guard del cspace root del TCB, así que el camino
es el "chroot" del CSpace del propio dispatcher. Alternativa más chica:
reducir la demanda (menos procesos, promover más chunks bajo presión).

---

## Continuación 10 (undécima sesión, 2026-12-18)

Kernel seL4 prístino `cfefdf28…f50a` verificado antes y después de cada boot.
Parche final `77fc708ca41ff5f5da75270078f93010577ec33796ce2f55ad3057e3b9a32773`;
el árbol parcheado reconstruye byte a byte el ELF
`a18949643baa3e995f00528d8ef6339cfc943d7a81050c6e96af2baa4fbc94c8` (boot 76,
`mkpatch_rc.sh` sobre `ff-childcap`). Logs en `logs-continuation/` (boot 76),
hashes en `hashes-continuation10.txt`, ledger en `boot-ledger.txt`.

### Veredicto

**Se mostró linuxfoundation.org.** El boot 76 produce el PNG de la página
https real: `/tmp/shot.png`, 1 476 882 B, md5
`f7918c07419f5f9dff7fe1ec651fd73a`, 1366x6488 RGBA, `shot_rc=0`, 0
`MOZ_CRASH`. El PNG se recuperó del serial (base64) y su md5 coincide con el
que imprimió el guest; la imagen muestra la página completa de The Linux
Foundation. Es el primer PNG de una página https real de Firefox sobre seL4 en
este proyecto (el del boot 50 era `file://`).

### El muro del CSpace, eliminado: chroot del dispatcher

Diseño (personalidad, `root_main.c`; kernel intacto):

- `TCB_SetSpace` (label 10) sobre el TCB propio (slot 1) con
  `cspace_root_data = 38`: el kernel (`decodeSetSpace` -> `updateCapData`)
  instala una copia del cap del CNode raíz con `guardSize = 38` y guard 0.
- Descomposición de CPtr con guard raíz 38 y radix 13: el nivel raíz consume
  51 bits y quedan 13 para un CNode hijo de radix 13 -> `CPtr = K<<13 | j`.
  Verificado contra `resolveAddressBits` del kernel prístino (DWARF: variables
  `radixBits`, `guardBits`, `levelBits`, `capGuard`, `offset`; fuente):
  `guard = (capptr >> ((n_bits - guardBits) & MASK(wordRadix))) & MASK(guardBits)`
  y `offset = (capptr >> (n_bits - levelBits)) & MASK(radixBits)`.
  `lookupSlot` acepta `bitsRemaining` para un endpoint no-CNode; las
  operaciones CNode exigen depth exacto.
- 3 CNodes hijos de 8192 slots: 32768 slots totales.
- Ids lógicos: `[0,8192)` = CNode raíz; `8192 + cn*8192 + j` = CNode hijo.
  `cptr()` traduce en `invoke()`/`recv`/`NBRecv`; `cap_svc`/`cap_idx`/
  `cap_depth` dan servicio/índice/depth de cada id para delete, retype y mint.
- Bootstrap: mientras el guard raíz es 51, un cap de CNode en un slot raíz SÍ
  es endpoint de resolución (51+13=64). En ese momento se mintean dentro de los
  CNodes hijos: copia del CNode raíz (guard 51) en el slot 8 del hijo 0, y
  copia de cada CNode hijo (guard 0) en su propio slot 16+cn. Después del
  chroot, esas copias son la única vía a los CNodes como service caps.

### Tabla de ciclos (continuación 10)

| # | ELF | cambio | medición | terminal |
|---|---|---|---|---|
| 74 | `f05c7d3f4169` | chroot | `[chroot] active guard=38 cnodes=2480,2481,2482 slots=32768`; **0 NO-SLOT**, 0 alloc FAILED; 97 conexiones TCP; fallos de escritura en `/tmp` (`sessionCheckpoints.json.tmp`, `/tmp/ffprof/settings`) | SIGSEGV ~32 min: `MOZ_RELEASE_ASSERT(result.isOk())` (SharedStringMap) |
| 75 | `ca88f8d245fa` | + MAX_DYN_NODES 96->512, dyn pool 32->128 MiB, censo `[dyn]` | 0 NO-SLOT; 0 fallos de escritura en `/tmp`; `[dyn] census nodes=106/512 pool=26.9/128 MiB`; `[shm] cache full` x13 | SIGSEGV ~24.5 min: IPDL `Error deserializing 'nsCString'` (pid 10) y abort del browser (Nimbus `RemoteSettingsExperimentLoader.sys.mjs:311`) |
| 76 | `a18949643baa` | + SHM_CACHE_MAX 2048->8192 | shm pico 2739/8192; 90 conexiones TCP; 0 NO-SLOT; 0 MOZ_CRASH | **PNG** md5 `f7918c07…`, `ZM_MARIONETTE_END` |

### Cadena de causas (cada una medida)

1. Boot 74: el chroot elimina el muro del CNode raíz (0 `NO-SLOT` en todo el
   boot; antes, 4353+ con el CNode lleno). El crash pasó al siguiente recurso:
   la tabla de dyn nodes (96). Evidencia: fallos de open-for-write en `/tmp`
   (nuevas rutas) y `dyn_new_node` devolvía -1 en silencio.
2. Boot 75: con 512 dyn nodes los fallos de `/tmp` desaparecen (medido: 0) y
   el censo muestra 106/512 nodos usados: la tabla ya no era el límite. El
   nuevo límite fue el page cache de shm (2048 entradas, `[shm] cache full`
   x13): falla la creación de memoria compartida para IPC y el proceso de
   contenido aborta deserializando un `nsCString`.
3. Boot 76: con 8192 entradas el pico real fue 2739; la carga termina, la
   captura se escribe y el browser sale con `shot_rc=0`.

### El PNG (evidencia del objetivo)

- Guest: `-rw-r--r-- 2 root root 1476882 /tmp/shot.png` y
  `f7918c07419f5f9dff7fe1ec651fd73a  /tmp/shot.png`.
- Host: bloque `PNG_B64_BEGIN..END` del serial decodificado (filtrando las
  líneas de log intercaladas de otros procesos) -> 1 476 882 B, md5 idéntico,
  PNG 1366x6488 RGBA.
- Fichero: `evidence/final-vm4/rootcause/shot76-linuxfoundation.png`.
  La imagen muestra la página completa de linuxfoundation.org (hero
  "Decentralized innovation. Built on trust.", "Explore our projects",
  Security, Digital Trust, Sustainability, eventos, noticias y footer).

### Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final a1894964
./mkpatch_rc.sh                                # patch 77fc708c aplica en ff-childcap y reconstruye a1894964
EXTRA_ENV='MOZ_DISABLE_NONLOCAL_CONNECTIONS=0' PREFS3='printf "user_pref(\"browser.region.network.url\", \"\");\nuser_pref(\"network.http.speculative-parallel-limit\", 0);\nuser_pref(\"network.http.http2.enabled\", false);\nuser_pref(\"security.OCSP.enabled\", 0);\nuser_pref(\"security.remote_settings.crlite_filters.enabled\", false);\nuser_pref(\"security.cert_pinning.enforcement_level\", 0);\n" >> /tmp/ffprof/user.js' \
  MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=nc76 ./run_guest_rc.sh 76 3600
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.
