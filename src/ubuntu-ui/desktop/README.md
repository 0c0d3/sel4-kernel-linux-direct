# desktop -- escritorio real (GTK3) sobre seL4: compositor Wayland genérico + app de toolkit (ff-desktop)

Compositor Wayland propio (sin libwayland) que sirve a **clientes reales**
(GDK/GTK3, o el `wl_demo` del track Wayland) sobre el framebuffer
`virtio-gpu-pci` del root task, más el `init` del guest y las piezas de
integración medidas en este track.

**Estado honesto:** el compositor funciona con GTK3 real en el host y en el
guest se llegó a GTK inicializado sobre Wayland; la ventana **no** llegó al
framebuffer de seL4 por agotamiento del CNode raíz (el kernel prístino fija
8192 slots). Detalle exacto y qué falta: `evidence/final-vm4/desktop/RESULT.md`.

## Layout

```
compositor/desktop_compositor.c  compositor Wayland genérico (server, no libwayland)
compositor/wl_proto.h            helpers del wire format
init/init_desktop.c             PID1: lanza compositor + apps de /etc/desktop.apps
config/desktop.apps             línea de comandos de la app a lanzar
config/fonts.conf               fontconfig mínimo (ramfs, sin scan de disco)
config/xkb-keymap.xkb           keymap XKB enviado por wl_keyboard.keymap
hosttest/                      prueba del compositor en el host (sin QEMU)
patches/wayland-compositor-desktop.patch
                               aplica con `patch -p1` sobre src/ubuntu-ui/wayland-compositor
patches/desktop-dispatcher-ff-final.patch
                               integración del dispatcher (gfx W3 + AF_UNIX + fixes)
build_guest.sh                 arma rootfs ramfs + imagen FF-FS + root-task.elf
build_desktop_disk.py          imagen FF-FS con la clausura GTK3 (desde el host)
drive_desktop.py               boot QEMU + screendump del monitor (sin GIF)
```

## Prueba en el host (sin QEMU, sin gastar boots)

El compositor también corre como proceso Linux normal escribiendo un PPM en
vez de `/dev/fb0` (`WL_HOSTTEST=1`). Es la forma de validar el protocolo con
GTK real antes de bootear:

```bash
./hosttest/hosttest.sh zenity --info --text="Hola seL4 desde GTK3"
./hosttest/hosttest.sh gnome-calculator
./hosttest/run-demo-host.sh          # cliente wl_demo del track Wayland
# capturas en hosttest/shots/ (frame completo 1024x768 del shadow del compositor)
```

`hosttest/xkb/keymap.xkb` se genera con
`setxkbmap -print | xkbcomp -xkb - keymap.xkb` (datos del host, sin descargas).

## Imagen del guest

Base del dispatcher: `src/dynamic-loader/seL4-integration` (W1) +
`src/firefox-bringup/final/ff-final.patch` (dynld + mmap/file-backed + threads +
bpf + FF-FS virtio-blk), y encima:

- driver `virtio-gpu` de W3 (`src/graphics-app/seL4-integration`) + `/dev/fb0`;
- transporte AF_UNIX con `SCM_RIGHTS` y pools `wl_shm` compartidos;
- fixes propios: `getresuid/getresgid` ABI Linux, dump de VMFault solo al
  fallar, rate-limit del spam `NO-SLOT`, `MAX_PROC 4`, árboles en `gen_ramfs`
  con directorios ancestros, `paddr` en `struct utstate` para DMA del vgpu.

```bash
WORK=/tmp/opencode/sel4-direct7/ff-desktop/work ./build_guest.sh
python3 drive_desktop.py --kernel /home/e/.../kernel-x86_64-pc99 \
  --initrd work/root-task.elf --disk work/desktop.img --outdir captures/cycleN
```

`build_guest.sh` copia del host (sin descargas): la clausura `ldd` recursiva de
la app GTK, fuentes DejaVu, `gschemas.compiled` y los 29 archivos xkb medidos
con `strace`. La app y las libs GTK viven en el disco FF-FS (la imagen del root
task no puede crecer: cada página del initrd cuesta un slot del CNode raíz).

## Protocolo implementado (servidor)

Núcleo: `wl_display` (sync/get_registry, delete_id), `wl_registry`,
`wl_compositor` v4 (`create_surface`, `create_region`), `wl_surface` v4
(attach/damage/frame/opaque+input region/commit/buffer transform+scale/
damage_buffer), `wl_region`, `wl_shm` (format ARGB8888+XRGB8888),
`wl_shm_pool` (create_buffer/resize), `wl_buffer`, `wl_callback`, `wl_output`
v2 (geometry/mode/scale/done), `wl_seat` v5 (capabilities/name, keyboard,
pointer básico), `wl_keyboard` (keymap XKB por fd, enter/key/modifiers/
repeat_info), `wl_data_device_manager` v3 (no-op: GDK lo exige para crear el
seat), `xdg_wm_base`, `xdg_positioner`, `xdg_surface` (configure serial/ack),
`xdg_toplevel` (configure/title/app_id) y `xdg_popup` (registro).

## Límites

- Un cliente a la vez; sin sub-superficies, sin wl_pointer completo, sin cursor
  theme, sin portapapeles real, sin iconos.
- El keymap que envía el compositor es rechazado por xkbcommon
  (`malformed number literal` en el texto de `xkbcomp`); GDK conserva el suyo
  por defecto y funciona.
- En el guest el mapeo `MAP_SHARED` del pool `wl_shm` en el segundo proceso
  falla hoy (`mmap` → `MAP_FAILED`), aunque en el host funciona.
- El CNode raíz de 8192 slots es el techo duro del guest (kernel prístino):
  la clausura GTK3 no entra completa y la evicción entra en livelock.
