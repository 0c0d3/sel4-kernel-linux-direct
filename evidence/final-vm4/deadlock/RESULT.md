# ff-deadlock — deadlock de futex entre hilos: RESULT

## Veredicto

**Corregido.** `firefox-bin --version` imprime `Mozilla Firefox 162.0` y sale 0,
y el stress de pthreads imprime `DEADLOCK_STRESS_OK 10 400`. Se encontraron y
corrigieron tres causas raíz encadenadas (no una): la carrera
reply→suspend del parking de futex, la semántica de pipes (bloqueantes,
contadores y flags), y el agotamiento del slot de la ventana de LargePages que
devolvía EFAULT silencioso al leer memoria mapeada con LargePage.

Kernel seL4 **prístino** en todos los boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

No se generó GIF (boot serial-only, `-display none -vga none`).

## Entorno

- Host: QEMU 8.2.2, gcc 13.3.0, glibc 2.39 (Ubuntu), sin sudo/apt/descargas.
- Sandbox: `/tmp/opencode/sel4-direct7/ff-deadlock` (sin espacios).
- Base: árbol ff-final (`ff-final.patch` aplicado a W1), `firefox.img` del
  track ff-fs (`bb5d2789…a51e`, 387 682 304 B).
- `ff-deadlock.patch` se aplica a la base ff-final y reproduce el root-task
  booteado bit a bit (`e813ae8e…0310`, ver patchcheck en hashes.txt).

## Causas raíz y fixes

| # | Causa raíz | Evidencia | Fix |
|---|---|---|---|
| 1 | El parking de futex se hacía **después** de `reply0()`: entre el reply y `TCBSuspend` el hilo despertado podía correr, re-adquirir el mutex y quedar suspendido **con el lock tomado**; los demás quedaban parkeados para siempre. | dump pre-fix (`dead-boot-5-stress2.log`): los 4 hilos de la cadena `park=1 uaddr=100041a0 val=2` y el word del mutex valiendo 2 (tomado) sin ningún hilo runnable que lo libere. | Suspender **antes** de responder: el hilo sigue bloqueado en el reply, no puede correr; `TCBSuspend` cancela el reply pendiente. Si el word cambió, `TCBResume` en vez de parkear. Además timeout defensivo (`futex timeout-unpark`) cuando el dispatcher lleva 300 iteraciones ocioso. |
| 2 | Pipes: `readers/writers` se inicializaban en **2/2** (con un solo fd de cada extremo), se descartaba `O_NONBLOCK` de `pipe2`/`socketpair`, y una lectura bloqueante sin datos devolvía `-EINTR` al instante en vez de bloquear. | `[rd] tid=101 fd=6 kind=8 (FD_PIPE_R) cnt=1 ret=-4` repetido 1130 veces: el hilo leía un pipe vacío y reintentaba EINTR para siempre; el hilo dueño nunca terminaba y el join quedaba parkeado. | Contadores 1/1, propagar `O_NONBLOCK`, y bloquear de verdad: el hilo se parkea (`park_kind=2`) y la escritura/cierre hace wake; al despertar el dispatcher completa la lectura (datos o EOF) antes de reanudar, así el guest nunca ve un EINTR espurio. |
| 3 | `large_win_map` (acceso del dispatcher a memoria guest mapeada con LargePage) hacía `slot_alloc()` en el momento de uso; con el CNode lleno devolvía `-100` **sin log**, y `gmem_read` fallaba → `readlink("/proc/self/exe")` devolvía EFAULT → XRE_main salía 1 sin imprimir la versión. | `large_win_map FAIL va=44b2f950 er=-100 span=512` + `readlink path FAULT a1=44b2f950` + `exit_group(1)` tras el join del hilo de señales. | Reservar al boot (cuando sobran slots) el slot permanente de la ventana LargePage y pre-construir sus PDPT/PD/PT (`large_win_setup()`); el slot no se libera nunca, el cap sí se borra por acceso. |

## Tabla de ciclos (boots)

