# ff-page — red del guest y arranque de Firefox con render sobre seL4

Track `ff-page` sobre la base **ff-deadlock** (`firefox-bin --version` =
`Mozilla Firefox 162.0`, exit 0). Objetivo: que Firefox, como guest del
dispatcher F2 sobre el kernel seL4 prístino, cargue una URL real y produzca un
screenshot. Estado: **parcial** (red del guest completa y verificada; Firefox
arranca mucho más allá de `--version` pero todavía no llega a cargar la URL ni
a producir el PNG). El detalle honesto, ciclo a ciclo, está en
`evidence/final-vm4/page/RESULT.md`.

| Archivo | Qué es |
|---|---|
| `ff-page.patch` | Diff contra la base ff-deadlock (`proj/`), aplica con `patch -p1`; verificado: reproduce `root-task.elf` `b0447469…` |
| `README.md` | Este documento: diseño, build/run exactos, flags/env y límites |
| `extract_png.py` | Extrae el screenshot (base64 por serial) del log a un PNG |
| `drive_page.py` | Driver QEMU (serial PTY + virtio-blk + virtio-net usernet) usado en los ciclos |

## Diseño de la integración

1. **Red del guest (puente F5)**: las fuentes de F5
   (`src/network-tls/src/net/{tcpip_min,dns_min,net_api}` +
   `src/driver/virtio_net_legacy`, copias **sin cambios** en `proj/src/f5/`) se
   enlazan dentro del root-task; las syscalls de socket del guest se rutean por
   `plat_net_*` (root_main.c) al driver virtio-net legacy en polling. El hilo
   del guest queda bloqueado en su fault mientras el root hace polling por él.
   Soporta `socket/connect/sendto/recvfrom/sendmsg/recvmsg/shutdown/bind/
   getsockname/getpeername/setsockopt/getsockopt` + `poll/select/epoll`.
   Límites heredados de F5: **una** conexión TCP a la vez, UDP solo DNS
   (emulado: la query del guest se resuelve con `dns_resolve_a` real contra
   10.0.2.3 y se encola una respuesta sintética), sin retransmisión TCP.
2. **Entorno Linux que Firefox necesita** (bugs reales encontrados y
   corregidos en el dispatcher): `/dev/shm` + `MAP_SHARED` coherente entre
   handles, `/proc/self/maps` sintético (glibc `pthread_getattr_np`),
   `getresuid/getresgid` con 3 punteros, `sched_getaffinity(pid,len,mask)`,
   `O_CREAT|O_EXCL` recién creado, `mmap` no-fijo sin solapar mappings
   existentes, páginas de archivo de 2 MiB con pedazos de varios filemaps,
   `brk`/`mremap`/`madvise`/`mprotect` mínimos.
3. **Presupuesto de CNode**: el CNode raíz (13 bits, 8192 slots) es el techo
   real (1 cap por página 4 KiB). Aportes de este track:
   - registro de páginas por proceso en una arena de LargePages (1 cap por
     512 páginas) en vez del BSS del root image (que también paga slots);
   - swap en RAM respaldado por LargePages (1 cap por 512 páginas
     almacenadas);
   - promoción a LargePage de 2 MiB para páginas de archivo y anónimas.

## Build

```sh
SAND=/tmp/opencode/sel4-direct7/ff-page
cd "$SAND/proj"
make ROOTFS="$SAND/rootfs" -j3      # -> out/root-task.elf
```

## Run (QEMU, kernel prístino, virtio-blk + virtio-net usernet)

```sh
SAND=/tmp/opencode/sel4-direct7/ff-page
cd "$SAND"
INITRD=proj/out/root-task.elf TIMEOUT=900 \
python3 proj/drive_page.py logs/page-N.log \
  /tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img \
  '<comandos del shell del guest>'
```

Servidor local del host para el primer intento de página:
`python3 -m http.server 18080 --bind 127.0.0.1 --directory "$SAND/webroot"`
(la usernet de QEMU expone el host en 10.0.2.2).

Firefox en el guest:

```sh
mkdir -p /tmp/ffprof /tmp/h
printf 'user_pref("network.dns.disableIPv6", true);\n...' > /tmp/ffprof/user.js
HOME=/tmp MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 \
MOZ_FORCE_DISABLE_E10S=1 MOZ_CRASHREPORTER_DISABLE=1 \
/usr/lib/firefox/firefox-bin --headless --safe-mode --no-remote \
  --profile /tmp/ffprof --window-size 800,600 --screenshot /tmp/lf.png \
  http://10.0.2.2:18080/
```

Motivos de los flags: `--headless` no necesita X/Wayland; los sandboxes se
desactivan porque el dispatcher no implementa namespaces/landlock/seccomp de
Firefox; `MOZ_FORCE_DISABLE_E10S` porque el stack F5 es de una conexión y un
proceso de contenido duplica el costo de CNode; crashreporter no tiene soporte
(no hay `fork`+`ptrace`+pipes de Firefox).

## Verificación en el guest (red)

`wget -q -O - http://10.0.2.2:18080/` devuelve el HTML con `FF-PAGE-MARKER`
(`wget-num-rc=0`), `nslookup linuxfoundation.org` devuelve
`3.131.150.69` (`nslookup-rc=0`), y `shmtest2` (shm_open + 2 handles +
2 mappings MAP_SHARED) pasa con coherencia en ambos sentidos.

## Límites conocidos

- El techo de CNode raíz sigue siendo el límite estructural: el swap y las
  LargePages lo estiran, pero un working set de browser completo no entra sin
  recortar más el root image o cambiar el diseño del kernel.
- `MAP_SHARED` es coherente entre mappings del mismo guest vía page cache del
  dispatcher; `fork` de una página compartida copia el contenido (no es
  compartida entre padre e hijo).
- El stack F5 no tiene retransmisión TCP, ni IRQ, ni más de una conexión.
- Entropía: `getrandom` del dispatcher es la base; para TLS de NSS se
  documenta lo que falte en RESULT.md.
