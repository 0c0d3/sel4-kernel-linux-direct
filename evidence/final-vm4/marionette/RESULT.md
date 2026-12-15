# ff-marionette - RESULT: captura vía Marionette en vez de --screenshot

Track sobre **ff-untyped** (`src/firefox-bringup/untyped/ff-untyped.patch`).
Kernel seL4 **prístino** en los 12 boots
(`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`), sin
recompilar ni parchear. Sin sudo/apt/descargas. Sin GIF.

Entregables: `src/firefox-bringup/marionette/` (`ff-marionette.patch` contra
ff-untyped, `marclient.c`, `marionette_client.py`, README) y este directorio
(logs seriales completos por boot, tabla de ciclos, hashes).

## Veredicto

**No se obtuvo el PNG.** Se consiguió arrancar Firefox con `--marionette` sobre
seL4, que Marionette escuche en `127.0.0.1:2828` (loopback implementado en la
personalidad), que el cliente Marionette del guest conecte, reciba el hello y
envíe `WebDriver:NewSession`. La sesión no llega a crearse: el hilo principal
del browser queda esperando IPC (futex en la región compartida de IPC,
`uaddr=3989f480`) de un proceso hijo que, forkeado con el CNode raíz casi
lleno (`free_n=1` de 8192 slots), muere con un VMFault
`ip=30eeed4d addr=ffffffffffffff28`. `moz:windowless` (que evitaría esperar la
ventana) es rechazado en Linux por Firefox 162, y `MOZ_FORCE_DISABLE_E10S` no
elimina los procesos de contenido en 162, así que no hay una configuración
del browser sin ese hijo. La variante de cliente en el host (túnel inverso)
queda documentada: el transporte por socket F5 no llegó a escribir el hello.

Regresión OK en los 12 boots: `hello_rc_is_42`,
`FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0`. Kernel prístino
intacto (hash en `hashes.txt`). Nada de GIF.

## Tabla de ciclos (12 boots)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición | Terminal |
|---|---|---|---|---|
| 1 | `9ecdda2069ca` | listener 127.0.0.1 en la personalidad + túnel inverso al relay del host (`hostfwd` imposible: F5 es sólo cliente y Marionette bindea loopback) | `bind/listen/accept LOOP` OK; túnel TCP a `10.0.2.2:2830` ESTABLISHED; Firefox acepta fd 29 | Sin hello: el cliente del host espera 900 s y no recibe nada |
| 2 | `ea0fd88ccc03` | + `poll` se parkea con deadline de 5 ms en vez de girar 2000 rondas; listener writable | Igual: accept + túnel, sin hello | Timeout del cliente (600 s) |
| 3 | `792678de9aab` | cliente Marionette **en el guest** (loopback por pipes, sin F5), binario estático | `exec load /bin/marclient err=-12` (ENOMEM del loader) | `Segmentation fault` |
| 4 | `04d30cebb548` | marclient dinámico (glibc del rootfs, camino de hello_dyn) | 874 `connect LOOP -> ECONNREFUSED`; Firefox: `Marionette server failed to start: Could not bind to port 2828` | `MOZ_CRASH Shutdown hanging at step AppShutdownConfirmed` |
| 5 | `98fa565183a1` | owner de la conexión TCP perezoso (se reclama en `connect`, no en `socket`): el socket del listener Marionette no puede fallar por EMFILE | Marionette `Listening on port 2828`; `accept LOOP -> fd 10`; hello recibido por marclient; `NewSession` enviado; el proceso de contenido (pid 11, e10s) VMFaulta `ip=30eeed4d addr=ffffffffffffff28 fsr=6` | `MOZ_CRASH` del proceso hijo; sin respuesta a NewSession |
| 6 | `98fa565183a1` | mismo ELF; `E10S_OFF=1` (e10s apagado) | Igual: hello + NewSession; el hijo preload del forkserver VMFaulta en el mismo `ip` | `MOZ_CRASH`; sin respuesta |
| 7 | `98fa565183a1` | mismo ELF; e10s off + `dom.ipc.forkserver.enable=false` | Igual: hello + NewSession; un hijo forkeado VMFaulta en el mismo `ip` | `MOZ_CRASH`; sin respuesta |
| 8 | `98fa565183a1` | mismo ELF; + `layers.gpu-process.enabled=false`, `gfx.webrender.software=true`, `fission.autostart=false`; el driver ya no corta en MOZ_CRASH | 1220 s completos: hello + NewSession; el hijo es el crashreporter (`exec /usr/lib/firefox/crashreporter`), que VMFaulta en el mismo `ip` (`demand_err=-1`, dirección fuera de toda región) | sin respuesta a NewSession; timeout del driver |
| 9 | `675689f9abd9` | marclient con `--windowless` (`moz:windowless:true`): NewSession no espera la ventana de la app | **NewSession SÍ responde**: 921 bytes por el pipe (`pipe wake ... res=925`); pero el match del cliente fallaba (bug: `strtol` sobre `",1,..."` tras consumir `[` y el tipo) y marclient quedó bloqueado esperando otro paquete | timeout del driver; sin PNG |
| 10 | `a21824ccc86b` | parser de respuestas corregido (`sscanf("[%d,%d")` + `skip_value`), se imprime la cabecera de cada paquete, Navigate no aborta, se intenta TakeScreenshot igual | El paquete de 921 B era un error de sesión: `[1,1,{"error":"session not created","message":"moz:windowless only supported on MacOS",...},null]` - en Linux `moz:windowless` no existe | marclient sale rc=1; sin PNG (323 s) |
| 11 | `a21824ccc86b` | mismo ELF; sesión normal (sin windowless), `-m 4G` en vez de 3G: el hijo de IPC/content crashaba con `free_n=1` al forkear | El pool sube a ~4 GiB (`free>=3888MiB`), pero al forkear el hijo el CNode raíz sigue en `free_n=1` (8192 slots, fijado por el kernel prístino) y el hijo VMFaulta igual | sin respuesta a NewSession; timeout del driver (1800 s) |
| 12 | `e6c13ecf27eb` | + `vfork` de tamaño browser permitido (cota 4096 -> 16384 páginas): `posix_spawn` fallaba con ENOSYS y Firefox caía a un `fork` caro cuyo hijo crashea | El copy eager del vfork (7045 páginas, `free_n=128`) ya no se rechaza, pero el hijo VMFaulta antes de exec en el mismo `ip=30eeed4d addr=ffffffffffffff28`; el fork posterior del proceso de contenido (12573 páginas, `free_n=1`) también crashea | sin respuesta a NewSession; timeout del driver (1800 s) |

