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

Base: el mismo `ff-childcap`; kernel seL4 prístino
`cfefdf28…f50a`. Parche actualizado: sha256
`d5bdd140c0dd3edd097d037cba1376209bd59a889f23dc913091314c93a6a0a9`; el árbol
parcheado reconstruye byte a byte el ELF entregado
`01bbb2787baee45c51fa76893f18edfc0f781c9cb259fdc5d8e07c7743e72907`
(`mkpatch_rc.sh` hace el chequeo: aplica sobre la base childcap y recompila).

## Dos causas raíz nuevas, corregidas

### 1. `MMAP_REGION_HIGH` (16 GiB) < reserva de 16 GiB de Firefox
Al cargar un documento chrome XUL, Firefox hace una reserva dispersa de
`0x400000000` bytes (16 GiB, `PROT_NONE`, `MAP_PRIVATE|MAP_ANONYMOUS`, a veces
`MAP_NORESERVE`). Con la región mmap en `[0x30000000, 0x400000000)` (15.25
GiB) la reserva no puede caber nunca: `mmap_pick` devuelve 0 y el canal JAR
termina en `NS_ERROR_OUT_OF_MEMORY` (0x8007000E) antes de insertar el elemento
raíz del documento.

- Evidencia: boots 16/17 (`wp ... status=2147942414`, `[jt] mmap_pick FAIL
  ... plen=400000000` x10). Reproducción en el host con `bigmmap.so`
  (sólo falla mmap >= 16 GiB): mismo terminal.
- Fix: `syscall_core.h`, `MMAP_REGION_HIGH` -> `0x400000000000` (64 TiB).
- Verificación: boot 18 `[disp] anon mmap pid=8 use=103204000 plen=400000000
  flags=4022`; boots 19-21 sin el evento OOM.

### 2. `arch_prctl`: ARCH_SET_GS/ARCH_GET_GS con números cruzados
wasm2c (RLBox) hace `arch_prctl(ARCH_SET_GS, base)` para el "segue". Linux:
`SET_GS=0x1001, SET_FS=0x1002, GET_FS=0x1003, GET_GS=0x1004`. La personalidad
trataba `0x1004` como SET_GS e inventaba `0x1005` GET_GS: `0x1001` -> EINVAL,
`wasm_rt_syscall_set_segue_base error: Invalid argument`, abort.

- Evidencia: boot 26 (`VMFault ip=10053931 addr=0`, `MOZ_CRASH ... Redirecting
  call to abort() to mozalloc_abort`).
- Fix: `syscall_core.c` caso 158 con los números correctos.
- Verificación: boot 27 parsea browser.xhtml (21 marcas `bm`, fases
  `onBeforeInitialXULLayout` y `onDOMContentLoaded`, `Tabbrowser.create`).

## Estado restante
Con `MEM=size=6G` (sólo QEMU; kernel intacto) el proceso de contenido llega a
`exec firefox-bin`, corren las idle tasks y Marionette recibe
`WebDriver:NewSession`, pero no responde: el proceso de contenido muere con
`VMFault ip=5141b040 addr=0` (lectura NULL) y las idle tasks no terminan.
Con 3 GB el fork del contenido ni siquiera entra
(`[u] fork-pre used<=2820MiB free>=240MiB`, `alloc_object FAILED type=9
sizebits=21`, `fork large alloc err=-101`), medido en el boot 27.

## Reproducción
```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
# build: make -C proj -j6 ROOTFS=$PWD/rootfs   (ELF final 01bbb278)
MEM=size=6G DISK=$PWD/x/firefox-mil7.img TAG=<tag> ./run_guest_rc.sh <n> 1500
```
Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

## Instrumentación de diagnóstico agregada en esta sesión (no es el fix)
- Trazas `[jt]` de openat/lseek/fstat/mmap/madvise/read de fds JAR, faults de
  filemap JAR, fallos de `vm_map_page_at`, `mremap`, `brk`, `mmap_pick`.
- `rc_quiet_logs` (root_main.c, por defecto 0): con 1 se silencian las líneas
  de park/poll/futex de alta frecuencia para corridas de diagnóstico.

---

# Continuación 2 (tercera sesión, 2026-12-17)

Base: el mismo `ff-childcap`; kernel seL4 prístino
`cfefdf28…f50a` en todos los boots. Parche actualizado: sha256
`957cd35489f26f69e02e726d72a0ade5f6ada33dcc5a1c4d465a5a96deb1dc54`; el árbol
parcheado reconstruye byte a byte el ELF entregado
`437f298aa7ac5449d03f5120da09bfb6bc26950bbe7b76ac4860e7e910e918e0`
(`mkpatch_rc.sh` hace el chequeo). Logs nuevos en
`evidence/final-vm4/rootcause/logs-continuation/` (boots 29-33), ledger en
`boot-ledger.txt`. Todos los boots: `MEM=size=6G` (sólo QEMU; kernel intacto),
`TIMEOUT=1500`, regresión OK (`hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`).

## Tabla de ciclos (continuación 2)

| # | ELF sha256 (12) | Cambio | Medición | Terminal |
|---|---|---|---|---|
| 29 | `50945d886cc6` | `sendmsg`/`recvmsg` sobre `FD_LOOP` + `SCM_RIGHTS` | desaparece el `ENOTSOCK`; 136 hitos (la cifra más alta hasta ahora) | sin sesión |
| 30 | `464cafc02e5f` | + trazas `[lp]` del ciclo de vida de `FD_LOOP` | `pipe error: No space left on device` en el padre; `[lp]`: el padre cierra fd 44 y el hijo ve HUP | sin sesión |
| 31 | `08649f4ef8f5` | + `sendmsg` en streaming + `epoll_ctl` con las ops correctas | sin ningún error de canal; `[lp]` limpio; los dos hijos mueren por `VMFault` | sin sesión |
| 32 | `b34c02ccaa06` | + volcado r11-r15, objeto r14 y `code@ip` en el fault fatal | `r14=libxul+0x14cab60` (tabla SIMD de rodata) | sin sesión |
| 33 | `437f298aa7ac` | + volcado del marco (`rsp+0x2438`) y del área MOZ_CRASH | el marco guardado es todo cero: el prólogo no se ejecutó -> salto corrupto | sin sesión |

## Dos causas raíz más, corregidas

### 1. `sendmsg`/`recvmsg` no soportaban `FD_LOOP` (socketpair), ni `SCM_RIGHTS`

Síntoma medido (boots 28-30):

```
[N, IPC I/O Child] WARNING: pipe error: Socket operation on non-socket: ... ipc_channel_posix.cc:645
Exiting due to channel error.
```

`[disp-note] pid=8 socketpair-duplex a=44 b=45`: el canal browser<->contenido
es un `socketpair(AF_UNIX, SOCK_STREAM)`, es decir `FD_LOOP`. `sendto`,
`recvfrom`, `shutdown`, `getsockopt`, `poll` y `epoll` ya trataban `FD_LOOP`,
pero `sendmsg`/`recvmsg` (lo que usa Chromium IPC) sólo aceptaban `FD_SOCK` y
devolvían `ENOTSOCK`. Tampoco procesaban `SCM_RIGHTS`, el mecanismo con el que
IPC adjunta descriptores a los mensajes.