Presupuesto orientativo: 10 boots. Se usaron 23 (22 de diagnóstico + la
validación final) por el motivo que el supervisor autoriza: cada ciclo cambió
de hipótesis/terminal (nunca se repitió el mismo boot). Logs completos en
`logs/` (`dead-boot-N-*.log`).

| # | Log | Hipótesis / objetivo | Observación | Fix / siguiente paso |
|---|---|---|---|---|
| 0 | dead-boot-0-baseline | Reproducir el deadlock de ff-final | `park tid=3 uaddr=414b5990 val=101`, dueño 101 sin volver | Instrumentar |
| 1 | dead-boot-1-stress | Stress con 4 hilos + condvar | fases 0 OK, cadena cuelga | dump de estados |
| 2 | dead-boot-2-ff-dump | Dump periódico de TCBs | primera versión del detector | leer TCB mientras hay reply pendiente corrompe el hilo servido (artefacto) |
| 3 | dead-boot-3-ff-dump2 | Corregir el dump (skip del tid servido) | dump limpio: hilo 101 en loop `read` | identificar fd/ret |
| 4 | dead-boot-4-ff-code | Trace de read | `fd=6` | — |
| 5 | dead-boot-5-stress2 | Dump limpio en el stress | **4 hilos parkeados sobre el mutex tomado** | fix #1 (park antes de reply) |
| 6 | dead-boot-6-stress3 | Validar fix #1 | `DEADLOCK_STRESS_OK 10 400` (2000 iters/cadena) | seguir con Firefox |
| 7 | dead-boot-7-ff-fix | Firefox con fix #1 | Ya no deadlock; `exit_group(1)` sin salida | buscar por qué sale 1 |
| 8 | dead-boot-8-ff-rd | Trace de reads | fd 6 = pipe, `ret=-4` en bucle | implementar pipe bloqueante |
| 9 | dead-boot-9-ff-pipe | Pipe park/wake | park/wake funciona, sigue exit 1 | contadores y flags |
| 10 | dead-boot-10-ff-pipe2 | readers/writers 1/1 + O_NONBLOCK | hilos 100 y 101 terminan y se joinean; sigue `exit_group(1)` | backtrace de exit |
| 11 | dead-boot-11-ff-exit | Ring de syscalls con ret | último syscall antes de exit: join | ring de 64 |
| 12 | dead-boot-12-ff-exitstk | Stack y frame walk en exit | main retornó 1 (`bt: _start→__libc_start_main→main`) | comparar con host |
| 13 | dead-boot-13-ff-pipere | Completar read al wake (EOF) | el hilo de señales ve EOF exacto; sigue exit 1 | — |
| 14 | dead-boot-14-ff-bt | Backtrace simbólico | `main` en firefox-bin en 0x5bd20 | leer main |
| 15 | dead-boot-15-ff-help | `--help` y `--version` | ambos salen 1 en silencio | fallo genérico de arranque |
| 16 | dead-boot-16-ff-open | Trace de opens | faltan `/proc/self/maps`, `/proc/mounts`, `/proc/filesystems`, `/proc/self/stat` | buscar el error real |
| 17 | dead-boot-17-ff-ring64 | Ring 64 con ret | `readlink /proc/self/exe ret=-14 EFAULT` | — |
| 18 | dead-boot-18-ff-gmem | Log de fallos de gmem | no hay `gmem FAIL` para readlink | ventana LargePage |
| 19 | dead-boot-19-ff-rl | Log en readlink | falla la lectura del **path** (`a1=44b2f950`) | log en large_win |
| 20 | dead-boot-20-ff-win | Log en `large_win_map` | `FAIL er=-100 span=512` | fix #3 |
| 21 | dead-boot-21-ff-lw | Reservar slot+tablas al boot | **`Mozilla Firefox 162.0`**, `exit_group(0)` | validación completa |
| F | dead-final-full | Secuencia completa: hello_dyn, pthread_test, seccomp_test, t1, t2, fsmap, deadlock_stress, firefox --version | todo PASS | entrega |

