<!--
  Snippet para integrar en el README principal (TAREA F6).
  No editar el README principal desde F6: el padre lo pega donde corresponda.
  Sección sugerida: "Gráficos en la VM (F6)".
-->

## Gráficos en la VM — primera ventana real desde el guest (F6)

Código: `src/graphics-app/` (`gfx_app.c`, `init.c`, `text_ui.c/h`,
`build-rootfs.sh`, `capture.py`, `run.sh`). Evidencia:
`evidence/gif/gfx-app-demo.gif` (4 frames × 500 ms, screendumps reales
de QEMU) + PNGs/serial en el sandbox del subagente
(`/tmp/opencode/sel4-direct4/graphics/captures/cycle4-final-virtio/`).

Qué se probó en VM (QEMU 8.2.2, `timeout` + monitor unix, sin sudo):

- **Dispositivo:** `-device virtio-gpu-pci,id=gpu0` (primaria) y
  `-vga std` (fallback Bochs), ambos con `/dev/fb0` 1280×800×32 vía
  DRM fbdev del kernel de *harness* (`virtio-gpu.ko`/`bochs.ko` =m
  cargados por el propio `init` con `finit_module` desde el initramfs).
- **App tangible:** ventana guest con título, líneas de texto, contador
  vivo (4 ticks/s + barra) y teclado real por evdev (PS/2 de QEMU):
  flechas mueven, `SPACE` pausa, `Q` cierra, `R` reabre, `ESC` sale.
  El GIF muestra inicial → movida → cerrada → reabierta
  (diff 21 % de píxeles entre frames; log serie `GFXAPP: key …`).
- **Captura:** `screendump` del monitor sobre el scanout virtio-gpu
  (`-vga none` + device; sin eso QEMU captura la VGA fbcon 720×400 —
  error del ciclo 2, corregido), PPM→PNG/GIF con PIL (sin ffmpeg host).

**Honestidad de la ruta:** esto corre sobre el bzImage Linux del host
como *andamiaje de prueba* (mismo criterio que las terminales B/C2),
**todavía no sobre seL4**. El ciclo 1 lo verificó: con el par prístino
sel4test + `-device virtio-gpu-pci`, la suite pasa completa por serial
(`144 tests passed … All is well in the universe`) pero la pantalla
queda en el texto SeaBIOS/iPXE: no hay driver gráfico userspace
levantado ni quien spawnee una app. `src/personality-dispatcher/`
(F2) estaba vacío al leerlo y al cerrar F6, y el loader dinámico (F4)
era solo directorios vacíos: por eso la app es **estática** y el
transporte probado es `/dev/fb0` del harness, con el texto del fallo
impreso *en la propia ventana* («seL4+personality F2: PENDING»).

Reproducir:

```bash
sel4-kernel-linux-direct/src/graphics-app/run.sh            # virtio-gpu
sel4-kernel-linux-direct/src/graphics-app/run.sh --device vga
```

### Ruta honesta hacia un navegador real (no intentado en F6)

Inventario host (solo lectura): `firefox` 162.0 es un wrapper shell →
`/usr/lib/firefox/firefox` (dinámico mínimo: libc/pthread/ld), pero el
motor real es `libxul.so` con **~96 entradas `ldd`** (NSS/NSPR, GTK,
cairo/pango, ffmpeg propio `libmozavcodec`, sandbox) y
`/usr/lib/firefox` ocupa **335 MB**; ya trae `libmozwayland.so`.
Orden de ataque realista:

1. **F2 personality**: dispatcher de syscalls Linux sobre el endpoint
   de faults (`mmap/brk/fork/execve/ioctl/openat/futex/…`). Sin esto
   no hay *ningún* binario Linux sobre seL4, ni gráfico ni de consola.
2. **F4 loader dinámico**: `PT_INTERP`, relocaciones, TLS, búsqueda de
   SONAMEs y el subconjunto de syscalls que usa `ld.so`. Meta
   intermedia: un *hello dinámico* en seL4, no Firefox.
3. **Driver gráfico seL4 userspace**: PD Microkit que haga PCI/BAR/
   virtqueues/DMA de virtio-gpu 2D (esqueleto en
   `../lfs-on-sel4/src/virtio/virtio_gpu*.c`) + `virtio-input`/PS2;
   recién ahí la ventana F6 se dibuja sin kernel Linux debajo.
4. **Compositor**: Wayland mínimo propio (buffers `wl_shm` por IPC
   desde procesos guest) o servidor X11 mínimo, con la app F6 como
   primer cliente nativo seL4 antes de pelear con GTK.
5. **F5 red/TLS**: virtio-net userspace + pila TCP/IP + TLS; Firefox
   además necesita NSS, certificados, sockets unix, `memfd`/shm,
   pipes y modelo multiproceso (padre/contenido/GPU).
6. **Recién después**: portar el árbol de librerías GTK/Wayland que
   pide `libxul.so` (decenas de `.so`, fonts, sandbox/seccomp) o
   compilar un navegador chico propio embebido.

Un navegador completo embebido es un proyecto de meses sobre F2+F4+F5;
el entregable correcto de esta fase es la ventana F6 + esta ruta.