Fix (`syscall_core.c`, casos 46/47):
- `sendmsg` sobre `FD_LOOP` escribe en el pipe de escritura, iov por iov, en
  streaming (sin buffer fijo).
- `recvmsg` sobre `FD_LOOP` lee del pipe de lectura y entrega los fds como un
  cmsg `SCM_RIGHTS`/`SOL_SOCKET`.
- Cola de fds por pipe etiquetada con el offset de escritura del mensaje:
  `recvmsg` instala los fds cuando el cursor de lectura pasó el primer byte del
  mensaje (regla de Linux), honra `MSG_CMSG_CLOEXEC`/`MSG_CTRUNC` y cierra los
  fds que no caben en el buffer de control.

### 2. `sendmsg` con buffer fijo de 4 KiB

Un único `sendmsg` de Chromium puede llevar hasta el espacio del pipe (~8 KiB).
El código juntaba el mensaje en `sock_msgbuf[4096]` y devolvía `ENOSPC` si no
cabía; el padre imprimía `pipe error: No space left on device` y cerraba el
canal. Las trazas `[lp]` del boot 30 muestran la cadena exacta: el padre cierra
su extremo (`[lp] close pid=8 fd=44 of=37 ref=1`) y el hijo ve HUP
(`[lp] hup pid=12 fd=6 of=38 … rd=16(r=1 w=0)`); los refcounts del openfile son
correctos (3→2→1). Fix: escritura en streaming por iov con bounce de 4 KiB.

### 3. `epoll_ctl` con las operaciones invertidas (menor)

Linux: `ADD=1, DEL=2, MOD=3`. La personalidad trataba `1|2` como ADD/MOD y `3`
como DEL, así que cada `EPOLL_CTL_DEL` del guest re-agregaba el fd y el set
quedaba con fds ya cerrados. Fix: 1=ADD, 3=MOD, 2=DEL.

## Estado restante (honesto)

**No se produjo el PNG.** Con el canal IPC vivo, los dos procesos hijo (pid 12 y
13) siguen muriendo con `VMFault` en su hilo principal. Evidencia (boots
32/33):
- pid=13, determinista entre boots: `ip=48e7a59c` (libxul+0x3e7959c),
  `addr=264a9000289f18`, `rax=264a9000264a90`, `rcx=4a90`, `r14=464cab60`.
- `r14` cae en rodata de libxul (tabla de constantes SIMD). Dos campos
  independientes del "objeto" (`o[c0]`, `o[d4]`) coinciden exactamente con el
  contenido del fichero en `r14 = base+0x14cab60`, así que ese puntero no es un
  objeto C++ válido: es un puntero a datos.
- La instrucción que falla (`mov 0x8(%rax,%rcx,8),%r13`) está en una función de
  `ipc_channel_posix.cc` (FDE 0x3e7a500..0x3e7b37f; strings cercanas: `Too many
  file descriptors!`, `pipe error: `, `MOZ_RELEASE_ASSERT(mData < mDataEnd)`).
- El marco guardado en `[rsp+0x2438]` (posición exacta tras el prólogo) es todo
  cero: el prólogo NO se ejecutó. El hilo saltó a mitad de función (ret o jmp
  indirecto) con `r14` ya cargado, así que el `VMFault` es consecuencia de un
  salto corrupto, no la causa.
- En el hilo principal, justo antes: `sendmsg(fd=5, 112 B) = 112`, `gettid`,
  fault.
- En boot 31, el primer fault del hijo fue un salto a un valor no canónico
  (`ip=addr=63852f0ee18cb00`), consistente con la misma clase de salto
  corrupto.

Próximos pasos concretos:
1. Volcar `[rsp-8]` y la cadena de retornos para identificar el origen del
   salto (no es una llamada directa: el frame no tiene `call`).
2. Revisar la restauración de contexto en el retorno de syscall
   (`root_main.c:5195/5219`) y el caso especial `at273`, que ajusta el rsp
   guardado.
3. Implementar entrega real de `SIGSEGV` (`rt_sigframe` + `ucontext` +
   `sigaltstack`) para que el crash handler de Firefox imprima la razón; hoy
   una falta fatal mata el grupo con `plat_thread_group_exit`.
4. Con el canal sano, revisar las idle tasks restantes: en el boot 29 la
   última tanda llegó a `browser-window-sessionstore-initialized`.

---

# Continuación 3 (cuarta sesión, 2026-12-17)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` en todos los
boots. Parche final `77c30d1e…`; el árbol parcheado reconstruye byte a byte el
ELF `12d570da…` (boot 40, `mkpatch_rc.sh`). Logs en
`evidence/final-vm4/rootcause/logs-continuation/` (boots 35-40), detalle
completo en `evidence/final-vm4/rootcause/RESULT.md` (Continuación 3).

## Veredicto

**No se produjo el PNG.** Se corrigieron las tres causas que mataban a los
procesos hijo y, en el boot 40, **ningún proceso muere** (0 VMFault, 0
MOZ_CRASH): Marionette recibe `WebDriver:NewSession` y queda en
`Waiting for initial application window` (las idle tasks no terminan).

## Causas raíz corregidas

### 1. `syscall` crudo en librerías de FF-FS → fast path sin RSP
El kernel prístino no puede preservar el RSP del usuario en el fast path
(`lea rsp,0xa10000; mov cr3,rsp` en la entrada, `xor rsp,rsp; sysretq` en la
salida). El rootfs embebido se parchea a `int 0xC8` en build, pero libxul/libc/
ld.so de la imagen FF-FS no. 794 sitios reales medidos con objdump (libxul 167).
Fix: `syscall_patch_file()` en `root_main.c` reescribe `0f 05`→`cd c8` al
materializar contenido FF-FS, con tabla generada (`syscall_patch_table.h`,
`gen_syscall_table.py`) y guarda por tamaño de imagen. Boot 36: `FASTPATH=0`.

### 2. Ficheros shm más chicos que su mapping
El receptor exige `st_size >= size`; los dyn files sólo tenían los bytes
escritos (p.ej. `0x70800 < 0x71000`). Fix: crecer hasta `off+plen` al crear la
vista MAP_SHARED (invariante que en Linux garantiza el `ftruncate` del creador).

### 3. Sellos F_SEAL_* ausentes
El receptor exige `F_GET_SEALS & F_SEAL_SHRINK`; el camino shm_open del guest
nunca sella el fichero (libxul sella el memfd). Fix: `F_ADD_SEALS`/`F_GET_SEALS`
por dynnode y sellar `SHRINK|GROW` al crear la vista compartida. Boot 40:
`[seal] GET seals=6`, sin abortos.

## También en esta sesión

