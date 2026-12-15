# ff-lastmile — última milla de Firefox sobre seL4: RESULT

Track sobre **ff-cnode**. Sandbox exclusivo `/tmp/opencode/sel4-direct7/ff-lastmile`.
Kernel seL4 **prístino** en los 12 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/lastmile/`
(`ff-lastmile.patch` + README) y este directorio (logs seriales completos
comprimidos, uno por boot, y hashes).

## Veredicto

**Parcial, honesto: no se produjo el PNG.** Se eliminaron y documentaron varias
causas raíz reales del letargo (esperas temporizadas de futex que dormían para
siempre, agotamiento de slots de hilo por zombies no reapeados, `poll` que no
bloqueaba, despertar de futex cruzado entre procesos) y, por primera vez, el
guest hizo red real desde Firefox (TCP/HTTP completo). El terminal actual es
**anterior a la creación del canal HTTP de la URL**: el hilo principal vuelve a
su event loop (self-pipe) después de la fase de arranque posterior a los
pedidos de addons/settings y la URL de la línea de comandos nunca se convierte
en `nsHttpChannel`.

La regresión completa del ELF entregado pasa: `hello_dyn`=42,
`FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0`.

## Tabla de ciclos (12 boots, presupuesto agotado)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición y terminal |
|---|---|---|---|
| 1 | `733bcc66…` | instrumentación: anillo de últimos traps por hilo, stall detector, dumps sin tope | 48 hilos usados, 43 parkeados, 5 girando; silencio tras iter=140000 |
| 2 | `f425a504…` | + traza `[M]` por mensaje (iter>120000) | último mensaje: `[M] 140708 pre tid=103 nr=7 a1=39815920 a2=1 a3=ffffffff` sin `dsp`: poll infinito con el spin de 5000 yields |
| 3 | `bfd84c89…` | watchdog de unpark + sign-extension del timeout de `poll` + 5000→30 yields + futex por proceso | 8 watchdogs (18/17/33/35 hilos despertados) que vuelven a parkear; sin navegación; cortado a los 18 min |
| 4 | `ee2ca558…` | + `FUTEX_WAIT` temporizado → `ETIMEDOUT` (no hay reloj real) + `REQUEUE` despierta instead de perder waiters | **primera red real del guest**: DNS y `connect STREAM -> 151.101.65.91:80`, `TCP ESTABLISHED`, `send len=295`, `recv n=322`, `release`; la URL pedida nunca aparece; 55 min |
| 5 | `ee2ca558…` | mismo ELF; prefs portal/connectivity off | `MOZ_CRASH(nsThreadPool::PutEvent() - Failed to create a new thread when pool is empty)` a los ~40 min; `free_n=0`; 48 slots usados (45 vivos + 3 zombies); `ff-rc=139` |
| 6 | `4af58f64…` | + reap de zombies (slot + TCB) | crash a los 45 s: `pthread_create failed`; causa: el fault-endpoint del CNode hijo no se liberaba (`CNode ... Destination not empty`) |
| 7 | `9a024b5e…` | reap libera también el ep del CNode hijo y reutiliza el menor `ep_slot` libre | 55 min sin crash (reapea tids 113-148); la URL sigue sin pedirse |
| 8 | `9a024b5e…` | + `MOZ_LOG` (Timer/TaskController/Headless/Widget/red) | **boot desperdiciado**: el patrón `PNG_END` apareció en el eco del comando y el driver cortó a los 49 s |
| 9 | `9a024b5e…` | `MOZ_LOG` completo (mismo ELF) | 105 líneas de log; última actividad: canales `nsHttp` de location/settings/addons; **nunca** el canal de la URL; 55 min |
| 10 | `5efd0979…` | + `poll` bloqueante real (`park_kind=3`, wake por pipe) | cortado a los 18 min: la referencia host mostró que `--safe-mode` + e10s-off cuelga al propio Firefox |
| 11 | `5efd0979…` | sin `--safe-mode` | poll park/wake funciona (3 parks con wake); 55 min; la URL sigue sin pedirse |
| 12 | `5efd0979…` | final: regresión + screenshot `about:blank` + URL local | regresión PASS (`hello_dyn`=42, `fsmap` PASS, `--version` 162.0); el intento `about:blank` inyectado a mano murió en `MOZ_CRASH(can't create crash reporter socketpair())` (comando sin `MOZ_CRASHREPORTER_DISABLE`, intento inválido); la corrida de la URL no llegó a ejecutarse |

## Causas raíz corregidas (con evidencia)

### 1. Espera temporizada de futex ignorada
`FUTEX_WAIT`/`WAIT_BITSET` usaban sólo `a1..a3` e ignoraban `a4` (timeout). El
hilo quedaba suspendido para siempre: un timer de arranque nunca vencía.
Fix: devolver `-ETIMEDOUT` en el acto; el llamador re-chequea su deadline con
`clock_gettime`, cuyo reloj falso avanza en cada llamada. Tras el fix apareció
la primera red real del guest (boot 4).

### 2. Slots de hilo agotados por zombies no reapeados (`MAX_THREADS=48`)
`plat_thread_exit()` marcaba `PR_ZOMBIE` pero no liberaba `used`, `tcb_cap`
ni el fault-endpoint del CNode hijo. En el boot 5 el proceso tenía 48/48
slots usados y el pool estalló con `MOZ_CRASH(nsThreadPool::PutEvent()…)`.
Fix final (`reap_zombie_threads`): `TCBSuspend` (cancela el reply pendiente) +
`delete_cap(TCB)` + `CNodeDelete` del ep en el CNode hijo + liberar el slot;
se ejecuta al fallar `alloc_thread_slot()` y cada 256 mensajes. Validado en
boot 7 (55 min sin crash).

### 3. `poll` no bloqueaba y el timeout de 32 bits no se sign-extendía
`timeout=-1` llegaba como `+4294967295` y entraba a una rama de 5000
`plat_yield()`; los event loops quedaban en busy-spin. Fix: cast a `int32_t`,
spin acotado a 30, y `park_kind=3` (el hilo se suspende y `plat_pipe_wake` lo
reanuda cuando `plat_poll_ready()` ve el poll set listo, sin consumir datos).

### 4. Wake de futex cruzado entre procesos
`plat_futex_wake` despertaba por `uaddr` sin mirar el proceso; con dos procesos
y librerías en el mismo VA se despertaban futexes ajenos. Fix: match por
`proc` además de `uaddr`. `FUTEX_REQUEUE`/`CMP_REQUEUE` ahora despiertan en vez
de perder waiters.

## Gates

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | no se tocó en los 12 boots |
| `ff-lastmile.patch` aplica limpio a ff-cnode | ✅ | `patch --dry-run` por ciclo; `b68ecb4a…` final |
| Causa raíz del letargo documentada | ✅ parcial | timers de futex, techo de hilos, poll, wake cruzado |
| 55 min de Firefox sin crash ni thrash | ✅ | boot 7 (`lastmile-boot-7.log.gz`) |
| Red real desde Firefox | ✅ | boot 4: `connect STREAM -> 151.101.65.91:80`, ESTABLISHED, send 295, recv 322 |
| Regresión final del ELF entregado | ✅ | boot 12: `status_hello=42`, `FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0` |
| PNG producido por Firefox | ❌ | ningún boot; `/tmp/lf.png` nunca existió |
| URL local pedida | ❌ | `10.0.2.2:18080` nunca aparece en un connect |

## Terminal exacto y capas restantes

El hilo principal (tid 4) queda en su event loop: `poll` del self-pipe
(fds 25/26) → `read(25)` → `write(26)` → `poll`, sin crear el canal HTTP de la
URL. Decenas de hilos quedan parkeados (los workers del pool, con condvars en
TLS al mismo offset) y algunos giran en `poll`/`epoll_wait`/`clock_gettime`.
Los pedidos de arranque a `location.services.mozilla.com`,
`firefox.settings.services.mozilla.com` y `services.addons.mozilla.org` sí se
inician; el de la URL no.

Capas restantes, en orden de sospecha:

1. **Reloj falso**: `tick_now_ms()` avanza 1 ms por llamada y es el mismo
   contador para `CLOCK_REALTIME` y `CLOCK_MONOTONIC`; el tiempo se congela si
   nadie lo consulta. En la referencia host, cualquier inconsistencia de reloj
   (LD_PRELOAD) reproduce un cuelgue de arranque.
2. **Serial de entrada sin buffer**: la UART se lee directo; mientras el guest
   está ocupado, los bytes que llegan se pierden (el comando largo del boot 12
   llegó truncado y el shell quedó esperando cerrar una comilla). Hoy se
   mitiga enviando en trozos cuando el shell está idle.
3. **`eventfd` aproximado a pipe de sólo lectura** (una escritura a un
   eventfd real hoy fallaría).
4. `wait4` devuelve `-EINTR` al instante si no hay hijo listo (spin de shell e
   init).

## Referencia host (NO es evidencia seL4)

El mismo Firefox 162.0 y las mismas librerías del guest, ejecutados nativamente
en Linux, producen el PNG 800x600 en segundos. Con `--safe-mode` +
`MOZ_FORCE_DISABLE_E10S=1` el propio Firefox del host se cuelga con
`[GFX1-]: RenderCompositorSWGL failed mapping default framebuffer, no dt`
(por eso el boot 11 se hizo sin `--safe-mode`). Un shim `LD_PRELOAD` que hace
no bloqueante a `poll` o que falsea cualquiera de los relojes reproduce un
cuelgue de arranque temprano. Estos experimentos sólo guiaron hipótesis: no se
presentan como resultados del guest.

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/lastmile-boot-{1..12}.log.gz` | logs seriales completos por boot |
| `logs/lastmile-boot-{1..12}.driver.log` | comandos exactos y duración |
| `boot-ledger.txt` | ELF sha256 por boot |
| `hashes-logs.txt` | sha256 de los logs comprimidos |
| `../../src/firefox-bringup/lastmile/ff-lastmile.patch` | parche contra ff-cnode (`b68ecb4a…`) |
| `../../src/firefox-bringup/lastmile/README.md` | mecanismos y correcciones |
