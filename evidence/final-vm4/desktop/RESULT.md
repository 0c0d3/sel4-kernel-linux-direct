# RESULT -- Track L: escritorio real (GTK3) sobre seL4 (ff-desktop)

Fecha: 2026-12-13. Sandbox exclusivo: `/tmp/opencode/sel4-direct7/ff-desktop`
(sin espacios). Entregables: `src/ubuntu-ui/desktop/` (compositor Wayland
genérico, init del guest, config, parches y harness) y este directorio de
evidencia.
**Kernel seL4 prístino intacto** en todos los boots: sha256
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
(`sel4-linux-integration/first-build/kernel-x86_64-pc99`); no se recompiló ni
parcheó. Sin sudo, sin apt, sin descargas. Sin GIF: sólo screendumps
`ppm`/`png` reales del monitor QEMU.

## Veredicto en una línea

**Parcial, honesto: la app GTK3 real (`zenity`) corre en el guest sobre seL4,
inicializa GDK/Wayland contra el compositor propio (bindea `wl_compositor`,
`wl_shm`, `wl_output`, `wl_seat`, `wl_data_device_manager`, crea superficies y
`wl_keyboard`) pero su ventana NO llegó al framebuffer**: el proceso agota el
CNode raíz del root task (8192 slots, fijado por el kernel prístino) y la
evicción de páginas entra en livelock (`npages=2343`, ping-pong entre
`va=30a19000` y la víctima `va=30a94000`) antes del primer `commit` con
buffer. El compositor y GTK sí se verifican de punta a punta **en el host**
(ver `src/ubuntu-ui/desktop/hosttest/shots/`), que no es evidencia seL4.

## Qué se verificó (real vs. host)

| Afirmación | Estado | Evidencia |
|---|---|---|
| Compositor Wayland propio (sin libwayland) sirve a GDK/GTK3 real | ✅ host | `hosttest/shots/zenity-frame.png`, `calculator-frame.png` (texto y widgets renderizados por GTK en el shadow 1024x768) |
| El mismo compositor presenta al cliente `wl_demo` en el framebuffer seL4 | ✅ seL4 | `cycles/cycle04-wldemo2`: `WLDEMO_READY`, 4 `presented surface=9`, 5 `[gfx] flush` (la ventana del demo no se ve por un límite del flujo shm, ver abajo) |
| GTK3 ejecuta en el guest y conecta al compositor por Wayland | ✅ seL4 | `cycles/cycle12-final-gtk`: `bind name=1 wl_compositor`, `name=2 wl_shm`, `name=3 wl_output`, `name=6 wl_data_device_manager`, `name=4 wl_seat`; `wl_surface id=10` y `id=12`; `wl_keyboard id=14` |
| La ventana GTK se ve en el framebuffer seL4 | ❌ **NO** | `cycle12`: sin `COMPOSITOR: presented`; CNode lleno |
| Toolkit cargado desde disco sin `failed to map segment` | ✅ | el dispatcher sirve la clausura por FF-FS (107 entradas) y la mapea (`filemap mmap`/`vmfault file` por id) |
| xkbcommon compila el keymap en el guest | ✅ (tras fixes) | `cycle11` mostró `failed to add default include path`; `cycle12` ya no. Causa: `usr/share` y `usr/share/X11` no existían como nodos y la resolución de paths es componente por componente |

## Arquitectura de la imagen entregada

```
QEMU: -vga none -device virtio-gpu-pci,id=gpu0
      -device virtio-blk-pci,drive=ffdisk,disable-modern=on   (FF-FS, read-only)
│
├─ seL4 prístino (kernel cfefdf28…)
│   └─ root-task = dispatcher W1+ff-final (F2 base):
│        dynld (ELF dinámicos, ld.so), mmap file-backed con caché de páginas,
│        hilos/futex, seccomp-BPF, driver virtio-blk FF-FS (userspace),
│        driver virtio-gpu PCI (userspace, de W3) + /dev/fb0,
│        AF_UNIX stream con SCM_RIGHTS (transporte Wayland)
│        ├─ PID1 /init (init_desktop) ── lanza y respawnea
│        ├─ /bin/wl-compositor  (desktop_compositor, estático)
│        └─ /usr/bin/zenity …   (GTK3 dinámico desde el disco FF-FS)
│              └── /tmp/wayland-0 (AF_UNIX del dispatcher) ──┘
```