- Descartado el "ajuste `at273`": glibc llama `set_robust_list` inline, `[rsp]`
  no es una dirección de retorno.
- Verificado contra el DWARF del kernel el layout de MRs de la
  UnknownSyscall (coincide con la personalidad) y el orden UAPI de
  TCBRead/WriteRegisters.
- Identificada `0x63852f0ee18cb00` como la canaria de pid=12 (RNG determinista
  de `dynld_adapter.c`), prueba de desincronización de pila.
- Implementada entrega real de SIGSEGV (`rt_sigframe`/ucontext/siginfo/
  sigaltstack/rt_sigreturn), pendiente de validación end-to-end.

## Próximos pasos

1. Idle tasks: instrumentar qué tarea queda pendiente tras
   `browser-window-sessionstore-initialized` (los procesos de contenido ya
   viven).
2. Validar la entrega de SIGSEGV con una falta forzada que tenga handler.
3. Cuando la ventana esté lista, `marclient` navega a `file:///tmp/page.html`
   y pide `WebDriver:TakeScreenshot` (imprime el PNG en base64 en el serial).

---

# Continuación 4 (quinta sesión, 2026-12-17/18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` en todos los
boots. Parche final `15e18347…`; el árbol parcheado reconstruye byte a byte el
ELF `ed209a83…` (boots 46/47, `mkpatch_rc.sh`). Logs en
`evidence/final-vm4/rootcause/logs-continuation/` (boots 41-47), detalle
completo en `evidence/final-vm4/rootcause/RESULT.md` (Continuación 4).

## Veredicto

**No se produjo el PNG.** Se corrigió la cuarta causa raíz de la personalidad
(los despertares espurios de `poll` infinito impedían madurar las idle tasks).
Con el fix, `browser-idle-startup-tasks-finished` dispara, Marionette responde
`WebDriver:NewSession` y `marclient` envía `WebDriver:Navigate`; la navegación
a `file:///tmp/page.html` queda pendiente (el `documentchannel` del hijo no es
atendido por el padre).

## Causa raíz 4: deadline blando de 5 ms en `poll` infinito

`poll(2)` con `timeout < 0` se aparcaba con `park_deadline = now + 5 ms` y, al
vencer, la personalidad devolvía 0 (timeout) al guest. En el boot 41 (imagen
instrumentada sin recompilar Firefox) el hilo `gmain` acumuló 140178 parks con
`poll_ready=0` y cero despertares por readiness: todos eran por el deadline,
~420k líneas de serial, y la cola de idle (`requestIdleCallback`) nunca corría
(`pw-idle-probe` jamás se imprimió; 0/10 idle tasks por ventana).

Fix (`syscall_core.c`, `core_park_service` caso 3): con `park_hard=0` (poll
infinito) el deadline blando se re-arma en lugar de despertar al guest; el
chequeo periódico `plat_poll_ready` sigue siendo la red de seguridad. Sólo un
timeout real devuelve 0. Verificación (boot 42): `pw-idle-probe`, 10/10 idle
tasks por ventana y `pw-idle-final-notify`.

## Memoria

Boot 42: 6G agota el pool de untyped (`[u] fail used<=6110MiB free>=21MiB`) y
el browser muere en `WebDriver:Navigate` (`VMFault ... demand_err=-101`).
Boots 43-47: `MEM=size=10G` (sólo QEMU; kernel intacto), sin `[u] fail`.

## Estado restante

El hijo crea `documentchannel:file:///tmp/page.html` y dispara
`OnStartRequest`; el padre nunca registra `DocumentChannelParent ctor` para
ese canal (boot 47, `DocumentChannel:5`). El timer de 300 s del Navigate
dispara en el Timer thread pero su callback no corre en el hilo principal; el
hilo principal del contenido queda aparcado en `poll` sin despertar. El CNode
raíz se llena (`cursor=8192 free_n=0`) y un fork de utility process falla con
ENOMEM. Próximos pasos en el RESULT.md (instrumentar `CanSend` del PNecko,
probar `MEM=size=8G`, control de carga sin DocumentChannel).

---

# Continuación 5 (sexta sesión, 2026-12-18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` verificado
antes y después de cada boot. Parche final `25181ca2…`; el árbol parcheado
reconstruye byte a byte el ELF `4e786cf7…` (`mkpatch_rc.sh`). Logs nuevos en
`logs-continuation/` (boots 48-50), hashes en `hashes-continuation5.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**Se produjo el PNG.** En el boot 50, `firefox --headless --screenshot
file:///tmp/page.html` renderiza la página y guarda `/tmp/shot.png`
(13619 B, md5 `9e0c32b0…`). El PNG se recuperó del serial (base64) y su md5
coincide con el que imprimió el guest; la imagen 1366x768 muestra la página
real (fondo azul, título "Firefox on seL4", párrafo y caja verde). El camino
`--screenshot` no usa `DocumentChannel` (0 constructores) y renderiza.

Queda pendiente el camino Marionette: el hilo principal del padre se traba
antes de despachar el constructor del `PDocumentChannel`, así que
`WebDriver:Navigate` no completa.

## Medición del camino Marionette (boots 48-49)

Boot 48 (mismo ELF que 47; sólo se agrega `MOZ_LOG=ipc:5`): tras el
`DocumentChannelChild ctor` de `file:///tmp/page.html`, el hilo
`IPC I/O Parent` recibe los seqno -85..-91, pero el hilo principal sólo
despacha -83..-88. El último `DispatchMessage` del hilo principal en todo el
boot es `seqno=14` (canal del compositor). El timer de 300 s del Navigate
vence de verdad en el Timer thread (`park resume tid=122 res=-110`,
deadline 1504291034228 ns) pero su callback no corre (`navdone`/`navfinally`
nunca se imprimen).

Boot 49 (ELF `4e786cf7` con una traza acotada `[ipc]` de cabeceras IPC en
`sendmsg`/`recvmsg` de `FD_LOOP`, instrumentación de diagnóstico en la
personalidad): el constructor de `file://` es
`PNecko::Msg_PDocumentChannelConstructor` (type `0x6c000f`,
route=`MSG_ROUTING_CONTROL`, seqno=-90, 916 B de payload; el nombre sale de
la tabla `StringFromIPCMessageType` de libxul). El padre **lo lee** (junto
con -89 en una lectura de 1120 B) pero **nunca despacha** -89 ni -90: el
hilo principal quedó trabado tras despachar `seqno=14`, en un ping-pong de
futex con el hilo `SwComposite` (ambos park=0, sin deadlock observable).
Todo lo posterior (los mensajes -89/-90 y el runnable del timer de 300 s)
queda encolado detrás.

## Estado restante

- El hilo principal del padre deja de despachar IPC tras `seqno=14`; falta
  identificar ese mensaje (la tabla de nombres de libxul lo resuelve) y
  determinar si el cuelgue es un wakeup perdido (experimento: habilitar el
  unpark de watchdog, legal como wakeup espurio, y ver si el ctor se
  despacha).
