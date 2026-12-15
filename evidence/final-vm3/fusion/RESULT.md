# RESULT — FUSIÓN (una sola imagen root-task: F2 + W1 + W2 + W3)

Fecha: 2026-12-12. Sandbox exclusivo: `/tmp/opencode/sel4-direct6/fusion/`
(`work/` = árbol de trabajo, `cycles/cycleN/` = log por boot, `verify/` =
verificación del parche). Entregables: `src/fusion-image/` (este directorio
hermano) + esta evidencia en `evidence/final-vm3/fusion/`.
Sin sudo, sin instalar paquetes. **Kernel seL4 prístino intacto**
(`sel4-linux-integration/first-build/kernel-x86_64-pc99`,
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`).
F2 original (`src/personality-dispatcher/`) y entregas W1/W2/W3 **sin tocar**
(verificado por sha256 + mtimes 11:54 al cierre). Todo userspace/root-task:
cero firmware de kernel.

## Veredicto en una línea

**Boot único secuencial con las tres integraciones vivas**: shell BusyBox →
`hello` estático → `hello_dyn` glibc dinámico (banner + exit 42) → DNS+HTTP
(`NETTEST PASS` + `wget http://localhost` rc=0 con marcador) → `gfx-app`
virtio-gpu (`GFXAPP_READY`, screendump gpu0 1024×768 no-negro, teclas
RIGHT/DOWN/ESC por PS2) → la shell retoma tras la ventana. 4 boots usados
de ~8 (ciclo 4 = `run.sh` del entregable end-to-end = evidencia final).

## Tabla por subsistema (boot final, ciclo 4 — `qemu-fusion-boot.log`)

| Subsistema | Estado | Línea clave del log final |
|---|---|---|
| Kernel seL4 prístino + root-task fusionado | **OK** | `module #0 … root-task.elf` + `[boot] cnode_bits=13 empty=[3741,8192)` |
| Shell (BusyBox vía `/init` B1 original) | **OK** | prompt `/ #` alcanzado (harness espera ese marcador) y retomado tras gfx: `FUSION-AFTER-GFX`/`FUSION-ALL-DONE` |
| `hello` estático (F2) | **OK** | `FUSION-HELLO-RC=0` |
| `hello_dyn` dinámico glibc (W1: F4 `LD_SO` + PT_INTERP) | **OK** | `hello from dynamic glibc binary on seL4 personality loader` + `FUSION-DYN-RC=42` |
| Red: link/ARP (W2 F5 en root-task) | **OK** | `[net] LINK ok ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3` |
| Red: DNS (emu 10.0.2.3 + F5 `dns_min`) | **OK** | `NETTEST dns localhost -> 127.0.0.1 OK` |
| Red: TCP+HTTP (guest nettest + wget) | **OK** | `NETTEST PASS` (rondas poll/epoll, 200 + `W2-NET-MARKER`) y `FUSION-WGET-RC=0` con `<p>FUSION-NET-MARKER…` impreso por la shell desde `http://localhost:<port>/` (servidor `python3 -m http.server` real en host, vía slirp) |
| TLS (extra W2, syscall 9999) | **BLOQUEADO (heredado, desactivado)** | Sin línea en el boot final: se buildea `W2_WITH_TLS=0` (ver R7). En W2 ya estaba bloqueado en el handshake (`wrfsbase` #UD, kernel sin `CONFIG_FSGSBASE_INST`); la fusión no lo empeora ni lo ejercita |
| Gráficos: driver virtio-gpu userspace (W3) | **OK** | `[vgpu] SUCCESS virtio-gpu ready (1024x768 resource 1 on scanout 0)` |
| Gráficos: app guest `/bin/gfx-app` sobre `/dev/fb0` emulado | **OK** | `GFXAPP_READY fb=1024x768`, `GFXAPP: key RIGHT … pos=182,209`, `GFXAPP: ESC received, exiting` |
| Gráficos: screendump gpu0 | **OK** | `frame-1`/`frame-2` 1024×768, nonblack 100 % (64×48), diff 19,5 % tras RIGHT×2/DOWN (`frame-{1,2}-gpu0.{ppm,png}` en esta evidencia) |

El criterio de aceptación (UN solo boot) se cumple en la secuencia
shell → hello → hello_dyn(42) → nettest PASS + wget localhost → gfx-app
dibuja → ESC → shell de vuelta, todo en la sesión serie única del ciclo 4.

## Ciclos prueba→error→corrección (4 boots)

| Boot | Resultado | Diagnóstico / corrección |
|---|---|---|
| 1 (árbol recién fusionado) | Shell/hello/hello_dyn **OK**, gfx **OK** completo (READY + teclas + ESC + frames 100 %/diff 19,5 %), red **muerta**: `NETTEST dns socket FAIL errno=19`, `wget: socket: No such device` | `[net] IOPort issue [cf8,cff] err=9 slot=5805`: W3 ya había emitido el cap `[0xcf8,0xcff]` al boot (`slot=3743 err=0`) y la segunda emisión idéntica de W2 falla. **Corrección (ciclo 2): compartir el cap único de W3** en vez de re-emitirlo (R9). El spam `Untyped Retype: Insufficient memory` (~16k) es preexistente en F2/W2/W3 que pasaron (14k en el log W2 final): no es regresión de la fusión |
| 2 (cap PCI compartido) | Todo **OK** excepto `nettest` reportado FAIL por el harness | Falso negativo del harness: nettest busca el literal `W2-NET-MARKER` y el webroot servía solo `FUSION-NET-MARKER` (`marker=0` con `status200=1`, 345 B). DNS+TCP+HTTP+`wget localhost rc=0` ya funcionaban. Corrección: webroot con ambos marcadores; sin tocar código del dispatcher |
| 3 (webroot corregido) | **ALL_PASS** (shell/hello/dyn/nettest/wget/gfx_ready/gfx_esc) | — |
| 4 = **final** (`src/fusion-image/run.sh` end-to-end desde el árbol entregable) | **ALL_PASS**, `qemu rc: 0` | Este es el boot de `qemu-fusion-boot.log`. El ELF reconstruido desde el entregable es byte-idéntico al de los ciclos 2–3 (`96148d41…`) |

Presupuesto de caps en el boot fusionado: cnode raíz 8192 slots
(`empty=[3741,8192)`), backing virtio-gpu 768 páginas + DMA de red
`slots=[4543,4591)` reservado **después** del probe gfx sin colisión
(verificado en los 4 ciclos: `[net] DMA reserved pages=48 … paddr0=0x1840000`).
No hizo falta agrandar arena ni cnode; el único ajuste de presupuesto es
apagar TLS/OpenSSL por defecto (R7), que en W2 solo ya había costado el
arena 16→6 MiB y seguiría compitiendo por slots con el backing gfx (768
caps) y el ramfs glibc de W1.

## Conflictos entre parches y resoluciones (orden W1 → W2 → W3)

Base: copia F2 en layout de build (`Makefile` raíz + `src/`), igual que W1/W3.

- **R1 — `Makefile` (W1 × W2):** ambos reescribían la regla de link de
  `out/root-task.elf`. Resolución: objetos dynld (W1) + objetos F5
  (`tcpip_min dns_min net_api virtio_net_legacy`) + TLS condicionado por
  `W2_WITH_TLS` en una sola regla.
- **R2 — includes en `root_main.c` (W1 × W2):** hunk W2 rechazado por el
  `#include "dynld_adapter.h"` de W1 en la misma zona. Resolución: ambos
  conjuntos de includes conviven (`dynld_adapter.h`, luego `f5/*.h`).
- **R3 — `gen_ramfs.py` (W1 × W2 × W3):** W2 aplicó con fuzz sobre la lista
  de W1. Resultado fusionado: entradas `nettest`/`tlstest` (W2) +
  guests dinámicos y `lib*` (W1, con semántica *skip-if-missing* de W1) +
  `gfx-app` y nodo `/dev/fb0` (W3) + `SYNTH` con `/etc/resolv.conf` y
  `/etc/hosts` (W2). `tlstest` falta en el rootfs fusionado → se saltea
  con aviso (TLS apagado).
- **R4 — `enum fd_kind` en `syscall_core.h` (W2 × W3):** W2 agregó `FD_SOCK`
  al final de la enumeración, rompiendo el contexto del hunk W3.
  Resolución: `…, FD_SOCK, FD_FB` (el valor numérico es interno al
  dispatcher; ningún ABI de guest depende del orden).
- **R5 — bloque de boot en `root_main.c` (W3 × W2):** el hunk W3 que emite
  los caps IOPort PCI/VBE/PS2 y corre `gfx_probe_boot()` no aplicaba por el
  comentario de reserva DMA de W2 en la zona. Resolución: inserción manual
  tras el bloque IOPort serie y **antes** de `plat_net_reserve_dma()`
  (orden secuencial de parches preservado; la reserva DMA encuentra
  ventana igual, ver presupuesto arriba). Al insertar se corrigió además
  el cierre de llaves para que el bloque W3 quede fuera del `if (e==0)`
  serie, como en el original W3.
- **R6 — rutas del diff W3:** `dispatcher-integration.diff` trae rutas de
  repo (`a/src/personality-dispatcher/…`); se remapearon a `a/src/…`
  (layout de build) antes de aplicar. El resto de hunks W3 (sección gfx,
  `plat_kbd_poll` desde el spin serie, `FD_FB`/`plat_gfx_flush` en
  `syscall_core`, `poll()` finito con fb) aplicó con offsets y sin
  rechazos, conviviendo con los hunks de sockets/poll/epoll de W2 en las
  mismas funciones (verificado por símbolos y por el boot).
- **R7 — TLS por defecto apagado (presupuesto):** `W2_WITH_TLS ?= 0` en el
  `Makefile` fusionado (W2 lo traía en 1). Motivos: (a) TLS ya estaba
  bloqueado sobre el kernel prístino (`wrfsbase` #UD sin
  `CONFIG_FSGSBASE_INST`, RESULT de W2) — habilitarlo no aporta criterio;
  (b) su arena OpenSSL (6 MiB ya reducido) y `libssl/libcrypto` compiten
  por la cnode raíz de 8192 slots contra el backing gfx y el ramfs W1.
  Se puede reactivar con `W2_WITH_TLS=1 F5_CA_PEM=<cert>` sin más cambios.
- **R8 — alias `__isoc99_sscanf` (consecuencia de R7):** con TLS apagado
  ningún header incluye `<stdio.h>`, desaparece el renombre macro que W2
  asumía y `tcpip_min.o` quedaba sin resolver. Resolución: alias explícito
  junto al `sscanf` de W2, solo en configuración sin TLS.
- **R9 — cap IOPort PCI compartido (corrección ciclo 1→2, la única corrección
  funcional de la fusión):** `net_ensure_dev()` reusa `pci_ioport_cap` de W3
  si existe; si no, emite el suyo como en W2. Hipótesis del `err=9`:
  segunda emisión del rango idéntico `[0xcf8,0xcff]`. Alternativa no
  descartada al 100 % (slot destino ocupado en ese instante del ciclo 1),
  pero compartir el dueño único del espacio de config PCI es correcto en
  ambos casos y los ciclos 2–4 lo validan.
- **R10 — `/init`:** la fusión conserva el `/init` B1 (shell) en vez del
  `init_sel4` de W3 (que reemplazaba a la shell por el spawner de gfx).
  `gfx-app` corre en foreground desde la shell tras las pruebas de red;
  sale con ESC (PS2 vía `sendkey`) y la shell retoma la misma sesión.
- **R11 — espacios VA del root (revisados, sin solape):** DMA red
  `0x10000000000` (PML4 idx2), LFB/BAR/backing gfx `0x9000000000…`
  (idx1), arena dinámica W1 `0x10000000..` en el vspace *del guest*.
  Sin cambios necesarios.
- **R12 — adaptaciones F5 de sandbox (de W2, retenidas):** copia plana a
  `src/f5/` con include aplanado en `tls_client.h` y arena OpenSSL
  16 MiB → 6 MiB en `openssl_freestanding_stubs.c` (solo afecta a TLS=1).
  Esas copias planas van **dentro** de `fusion.patch`, así el parche es
  autocontenido (a diferencia de W2, cuyo script las copiaba en build).

## Artefactos

Repo (`sel4-kernel-linux-direct/`):

```text
src/fusion-image/            árbol fusionado completo y compilable
  Makefile                   build (dynld + F5 + TLS opcional apagado)
  fusion.patch               diff único vs F2 original (aplica limpio, ver abajo)
  src/                       root_main/syscall_core(.c/.h)/gen_ramfs.py + F4 + adaptador + f5/
  guest/                     fuentes guest (hello_dyn, nettest, gfx_app_sel4, text_ui)
  build_rootfs.sh            rootfs B1 + W1/W2/W3 guests (conserva /init shell)
  drive_fusion.py            harness QEMU pty+monitor+net+gpu, secuencial por markers
  run.sh                     build + boot único (reproduce la evidencia)
  README.md                  notas de fusión y uso
evidence/final-vm3/fusion/
  RESULT.md                  este archivo
  qemu-fusion-boot.log       serial completo del boot final (ciclo 4)
  frame-{1,2}.ppm/.png       screendumps gpu0 1024×768 (inicial / tras teclas)
  run-cycle4.log             salida del harness/run.sh del ciclo final
  MANIFEST.txt               sha256 de artefactos (kernel, root-task, parche, log, frames)
```

Hashes clave: kernel prístino `cfefdf28…`; `root-task.elf` fusionado
`96148d41c39ae33e32269cdc06773f3d7f7cc66c4f0c4873c9049d73fd691f90` (9 541 384 B;
idéntico en ciclos 2, 3 y 4, y en la reconstrucción desde `fusion.patch`).
`fusion.patch` verificado en sandbox (`verify/`): aplicado con `patch -p1`
sobre una copia limpia de F2 produce un árbol byte-idéntico al booteado
(`diff -r` vacío) y recompila al mismo `root-task.elf` (sha idéntico).

Reproducir (sin sudo):

```bash
bash src/fusion-image/run.sh   # build + boot único secuencial
# a mano:
bash src/fusion-image/build_rootfs.sh /tmp/opencode/sel4-direct6/fusion/rootfs
make -C /tmp/opencode/sel4-direct6/fusion/proj ROOTFS=/tmp/opencode/sel4-direct6/fusion/rootfs W2_WITH_TLS=0
INITRD=/tmp/opencode/sel4-direct6/fusion/proj/out/root-task.elf \
  python3 src/fusion-image/drive_fusion.py /tmp/qemu-fusion-boot.log /tmp/frame
```

## Limitaciones honestas (heredadas, no maquilladas)

- **TLS bloqueado y apagado** en esta imagen (R7): el puente de sockets
  W2 queda probado en plano (DNS/TCP/HTTP); el handshake con OpenSSL en el
  root sigue esperando una vía sin `wrfsbase` (detalle en el RESULT de W2).
- Red F5: 1 conexión TCP a la vez, sin retransmisión robusta, polling sin
  IRQ; entropía TLS demo no apta para claves (si se reactiva TLS).
- Gráficos: framebuffer directo 1024×768 sin compositor ni Wayland; la
  ventana la dibuja el propio `gfx-app` guest y el root copia el frame al
  recurso virtio-gpu en cada `FBIOPAN_DISPLAY`. Teclado PS2 por polling;
  sin mouse. El `counter` de la app queda en 0 (`clock_gettime` del
  dispatcher avanza por llamada, herencia F2 ya documentada en W3).
- Dinámico (W1): arena ET_DYN fija y `protect` no-op, igual que en su RESULT.
- El log serial trae el spam preexistente `Insufficient memory` de los
  reintentos especulativos de retype de F2 (también en los boots finales
  de W2/W3 aceptados); no afecta a ningún criterio de esta fusión.
- Bootloader/QEMU (SeaBIOS, slirp, modelos virtio) son andamiaje fuera de
  seL4, igual que en W1/W2/W3; el kernel y todo driver corren en userspace.
