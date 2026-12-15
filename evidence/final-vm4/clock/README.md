# ff-clock - reloj real y última milla de Firefox sobre seL4

Base: **ff-lastmile** (`src/firefox-bringup/lastmile/ff-lastmile.patch` sobre
ff-cnode). Este track entrega `ff-clock.patch` **contra ff-lastmile**.

Sandbox de desarrollo: `/tmp/opencode/sel4-direct7/ff-clock`.
Kernel seL4 **prístino** en todos los boots (`kernel-x86_64-pc99`, sha256
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`), sin
recompilar ni parchear.

## Problema

La imagen integrada corría Firefox con red real del guest, pero el hilo
principal quedaba en su event loop y la URL nunca llegaba a `nsHttpChannel`.
El reloj del guest era falso: un único contador `plat_tick_ms` que avanzaba
**1 ms por llamada**, compartido por `CLOCK_REALTIME` y `CLOCK_MONOTONIC`. El
tiempo se congelaba si nadie lo consultaba, REALTIME y MONOTONIC no podían
distinguirse y `nanosleep` no dormía (sumaba al contador). Además la UART se
leía directo (sin buffer), `eventfd` era un pipe de sólo lectura aproximado y
`wait4` devolvía `-EINTR` tras 64 yields.

## Cambios de este patch

### 1. Reloj real y coherente (`root_main.c`, `syscall_core.c`)

- **Fuente**: TSC del guest (`rdtsc`), leído en cada consulta. Se calibra una
  vez al arranque contra el **RTC CMOS** (IOPort cap `[0x70,0x71]` emitido con
  `IOPortControlIssue`): se miden los ticks de TSC entre dos flancos de
  segundo del RTC (`tsc_hz`). La época Unix se lee del RTC (BCD/binario,
  12/24 h) con `days_from_civil`.
- `CLOCK_REALTIME` = época RTC al arranque + transcurrido monótono.
  `CLOCK_MONOTONIC`, `MONOTONIC_RAW`, `MONOTONIC_COARSE`, `BOOTTIME`,
  `BOOTTIME_ALARM` = TSC. `REALTIME_COARSE`/`REALTIME_ALARM`/`TAI` =
  REALTIME. `PROCESS_CPUTIME_ID`/`THREAD_CPUTIME_ID` se aproximan con el reloj
  de pared (1 vCPU). Cada tipo tiene su base; el offset REALTIME-MONOTONIC es
  fijo tras el arranque.
- Conversión TSC→ns sin división de 128 bits (no hay libgcc): parte entera
  exacta + fracción en `double` (error < 1 ns, monótona).
- `clock_gettime` valida el id (`-EINVAL`), `clock_getres` devuelve 1 ns,
  `gettimeofday` escribe `tv_sec`/`tv_usec` **en el puntero correcto**
  (antes `tv_usec` iba a `tz+8` y se perdía), `time()`, `sysinfo`, `times`.
- **`nanosleep`/`clock_nanosleep`** (con `TIMER_ABSTIME`): park con deadline;
  el hilo no vuelve a correr hasta que vence.
- **`poll`/`ppoll`**: park con deadline; `ppoll` lee el `timespec` real
  (antes cualquier timeout finito se trataba como 0).
- **`FUTEX_WAIT`/`WAIT_BITSET` con timeout**: park con deadline; se despierta
  por `FUTEX_WAKE` o por vencimiento (`-ETIMEDOUT`), en vez de devolver
  `-ETIMEDOUT` en el acto.
- `service_parks()` en el bucle del dispatcher (idle y entre mensajes)
  reanuda los hilos parkeados cuyo plazo venció, cuyo fd está listo o cuyo
  hijo terminó.

### 2. Serial de entrada con buffer (`root_main.c`)

Anillo RX de 64 KiB drenado de la FIFO de COM1 en cada iteración del bucle y
en lecturas bloqueantes. Antes, los bytes que llegaban mientras el guest
estaba ocupado se perdían (comandos largos truncados). Verificado en guest
con una línea de 188 bytes: `${#L}` = 188 y md5 idéntico al del host.

### 3. `eventfd` real (`syscall_core.c`)

Objeto contador con `EFD_SEMAPHORE`/`EFD_NONBLOCK`/`EFD_CLOEXEC`: `read`
devuelve 8 bytes y consume (1 con semáforo), `write` suma 8 bytes, `poll`/
`epoll` lo marcan legible si el contador es > 0, y la lectura bloqueante se
parkea hasta que haya contador. Antes era un `FD_PIPE_R` de sólo lectura.

### 4. `wait4` bloqueante (`syscall_core.c`)

Si hay hijo pero ninguno es zombie y no es `WNOHANG`, el hilo se parkea; al
terminar un hijo, `service_parks()` recolecta el zombie, escribe el status y
reanuda el hilo con el pid del hijo en RAX. Antes hacía 64 `yield` y devolvía
`-EINTR`, con el shell e init girando.

### 5. Cierre de fds al salir (`root_main.c`)

Un proceso que termina libera sus descriptores en el acto (como Linux) en vez
de esperar a `wait4`. Sin esto, un hijo zombie mantenía vivo el extremo de
escritura de un pipe y el padre (`$(...)` del shell) quedaba parkeado para
siempre.

### 6. `vfork`/`posix_spawn` (`syscall_core.c`, `root_main.c`)

Se acepta `CLONE_VM` junto a `CLONE_VFORK` (máscara de `clone`), y `clone3`
con stack de llamante (glibc `posix_spawn` usa `clone3(CLONE_VM|CLONE_VFORK,
stack, stack_size)`). Se aproxima como `fork` normal (espacio de direcciones
copiado) y el hijo arranca en el stack indicado; sólo si el padre tiene
≤4096 páginas (p. ej. BusyBox `timeout`), porque la copia ansiosa de un
navegador agota frames/slots. Para procesos grandes se declina limpio con
`ENOSYS`. Antes `vfork` era `ENOSYS` siempre y rompía `timeout(1)`
("vfork: Function not implemented"), `posix_spawn` y el spawn de `gfxtest`.

### 7. Timestamps de `stat` reales (`syscall_core.c`)

`struct stat` lleva `atime/mtime/ctime` del reloj REALTIME, no la época 1970.

### 8. Diagnóstico (`root_main.c`, `syscall_core.c`)

Anillo de los últimos 64 traps por hilo (`nr/a1/ret/rip`) con resolución a
`ff_id+offset`, stack walk del hilo principal en stalls, y logs acotados
`[clk]` (primeras llamadas por id, aviso `BACKWARDS`), `[poll]`, `[futex]`,
`[epoll]`, `[eventfd]`, `[diag]`, `[disp] park resume` / `futex park`.

## Límites declarados

- `PROCESS_CPUTIME_ID`/`THREAD_CPUTIME_ID`: tiempo de pared (1 vCPU).
- `BOOTTIME` = MONOTONIC (no hay suspend en el guest); `MONOTONIC_RAW` =
  MONOTONIC (el TSC ya es la fuente cruda).
- Resolución nominal 1 ns; error de conversión < 1 ns.
- `eventfd`: una escritura que desbordaría `2^64-2` devuelve `EAGAIN` aunque
  el fd sea bloqueante.
- `vfork`: el padre no queda bloqueado hasta el exec del hijo (el espacio de
  direcciones es una copia); si el exec del hijo falla, el padre no ve el
  error en memoria compartida. Sólo se acepta para padres ≤4096 páginas.
- Si el RTC no está disponible: TSC supuesto a 1 GHz y época 2025-01-01.

## Verificación del parche

```
$ sh mkpatch-clock.sh ff-clock.patch
checking file src/root_main.c
checking file src/syscall_core.c
checking file src/syscall_core.h
patch OK: ff-clock.patch
```

Aplicado a una copia limpia de `ff-lastmile/proj` y compilado con `make -j3`
produce el mismo ELF que el sandbox (`5c02fe05ae20106f…`), bit a bit.

## Aplicar y construir

```
cd /tmp/opencode/sel4-direct7 && cp -a ff-lastmile ff-clock
cd ff-clock/proj && patch -p1 < ../../ff-clock.patch && make -j3
```

Resultados completos de los 12 boots, comparación de relojes y terminal
exacto: `evidence/final-vm4/clock/RESULT.md`.