- CNode raíz lleno en el Navigate (`cursor=8192 free_n=0`, sin fallos de
  allocación después del Navigate): no es la causa del cuelgue, pero es un
  límite real; con `MEM=8G` habría más swap (menos caps).
- Entrega real de SIGSEGV: implementada, aún sin ejercitar end-to-end.

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final 4e786cf7
./mkpatch_rc.sh                                # patch 25181ca2 aplica en ff-childcap y reconstruye 4e786cf7
# PNG (boot 50):
MODE=shot MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=shot ./run_guest_rc.sh 50 900
#   -> PNG_B64_BEGIN .. PNG_B64_END en el serial; md5 del PNG decodificado: 9e0c32b06810e6d3858f12ab66b26bb5
# Navigate (boots 48/49):
EXTRA_ENV='MOZ_LOG=ipc:5,DocumentChannel:5' MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1600
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.
---

# Continuación 6 (séptima sesión, 2026-12-18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` verificado
antes y después de cada boot. Sin cambios de código finales: los experimentos
de watchdog (boots 52/53) se revirtieron y el ELF final vuelve a ser
`4e786cf7…` (el mismo del boot 50, `mkpatch_rc.sh` lo reconstruye); parche
regenerado `de5b76e3…`. Logs en `logs-continuation/` (boots 51-54), hashes en
`hashes-continuation6.txt`, ledger en `boot-ledger.txt`, detalle completo en
`RESULT.md` (Continuación 6).

## Veredicto

**No se mostró linuxfoundation.org.** El DNS del guest resuelve el dominio
(`3.131.150.69`) pero la carga nunca crea un socket TCP: el hilo principal del
browser se traba antes, en un mutex futex de Mozilla (`MutexImpl`) que nunca se
libera. Los wakeups espurios (futex solo y todos los park kinds) no lo
destraban: no es un wakeup perdido de un waiter aparcado.

## Lo medido en esta sesión

- Boot 51: primer intento del URL real por `--screenshot`; 0 TCP, 17 stall
  dumps, sin screenshot.
- Boot 52: watchdog futex-only + `nsRefreshDriver:5`: el refresh driver no
  está en un tick infinito (todos los ticks terminan, 0 transacciones); main
  termina aparcado en `MutexImpl` val=2 cur=2.
- Boot 53: watchdog extendido a todos los park kinds (pipe/poll/wait4/epoll):
  sin efecto -> espera circular lógica, no wakeup perdido.
- Boot 54: `--safe-mode` + `MOZ_FORCE_DISABLE_E10S=1` (arranque magro): sin
  stalls detectados pero el URL ni siquiera se consulta por DNS; el hilo
  principal sigue en el loop de poll sobre el mutex val=2. Sin PNG.

## Próximos pasos

1. Shadow ownership de futexes en la personalidad para nombrar al holder del
   mutex en el stall.
2. Reproducir en el host con el mismo Firefox/perfil y gdb (tabla FDE +
   cadenas).
3. Perfil sin Places/SQLite (`places.history.enabled=false`) para descartar
   ese lock.

## Reproducción

Ver `RESULT.md` (Continuación 6): `MODE=shot SHOTURL=https://linuxfoundation.org
... ./run_guest_rc.sh <n> 1200` y la variante con `--safe-mode`/`E10S_OFF=1`.

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

---

# Continuación 7 (octava sesión, 2026-12-18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` verificado
antes y después de cada boot. Parche final `0c256af8…`; el árbol parcheado
reconstruye byte a byte el ELF `93c6bff6…` (`mkpatch_rc.sh`). Logs nuevos en
`logs-continuation/` (boots 55-62), hashes en `hashes-continuation7.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**No se mostró linuxfoundation.org.** Pero se pasó de "ningún socket TCP en
ningún boot" a **la primera conexión TCP real del proyecto** (handshake
completo contra 3.131.150.69:443 y bytes TLS intercambiados), y se
encontraron y corrigieron dos bugs de personalidad medidos:

1. Lectura de un fichero dyn de longitud 0 devolvía EIO en vez de EOF: era el
   `NS_ERROR_STORAGE_IOERR` de `places.sqlite`/`formhistory.sqlite` de todos
   los boots.
2. No existía `/dev/urandom` ni `/dev/random`: NSS no inicializaba, el
   proveedor de socket `"ssl"` no existía y toda conexión https fallaba con
   `NS_ERROR_UNKNOWN_SOCKET_TYPE` antes de crear el socket.

También se implementó el **shadow futex ownership** pedido (sólo
diagnóstico): waiters por palabra, último waker, referencias exactas en
registros/pila y cadena de espera con detección de ciclos, volcado en cada
censo y en el stall.

## Tabla de ciclos (continuación 7)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 55 | `b9c33447e25a` | shadow futex (1er intento) | abortado a los ~4 min: bug propio (la tabla evictaba en vez de usar slots libres) | sin datos, no cuenta |
| 56 | `2ae86433eaec` | shadow corregido + censo de fds para todo pid>2, URL https | gates OK; 0 TCP; al final todos duermen, pipe del appshell vacío (`cnt=0`, `wtot=rtot`) y eventfd 0 | TIMEOUT, sin PNG |
| 57 | `2ae86433eaec` | + `DocumentChannel:5,nsHttp:4,nsSocketTransport:4,nsHostResolver:5` | la carga arranca: canal https, DNS 3.131.150.69, `nsSocketTransport::Init`; nunca socket TCP; crash a 582 s con `handlingInterrupt` | SIGSEGV |
| 58 | `2ae86433eaec` | `dom.use_watchdog=false`, `max_script_run_time=0` (prefs) | DNS ok; 0 TCP; mismo terminal: el watchdog NO es la causa | TIMEOUT, sin PNG |
| 59 | `ad4d9bbcf58c` | FIX: lectura de fichero dyn vacío -> EOF | `Could not open connection` = 0; sigue 0 TCP y el mismo crash a 579 s | SIGSEGV |
| 60 | `ad4d9bbcf58c` | + `nsSocketTransport:5,nsHttp:5` | transport creado/Init/destruido sin conectar; canal `0x804B0033` = UNKNOWN_SOCKET (NSS no inicializa) | TIMEOUT |
| 61 | `93c6bff65d40` | FIX: `/dev/urandom` y `/dev/random` (FD_RANDOM) | `/dev/urandom` se lee; NSS ya no bloquea; el primer connect real aborta por la guarda `MOZ_DISABLE_NONLOCAL_CONNECTIONS=1` a los 155 s | SIGSEGV (guarda) |
| 62 | `93c6bff65d40` | `MOZ_DISABLE_NONLOCAL_CONNECTIONS=0` + region/speculative connect off | **primer TCP ESTABLISHED**: `3.131.150.69:443`, ClientHello 1897 B enviado, ~4.8 KB TLS recibidos, FIN del servidor; sin screenshot | TIMEOUT |

Justificación de cada boot: no hay forma de observar el guest sin bootear;
cada boot mide una hipótesis distinta (shadow, logs de la carga, watchdog,
SQLite, socket transport, entropía, conexión no-local) o valida un fix. Los
análisis entre boots se hacen sobre la fuente de Firefox del host, el libxul
del guest y los logs ya capturados.

## Shadow futex ownership (instrumentación, no fix)

`root_main.c` mantiene una tabla por `(pid, uaddr)` con waiters actuales,
último `FUTEX_WAKE` (emisor, rip, nº pedido/despertado, tids, distancia en
secuencia), anillo de 8 eventos por palabra y, al volcar, la palabra actual,
la cadena waiter -> último despertado -> palabra en la que duerme ése -> ...
con detección de ciclos y referencias exactas (±8) en registros/pila de cada
hilo con su estado de park. Se vuelca en cada censo (conciso) y en el dump de
stall (completo). No cambia ningún park/wake.

Lo medido: los hilos que esperan lo hacen en condvars privadas (palabra 0)
con un solo waiter, o en ping-pong main<->Timer; no hay mutex con varios
waiters ni un dueño que no libere en el instante del dump. El estado terminal
es el conjunto entero de hilos durmiendo, no un mutex retenido.

## El camino https, medido

- Boot 57: la carga del URL llega a `nsHttp uri=https://linuxfoundation.org/`,
  resuelve DNS (`3.131.150.69`), crea `nsSocketTransport` y
  `DocumentChannelChild/Parent`, `HttpChannelChild/Parent`; ningún
  `socket(AF_INET, SOCK_STREAM)`.
