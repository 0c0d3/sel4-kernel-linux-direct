# marionette - captura de Firefox en seL4 vía Marionette

Base: **ff-untyped** (`src/firefox-bringup/untyped/ff-untyped.patch` aplicado
sobre ff-connect). Kernel seL4 prístino
(`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`), sin
recompilar ni parchear.

Objetivo: esquivar el camino del browser sin ventana de `--screenshot`
(hidden frame con `doc.documentElement is null`) arrancando Firefox
headless con `--marionette` y tomando la captura con el comando WebDriver
`TakeScreenshot` de un cliente Marionette real.

## Por qué no hay `hostfwd=tcp::2828-:2828`

El servidor Marionette de Firefox crea su socket con
`nsIServerSocket.LoopbackOnly` (`server.sys.mjs`: `new ServerSocket(port,
KeepWhenOffline | LoopbackOnly, 1)`), es decir bindea **127.0.0.1** dentro
del guest. La pila de red del root task (F5 `tcpip_min`) es **sólo cliente**:
no tiene LISTEN/accept/SYN-ACK, así que un `hostfwd` de QEMU slirp (que
entrega el SYN a `10.0.2.15:2828`) no puede llegar al listener de loopback.

## Cómo se resuelve el loopback (ff-marionette.patch)

El loopback TCP vive en la personalidad (`syscall_core.c`), sin tocar la
pila F5:

- `bind(127.0.0.1:P)` convierte el fd en `FD_LOOPLSN` (listener interno) y
  libera el slot F5 que el `socket()` había reservado.
- `listen()` lo marca. `poll`/`select`/`epoll` lo declaran legible cuando hay
  una conexión en cola y escribible como un listener real.
- `connect(127.0.0.1:P)` desde otro proceso crea **dos pipes** (uno por
  dirección) y encola el extremo servidor en el listener.
- `accept()` devuelve ese extremo como `FD_LOOP`: lectura de un pipe,
  escritura del otro. `read/write/send/recv/poll/select/epoll/shutdown/
  getsockname/getsockopt` lo tratan como socket duplex.
- `gen_ramfs.py` embebe `bin/marclient` en el rootfs.

`marclient` corre en el guest, conecta por loopback y habla el protocolo
Marionette v3 (`"<len>:<json>"`, comandos `[0,id,name,params]`, respuestas
`[1,id,error,result]`): `WebDriver:NewSession`, `WebDriver:Navigate`,
`WebDriver:TakeScreenshot` (base64), `Marionette:Quit`. Imprime el PNG entre
`MAR_PNG_BEGIN`/`MAR_PNG_END` para que el log serial lo saque del guest.

`marionette_client.py` es el cliente del host (misma lógica en Python) más
un relay: fue la primera variante (túnel inverso guest->host cuando
`accept()` ocurría). Se conserva como herramienta; el camino que llegó más
lejos es el cliente en el guest.

## Uso de marclient

```
marclient [--windowless] [--no-navigate] [url]
```

`--windowless` envía `moz:windowless:true` (en Firefox 162 sólo funciona en
macOS: el servidor responde `moz:windowless only supported on MacOS`).

## Reproducir

```sh
cd proj && patch -p1 < ff-marionette.patch        # sobre ff-untyped
gcc -O2 -o rootfs/bin/marclient marclient.c       # cliente dinámico (glibc del rootfs)
make -j3 ROOTFS=<rootfs>
# boot: ver evidence/final-vm4/marionette/run_marionette_guest.sh
```

El binario estático de marclient no carga en el guest (`exec load err=-12`,
ENOMEM del loader): usar enlace dinámico contra la glibc del rootfs, como
`hello_dyn`.

## Verificación del parche

```
patch -p1 --dry-run < ff-marionette.patch     # -> checking file src/{gen_ramfs.py,root_main.c,syscall_core.c,syscall_core.h}
# rebuild desde ff-untyped + parche = ELF booteado
```
