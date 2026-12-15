# RESULT — TAREA F6 (app gráfica real en VM)

Fecha: 2026-12-12. Sandbox exclusivo: `/tmp/opencode/sel4-direct4/graphics/`.
Entregables: este directorio `src/graphics-app/` + GIF en
`evidence/gif/gfx-app-demo.gif`. Sin sudo, sin instalar paquetes.
Kernel prístino intacto; F2/F4/F5 y README principal sin tocar
(solo se deja `README-snippet.md` para el padre).

## Veredicto en una línea

Ventana gráfica **real, renderizada por el guest y capturada por
screendump de QEMU** (inicial → movida → cerrada → reabierta por
teclado inyectado), con `virtio-gpu-pci` y también con VGA std —
pero sobre el **bzImage Linux de harness** (andamiaje de prueba,
mismo criterio B/C2), **no todavía sobre seL4**: F2 no existe aún y
el ciclo 1 probó el bloqueo exacto en seL4 (suite serial OK,
pantalla SeaBIOS, nadie spawnea gráficos). La propia ventana lo
imprime: `seL4+personality F2: PENDING (no dispatcher yet)`.

## Gates

| # | Criterio | Estado | Evidencia |
|---|---|---|---|
| 1 | Framebuffer real en VM, no mock host | **SÍ (harness)** | Guest abre `/dev/fb0` 1280×800×32 de `virtio_gpudrmfb` (virtio-gpu-pci) / `bochs-drmdrmfb` (VGA std); módulos =m cargados por `init` propio con `finit_module`. Serial: `GFXAPP: fb0 1280x800 … offsets r16 g8 b0`, `GFXAPP_READY`. |
| 2 | App tangible propia, estática, con título/texto/contador y teclado | **SÍ** | `gfx_app.c` (estático, sin PT_INTERP): ventana con título, 7 líneas, contador 4/s + barra, `paused`. Teclas por evdev PS/2 (`sendkey` del monitor): RIGHT×3, DOWN×2 mueven; `spc` pausa; `q` cierra; `r` reabre; ESC sale. Serial `GFXAPP: key RIGHT … pos=394,281 counter=18` etc. |
| 3 | Captura PPM→PNG/GIF real de QEMU | **SÍ** | `capture.py`: monitor unix, `screendump <ppm> gpu0`, `sendkey`, PIL (no hay ffmpeg host). GIF 4 frames×500 ms = ~2 s. Stats por frame en `capture-info.txt` (nonblack 100 %, diffs 21,2 %/0,2 %/21,4 %/21,4 %). |
| 4 | Ruta seL4/personality | **BLOQUEADO (probado)** | Ciclo 1: par prístino sel4test (kernel `cfefdf28…` + imagen B2) + `virtio-gpu-pci`: suite completa por serial, screendump = solo SeaBIOS/iPXE 720×400. `src/personality-dispatcher/` vacío al inicio y al cierre; sin dispatcher Linux no hay app que dibuje. Detalle abajo. |
| 5 | Firefox/Wayland | **No intentado (inventario)** | Ver `README-snippet.md` §ruta honesta. Host: Firefox 162.0 wrapper → binario mínimo libc/pthread; motor `libxul.so` ~96 libs ldd; `/usr/lib/firefox` 335 MB; trae `libmozwayland.so`. |

## Ciclos boot→capturar→corregir (error → fix)

| Ciclo | Boot / captura | Error observado | Fix aplicado |
|---|---|---|---|
| 1 seL4 | Par prístino sel4test + `-device virtio-gpu-pci,id=gpu0`, 90 s+, screendump | Pantalla = SeaBIOS/iPXE (720×400, mean 2.3). La suite pasa por serial (1622 líneas, `144 tests passed` / `All is well`) pero no hay driver gráfico ni spawn de app guest. F2 vacío confirmado en árbol. | Aceptado como bloqueo documentado: no se fuerza mock. Se sigue con el harness disponible para probar device+app+captura, etiquetando la ventana con ese estado. PNG: `captures/cycle1-sel4/sel4-virtio-gpu-screen.png` (solo sandbox). |
| 2 virtio (1ª) | bzImage 6.14 + rootfs F6 + `virtio-gpu-pci`, app dibuja y teclado responde (serial RIGHT) | Screendumps 720×400 idénticos, diffs 0,0 %: era la **fbcon VGA** (console0 por defecto), no el scanout virtio. | **Ciclo 3:** `-vga none` + `-device virtio-gpu-pci,id=gpu0` + `screendump <ppm> gpu0` con fallback. |
| 3 virtio (2ª) | Ídem con fix de device | Ventana OK pero en 1024×768 dentro de scanout 1280×800: bandas negras derecha/abajo (el `FBIOPUT_VSCREENINFO` no lo honra fbdev con fbcon activa; la app creía 1024×768). | **Ciclo 4:** quitar el PUT, usar el modo por defecto que reporta `/dev/fb0` y dibujar adaptativo (W×H leídos por ioctl). |
| 4 virtio final | Igual, modo default | Sin bandas; nonblack 100 %; diffs movida/cerrada 21 %. Único resto: rectangulito negro fijo en borde izquierdo (cursor QEMU/virtio, no dibujo nuestro: se repite idéntico en todos los frames). | Aceptado y anotado; no afecta la ventana. |
| 5 VGA fallback | `--device vga` (Bochs std), mismo rootfs | `init` carga virtio en vano (sin device), no aparece fb0, cae a `bochs.ko` → fb0 1280×800, misma ventana/teclas. | Fallback validado tal cual estaba diseñado; sin cambios. |
| 6 verificación | `run.sh` de punta a punta (build+capture→evidence) | Sin errores; GIF regenerado idéntico en contenido (diffs 21,2/0,2/21,4/21,4 %) | GIF final en `evidence/gif/` sale del script entregado, no de una corrida manual. |

