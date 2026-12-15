# RESULT -- Track G: compositor Wayland mínimo sobre el framebuffer (ff-wayland)

Fecha: 2026-12-12. Sandbox exclusivo: `/tmp/opencode/sel4-direct7/ff-wayland/`
(`wl/` = código, `work-wl/` y `work-wl2/` = rootfs + builds, `captures/` =
evidencia por boot).
Entregables: `src/ubuntu-ui/wayland-compositor/` (código + parche contra W3 +
cliente demo + README) y este directorio de evidencia.
**Kernel seL4 prístino intacto**: sha256
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a` verificado al
final de cada build (`build.sh` imprime `sha256sum` del kernel usado); no se
recompiló ni parcheó. Sin sudo, sin paquetes, sin descargas.

## Veredicto en una línea

**Un compositor Wayland mínimo (server propio, sin libwayland) corre como guest
Linux sobre seL4 prístino en el root-task F2 junto a un cliente `wl_demo`; el
cliente pinta un patrón shm en pantalla vía `virtio-gpu-pci` y recibe el teclado
PS/2 como `wl_keyboard`** (screendump gpu0 1024x768 no-negro 98,7 %; tras
`sendkey a,b,spc` el 99,27 % de la ventana del cliente cambia -- la paleta rota y
el bloque blanco se mueve: diff del 38,78 % de la pantalla completa). GTK3 no es
posible en este track (límites abajo, documentados). Sin GIF.

## Arquitectura

```
QEMU: -vga none -device virtio-gpu-pci,id=gpu0
│
├─ seL4 prístino (kernel cfefdf28…)
│   └─ root-task = dispatcher F2 + driver virtio-gpu PCI (W3) + extensiones G
│       ├─ AF_UNIX sockets en el dispatcher (ring buffer, SCM_RIGHTS)
│       ├─ mmap MAP_SHARED de memfd: registro de frames compartidos
│       │    (vm_map_shared_page, root_main.c)
│       └─ /dev/fb0 emulado (mmap + FBIOPAN_DISPLAY = flush al device real)
│            ├─ guest PID1  /init            (init_wl: fork/respawn)
│            ├─ guest       /bin/wl-compositor  (lee stdin = PS/2, presenta)
│            └─ guest       /bin/wl-demo        (cliente wl_shm + xdg_toplevel)
│                 └── /tmp/wayland-0 (AF_UNIX) ──┘
```

| Corre **sobre seL4 prístino** | Andamiaje / fuera de seL4 |
|---|---|
| Dispatcher F2 (root task) con sockets AF_UNIX, paso de fds y frames compartidos; driver virtio-gpu userspace de W3; cola PS/2 | Modelos de dispositivo QEMU (virtio-gpu-pci, PS/2), monitor QEMU (`screendump`/`sendkey`), SeaBIOS |
| Compositor Wayland (presentación en `/dev/fb0`), cliente `wl_demo`, init_wl | Rootfs BusyBox B1 como base del ramfs |

No es un mock host-rendered: los píxeles los escribe el cliente en un memfd
mapeado `MAP_SHARED` sobre frames del guest; el compositor (otro proceso guest)
lee esas mismas páginas físicas y las copia al framebuffer emulado; el root-task
las transfiere al recurso virtio-gpu y hace TRANSFER/FLUSH. QEMU muestra ese
scanout.

## Protocolo y extensiones del dispatcher

- Wire format propio (`guest/wl_proto.h`), sin libwayland.
- Server: `wl_display` (sync/get_registry), `wl_registry` (bind),
  `wl_compositor` (create_surface), `wl_surface` (attach/commit/frame),
  `wl_shm`/`wl_shm_pool`/`wl_buffer`, `xdg_wm_base`/`xdg_surface`/`xdg_toplevel`
  (configure/ack_configure/pong/set_title), `wl_seat`/`wl_keyboard`
  (capabilities/name/enter/key).
- Dispatcher (`dispatcher-wayland.diff`, 655 líneas, aplica limpio con
  `patch -p1` sobre el dispatcher W3):
  1. AF_UNIX stream: `socket/bind/listen/accept/accept4/connect/sendto/recvfrom/
     sendmsg/recvmsg/socketpair/shutdown/getsockname/getpeername/setsockopt/
     getsockopt`, `SCM_RIGHTS`, soporte en `poll/select/epoll/read/write/FIONREAD`.
  2. memfd `MAP_SHARED`: `vm_map_shared_page()` con registro
     `(dynnode, página) -> frame cap`; `fork` comparte páginas en vez de copiarlas.
  3. `gen_ramfs.py`: payloads `bin/wl-compositor` y `bin/wl-demo` (no `gfx-app`).

## Ciclos de boot (5 boots usados de 10)

| Boot | Comando (resumen) | Error / hallazgo | Fix |
|---|---|---|---|
| 1 `cycle01-base-env` | demo W3 de base, `-vga none -device virtio-gpu-pci`, screendump gpu0 | ninguno: entorno sano (nonblack 100 %, ventana W3) | -- |
| 2 `cycle02-oom` | compositor+wl_demo v1 | `mmap pool: Cannot allocate memory` y `Untyped Retype: Insufficient memory (4096 bytes needed, 0 available)`: el `dyn_pool` de 8 MiB y los 300 frames compartidos agotaron los untypeds del root task | `dyn_resize()` para memfd compartido ya no asigna el buffer de datos (las páginas viven en el registro compartido); `dyn_pool` vuelve a 1 MiB |
| 3 `cycle03-first-success` | v2 | **éxito**: `WLDEMO_READY`, pool fd entregado por SCM_RIGHTS, `presented buffer 0 (640x480)`, teclas a,b,spc entregadas al cliente y patrón re-presentado | -- (además, antes de bootear, el dry-run en host encontró: `recvmsg` con iov 0 devuelve EAGAIN y se perdían mensajes de 8 bytes; y leer header con `recv()` descartaba el SCM_RIGHTS pendiente) |
| 4 `cycle04-final` | v3 (guardas attach buffer 0 / commit sin buffer) | **éxito reproducible**: frames idénticos a cycle03 (mismo sha256 del frame inicial), diff 1,04 % tras teclas (solo el bloque móvil) | -- |
| 5 `cycle05-final2` | v4 (la paleta de cuadrantes rota con cada tecla) | **éxito final**: diff 38,78 % de pantalla / 99,27 % de la ventana tras a,b,spc; serial muestra `KEY evdev=30/48/57 pressed` y 3 `presented buffer` | -- |

Comandos exactos de la captura (también en `cycleNN/capture-info.txt`):

```bash
python3 capture.py --kernel /home/e/Documentos/Proyecto\ predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99 \
  --initrd work-wl2/proj/out/root-task.elf --outdir captures/cycle05-final2 \
  --device virtio --wait-ready WLDEMO_READY --boot-timeout 150 \
  --keys a,b,spc --extra-key-delay 4.0 --gif-out .../_ignore.gif
