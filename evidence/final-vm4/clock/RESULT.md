# ff-clock - RESULT

Track sobre **ff-lastmile**. Sandbox exclusivo `/tmp/opencode/sel4-direct7/ff-clock`.
Kernel seL4 **prístino** en los 12 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/clock/`
(`ff-clock.patch`, sha256 `605ff9a7cda8688d84fa993e38d58f83ee91d40a8e4138af869fff27e0b6044d`,
+ README) y este directorio (logs seriales completos comprimidos por boot,
driver logs con los comandos exactos, ledger y hashes).

## Veredicto

**Parcial, honesto: no se produjo el PNG.** Se reemplazó el reloj falso por un
reloj real y coherente (TSC calibrado contra el RTC CMOS, con bases separadas
por tipo de reloj) y se corrigieron las aproximaciones de la última milla:
serial de entrada con anillo de 64 KiB, `eventfd` real, `wait4` bloqueante,
cierre de fds al salir, `stat` con timestamps reales y `vfork` para procesos
chicos. La regresión completa del ELF entregado pasa en el boot 11:
`hello_dyn`=42, `FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0` y
`date -u` = hora UTC real.

Firefox arranca, mapea su clausura, crea 41 hilos y queda **idle**: todos los
hilos esperan en futexes de glibc y el hilo principal espera en una condvar de
GLib. No hay ninguna conexión TCP; sólo DNS del guest. La URL nunca se pide.
El siguiente terminal está documentado abajo con tid/ip/syscall.

## Comparación de relojes: antes vs. después

| Reloj / llamada | Antes (ff-lastmile) | Después (ff-clock) |
|---|---|---|
| `CLOCK_REALTIME` | mismo contador `plat_tick_ms` que MONOTONIC, base fija 2025-01-01, +1 ms por llamada | época del RTC CMOS + transcurrido del TSC; `date -u` del guest = UTC real |
| `CLOCK_MONOTONIC` | mismo contador que REALTIME; se congela si nadie consulta | TSC continuo desde el arranque, independiente de REALTIME |
| `MONOTONIC_RAW` / `_COARSE` / `BOOTTIME` | mismo contador, sin distinción | derivados del TSC (RAW=MONOTONIC y BOOTTIME=MONOTONIC documentados: no hay suspend) |
| `CLOCK_TAI` / `REALTIME_ALARM` | REALTIME falso | REALTIME real |
| `gettimeofday` | `tv_sec` ok; `tv_usec` escrito en `tz+8` (se perdía con tz=NULL) | `tv_sec`/`tv_usec` en `tv` |
| `time()` | contador falso | REALTIME |
| `clock_getres` | 1 ms para todo | 1 ns |
| `nanosleep` | no dormía: sumaba ms al contador | duerme de verdad (park con deadline; boot 3: `sleep 2` → `DLT_3` con `date +%s` truncado a segundos) |
| `poll`/`ppoll` timeout | `-1` mal sign-extendido; ppoll finito → 0 | timeout real; park con deadline |
| `FUTEX_WAIT` con timeout | `-ETIMEDOUT` inmediato | park con deadline; 80 vencimientos reales en el boot 5 |
| timestamps de `stat` | época 1970 | REALTIME |

Evidencia de continuidad y coherencia (11 boots):
- `tsc_hz` calibrado en cada boot = 2 194 895 000 ± 50 000 (0,005 % de
  dispersión): la calibración RTC es estable.
- `selfcheck dmono≈dreal≈10 020 000 ns` en todos los boots (ambos relojes
  avanzan juntos; la diferencia de ns es el costo de leer dos veces el TSC).
- **0** avisos `BACKWARDS` en los 11 logs.
- Ids de reloj ejercitados por el guest: 0 (REALTIME), 1 (MONOTONIC),
  6 (MONOTONIC_COARSE), 7 (BOOTTIME).
- `date -u` del guest: `Mon Dec 14 08:38:00 UTC 2026` (boot 1), coherente con
  la época del RTC y la hora UTC del host.

## Correcciones de la última milla (con evidencia)

| Corrección | Evidencia |
|---|---|
| Serial RX con anillo de 64 KiB | línea de 188 bytes: `${#L}`=188 en guest = longitud host; md5 del guest = `4974fb89d07883706a4bd34e3c150984` = md5 host |
| `eventfd` real (contador, semáforo, nonblock, poll/epoll, lectura bloqueante parkeada) | boot 5: `[eventfd] write id=0 v=1 now=1` / `read id=0 v=1 left=0` |
| `wait4` bloqueante (park hasta zombie, RAX=pid, status en memoria) | boots 3/5/11: `park resume tid=2 kind=6 res=5 we=0 re=0` (antes: `-EINTR` tras 64 yields) |
| fds cerrados al salir | boot 2→3: el deadlock `$(date)` + zombie que retenía el pipe desaparece |
| `vfork` chico (`timeout(1)`) | boot 7: `timeout: vfork: Function not implemented`; con el fix, el camino llega a `plat_fork` |
| `stat` con timestamps reales | `fill_stat144` escribe REALTIME en atime/mtime/ctime |

## Tabla de ciclos (12 boots, presupuesto agotado)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición y terminal |
|---|---|---|---|
| 1 | `b335c38d…` | reloj real + serial ring + eventfd + wait4 + fds al salir | reloj RTC/TSC OK, serial 188/188, hello 42, fsmap PASS, --version 162.0, wait4 park OK; bug: el watchdog idle despertaba todo park -> shell muere; cortado (fix ya hecho) |
| 2 | `8d177194…` | + watchdogs sólo futex | hello 42, --version 162.0, serial 188/188, date UTC; deadlock: zombie retiene el pipe del `$(...)`; cortado (fix: cerrar fds al salir) |
| 3 | `32b8ae3f…` | + fds al salir | `sleep 2` real (park kind=4 por deadline, `DLT_3`); wait4 kind=6 OK; cortado por patrón literal `DLT_2` |
| 4 | `32b8ae3f…` | Firefox screenshot URL, 55 min | sin PNG; 41 hilos; un hilo gira `epoll_wait`+`clock_gettime` |
| 5 | `c8e5962e…` | + epoll park/deadline y logs epoll/eventfd, 30 min | sin PNG; epoll `id=0 fd=15` con `fd=18` pipe registrado; eventfd OK; sin TCP; main en espera de GLib |
| 6 | `5593cd5e…` | + rip/fm de parks futex + stack del main, 25 min | stack: `g_cond_wait` (GLib) + cadena GIO; `gfxtest` no puede spawnear (clone CLONE_VM\|CLONE_VFORK -> ENOSYS) |
| 7 | `5593cd5e…` | wrapper `timeout(1)` | `timeout: vfork: Function not implemented`: Firefox nunca corre |
| 8 | `8f239886…` | + CLONE_VM aceptado | about:blank colgado 40+ min; sin `ab-rc` (la alarma de `timeout` no se entrega: no hay señales) |
| 9 | `e40fb57e…` | + anillo de 64 traps con fm + stack walk | about:blank 25 min; main en loop futex `52a39278` tras `clone3`(hilo); último no-futex: `read(13)=1`, `clock_gettime`, `sigprocmask`, `clone3`→tid 144 |
| 10 | `bae112ff…` | + clone3 con stack al camino vfork | spawn de `gfxtest` llega al fork y falla ENOMEM (copia ansiosa del navegador); frames perdidos -> mmap ENOMEM -> VMFault/SIGSEGV (`ab-rc=139`) |
| 11 | `5c02fe05…` | + copia vfork sólo si el padre tiene ≤4096 páginas; env DBUS/GSETTINGS off; diag 48 | **regresión PASS** (hello 42, FSMAP PASS, --version 162.0, date UTC); about:blank sigue colgado: 41/41 hilos parkeados, main en condvar `53437338` tras `clone3`(hilo)+`read(13)=1`; sin PNG |
| 12 | `5c02fe05…` | intento final de screenshot de la URL `http://10.0.2.2:18081/` con el build entregado, 50 min | sin PNG; mismo terminal que el boot 11 (41 hilos parkeados, main en `FUTEX_WAIT`); sólo 4 `connect DGRAM` DNS, ningún TCP y ningún connect a 10.0.2.2:18081 |

## Terminal exacto y capas restantes

Estado final del boot 11 (ELF entregado), hilo principal de Firefox
(tid=8, pid=8):

```
[dl] tid=8 pid=8 st=1 main=1 park=1 uaddr=53437338 val=0 tcb=3227 rd=0 rip=30e98b41 rsp=186de1f0 rax=0
[dl]   h[0..47] nr=202 a1=53437338 ret=0 rip=30e98b3f
```

- `ip` 0x30e98b41 = glibc `libc.so.6` (mapeada en 0x30e00000; offset de
  archivo 0x98b3f = instrucción `syscall` con `eax=0xca` = 202 futex,
  verificado desensamblando la libc extraída de la imagen).
- `syscall`: `FUTEX_WAIT` sobre la condvar 0x53437338, valor esperado 0,
  valor actual 0. Despertado repetidamente por el watchdog (ret=0) y vuelve a
  esperar: la condición nunca se cumple.
- Los 41 hilos del proceso están parkeados (mayoría `FUTEX_WAIT` en
  direcciones TLS/heap distintas, rip en el mismo wrapper de libc), el hilo
  de epoll espera para siempre en un pipe (fd 18) y el `eventfd` funciona
  (write 1 / read 1).
- Último tramo no-futex antes del loop: `clone3` (crea un hilo),
  `mprotect`, VMFault de página file-backed, `read(13)=1`,
  `clock_gettime(MONOTONIC)`, `rt_sigprocmask`, y `FUTEX_WAIT`.
- En el boot 6 el stack del main resolvía a `g_cond_wait` de GLib con una
  cadena de GIO (thread pool / g_bus_get_sync); en el boot 11 el stack no
  resolvió frames de código (las libs mapeadas sin filemap no se pueden
  resolver por id).
- Red: sólo 4 `connect DGRAM -> 10.0.2.3:53` (DNS del hostname del guest);
  **ninguna** conexión TCP y ningún connect a 10.0.2.2:18081.

Capas restantes, en orden de sospecha:

1. Deadlock de arranque de Gecko: el hilo principal espera una condvar tras
   crear un hilo y leer 1 byte de un pipe; el hilo creado y los workers
   también esperan. No hay un waker. Puede ser una señal perdida en el
   handshake de `nsThread` o un subsistema (GIO/GLib) esperando un evento que
   nunca se encola.
2. Spawn de procesos (`posix_spawn`) sin soporte real de vfork/CLONE_VM
   compartido: el intento de spawn de `gfxtest` falla (ENOSYS en el build
   entregado). Un vfork con espacio de direcciones compartido de verdad
   (y desacople en exec) es la implementación correcta pendiente.
3. Señales no entregadas: `timeout(1)` no puede matar por alarma y los
   handlers de señales se difieren; cualquier espera por señal no termina.

## Gates

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | no se tocó en los 12 boots |
| `ff-clock.patch` aplica limpio a ff-lastmile | ✅ | `patch --dry-run` + build idéntico (`5c02fe05…`) desde una copia limpia |
| Relojes separados y coherentes | ✅ | tabla de arriba; 0 `BACKWARDS`; `date -u` UTC |
| Serial de entrada sin pérdida | ✅ | línea de 188 bytes intacta |
| `eventfd` real | ✅ | write/read de contador en guest |
| `wait4` bloqueante | ✅ | park kind=6 completado con pid real |
| Regresión: hello_dyn 42 | ✅ | boot 11 |
| Regresión: FSMAP PASS | ✅ | boot 11: `FSMAP sampled=184 bad=0 PASS` |
| Regresión: --version 162.0 | ✅ | boots 9/11 |
| PNG producido por Firefox | ❌ | ningún boot; `/tmp/lf.png` nunca existió |
| URL local pedida | ❌ | `10.0.2.2:18081` nunca aparece en un connect |

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/clock-*.log.gz` | logs seriales completos por boot |
| `logs/boot-N.driver.log` | comandos exactos, patrones y duración por boot |
| `boot-ledger.txt` | ELF sha256 y resultado por boot |
| `hashes.txt` | sha256 de logs comprimidos, patch y ELF entregado |
| `../../src/firefox-bringup/clock/ff-clock.patch` | parche contra ff-lastmile (`605ff9a7…`) |
| `../../src/firefox-bringup/clock/README.md` | mecanismos, límites y verificación del parche |