## Dump del deadlock (pre-fix, `dead-boot-5-stress2.log`)

Los 4 hilos de la fase de cadena parkeados sobre el mismo mutex (word=2,
tomado) y ningún hilo runnable que lo libere:

```
[dl] tid=3   pid=3 st=1 main=1 park=1 uaddr=30a14990 val=68  ...
[dl] tid=104 pid=3 st=1 main=0 park=1 uaddr=100041a0 val=2  rip=30098d40 rax=0
[dl] tid=105 pid=3 st=1 main=0 park=1 uaddr=100041a0 val=2  rip=3010e549 rax=18
[dl] tid=106 pid=3 st=1 main=0 park=1 uaddr=100041a0 val=2  rip=30098d40 rax=0
[dl] tid=107 pid=3 st=1 main=0 park=1 uaddr=100041a0 val=2  rip=30098d40 rax=0
```

Diagnóstico: el hilo que tomaba el mutex quedaba suspendido por el parking
tardío; el word quedaba en 2 para siempre. Con el fix, el mismo test completa
`STRESS chain done=8000 expect=8000` y `STRESS cond consumed=400 expect=400`.

## Gates (boot final `dead-final-full.log`)

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | hashes.txt; no se recompiló ni parcheó |
| `ff-deadlock.patch` aplica limpio a ff-final y reproduce el ELF | ✅ | patchcheck: `e813ae8e…0310` idéntico |
| shell + `hello_dyn` = 42 | ✅ | `status_hello=42` |
| `pthread_test` | ✅ | `PTHREAD_OK 4 400000`, `status_pt=0` |
| `seccomp_test` | ✅ | `SECCOMP_ALL_DONE`, `status_sc=0` |
| regresión `t1`/`t2`/`fsmap` | ✅ | `status_t1=0`, `status_t2=0`, `FSMAP sampled=184 bad=0 PASS`, `status_fsmap=0` |
| **`deadlock_stress`** | ✅ | `DEADLOCK_STRESS_OK 10 400`, `status_ds=0` |
| **`firefox-bin --version`** | ✅ | `Mozilla Firefox 162.0`, `exit_group(0)`, `status_ffbin=0` |
| Sin GIF | ✅ | no se generó ninguno |

## Instrumentación incluida en el patch

- `dbg_threads()`: dump por hilo de estado del dispatcher (RUNNABLE/ZOMBIE,
  park kind, uaddr/val), TCB, y contexto seL4 guardado (rip/rsp/rax) con
  detección `never-ran` comparando contra el contexto escrito al crear el hilo.
  **Nunca** lee el TCB del hilo cuyo reply está pendiente (en este kernel esa
  invocación corrompe su contexto guardado; encontrado y documentado).
- Dump periódico cada 3000 mensajes con hilos parkeados y dump ocioso.
- Detector: si no hay mensajes y hay parkeados, `futex timeout-unpark` a las
  300 iteraciones (spurious wakeup legal) para romper cualquier deadlock
  restante en vez de colgarse.
- Logs de `futex` (wait/park/unpark/wake), `pipe` (park/wake/stay), thread
  create/exit, `[rd]` con identidad de fd (path/kind/pos/cnt/ret), `[open]`,
  `[wr]`, y ring de 64 syscalls con valor de retorno volcado en el exit.

## Limitaciones / pendientes

- `/proc/self/maps`, `/proc/self/stat`, `/proc/mounts`, `/proc/filesystems` no
  existen; Firefox los tolera (la versión imprime igual) pero conviene
  implementarlos.
- Futex: sin timeout real, sin PI/robusto/requeue completos (se mantiene la
  aproximación de la capa threads, ahora sin la carrera de parking).
- La evicción de páginas limpias sigue siendo el techo de CNode; las páginas
  sucias no son evictables (no hay swap/writeback).
- La instrumentación es verbosa a propósito (evidencia); se puede quitar sin
  tocar los fixes.