- Boot 60: en `DnsAndConnectSocket::SetupStreams`, tras crear e `Init` el
  transport, se destruye sin conectar y la conexión se crea con
  `sockettransport=0`; `Activate` falla con `0x804B0033`
  (`NS_ERROR_UNKNOWN_SOCKET_TYPE`, tabla de errores de libxul). En la fuente,
  `nsSocketProviderService::GetSocketProvider("ssl")` devuelve ese error
  cuando `EnsureNSSInitializedChromeOrContent()` falla.
- El guest no tenía `/dev/urandom` ni `/dev/random`
  (`[open-fail] ... err=ENOENT` en todos los boots). Reproducción en el host
  sin boot: con un shim que hace inopenables esos nodos, el mismo Firefox se
  cuelga y loguea `channelStatus: 2152398899` (= `0x804B0033`).
- Boot 61: `/dev/urandom` se lee (kind=16), y el primer connect real del
  browser choca con `MOZ_DISABLE_NONLOCAL_CONNECTIONS=1`
  (`Attempting to connect to non-local address!`).
- Boot 62: con la guarda desactivada (`=0`) y region/speculative connect
  apagados: `socket(AF_INET, SOCK_STREAM)` (5), `connect STREAM -> 3.131.150.69:443`,
  `TCP ESTABLISHED local_port=49152`, `[net] send len=1897`, y la respuesta TLS
  del servidor (~4.8 KB) seguida de FIN (`CLOSE_WAIT`). El socket queda
  legible sin que nadie lo drene y la página no llega a renderizar. Otra
  conexión a 151.101.1.91 completó un intercambio TLS/HTTP corto, así que el
  stack TCP/TLS funciona en general.
- Límite real: una sola conexión TCP por guest (`net_tcp_owner`); las demás
  reciben EMFILE (`connect STREAM slot=1 refused EMFILE`).

## Qué queda descartado

- Wakeup perdido (watchdog futex y todos los park kinds, boots 52/53).
- Watchdog/interrupt de JS como causa (boot 58).
- Places/SQLite como causa del wedge (boot 59, y el shim en el host).
- Bytes pendientes en canales o appshell (censos de fds).
- Falta de entropía, no-local y NSS (corregidos/desactivados en 61/62).

## Próximos pasos concretos

1. El stall de TLS de linuxfoundation.org: el servidor manda su flight y FIN;
   el cliente no manda su segundo flight ni drena el socket. Instrumentar
   `SSLDEBUG`/`MOZ_LOG=nsHttp:5` en el boot 62 y revisar retransmisión/ACK
   del stack F5 (posible segmento ACKeado sin entregar).
2. Soportar más de una conexión TCP (array de stacks F5 en vez de
   `net_tcp_owner` único).
3. EPOLLET real (hoy epoll ignora `EPOLLET`: un eventfd sin drenar hace girar
   al hilo AudioIPC RPC, `[epoll] ev … n=100000`).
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

---

# Continuación 8 (novena sesión, 2026-12-18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` verificado
antes y después de cada boot. Parche final `b73d2ba0…`; el árbol parcheado
reconstruye byte a byte el ELF `cff45f92…` (`mkpatch_rc.sh`). Logs nuevos en
`logs-continuation/` (boots 63-66), hashes en `hashes-continuation8.txt`, ledger
en `boot-ledger.txt`.

## Veredicto

**No se mostró linuxfoundation.org** (no hay PNG). Pero se corrigieron las dos
causas que impedían que la red funcionara y el browser pasó de "una conexión
TCP que se muere en el segundo flight" a **cargar de verdad
`www.linuxfoundation.org` por HTTPS**:

1. `net_tcp_owner`: una sola conexión TCP por guest -> stack TCP por socket
   (16 concurrentes).
2. `send()` rechazado tras el FIN del peer (`CLOSE_WAIT`) -> permitido
   (half close), que es lo que dejaba al cliente TLS sin mandar su segundo
   flight.

La carga sigue sin terminar dentro del timeout (45 min en el boot 66): el
guest es muy lento y el estado terminal es un conjunto de hilos de
StreamTransport aparcados en un mutex de libc con handoff continuo (sin
evidencia de deadlock). (boot 64 en curso)

## Tabla de ciclos (continuación 8)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 63 | `cff45f9210d6` | FIX: stack TCP por socket (16 concurrentes) + `send()` en `CLOSE_WAIT` + compactación del rx_buf + instrumentación de la lectura | abortado a los 600 s por el timeout del arnés (no es terminal propio): el handshake TLS a 3.131.150.69 COMPLETA (`send len=64 ok state=CLOSE_WAIT`) y llegan records `17 03 03`; DOS conexiones TCP concurrentes (slots 0/1, puertos 49152/49153); sin PNG aún | ABORTADO 600 s |
| 64 | `cff45f9210d6` | mismo ELF que 63, corrida completa | TIMEOUT 1200 sin PNG: tras completar el apex, DNS de `www.linuxfoundation.org` (199.60.103.225) y descarga TLS real en ESTABLISHED al final, socket drenado, sin send FAIL | TIMEOUT 1200 |
| 65 | `cff45f9210d6` | mismo ELF, timeout 3000 (distinguir lento de trabado) | TIMEOUT 3000 (50 min) sin PNG: 12 conexiones, 0 send FAIL; el apex cierra a los ~2.3 s y no se llega a www (sin DNS de www); conexiones de servicios en segundo plano liberadas por `recv idle timeout` | TIMEOUT 3000 |
| 66 | `cff45f9210d6` | mismo ELF + OCSP/CRLite/pinning off (sacar trabajo de red de la verificación de cert); timeout 2700 | TIMEOUT 2700 (45 min) sin PNG: llega a www.linuxfoundation.org (199.60.103.31), varias conexiones; al final StreamTrans acumulados en el mutex `534107a0` y una conexión ESTABLISHED a 104.17.25.14; 0 send FAIL; una conexión a www liberada por `recv idle timeout` en ESTABLISHED | TIMEOUT 2700 |

