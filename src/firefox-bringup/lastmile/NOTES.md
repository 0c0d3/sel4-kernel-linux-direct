# ff-lastmile - notas de ciclos (sandbox /tmp/opencode/sel4-direct7/ff-lastmile)

Base: copia de ff-cnode (proj + rootfs + drive_page.py + run_ff.sh).
Kernel pristino: sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a.

## Instrumentacion agregada (sobre ff-cnode)
- struct thread: hist_nr/hist_ret/hist_rip[8] + hist_i (anillo de ultimos traps).
- dbg_threads imprime el anillo; dump sin tope (por episodio idle y periodico).
- stall_check: hash del estado (tid,park_kind,uaddr,val,state,park_pipe) por mensaje;
  si no cambia por 3000/12000/30000... mensajes, dump completo.
- lm_watchdog_unpark: cada 30000 mensajes loguea uaddr/val/cur de cada futexero y lo
  despierta (spurious wakeup legal).
- trace [M] por mensaje cuando loop_iters > 120000 (pre/dsp/reply/park).

## Boots
| # | ELF sha256 | Cambio | Resultado |
|---|---|---|---|
| 1 | 733bcc66... | instrumentacion (hist, stall, dumps) | Llega a 48 hilos usados; 5 hilos giran (poll/epoll/clock) y 43 quedan parkeados; tid=144 parkeado en 0x103643874 sin wake. Silencio tras iter=140000. |
| 2 | f425a504... | + traza [M] | Ultimo mensaje: `[M] 140708 pre tid=103 nr=7 a1=39815920 a2=1 a3=ffffffff` (poll infinito); sin linea `dsp`: el handler tarda (rama 5000 yields por timeout -1 mal sign-extendido). Sin actividad de red tras DNS inicial. |
| 3 | bfd84c89... | + watchdog de unpark + fix sign-extension de poll (timeout) + 5000->30 yields + futex_wake por proceso | Watchdogs 18/17/33/35/... hilos despertados, todos re-parkean; sin navegacion ni connect HTTP. Cortado a los ~18 min (documentado). 257k mensajes en 17 min: el fix de poll acelera el spin. |
| 4 | ee2ca558... | + FUTEX_WAIT temporizado -> ETIMEDOUT inmediato (no hay reloj real) + REQUEUE despierta en vez de perder waiters | **Progreso**: por primera vez Firefox sale del idle y hace red: DNS firefox-portal-detection.com y TCP/HTTP real a 151.101.x.91:80 (connect STREAM, ESTABLISHED, send len=295, recv 322, release). Pero el servicio de portal reintenta en bucle y la URL pedida (10.0.2.2:18080) nunca aparece en ningun syscall. 55 min, 364k mensajes. |
| 5 | ee2ca558... (mismo ELF) | prefs: captive-portal y connectivity service off | Sin bucle de portal. A los ~40 min: `MOZ_CRASH(nsThreadPool::PutEvent() - Failed to create a new thread when pool is empty)`; `free_n=0`; 48 slots usados (45 vivos + 3 zombies); `ff-rc=139`; sin PNG. |
| 6 | 4af58f64... | + reap de zombies (slot + TCB) | Crash a los 45 s: `MOZ_CRASH(pthread_create failed)`. Causa: al reap no se liberó el slot del fault-endpoint en el CNode del proceso; el siguiente mint falló con `CNode ... Destination not empty` (slot=1). |
| 7 | 9a024b5e... | reap libera también el ep del CNode hijo y reutiliza el menor ep_slot libre | 55 min completos sin crash (reapea tids 113-148); el techo de slots/TCB ya no corta; la URL sigue sin pedirse. |
| 8 | 9a024b5e... | + MOZ_LOG (Timer/TaskController/Headless/Widget/red) | Boot desperdiciado: el patron PNG_END aparecio en el eco del comando; cortado a los 49 s. |
| 9 | 9a024b5e... | MOZ_LOG completo | 105 lineas; ultima actividad = canales nsHttp de location/settings/addons, nunca el de la URL; 55 min. |
| 10 | 5efd0979... | + poll bloqueante (park_kind=3) | Cortado a los 18 min: la referencia host mostro que --safe-mode + e10s-off cuelga al propio Firefox. |
| 11 | 5efd0979... | sin --safe-mode | poll park/wake OK (3 parks con wake); 55 min; la URL sigue sin pedirse. |
| 12 | 5efd0979... | final: regresion + about:blank + URL | Regresion PASS (hello=42, fsmap PASS, 162.0). about:blank inyectado a mano murio en MOZ_CRASH(cant create crash reporter socketpair()) por no llevar MOZ_CRASHREPORTER_DISABLE; la corrida de la URL no llego a ejecutarse. |
