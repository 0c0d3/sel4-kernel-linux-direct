# ff-lastmile — última milla de Firefox sobre seL4 (base ff-cnode)

Parche del dispatcher sobre **ff-cnode** (la imagen integrada que corre Firefox
~31 min con 0 `NO-SLOT` y 0 evicciones). Ataca el terminal siguiente: el
proceso queda en un **livelock/idle** (hilos parkeados en futex que nadie
despierta, otros girando en `poll`/`epoll_wait`/`clock_gettime`) y nunca llega
a pedir la URL ni a producir el PNG.

Kernel seL4 **prístino** (no se recompila ni se parchea):
`sel4-linux-integration/first-build/kernel-x86_64-pc99`,
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.

## Fixes

| # | Defecto | Efecto observado | Fix |
|---|---|---|---|
| 1 | `FUTEX_WAIT` con timeout (`a4 != 0`, ops 0 y 9) parkea el hilo y el timeout se ignora | una espera temporizada (timer/condvar) duerme para siempre: los timers de arranque nunca vencen | devolver `-ETIMEDOUT` en el acto: el llamador re-chequea su deadline con `clock_gettime`, que avanza el reloj falso en cada llamada, así el timer vence en vez de colgarse |
| 2 | `FUTEX_REQUEUE`/`CMP_REQUEUE` devolvían 0 sin mover ni despertar waiters | un waiter “movido” a otro uaddr quedaba perdido | despertar a los waiters del uaddr (spurious wakeup legal) en vez de perderlos |
| 3 | `plat_futex_wake` despertaba por `uaddr` sin mirar el proceso | dos procesos con el mismo VA (librerías) podían despertarse futexes ajenos | match por `proc` además de `uaddr` |
| 4 | `poll`: `timeout = (int64_t)a3` sin sign-extender | `timeout=-1` (0xffffffff) llegaba como `+4294967295` y entraba a un spin de 5000 `plat_yield()` por llamada | cast a `int32_t`; el spin acotado pasa a 30 yields |
| 5 | Los hilos que salían nunca liberaban su slot (`MAX_THREADS=48`) ni su cap de TCB en el CNode raíz | al llenarse los 48 slots `alloc_thread_slot()` falla: `nsThreadPool::PutEvent() - Failed to create a new thread when pool is empty` → `MOZ_CRASH` (boot 5, rc=139); antes, pools esperando un hilo que ya no puede existir | `reap_zombie_threads()`: `TCBSuspend` (cancela el reply pendiente) + `delete_cap(TCB)` + liberar el fault-endpoint del CNode hijo + liberar el slot; se llama al fallar `alloc_thread_slot()` y cada 256 mensajes |
| 6 | `poll` sobre un pipe con timeout infinito no bloqueaba: devolvía 0 y el guest reintentaba | event loops de Firefox en busy-spin (y el dispatcher sin llegar nunca a idle) | `park_kind=3`: el hilo se suspende y `plat_pipe_wake()` lo reanuda cuando el poll set está listo (`plat_poll_ready()`, sin consumir datos); el unpark de idle sigue como red de liveness |

## Diagnóstico incluido

- Anillo de los últimos 8 traps por hilo (`nr`, `ret`, `rip`) impreso en
  cada dump.
- `stall_check`: hash del estado de todos los hilos (park kind, uaddr, val,
  estado, pipe); si no cambia por 3000/12000/30000 mensajes, dump completo.
- Watchdog cada 30000 mensajes: loguea `uaddr/val/cur` de cada futexero y lo
  despierta (spurious wakeup legal).
- Traza `[M]` por mensaje a partir de `loop_iters > 120000`
  (`pre`/`dsp`/`reply`/`park`), que localizó el último syscall atendido.
- Dumps sin tope por episodio de idle y periódicos.

## Aplicar

```sh
cd <dispatcher ff-cnode>        # layout: Makefile en la raíz, fuentes en src/
patch -p1 < ff-lastmile.patch
make ROOTFS=<rootfs>            # gcc + qemu-system-x86_64 en el host
```

El parche aplica limpio a ff-cnode (verificado con `patch --dry-run` en cada
ciclo; ver hashes en la evidencia).