Justificación de cada boot: no hay forma de observar el guest sin bootear; el
63 valida los fixes medidos en el 62 (se cortó por el timeout del arnés, no por
el guest) y el 64 repite el mismo ELF con el timeout completo.

## Causa raíz del segundo flight TLS perdido (medida en el boot 62)

La secuencia del boot 62 (`logs/rootcause-nl62-62.log`) para la conexión a
`3.131.150.69:443`:

1. `TCP ESTABLISHED slot=0 local_port=49152`; el guest envía el ClientHello
   (`[net] send slot=0 len=1897 ok`).
2. El servidor manda su flight TLS 1.3 completo y el guest lo lee:
   `recv n=5/1210` (ServerHello), `5/1` (ChangeCipherSpec), `5/36`
   (EncryptedExtensions), `5/781/1448/1240` (Certificate, 3469 B),
   `5/96` (CertificateVerify), `5/53` (Finished), `5/96`, `5/53` y el
   NewSessionTicket (`17 03 03 00 8b`, 139 B).
3. Acto seguido el servidor manda FIN: `state=CLOSE_WAIT fin=1`.
4. El cliente intenta su segundo flight y la personalidad lo rechaza:
   `[net] send FAIL slot=0 len=64 ... err=queue_send 0 (not established?)`.
   `tcpip_tcp_queue_send` exigía `state == ESTABLISHED`, pero en `CLOSE_WAIT`
   el peer sólo cerró *su* dirección: Linux permite seguir escribiendo (half
   close). El fallo se traduce a `ETIMEDOUT` y NSS aborta la conexión
   (`release slot=0 closing TCP`).

No fue un problema de readiness: los `poll` del hilo `Socket Thread` veían el
socket legible (`rd=1`) y la app leyó los ~4.9 KB completos. Tampoco fue el
mutex del hilo principal: el flight del cliente ni siquiera llegó a encolarse.

Reproducción en el host (sin boot): un cliente TLS que manda el ClientHello y
no responde al flight del servidor ve el FIN del apex `linuxfoundation.org` a
los ~2.3 s; `www.google.com`, `example.com` y `www.linuxfoundation.org` no
cierran (8 s de espera). El apex cierra muy pronto; el flight tardío ya no
sirve (el servidor no responde al Finished enviado tras el FIN). El browser
reintenta y, cuando alcanza a completar el handshake del apex, recibe el
redirect a `www.linuxfoundation.org` (199.60.103.225/31): en el boot 64 la
descarga real de la página va por ahí en `ESTABLISHED`.

Por qué el guest llega tarde: en la fuente, `AuthCertificateHook` corre en el
hilo de sockets y despacha la verificación del certificado a un pool
(`gCertVerificationThreadPool`) devolviendo `SECWouldBlock`: el handshake NO
manda el Finished del cliente hasta que termina la verificación (ruta de
confianza, firma ECDSA, OCSP/CRLite). En una CPU emulada de un núcleo eso tarda
más que los ~2.3 s del servidor. El boot 64 alcanzó a completar uno de esos
handshakes y llegó a www; el 65 no (12 conexiones, ninguna a www).

## Fix: stack TCP por socket (varias conexiones concurrentes)

`net_tcp_owner` era un único dueño para todo el guest y `net_st`/`net_conn`
eran globales. Ahora cada `struct netsock` tiene su propio `tcpip_stack_t` y
`net_conn_t` (16 slots), el puerto efímero sale de un contador global (4-tuplas
distintas) y `drv_rx` demultiplexa: las tramas TCP se entregan al stack cuyo
puerto local coincide (o se descartan si no hay dueño), las UDP al stack de DNS
y las ARP a todos. Ya no hay `EMFILE` por una segunda conexión (boot 63: slots
0 y 1 conectados a la vez).

## Fix: send() tras el FIN del peer (half close)

`tcpip_tcp_queue_send`/`tcpip_tcp_build_next` aceptan `CLOSE_WAIT` y
`plat_net_poll` marca el socket escribible en ese estado, como Linux.

## Instrumentación de la lectura (diagnóstico)

`[net] recv slot=… n=… buf=<antes>-><después> state=… fin=… hdr=<hex>`
(la cabecera TLS se ve cuando la app lee 5 bytes) y
`[net] send FAIL … state=… tx_len=… rx_avail=…`. Con `buf=0->0` y `fin=1` se
distingue "no quedan bytes" de "quedan bytes sin drenar". En el boot 63 el
backlog máximo del stack fue 4122 B (sin desbordes) y todas las lecturas con
`fin=1` drenaron a 0.

## El "wedge" del hilo principal, revisado con el shadow futex del boot 62

El dato del boot 62 no confirma la "espera circular en
`mozilla::detail::MutexImpl`" de sesiones anteriores. El hilo principal
(tid=8) espera repetidamente en `0x53414378`, una palabra de una región anónima
de 1 MiB (`anon mmap use=53400000 plen=100000`), y el `rip` del park
(`30e98d3e`) es `__lll_lock_wait_private` de libc, no un mutex de Mozilla. En
cada ocasión lo despierta otro hilo (Timer, Socket Thread, ...) y el hilo
principal sigue ejecutando: el censo lo ve `park=0` con `pc/pr` crecientes
(3509/2562 -> 3557/2606). Los informes `[FX]` muestran cadenas de condvar con
un único waiter y `lastwake` del hilo principal: handoff continuo, no un dueño
que no libere. Conclusión honesta: no hay evidencia de deadlock; el browser
avanza pero no termina la carga dentro del timeout.

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final cff45f92
./mkpatch_rc.sh                                # patch b73d2ba0 aplica en ff-childcap y reconstruye cff45f92
EXTRA_ENV='MOZ_DISABLE_NONLOCAL_CONNECTIONS=0' PREFS3='printf "user_pref(\"browser.region.network.url\", \"\");\nuser_pref(\"network.http.speculative-parallel-limit\", 0);\n" >> /tmp/ffprof/user.js' \
  MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> 1200
# variantes: <n> 3000 (boot 65, mismo comando) y prefs OCSP/CRLite off + 2700 (boot 66, ver README)
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.

---

