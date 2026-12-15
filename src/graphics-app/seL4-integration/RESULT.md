# RESULT — TAREA W3 (app gráfica sobre seL4 prístino)

Fecha: 2026-12-12. Sandbox exclusivo: `/tmp/opencode/sel4-direct5/graphics-int/`
(`work/` = copia del dispatcher F2 + rootfs B1 + builds; `captures/cycleN/` = evidencia por boot).
Entregables: este directorio `src/graphics-app/seL4-integration/` + evidencia en
`evidence/final-vm2/graphics/`. Sin sudo, sin instalar paquetes.
**Kernel prístino intacto** (sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`,
el mismo registrado desde F6); F2 original, F4 y F5 **sin tocar** (solo se escribió
en el sandbox y en los dos directorios de entrega de esta tarea).

## Veredicto en una línea

**Primera ventana real sobre seL4**: la app gráfica de F6 (ventana con
título/texto/contador y teclado) ahora corre como *payload guest Linux sobre el
dispatcher F2* en el kernel seL4 prístino, y dibuja sobre `virtio-gpu-pci`
exclusivo (`-vga none`) gracias a un **driver virtio-gpu PCI en userspace**
implementado en el root-task de seL4 (sin parches al kernel). Screendump del
monitor QEMU (`screendump … gpu0`) 1024×768 no-negro y con diff del 24,8 %
tras `sendkey`: la ventana se mueve/cierra/reabre desde el guest. GIF final:
`evidence/final-vm2/graphics/gfx-sel4-demo.gif`.

## Vía de integración elegida (UNA, documentada)

**Payload guest sobre el dispatcher F2** (copia en sandbox; diff de
integración en `dispatcher-integration.diff`, archivos completos en
`dispatcher/`). Se descartó el PD Microkit separado porque F2 *es* el
root-task freestanding que ya posee los untypeds (incluidos los de
dispositivo), el loader de guest y el loop de faults: un PD Microkit sería un
sistema paralelo que F2 no lanza.

```
QEMU: -vga none -device virtio-gpu-pci,id=gpu0
│
├─ seL4 prístino (kernel cfefdf28…)
│   └─ root-task (= dispatcher F2 + driver gráfico W3, ring 3, hilo inicial)
│       ├─ IOPort caps: PCI 0xCF8, Bochs VBE 0x1CE–0x1D0, PS/2 0x60–0x64
│       ├─ BARs mapeadas desde untypeds de dispositivo (PageMap, cache-off)
│       ├─ driver virtio-gpu: caps PCI → common/notify → controlq
│       │    (GET_DISPLAY_INFO, RESOURCE_CREATE_2D, ATTACH_BACKING,
│       │     SET_SCANOUT, TRANSFER_TO_HOST_2D, RESOURCE_FLUSH)  [polling]
│       │    fallback: Bochs VBE std (modo 1024×768×32 + LFB)
│       ├─ teclado PS/2: polling + traducción set1 → cola → stdin del guest
│       └─ dispatcher: syscalls Linux del guest (open/mmap/ioctl de un
│          /dev/fb0 emulado; FBIOPAN_DISPLAY = flush al dispositivo real)
│            └─ guest: init_sel4 (PID1) → gfx_app_sel4 + text_ui (F6)
│                 ventana/contador/teclas ARROWS/SPACE/Q/R/ESC
```

Caption honesto (qué corre sobre seL4 y qué es andamiaje):

| Corre **sobre seL4 prístino** (código de esta tarea) | Andamiaje / fuera de seL4 |
|---|---|
| Root-task dispatcher F2 (syscalls, ELF loader, faults) + driver virtio-gpu userspace (PCI caps, queues DMA, protocolo 2D completo de init/flush) + driver Bochs VBE fallback + polling/traducción PS/2 | Modelos de dispositivo QEMU (`virtio-gpu-pci`, VGA std, PS/2), SeaBIOS (asigna BARs antes del kernel; el driver las *lee*, no las asigna) |
| Guest completo: `init_sel4` + `gfx_app_sel4` + `text_ui` (misma app de F6, adaptada de fbdev/evdev a fbdev-del-dispatcher/stdin-PS2) | Monitor QEMU por socket unix (`screendump`/`sendkey`), `capture.py`, ensamblado GIF con PIL |
| Protocolo fbdev emulado en el dispatcher (FBIOGET_VSCREENINFO/FSCREENINFO, mmap, FBIOPAN_DISPLAY) | Rootfs B1/BusyBox como base del ramfs (en este boot `/bin/gfx-app` reemplaza a la shell; BusyBox ni se ejecuta) |

O sea: **no es un mock host-rendered**. Lo único que pinta píxeles es el guest
dibujando en su framebuffer; el root-task copia esa memoria al recurso
virtio-gpu (backing DMA) y emite TRANSFER/FLUSH; QEMU muestra ese scanout.
El texto de la propia ventana lo dice: `driver: userspace virtio-gpu PCI
(seL4 root task)`, `kernel: seL4 pristine + F2 guest (no Linux)`
(tras la corrección LABEL-FIX de abajo; en el GIF original de `final-vm2`
decía erróneamente `driver: userspace Bochs VBE (seL4 root task)`).

> **Corrección LABEL-FIX (2026-12-12):** la etiqueta por defecto en
> `guest/gfx_app_sel4.c` (`GFX_DRIVER_LABEL`, línea 24) se corrigió de
> `userspace Bochs VBE (seL4 root task)` a
> `userspace virtio-gpu PCI (seL4 root task)`; se reconstruyó con el pipeline
> W3 en sandbox y se re-capturó en QEMU virtio-only
> (`-vga none -device virtio-gpu-pci,id=gpu0`, screendump gpu0): la ventana
> ahora se lee `driver: userspace virtio-gpu PCI (seL4 root task)`, con
> screendumps 1024×768 no-negros al 100 % y diff del 24,9 % tras teclas.
> Evidencia nueva: `evidence/final-vm3/graphics-label/gfx-sel4-demo-fixed.gif`
> (sha256 `effa4e276c…`), frames `frame-1-initial-gpu0.png`
> (`b3d2aebe…`) / `frame-2-afterkeys-gpu0.png` (`1a53b9c9…`) y `SHA256SUMS.txt`
> en ese directorio. El GIF de `final-vm2` queda como registro histórico
> previo a la corrección.

## Gates

| # | Criterio | Estado | Evidencia |
|---|---|---|---|
| 1 | Driver gráfico en userspace sobre seL4 (MMIO/IRQ o polling documentado) | **SÍ (virtio-gpu, polling)** | `[vgpu] SUCCESS` + 6 comandos init con resp. `1100/1101` en `evidence/final-vm2/graphics/serial.log`. Polling del used-idx (sin caps IRQ en esta vía). Fallback Bochs VBE también userspace (ciclo 2). |
| 2 | App de F6 adaptada consumiendo la API userspace, dibujando desde el guest | **SÍ** | Guest abre `/dev/fb0` 1024×768×32 (`GFXAPP: fb0 1024x768 … offsets r16 g8 b0`, `GFXAPP_READY`), ventana completa en screendump gpu0. |
| 3 | Integración sobre F2 (una vía), sin tocar el original | **SÍ** | Diff en `dispatcher-integration.diff` (aplica limpio, verificado con `patch --dry-run`); original F2 intacto (mtimes 11:54). |
| 4 | ≤ ~8 boots QEMU con `-device virtio-gpu-pci` + screendump por monitor | **SÍ (8 boots)** | Ciclos abajo; final: `-vga none -device virtio-gpu-pci,id=gpu0`, `screendump … gpu0`. |
| 5 | Screendump PPM/PNG no-negro + respuesta a tecla (`sendkey`) | **SÍ** | `frame-1-initial-gpu0.png` nonblack 100 % (1024×768); tras RIGHT×3/DOWN×2/SPACE/Q/R: diff 24,8 % y serial `GFXAPP: key RIGHT … pos=266,265` etc. |
| 6 | GIF corto desde screendumps | **SÍ** | `gfx-sel4-demo.gif` (2 frames 800×600 ×900 ms, PIL vía `make_frames_gif.py` entregado). |

## Ciclos boot → error → fix (8 boots, sandbox `captures/`)

| Boot | Error / hallazgo observado | Fix aplicado |
|---|---|---|
| 1 probe (ambos devices, shell guest) | PCI scan OK (VGA `1234:1111` BAR0=`fd000000`; virtio-gpu `1af4:1050` BAR4=`fe000000`). **DISPI ID=0**: error del kernel por serie «Ports 463–464 fall outside permitted range 462–463» — el acceso 16-bit a 0x1CF toca 0x1D0 y mi cap solo llegaba a 0x1CF. **Retype MR4 = slot destino/secuencial** (probado en RAM con `PageGetAddress`: paddr=base). Skip de BAR con LargePages falló en el chunk 6: «Slot #2431 in destination window non-empty» (la sonda liberó un slot que el cursor monotónico volvió a pisar). Cadena de caps truncada en MSI-X (vndr=0x11). Sin logs PS/2: el root queda bloqueado en la espera serie y nunca llega a su loop idle. | Cap VBE ampliada a `0x1CE–0x1D0`; sonda reserva 6 slots y filtra (leak) su cap; skip por chunks de tipo **Untyped** (un retype por tramo alineado); cadena de caps seguida completa; PS/2 se pollea también desde `plat_serial_read_byte_noblock()`. |
| 2 gfx Bochs (ambos) | **Ventana OK sobre VGA std** (1024×768, nonblack 100 %) vía `/dev/fb0`→LFB Bochs: prueba toda la vía guest→dispatcher→flush. Pero frame2 diff 0,0 %: las teclas se procesaron *después* del snapshot (serial las confirma) — los spins de poll/read con polling PS/2 sin throttle y el `poll()` finito bloqueante del dispatcher hacían el round-trip muy lento. | Throttle de polling PS/2 (1/8 llamadas); `poll()` finito con timeout real solo para el proceso con fb mapeado; harness con espera post-teclas mayor. |
| 3 virtio-1 (ambos) | `queue_enable=1`, status `0b`, pero `GET_DISPLAY_INFO` TIMEOUT (used nunca avanza). Dos bugs: (a) flags+next del descriptor escritos como un solo u32 → `next=0` (auto-bucle); (b) dirección notify sin el término `+notify_cap_offset` (escribía en la base de la BAR, no en +0x3000). | Descriptor con u16 separados flags/next; `notify_base = VG_BAR_VA + notify_off`. |
| 4 virtio-2 (ambos) | Mismo TIMEOUT. Tercer bug: `VRING_DESC_F_WRITE` vale **2**, yo usaba 1 (=NEXT: la respuesta encadenaba de vuelta al descriptor 0). | flags de respuesta = 2. |
| 5 virtio-only (`-vga none`) | BAR map falló en la página 4 (−79): SeaBIOS asignó BAR4=`febfc000`, justo bajo el hueco IOAPIC (`fec00000` no tiene untyped de dispositivo); mi mapa forzado de 64K se salía de la región (`fe800000` bits22 termina en `fec00000`). | Mapear exactamente lo que declaran las caps (common+notify = 4 páginas). |
| 6 virtio-3 (ambos) | **Init virtio completa OK** (los 6 comandos `1100/1101`, SUCCESS) pero el primer flush en runtime TIMEOUT con used basura. Causa: las VA del root para BAR/DMA virtio (`0x9000100000/+0x200000`) caían **dentro** de la ventana LFB Bochs (`0x9000000000`+3MB) mapeada después; el mapeo Bochs pisó las mappings virtio. | Reubicar VA virtio fuera del rango LFB. |
| 7 virtio-4 (ambos) | Flush sigue TIMEOUT (`used=6 status=30`): moví las VA solo +1MB, todavía dentro de los 3MB del LFB (status leído = bytes del LFB). | VA virtio ≥ `0x9000400000` (fuera del LFB). |
| 8 **final virtio-only** | — | **ÉXITO**: init OK, 0 timeouts, flush #1/#2 OK, teclas procesadas (RIGHT×3/DOWN×2/SPACE/Q/R en serial), screendumps gpu0 1024×768 con diff 24,8 %. Frame2==frame3 porque SPACE pausó el contador tras reabrir (correcto). |

Capturas por ciclo (sandbox): `captures/cycle1-probe/`, `cycle2-gfx/` (Bochs OK),
`cycle3-virtio/`, `cycle4-virtio2/`, `cycle5-virtio3/`, `cycle6-virtio4/`,
`cycle7-virtio5/`, `cycle8-final-virtio/` (**final**).

## Artefactos

Repo (`sel4-kernel-linux-direct/`):

```text
src/graphics-app/seL4-integration/RESULT.md             este archivo
src/graphics-app/seL4-integration/guest/gfx_app_sel4.c  app F6 adaptada (fbdev dispatcher + stdin PS/2)
src/graphics-app/seL4-integration/guest/init_sel4.c     PID1 guest: fork/exec gfx-app + respawn
src/graphics-app/seL4-integration/guest/text_ui.c/.h    primitivas F6 reutilizadas (MIT)
src/graphics-app/seL4-integration/dispatcher/           copia F2 modificada (root_main/syscall_core.c/.h/gen_ramfs.py/Makefile/linker.ld)
src/graphics-app/seL4-integration/dispatcher-integration.diff  diff vs F2 original (1233 líneas, aplica limpio)
src/graphics-app/seL4-integration/capture.py            harness QEMU monitor: screendump/sendkey/PNG/GIF
src/graphics-app/seL4-integration/make_frames_gif.py    GIF desde PNGs con PIL (reemplaza make-terminal-gif.py para frames)
src/graphics-app/seL4-integration/build.sh / run.sh     build reproducible + captura final
evidence/final-vm2/graphics/                            frame-{1,2,3}-*.{ppm,png}, serial.log, capture-info.txt, gfx-sel4-demo.gif
evidence/final-vm2/graphics/bochs-fallback-cycle2/      frame-1 + serial del ciclo Bochs OK (fallback)
```

Hashes de la evidencia final (ciclo 8):
`frame-1-initial-gpu0.png 92053636…`, `frame-2/3…png b6ece10d…` (idénticas: contador
pausado), `gfx-sel4-demo.gif 001478ff…` (2 frames; el 3.º era duplicado y se omitió),
imagen root-task del boot final `056525d8…` (un rebuild con `build.sh` recompila
equivalente; verificado que compila y que el diff aplica, sin re-bootear para
respetar el presupuesto de boots).

Reproducir (sin sudo):

```bash
bash src/graphics-app/seL4-integration/build.sh   # WORK/KERNEL/ROOTFS_SRC configurables
bash src/graphics-app/seL4-integration/run.sh     # build + captura virtio-only + GIF
# a mano:
python3 src/graphics-app/seL4-integration/capture.py \
  --kernel /home/e/Documentos/Proyecto\ predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99 \
  --initrd /tmp/opencode/sel4-direct5/graphics-int/work/proj/out/root-task.elf \
  --outdir evidence/final-vm2/graphics --device virtio --extra-key-delay 3.0
```

## Notas / limitaciones honestas

- **No hay Wayland ni compositor; no hay Firefox.** Esto es un framebuffer
  directo (`/dev/fb0` emulado) con un único cliente gráfico: la ventana la
  dibuja la propia app (mover/cerrar/abrir = redibujar con otra geometría al
  recibir teclas). Es el *primer cliente gráfico* sobre seL4, no un sistema
  de ventanas.
- **Sin IRQs**: todo es polling (used-idx de virtio con yields, estado PS/2
  con throttle). Funciona porque mientras el root atiende un flush, el guest
  está bloqueado esperando el reply de su fault; no hay concurrencia real.
- El flush copia el frame completo (3MB) en cada `FBIOPAN_DISPLAY`; la
  cadencia del contador es aproximada (el `clock_gettime` del dispatcher
  avanza por llamada, herencia de F2).
- Modo fijo 1024×768, un scanout, recurso 1, features virtio ofrecidas = 0
  (sin VIRGL), cola de cursor sin usar. Teclado PS/2 set1 con traducción
  (flechas/ESC/SPACE/Q/R y letras básicas con shift); sin mouse ni virtio-input.
- El driver vive **dentro del root-task de F2** (hilo inicial de seL4, ya
  privilegiado por construcción en esta arquitectura), no como PD Microkit
  aislado: extraerlo a un PD con caps mínimas (BAR/notify/IOPort acotadas)
  queda como paso futuro y requeriría la vía Microkit que esta tarea
  descartó a favor del payload guest.
- Alcance distinto y no confundir: A2 (`src/drivers-userspace/virtio-console/`)
  es una probe de consola serie en un PD Microkit; W3 es GPU en el root-task.
  Ninguno de los dos toca el kernel.
- Fallback Bochs: si la init virtio falla y hay VGA std presente, el mismo
  flush cae al LFB Bochs (probado en ciclo 2). En el boot final virtio-only
  ese fallback no aplica por no haber dispositivo VGA.