```

## Evidencia

| Archivo | Qué muestra |
|---|---|
| `cycle01-base-env/serial.log` + png | entorno W3 base bootea en el sandbox (screendump gpu0 no-negro) |
| `cycle02-oom/serial.log` + png | primer intento: OOM de untypeds al mapear el pool |
| `cycle03-first-success/serial.log` + png x3 | primer éxito completo (configure, pool por fd, present, teclas) |
| `cycle04-final/serial.log` + png/ppm x3 | corrida v3 (bloque móvil) |
| `cycle05-final2/serial.log` + png/ppm x3 | **corrida final v4** (rotación de paleta): frame-1/2/3 gpu0 |
| `SHA256SUMS.txt` | hashes de todos los archivos |

Artefactos clave de cycle05 (final): `root-task.elf` sha256
`84d87cf6f3b36ed5c21e0020e4ac69dc81168f14589d17dc3f8a75a19560477f` (construido
desde el árbol entregado con `build.sh`), `frame-1-initial-gpu0.png`
`625d613c…` (idéntico en cycles 3/4/5: patrón inicial determinista),
`frame-2-afterkeys-gpu0.png` `0d39ccdf…` (frame-3 idéntico: estado estable),
kernel `cfefdf28…`. El build de cycle04 (`c3ee8f2f…`) también se reproduce bit a
bit desde su fuente.

Marcadores en `cycle05-final2/serial.log`:

```
COMPOSITOR: fb0 1024x768 bpp=32 stride=4096
COMPOSITOR: listening on /tmp/wayland-0
WLDEMO: connected to /tmp/wayland-0
WLDEMO: shm pool fd=4 size=1228800 map=0x30000000
COMPOSITOR: shm pool id=12 fd=6 size=1228800 map=0x30300000
COMPOSITOR: presented buffer 0 (640x480)
WLDEMO_READY
WLDEMO: KEY evdev=30 pressed (count=1)
COMPOSITOR: presented buffer 0 (640x480)   (tras cada tecla)
```

## Límites (honestos)

- **GTK3: no es viable en este track.** Razones concretas:
  1. No hay *development headers* de GTK3 en el host (`gtk+-3.0.pc` no existe;
     solo las libs runtime `libgtk-3.so.0`/`libgdk-3.so.0`). No se puede compilar
     `gtk_hello` sin descargar paquetes (prohibido).
  2. El dispatcher solo carga ELFs **estáticos ET_EXEC**: rechaza `ET_DYN`
     (`root_main.c`: `elf type %d not EXEC`) y `PT_INTERP` (`PT_INTERP present,
     refusing`). GTK3 es una librería dinámica y necesita `ld-linux.so`.
     (La entrega `src/dynamic-loader/` de otro track es trabajo separado, no
     modificado ni integrado acá.)
  3. Aun con enlazado dinámico harían falta: backend Wayland de GDK
     (`libwayland-client.so.0` + protocolos `xdg-shell`, `wl_output`, cursor,
     xkb keymap), fontconfig/pango con fuentes, dbus/GIO, y `wl_keyboard.keymap`.
     Nada de eso existe en el rootfs BusyBox del guest.
- Un solo cliente conectado a la vez; sin `wl_output`, `xdg_popup`, pointer,
  cursor, portapapeles, sub-superficies ni `wl_callback` diferido (frame =
  done inmediato). El compositor asume el layout de objetos de `wl_demo`
  (un surface, registry en el id 2).
- Sin `wl_keyboard.keymap` (no hay datos xkb en el guest): el cliente recibe
  keycodes evdev derivados de la traducción PS/2->ASCII del dispatcher, no
  scancodes PS/2 crudos (el dispatcher traduce set 1 a ASCII/secuencias ANSI).
- `read()` sobre socket vacío devuelve `EAGAIN` aun siendo bloqueante: el
  dispatcher es un único hilo root de seL4; bloquear en un syscall detendría al
  otro proceso guest. Ambos programas usan `poll(timeout=0)` + `sched_yield`.
- El socket Wayland es un nombre interno del dispatcher (no hay nodo en el
  ramfs); `/tmp/wayland-0` se resuelve por comparación de path.

## Reproducir

```bash
cd src/ubuntu-ui/wayland-compositor
WORK=/tmp/opencode/sel4-direct7/ff-wayland/work-wl2 ./build.sh
WORK=/tmp/opencode/sel4-direct7/ff-wayland/work-wl2 EVID=.../evidence/final-vm4/wayland/cycle-final ./run.sh
```