# Continuación 9 (décima sesión, 2026-12-18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` verificado
antes y después de cada boot. Parche final `ef9fde9e…`; el árbol parcheado
reconstruye byte a byte el ELF `35249b41…` (`mkpatch_rc.sh`). Logs nuevos en
`logs-continuation/` (boots 67-73), hashes en `hashes-continuation9.txt`,
ledger en `boot-ledger.txt`.

## Veredicto

**No se mostró linuxfoundation.org en un PNG.** Lo que sí quedó medido y
corregido es la causa que hacía inservible la red del guest: `recv` gastaba
hasta 3000 rondas de bombeo (cada una hasta 400000 lecturas del anillo virtio)
antes de devolver ETIMEDOUT, incluso en sockets nonblocking. Con el fix, el
mismo ELF pasó de 11 conexiones TCP en 45 min (boot 66) a 102 conexiones y
4.26 MB recibidos en 25 min (boot 67), y la página de linuxfoundation.org se
descarga de verdad (www.linuxfoundation.org en 199.60.103.225/31, más decenas
de recursos de terceros).

El límite que impide terminarla es el CSpace del root task: un único CNode de
8192 slots. A los ~14-27 min de carga el guest emite miles de
`alloc_object NO-SLOT` con `free_n=0`; la evicción (páginas de fichero a disco,
anon a swap) ya está al máximo y las fallas de demanda empiezan a devolver
ENOMEM: muere un proceso de contenido (`demand_err=-12`) y/o la creación de un
`SharedStringMap` falla y dispara `MOZ_RELEASE_ASSERT(result.isOk())` en el
browser. También hubo asserts intermitentes del motor JS
(`!cx->realm()->handlingInterrupt()`, boots 71/72) que matan el browser antes.

## Causa raíz corregida: `recv` hacía busy-wait y devolvía ETIMEDOUT

`net_recv()` (f5/net_api.c) bombeaba el dispositivo hasta `idle_rounds` veces
(3000 en sockets) antes de devolver -2 ("idle timeout"). Cada ronda sin tráfico
cuesta hasta 400000 lecturas del anillo virtio en `drv_rx` (root_main.c).
Medición del boot 66: 10 lecturas vacías con `nonblock=1` y
`err=recv idle timeout`, y el release de la conexión ESTABLISHED acto seguido.
Aun siendo lecturas nonblocking (NSPR pone O_NONBLOCK y usa poll), la
personalidad las trataba como bloqueantes.

Fix (personalidad, `ff-rootcause.patch`):
1. `net_recv()` ya no espera: devuelve lo que haya, 0 en FIN, -1 en RST y -2
   ("would block") si no hay nada, tras un único pump rápido.
2. `plat_net_recvfrom` traduce "would block" a EAGAIN (nunca ETIMEDOUT). Con
   O_NONBLOCK el guest recibe EAGAIN como en Linux; sin O_NONBLOCK el thread se
   aparca (park kind 8) hasta data/FIN/RST/shutdown.
3. `net_pump_quick`: los chequeos de readiness (poll/epoll/recv) usan 64 spins
   de RX en vez de 400000; `drv_rx` lo respeta.
4. Cola de espera por socket: el slot del socket es la clave del park
   (`park_pipe`); `core_park_service` caso 8 re-chequea el socket (bombeando RX)
   y completa la lectura a nombre del thread (read/recvfrom/recvmsg), igual que
   el camino de pipes.

## Tabla de ciclos (continuación 9)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 67 | `35249b41aec3` | fix recv (sin busy-wait, EAGAIN real, park kind 8) | 102 conexiones TCP y 4.26 MB recibidos en 25 min (boot 66: 11 conexiones en 45 min); www.linuxfoundation.org alcanzado en dos IPs y decenas de recursos de terceros descargados; 0 send FAIL | TIMEOUT 1500, aún cargando |
| 68 | `35249b41aec3` | mismo ELF, h2 habilitado, TIMEOUT 3600 | 68 conexiones; crash `MOZ_RELEASE_ASSERT(result.isOk())` (SharedStringMap) tras `PT_Map err=2` con el CNode al límite (free_n=6) | SIGSEGV ~27 min |
| 69 | `35249b41aec3` | h2 off + RDD process off, TIMEOUT 3600 | 106 conexiones; mismo assert tras 4353+ `alloc_object NO-SLOT type=8` con free_n=0 | SIGSEGV ~27 min |
| 70 | `35249b41aec3` | validación del park kind 8: `wget http://199.60.103.225/` (lectura bloqueante) | `[net] park tid=5 fd=3 slot=0 op=0 len=4096` → `[net] recv slot=0 n=408` → `[disp] park resume tid=5 kind=8 res=408`: el thread se aparca y se completa con los datos que llegan (HTTP/1.1 403 del servidor, pero la lectura bloqueante funcionó) | OK (gates hello_rc_is_42, FSMAP PASS) |
| 71 | `35249b41aec3` | + javascript.enabled=false, TIMEOUT 3600 | 40 conexiones; muere el proceso de contenido (VMFault) y después el browser en el mismo assert de SharedStringMap; `NO-SLOT` con free_n=0 | SIGSEGV ~19 min |
| 72 | `35249b41aec3` | + images off, TIMEOUT 3600 | 1 conexión; el browser muere en `MOZ_RELEASE_ASSERT(!cx->realm()->handlingInterrupt())` (js::RunScript) | SIGSEGV ~10 min |
| 73 | `35249b41aec3` | 72 + watchdog/hang-monitor off, TIMEOUT 3600 | 22 conexiones; el proceso de contenido muere con VMFault en libglib (demand_err=-12, sin frame) y después el browser en el mismo assert de SharedStringMap | SIGSEGV ~14 min |

Justificación de cada boot: no hay forma de observar el guest sin bootear. El
67 valida el fix de recv con la carga real; 68/69 prueban si un conjunto de
recursos distinto evita el muro del CNode; 70 valida el park de lectura
bloqueante sin Firefox (rápido); 71/72/73 prueban si una carga más liviana
(sin JS, sin imágenes) llega a `readyState=complete` antes del muro; 72 además
midió el assert de interrupt de JS y 73 lo intenta evitar apagando el watchdog.

## El muro estructural: CNode raíz de 8192 slots

El boot 69 (h2 off, RDD off) llega a 4353+ fallos
`alloc_object NO-SLOT type=8 sizebits=12 cursor=8192 free_n=0`. La presión se
alivia sólo con evicción (páginas de fichero limpias y anon a swap; `swap_used`
507-875; en el momento del crash el browser tenía ~400 páginas 4K evictables).
Al agotarse, la creación de un `SharedStringMap` (memoria compartida del IPC)
falla y `SharedStringMap::SharedStringMap(SharedStringMapBuilder&&)` revienta en
`MOZ_RELEASE_ASSERT(result.isOk())` (FDE de libxul 0x4a6f250..0x4a71187; la
cadena del assert está en 0xd3349d).

