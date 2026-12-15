# ff-connect.patch - por qué el flujo de URL no llega a TCP

Base: **ff-stable** (`src/firefox-bringup/stable/ff-stable.patch` aplicado sobre
ff-shmcap). El parche toca sólo `src/root_main.c`, `src/syscall_core.c` y
`src/syscall_core.h`; no toca el kernel (seL4 prístino,
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`).

```
cd proj && patch -p1 < ff-connect.patch
make -j3 ROOTFS=<rootfs>
```

## Hipótesis del encargo y veredicto

Encargo: "connect no bloqueante devuelve EINPROGRESS y poll/select no reporta
POLLOUT para un socket que conecta, así que el canal HTTP espera para
siempre".

**Descartada con evidencia.** En esta pila `connect(2)` no es asíncrono: el
root task hace ARP + SYN + espera de SYN-ACK dentro de `plat_net_connect()`
(`net_connect_tcp()` en `src/f5/net_api.c`) y devuelve 0 o el errno, nunca
`EINPROGRESS`; el guest no puede observar un socket en estado *connecting*.
Además el canal HTTP de la URL **nunca se crea**: no hay ningún `socket(AF_INET,
SOCK_STREAM)` para la URL en ningún boot, así que no hay ni connect ni poll de
ese socket que arreglar. La instrumentación de este parche ([poll] fd/ev/rev,
[epoll] scan, connect/getsockopt/errno, estado TCP en `plat_net_poll`) es la
que lo mide.

## Causa raíz real (cadena, con evidencia)

1. `--screenshot URL` no abre un `nsHttpChannel` de la URL: `HeadlessShell`
   crea primero un *windowless browser* remoto (`HiddenFrame`,
   `CHROME_REMOTE_WINDOW`) y espera su carga; si esa carga falla, nunca llega
   a `browser.loadURI(URL)`. Evidencia (dump habilitado): `Failure taking
   screenshot: TypeError: can't access property "appendChild",
   doc.documentElement is null` (boots 6/9) y `nsHttpChannel::Init` sólo para
   `location.services.mozilla.com` en MOZ_LOG (boots 2/9).
2. Esa carga remota necesita un proceso de contenido. El `fork()` del proceso
   de Firefox (10.709-12.694 entradas de página) moría con `ENOMEM`: la copia
   ansiosa del espacio de direcciones necesitaba ~1 cap por página y el CNode
   raíz (8192 slots, fijado por el kernel prístino) estaba lleno
   (`alloc_object NO-SLOT ... free_n=0`). **Corregido** en este parche con una
   copia por span: un `LargePage` (512 páginas) se copia a **un** cap del hijo
   usando dos ventanas de 2 MiB; las entradas de 4 KiB superpuestas se
   fusionan dentro del span. Medido: el fork del browser pasa de `ABORTED`
   (boots 2/3) a `fork pid=7 -> child=8 eager ... ` y `pid=8 execve
   /usr/lib/firefox/firefox-bin argc=18` (boot 8).
3. El siguiente techo es memoria física: al cargar el segundo Firefox
   (forkserver) el pool de untypeds se agota o se agrieta (`Untyped Retype:
   Insufficient memory ... 0 bytes available`, `alloc_object FAILED type=9
   sizebits=21`) y el root task muere con un cap fault (deref nulo en
   `vm_demand_page`, sin identificar). Se redujo la arena de swap de 512 a
   128 MiB (se reservaba entera al boot y estaba sin usar). Medición final en
   RESULT.md: el forkserver llega a ejecutar (`execve ... argc=18`) pero el
   flujo de la URL no se completa y no hay PNG.

## Qué cambia

- `fork` eager con spans como `LargePage` (1 cap/2 MiB) en vez de 512 caps de
  4 KiB, con merge de entradas de 4 KiB solapadas y fallback 4 KiB.
- Ventana grande secundaria (`LARGE_WINDOW2_VA`) para copiar de ventana a
  ventana.
- Arena de swap de 128 MiB (antes 512 MiB).
- Instrumentación acotada: poll/ppoll sobre sockets, epoll_scan, socket(),
  connect(), getsockopt(), estado de `plat_net_poll`, censo de untypeds al
  fallar una asignación, entrada de `fork`.