Corre sobre seL4: dispatcher, drivers virtio-blk/virtio-gpu en userspace,
compositor, init y la app. Andamiaje: modelo de dispositivo QEMU, monitor
QEMU (screendump/sendkey), SeaBIOS, y el host sólo como fuente de la clausura.

Build reproducible: `WORK=… ./build_guest.sh` (rootfs ramfs mínimo + imagen
FF-FS de 36,9 MiB + `root-task.elf`). root-task del boot final:
sha256 `7839ff48613e6ef1979a475e1b4694790c61255fb74ae1b23441927423524d30`;
disco `desktop.img`: `e7ee05c2d782266818dcc7b955bd7e0bff16594edc4a0dca023e38f5902ca4c2`.

## Protocolo Wayland agregado (sobre el compositor mínimo entregado)

- Mapa de objetos genérico por `id` (el mínimo asumía el layout de `wl_demo`).
- `wl_output` v2: `geometry`, `mode`, `scale`, `done`, `release`.
- `wl_seat` v5: `capabilities` (keyboard), `name`, `get_keyboard`, `release`.
- `wl_keyboard` v5: `keymap` (XKB por fd SCM_RIGHTS), `repeat_info`, `enter`,
  `key`, `modifiers`, `leave`.
- `wl_data_device_manager` v3 + `wl_data_source`/`wl_data_device` no-op:
  **GDK no crea el seat si falta** (verificado en el host: sin este global no
  bindea `wl_seat` en ninguna versión).
- `wl_region`, `wl_surface` v4 (`set_opaque_region`, `set_input_region`,
  `damage_buffer`, `set_buffer_transform`, `set_buffer_scale`), `wl_callback`.
- `wl_shm` con formatos ARGB8888 **y** XRGB8888; `wl_shm_pool.resize`.
- `xdg_positioner`, `xdg_surface` (`configure` con serial + `ack_configure`,
  `set_window_geometry`), `xdg_toplevel` (`configure`, `title`, `app_id`,
  min/max size, etc.), `xdg_popup` (registro).
- `wl_display.delete_id` y cola ordenada de fds SCM_RIGHTS: en el wire format
  de libwayland los fds **no** ocupan bytes en el payload y pueden llegar
  adjuntos a un mensaje anterior del mismo `sendmsg`.
- Presentación multicapa: fondo + superficies mapeadas, `wl_buffer.release`
  tras copiar y `wl_callback.done` diferido a la presentación.

## Tabla de ciclos (12 boots, presupuesto agotado)

Cada ciclo con log completo y frames en `cycles/cycleNN-*/`.