Reparto de caps en el censo del crash (boot 69): pagecaps=4102, ptcaps=148,
tcbcaps=59, proccaps=16, shm masters=1369, untyped=115, cursor=8192. Las "shm
views" (1923 en el boot 68) son alias 4K de masters: en seL4 x86-64 un cap de
frame mapeado lleva el ASID en el propio cap, así que cada mapeo vivo exige un
cap derivado (ver childcap/README.md, ataque (a)); no se pueden colapsar a
LargePage.

Próximo paso estructural concreto: extender el CSpace del root task. Hoy es un
único CNode de 13 bits con guard de 51 bits fijado en el TCB al arrancar; para
direccionar un CNode hijo por CPtr el guard raíz tendría que bajar a 38 (quedan
13 bits para el índice hijo: CPtr = K<<13 | j) y habría que renumerar todas las
referencias a caps (slot_alloc, delete_cap, slot_owner). El análisis ya está en
childcap/README.md, ataque (c): este kernel no tiene `CNode_SetGuard` y
`TCBConfigure` sólo cambia el guard del cspace root del TCB, así que el camino
es el "chroot" del CSpace del propio dispatcher. Alternativa más chica:
reducir la demanda (menos procesos, promover más chunks bajo presión).

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final 35249b41
./mkpatch_rc.sh                                # patch ef9fde9e aplica en ff-childcap y reconstruye 35249b41
EXTRA_ENV='MOZ_DISABLE_NONLOCAL_CONNECTIONS=0' PREFS3='...' \
  MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=<tag> ./run_guest_rc.sh <n> <timeout>
# validación del park de lectura bloqueante (boot 70):
INITRD=$PWD/proj/out/root-task.elf TIMEOUT=240 MEM=size=10G DISK=$PWD/x/firefox-idle46.img \
  python3 run_marionette.py logs/nc-blocking-70.log 'hello_dyn; echo hello_rc_is_$?; fsmap; wget -T 60 -O /tmp/x http://199.60.103.225/; echo wget_rc=$?; sleep 1; echo ZM_MARIONETTE_END'
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0` (el boot 70 no lanza Firefox: no hay línea de versión).

---

# Continuación 10 (undécima sesión, 2026-12-18)

Base: el mismo `ff-childcap`; kernel seL4 prístino `cfefdf28…f50a` verificado
antes y después de cada boot. Parche final `77fc708c…`; el árbol parcheado
reconstruye byte a byte el ELF `a1894964…` (`mkpatch_rc.sh`). Boots nuevos 74-76,
ELF `f05c7d3f…`/`ca88f8d2…`/`a1894964…`; logs en `logs-continuation/` (76),
hashes en `hashes-continuation10.txt`, ledger en `boot-ledger.txt`.

## Veredicto

**Se mostró linuxfoundation.org.** En el boot 76,
`firefox --headless --screenshot https://linuxfoundation.org` carga la página
y guarda `/tmp/shot.png` (1 476 882 B, md5 `f7918c07…`, 1366x6488 RGBA,
`shot_rc=0`). El PNG se recuperó del serial (base64) y su md5 coincide con el
que imprimió el guest; la imagen muestra la página completa real de The Linux
Foundation (hero "Decentralized innovation. Built on trust.", proyectos,
seguridad, eventos, noticias y footer). Es el primer PNG de una página https
real de Firefox sobre seL4 en este proyecto.

## Fix: chroot del CSpace del dispatcher (guard raíz 51 -> 38)

El muro estructural del boot 69 era el CNode raíz de 8192 slots. Se extendió el
CSpace del propio dispatcher con CNodes hijos **sin tocar el kernel**:

1. `TCB_SetSpace` sobre el TCB propio instala una copia del cap del CNode raíz
   con `cspace_root_data = 38` (guardSize; guard 0). El nivel raíz consume
   38+13 = 51 bits; los 13 restantes indexan un CNode hijo de radix 13:
   `CPtr = K<<13 | j`.
2. La matemática se verificó contra `resolveAddressBits` del kernel prístino
   (DWARF y fuente): guard primero y radix después, MSB-first; `lookupSlot`
   tolera bits sobrantes para endpoints no-CNode y `lookupSlotForCNodeOp` exige
   depth exacto.
3. Tres CNodes hijos de 8192 slots => 32768 slots totales (+24576).
4. Los ids lógicos conservan el significado viejo para el CNode raíz
   `[0,8192)` y se extienden: `id = 8192 + cn*8192 + j`. `cptr()` traduce en
   `invoke()`/`recv`/`NBRecv`; `delete_cap`, `alloc_object` y los mints usan
   `cap_svc`/`cap_idx`/`cap_depth`.
5. Un cap CNode sólo puede ser endpoint de resolución si su nivel consume
   todos los bits restantes: las copias del CNode raíz (guard 51) y de cada
   CNode hijo (guard 0) se mintean dentro de un CNode hijo mientras el guard
   raíz todavía es 51.

## Tabla de ciclos (continuación 10)

| # | ELF sha256 (12) | cambio | medición | terminal |
|---|---|---|---|---|
| 74 | `f05c7d3f4169` | chroot (guard 38, 3 CNodes hijos) | chroot activo; **0 NO-SLOT**; 97 conexiones TCP; fallos de escritura en `/tmp` | SIGSEGV ~32 min: `MOZ_RELEASE_ASSERT(result.isOk())` (SharedStringMap) |
| 75 | `ca88f8d245fa` | + MAX_DYN_NODES 96->512, dyn pool 32->128 MiB, censo `[dyn]` | 0 NO-SLOT; 0 fallos de escritura en `/tmp` (nodes=106/512); `[shm] cache full` x13 | SIGSEGV ~24.5 min: IPDL `Error deserializing 'nsCString'` (pid 10) + abort Nimbus |
| 76 | `a18949643baa` | + SHM_CACHE_MAX 2048->8192 | shm pico 2739/8192; 90 conexiones; 0 MOZ_CRASH | **PNG** (md5 `f7918c07…`) |

Justificación de cada boot: no hay forma de observar el guest sin bootear; cada
uno valida el fix medido en el anterior y mide el siguiente límite.

## Reproducción

```sh
cd /tmp/opencode/sel4-direct7/ff-rootcause
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # cfefdf28…f50a
make -C proj -j6 ROOTFS=$PWD/rootfs            # ELF final a1894964
./mkpatch_rc.sh                                # patch 77fc708c aplica en ff-childcap y reconstruye a1894964
EXTRA_ENV='MOZ_DISABLE_NONLOCAL_CONNECTIONS=0' PREFS3='...' \
  MODE=shot SHOTURL=https://linuxfoundation.org MEM=size=10G DISK=$PWD/x/firefox-idle46.img TAG=nc76 ./run_guest_rc.sh 76 3600
# -> Screenshot saved to: /tmp/shot.png; shot_rc=0; PNG_B64_BEGIN..END en el serial
# el PNG del serial se decodifica y su md5 debe ser f7918c07419f5f9dff7fe1ec651fd73a
sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"   # de nuevo cfefdf28…f50a
```

Regresión en cada boot: `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`,
`Mozilla Firefox 162.0`.