## Por qué no hay `hostfwd=tcp::2828-:2828`

El servidor Marionette de Firefox crea su socket con
`nsIServerSocket.LoopbackOnly` (`server.sys.mjs`: `new ServerSocket(port,
KeepWhenOffline | LoopbackOnly, 1)`), es decir bindea **127.0.0.1** dentro del
guest. La pila de red del root task (F5 `tcpip_min`) es **sólo cliente**: en
`syscall_core.c` `listen`/`accept` sobre un socket de red devolvían `ENOSYS`
y `tcpip_min.c` no tiene camino de servidor (sin LISTEN, sin cola de accept,
sin SYN-ACK). Un `hostfwd` de QEMU slirp entrega el SYN a `10.0.2.15:2828`,
donde no hay nada escuchando, así que no puede llegar al listener de
loopback. Por eso el loopback se implementa dentro de la personalidad
(ver README).

## Terminal exacto (si no hay PNG)

- marclient: `marclient> [0,1,"WebDriver:NewSession",{}]` sin respuesta.
- El hilo principal del browser queda estacionado en futexes de la región
  IPC compartida (`uaddr=3989f480`, `rip=30e98d3e` en libxul), p.ej.
  `[disp] futex park tid=8 uaddr=3989f480 val=2 cur=0 gr=4 suspend=0`.
- Un hijo forkeado para IPC/crashreporter muere con
  `[disp] VMFault pid=10 tid=10 ip=30eeed4d addr=ffffffffffffff28 prefetch=0 fsr=6`
  seguido de `MOZ_CRASH`.

## Límites conocidos

- `moz:windowless` sólo existe en macOS (lo dice Firefox 162 mismo).
- `MOZ_FORCE_DISABLE_E10S` no elimina los procesos de contenido en Firefox
  162 (verificado también con el Firefox del host: 13 procesos `firefox-bin`
  con la variable puesta).
- El CNode raíz es de 8192 slots (fijado por el kernel prístino): el fork de
  un segundo Firefox llega con `free_n=1`, y más RAM (`-m 4G`) no agrega
  slots al CNode.
- La pila F5 soporta una sola conexión TCP a la vez.

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/guest-boot-N.log.gz` | log serial completo por boot |
| `logs/marionette-boot-N.log.gz` | logs de los boots con cliente del host |
| `logs/*.log.time` | inicio/fin de cada boot |
| `boot-ledger.txt` | ELF sha256 y terminal por boot |
| `hashes.txt` | sha256 de kernel, parche base, parche entregado, ELFs, logs y PNG |
| `run_marionette_guest.sh`, `run_marionette.py`, `run_marionette.sh`, `marionette_client.py`, `marclient.c`, `extract_png.py`, `png_check.py` | drivers y clientes usados |
| `../../src/firefox-bringup/marionette/ff-marionette.patch` | parche contra ff-untyped |