| # | Ciclo | Base | Error / hallazgo | Fix |
|---|---|---|---|---|
| 1 | cycle01-baseline | wayland-compositor entregado | ninguno: entorno sano (`WLDEMO_READY`, 99,5 % no-negro) | -- |
| 2 | cycle02-merged | fusión+Wayland | el demo no arranca: `/etc/desktop.apps` no está en el ramfs | agregar la entrada a `gen_ramfs.py` |
| 3 | cycle03-wldemo | fusión+Wayland | pool del compositor `size=6`: el placeholder de fd del demo viejo se decodificaba como tamaño; VMFault al leer más allá del pool | `wl_demo` sin placeholder de fd (wire de libwayland) + guarda de tamaño en el compositor |
| 4 | cycle04-wldemo2 | fusión+Wayland | `WLDEMO_READY` y 4 `presented`, pero `shm pool … map=0xffffffffffffffff` en el compositor: el `mmap MAP_SHARED` del pool en el segundo proceso falla en el guest; la ventana no cambia el scanout | límite documentado (en host funciona) |
| 5 | cycle05-gtk1 | ff-final+gfx+Wayland | `exec /usr/bin/zenity … needs file-backed mmap/exec` (exec de binario en disco no soportado) y no hay `[vgpu]` (faltaba `gfx_probe_boot()`) | app al ramfs; reactivar `gfx_probe_boot()` |
| 6 | cycle06-gtk2 | ídem | GTK carga la clausura; `Gtk-WARNING: running setuid or setgid … Refusing to initialize GTK+` | ver ciclo 9 (getresuid) |
| 7 | cycle07-gtk3 | ídem | `/etc/desktop.apps` partía la línea en 3 apps; `alloc_object NO-SLOT` masivo | una línea por app |
| 8 | cycle08-gtk4 | ídem | args OK; sigue el rechazo setuid; CNode al tope | -- |
| 9 | cycle09-gtk5 | ídem | `getresuid`/`getresgid` escribían 3 palabras en el primer puntero | 3 punteros separados (ABI Linux) |
| 10 | cycle10-gtk6 | ídem | tras el fix GTK avanza (hilos, `mmap` anónimos); `xkbcommon: failed to add default include path` → crash en libxkbcommon | recorte del ramfs (sin BusyBox/tests), `MAX_PROC 4`, rate-limit de `NO-SLOT`; datos xkb al ramfs |
| 11 | cycle11-gtk7 | ídem | el error xkb persiste pese a que los 29 archivos están en el ramfs | diagnóstico: `usr/share`/`usr/share/X11` no existen como nodos y `resolve_rec` camina componente por componente |
| 12 | cycle12-final-gtk | ídem | **xkb corregido** (sin error), fuentes en ramfs; GTK conecta y crea superficies; luego `alloc_object NO-SLOT cursor=8192 free_n=0`, evicción en ping-pong, `npages=2343`, 185k faults, sin `presented` en 900 s | presupuesto de boots agotado: parar y documentar |

## Bloqueo exacto (ciclo 12) y qué falta

- `[boot] cnode_bits=13 empty=[3529,8192)` → 4663 slots libres al boot.
- La clausura GTK3 mapeada supera ese presupuesto: `alloc_object NO-SLOT
  type=8 sizebits=12 cursor=8192 free_n=0` repetido; la evicción desmapea
  páginas limpias una por una pero el fault siguiente las repite
  (`filemap evict pid=3 va=30a94000 … npages=2343` intercalado con
  `vmfault file pid=3 va=30a19000 id=53 off=53000`).
- Al ser el CNode del root task un recurso fijo del kernel (`cnode_bits=13`),
  no hay swap ni writeback para páginas sucias: el working set de GTK no entra.
- Además, el pool `wl_shm` compartido no se puede mapear hoy en el segundo
  proceso (`mmap → MAP_FAILED`, ciclo 4); aun resolviendo el CNode, eso debe
  arreglarse para que el compositor lea los píxeles de GTK.
- Lo que falta, en orden: (1) evicción que no haga ping-pong (proteger
  páginas con faults recientes o subir capacidad con LargePages de archivo ya
  aplicadas a más rangos); (2) compartir el pool entre procesos; (3) con eso
  GTK debería mapear y presentar (el diálogo de `zenity` es 269x216, pool
  chico).

## Evidencia

| Archivo | Contenido |
|---|---|
| `cycles/cycleNN-*/serial.log` | log serial completo de cada boot (12) |
| `cycles/cycleNN-*/frame-*.png/ppm` | screendumps reales del monitor QEMU (`gpu0`) |
| `cycles/cycleNN-*/capture-info.txt` | comando QEMU exacto + stats por frame |
| `inventory.md` | inventario del host (toolkits, headers, binarios) |
| `hashes.txt` | sha256 de todos los archivos de esta evidencia |

## Reproducir

```bash
# host (sin QEMU):
cd src/ubuntu-ui/desktop && ./hosttest/hosttest.sh zenity --info --text="Hola seL4 desde GTK3"
# guest:
WORK=/tmp/opencode/sel4-direct7/ff-desktop/work ./build_guest.sh
python3 drive_desktop.py --kernel "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99" \
  --initrd work/root-task.elf --disk work/desktop.img --outdir captures/cycleN --wait-ready "COMPOSITOR: presented"
```
