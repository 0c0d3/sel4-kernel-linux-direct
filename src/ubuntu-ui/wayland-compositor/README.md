# wayland-compositor -- Wayland mínimo sobre el framebuffer virtio-gpu (Track G)

Compositor Wayland mínimo y cliente `wl_demo`, ambos como payloads Linux
estáticos corriendo en el guest sobre **seL4 prístino** con el **dispatcher F2**
(seL4 root task). El compositor presenta en el `/dev/fb0` emulado por el
dispatcher (driver virtio-gpu PCI en userspace, framebuffer 1024x768x32) y el
teclado PS/2 llega como `wl_keyboard`.

Sin libwayland: el formato de cable se implementa en `guest/wl_proto.h` y el
subconjunto de protocolo en `guest/wayland_compositor.c` / `guest/wl_demo.c`.
El transporte es un socket AF_UNIX implementado por el dispatcher, con paso de
fds por `SCM_RIGHTS` para los pools `wl_shm` (memfd con páginas compartidas
entre procesos).

## Layout

```
wayland-compositor/
  build.sh                  build reproducible del root-task.elf
  run.sh                    build + captura QEMU en evidence/final-vm4/wayland/
  capture.py                harness QEMU (screendump/sendkey), copia de W3
  dispatcher-wayland.diff   diff contra el dispatcher W3 (aplica con patch -p1)
  dispatcher/               copia completa del dispatcher W3 modificado
  guest/
    wayland_compositor.c    compositor mínimo (server Wayland + present)
    wl_demo.c               cliente de prueba (wl_shm, xdg_toplevel, teclado)
    init_wl.c               PID1: lanza compositor y cliente, respawn
    wl_proto.h              helpers del wire format (compartidos)
```

## Build

Requisitos: gcc, make, python3, QEMU 8.2 y el kernel seL4 prístino
`sel4-linux-integration/first-build/kernel-x86_64-pc99`
(sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`).

```bash
WORK=/tmp/opencode/sel4-direct7/ff-wayland/work-wl ./build.sh
```

`build.sh` copia el rootfs base BusyBox (`/tmp/opencode/sel4-direct/userspace/rootfs`
por defecto, override `ROOTFS_SRC`), compila los tres payloads estáticos y arma
`$WORK/proj/out/root-task.elf`. El kernel nunca se recompila: se pasa tal cual
como `-kernel` a QEMU.

## Run

```bash
WORK=/tmp/opencode/sel4-direct7/ff-wayland/work-wl ./run.sh
```

o a mano:

```bash
qemu-system-x86_64 -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
  -smp 1 -m 3072 -display none -serial file:serial.log \
  -monitor unix:monitor.sock,server,nowait -no-reboot \
  -vga none -device virtio-gpu-pci,id=gpu0 \
  -kernel .../kernel-x86_64-pc99 -initrd .../root-task.elf
# (monitor) screendump frame.ppm gpu0
# (monitor) sendkey a
```

## Dry-run en el host (sin QEMU)

`./hosttest.sh` compila el compositor y el cliente para el host; con
`WL_HOSTTEST=1` el compositor escribe el frame a un PPM en vez de usar
`/dev/fb0`. Sirve para depurar el protocolo sin gastar boots.

## Protocolo implementado

Servidor (compositor):
- `wl_display`: `sync` (`wl_callback.done`), `get_registry`
- `wl_registry`: `bind` -> `wl_compositor` v4, `wl_shm` v1, `xdg_wm_base` v1, `wl_seat` v4
- `wl_compositor`: `create_surface`
- `wl_surface`: `attach`, `commit`, `frame` (done inmediato); `damage` se ignora
- `wl_shm`: `create_pool`; `wl_shm_pool`: `create_buffer`; `wl_buffer`: `destroy`
- `xdg_wm_base`: `get_xdg_surface`, `pong`; `xdg_surface`: `get_toplevel`, `ack_configure`;
  `xdg_toplevel`: `set_title` (log)
- `wl_seat`: `get_keyboard`; `wl_keyboard`: `release`; eventos `capabilities`, `name`,
  `enter`, `key`

Cliente (`wl_demo`): dibuja un patrón de colores (4 cuadrantes con gradiente +
damero + bloque blanco móvil) en un pool `memfd_create` mapeado `MAP_SHARED`,
crea el `xdg_toplevel` "wl_demo", atiende `configure`/`ack`, y en cada tecla
redibuja (mueve el bloque) y vuelve a commitear. Imprime cada keycode evdev
recibido por `wl_keyboard`.

## Extensiones del dispatcher

`dispatcher-wayland.diff` agrega al dispatcher W3:
1. Sockets AF_UNIX (stream) con `socket/bind/listen/accept/connect/sendmsg/recvmsg/
   sendto/recvfrom/socketpair/shutdown/getsockname/getpeername/setsockopt/getsockopt`,
   `SCM_RIGHTS` para pasar fds, y soporte en `poll/select/epoll/read/write/FIONREAD`.
2. `mmap` compartido para memfd: registro de frames compartidos por `(dynnode, página)`
   en `root_main.c` (`vm_map_shared_page`), de modo que cliente y compositor ven
   las mismas páginas físicas. `fork` comparte esas páginas en vez de copiarlas.
3. `gen_ramfs.py`: los payloads del ramfs son `bin/wl-compositor` y `bin/wl-demo`
   en vez de `bin/gfx-app`.

## Límites conocidos

- Un solo cliente conectado a la vez; sin sub-superficies, sin xdg_popup, sin
  wl_output, sin portapapeles, sin cursor/pointer.
- No se envía keymap xkb (`wl_keyboard.keymap`): el guest no tiene datos xkb.
  Los keycodes se derivan de la traducción PS/2->ASCII del dispatcher (por eso
  el cliente imprime el keycode evdev, no el scancode PS/2 crudo).
- `read()` de un socket vacío devuelve `EAGAIN` aunque sea bloqueante: el
  dispatcher es un único hilo root de seL4 y bloquear dentro de un syscall
  detendría al otro proceso guest. Los programas usan poll(timeout 0) +
  `sched_yield`.
- El "socket" de Wayland es un nombre dentro del dispatcher (sin nodo en el
  ramfs); el cliente conecta por path `/tmp/wayland-0`.
- GTK3 no es viable en este track (ver RESULT.md en la evidencia).