Capturas por ciclo (sandbox, PNG+PPM+serial+`capture-info.txt`):
`captures/cycle1-sel4/`, `cycle2-virtio/`, `cycle3-virtio-fix/`,
`cycle4-final-virtio/` (**final**), `cycle5-vga/`.

## Artefactos

Repo (`sel4-kernel-linux-direct/`):

```text
src/graphics-app/gfx_app.c          app fb0 (ventana, contador, teclado evdev+stdin)
src/graphics-app/init.c             PID1: mounts + finit_module virtio/bochs + exec gfx-app
src/graphics-app/text_ui.c/.h       primitivas 8x16 reutilizadas de ../lfs-on-sel4 (MIT)
src/graphics-app/build-rootfs.sh    gcc -static + módulos .ko.zst + cpio newc gzip
src/graphics-app/capture.py         QEMU monitor: screendump/sendkey/PNG/GIF (linux|sel4)
src/graphics-app/run.sh             build+capture+copia GIF a evidence/gif/
src/graphics-app/README-snippet.md  texto para el README principal (F6 + ruta Firefox)
src/graphics-app/RESULT.md          este archivo
evidence/gif/gfx-app-demo.gif       sha256 006703f5… 4 frames 800x500 @500ms (de `run.sh`, ciclo 6)
```

Sandbox (`/tmp/opencode/sel4-direct4/graphics/`):

```text
out/rootfs.cpio.gz                  sha256 ead909dd… (ver out/MANIFEST.txt)
captures/cycle4-final-virtio/ + captures/final/ (run.sh)  frame-{1..5}-*.{ppm,png}, serial.log
captures/cycle1-sel4/               evidencia del bloqueo seL4 (PNG SeaBIOS + serial suite)
captures/cycle5-vga/                fallback Bochs verificado
```

Reproducir (sin sudo):

```bash
src/graphics-app/run.sh                       # virtio-gpu (default)
src/graphics-app/run.sh --device vga          # fallback VGA std/Bochs
# a mano:
bash src/graphics-app/build-rootfs.sh
python3 src/graphics-app/capture.py --mode linux --device virtio-gpu \
  --kernel /boot/vmlinuz-6.14.0-37-generic \
  --initrd /tmp/opencode/sel4-direct4/graphics/out/rootfs.cpio.gz \
  --outdir /tmp/opencode/sel4-direct4/graphics/captures/final
# ciclo seL4 (bloqueo):
python3 src/graphics-app/capture.py --mode sel4 --device virtio-gpu \
  --kernel /tmp/opencode/sel4-direct2/userspace-iso/out/kernel-x86_64-pc99 \
  --initrd /tmp/opencode/sel4-direct2/userspace-iso/out/sel4-ubuntu-boot.img \
  --outdir /tmp/opencode/sel4-direct4/graphics/captures/cycle1-sel4
```

## Notas / limitaciones honestas

- **No es seL4 todavía.** El único kernel bajo el que la ventana
  dibujó es el bzImage 6.14 del host usado como andamiaje; los
  drivers DRM son del harness. Sobre seL4 falta: dispatcher F2
  (syscalls Linux), loader F4 (a la lectura había solo directorios
  vacíos en `src/dynamic-loader/`, por eso la app es estática) y un
  driver virtio-gpu userspace (esqueleto en `lfs-on-sel4/src/virtio/`).
  Presentar el GIF como «seL4» sería falso; la ventana misma dice
  «harness: Linux bzImage test VM» en ámbar.
- El dibujo es agnóstico al transporte: `text_ui` sobre shadow
  0x00RRGGBB + blit respetando offsets fb_var (r16 g8 b0 medido).
  Al llegar F2, el mismo `draw_frame` puede ir sobre un recurso
  virtio-gpu 2D userspace con `transfer_to_host`/`flush`.
- Modo: se usa el default del fbdev (1280×800 en ambos devices);
  pedir 1024×768 por `FBIOPUT_VSCREENINFO` no se honra (ciclo 3→4).
- `sendkey` requiere el foco en el teclado PS/2 emulado; evdev lee
  `event*` sin `EVIOCGRAB` (convive con fbcon/tty0 sin pelear foco).
- Sin ffmpeg en el host: GIF generado con PIL (frames clave).
