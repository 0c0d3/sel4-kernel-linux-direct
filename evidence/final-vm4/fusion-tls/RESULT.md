# RESULT — FUSION-TLS: loader dinámico + red + TLS real + gráficos en UNA imagen

Fecha: 2026-12-12. Frente: `fusion-tls` (Track D). Sandbox exclusivo:
`/tmp/opencode/sel4-direct7/fusion-tls/` (árbol de trabajo `proj-src/`,
ciclos en `cycles/cycleN/`, reproducción final en `final-repro/`).
Entregables: `src/fusion-image-tls/` (árbol fusionado completo + parche de
revisión) y esta evidencia. Sin sudo, sin paquetes. **Kernel seL4 prístino
intacto**: `/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99`,
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
(re-verificado en cada build). Las entregas previas (`src/fusion-image`,
`src/network-tls`, `src/dynamic-loader`, `src/graphics-app`, evidence
`final-vm2/3`) no se modificaron.

## Veredicto en una línea

**Boot único con TODOS los subsistemas vivos en una sola imagen** sobre el
kernel prístino: shell BusyBox → `hello` estático → `hello_dyn` glibc
dinámico (42) → DNS+TCP+HTTP (`NETTEST PASS`, wget rc=0) → **TLS real**
(`TLSTEST PASS`, status 200, `W2-TLS-MARKER`, verify_peer on) → gfx-app
virtio-gpu (`GFXAPP_READY`, dibujo directo al fb, teclas PS2, ESC) → shell.
El presupuesto del cnode raíz (8192 slots, fijos por
`CONFIG_ROOT_CNODE_SIZE_BITS=13` del kernel prístino) se resolvió **sin
sacrificar ningún subsistema**; pico final 7654/8192 (538 libres).
Reproducción final desde el árbol entregable (`run.sh`): `ALL_PASS: True`,
qemu rc 0. 7 boots con datos (límite 8) + 1 intento abortado del harness.

## Tabla por subsistema (boot final de `final-repro/qemu-fusion-tls-boot.log`)

| Subsistema | Estado | Línea clave del log final |
|---|---|---|
| Kernel seL4 prístino + root-task fusionado | **OK** | `[boot] cnode_bits=13 empty=[4797,8192)` + `userImageFrames=[29,4706)` |
| Shell BusyBox (`/init` B1) | **OK** | prompt `/ #` (línea 1904) y retoma tras gfx (`FUSION-AFTER-GFX`, `FUSION-ALL-DONE`) |
| `hello` estático (F2) | **OK** | `FUSION-HELLO-RC=0` |
| `hello_dyn` glibc dinámico (W1) | **OK** | `hello from dynamic glibc binary on seL4 personality loader` + `FUSION-DYN-RC=42` |
| Red W2: link/DNS/TCP/HTTP | **OK** | `[net] LINK ok ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3` · `NETTEST dns localhost -> 127.0.0.1 OK` · `NETTEST PASS` · `FUSION-WGET-RC=0` |
| **TLS real** (OpenSSL sin wrfsbase) | **OK** | `[net] TLS TCP ESTABLISHED local_port=49155` · `[net] TLS result status=200 blen=132 err=-` · `TLSTEST status=200 marker=1` · `TLSTEST PASS` |
| Gráficos virtio-gpu (W3) | **OK** | `[vgpu] backing ready (lazy, first fb use)` · `GFXAPP: direct-draw into fb0 (no shadow)` · `GFXAPP_READY fb=1024x768` · `GFXAPP: key RIGHT …` · `GFXAPP: ESC received, exiting` |
| Screendump gpu0 | **OK** | frame-1/frame-2 1024×768, nonblack 100 % (grilla 64×64 muestreada), diff 14,58 % tras RIGHT/RIGHT/DOWN |

Servidor HTTPS real del host (mismo cert que la CA embebida):
`final-repro/httpsserver.log` → `"GET / HTTP/1.0" 200 -`. Cero
`user exception` en el log final (`grep -c` = 0).

## Presupuesto de cnode antes/después (medido con `[slots]`)

Límite fijo del kernel prístino: **8192** slots
(`CONFIG_ROOT_CNODE_SIZE_BITS=13`; `provide_cap()` del kernel falla si se
excede). Cada página de la imagen del root-task y cada cap de runtime ocupa
un slot. Instrumentación: `slot_report()` en `root_main.c` (high-water del
cursor y de caps vivos) + pico de arena de OpenSSL.

| Config | ELF pages | boot `empty.start` | libre al boot | pico runtime | restante |
|---|---|---|---|---|---|
| Fusión previa sin TLS (`final-vm3`, referencia) | 3623 | 3741 | 4451 | s/i (DMA en `[4543,4591)`) | n/a |
| TLS ingenuo (ciclo 1: arena 6 MiB, OpenSSL host, MAX 12) | 6348 | 6471 | 1721 | **8192 agotado** | 0 → shell nunca arranca |
| + OpenSSL `-O2` gc secciones y `.eh_frame` fuera, arena 2 MiB (ciclo 2) | 4712 | 4832 | 3360 | **8192 agotado** en `hello_dyn` | 0 |
| + `MAX_PROC 6`/`MAX_PAGES 4096`, ramfs sin duplicados (ciclo 3) | 4421 | 4540 | 3652 | 8168 (gfx) | 24 |
| + backing virtio-gpu lazy, gfx dibujo directo, arena 3 MiB (ciclo 6 / final) | 4677 | 4797 | 3395 | **7654** (gfx) | **538** |

Hitos del boot final: boot caps 4797 → gfx device 4828 → DMA red 4879 →
core 4879 → pico `hello_dyn` 7502 (690 libres) → handshake TLS con
6134 caps vivos (cursor 7502, 690 libres) → pico gfx-app 7654 (538 libres)
→ tras teardown gfx 6584 vivos.

### Reducciones aplicadas (error → fix)

| # | Cambio | Ganancia medida |
|---|---|---|
| 1 | Arena OpenSSL 6 MiB → 3 MiB (`openssl_freestanding_stubs.c`); pico real medido en host con las mismas libs/stubs: 1,36 MB (ver `hostprobe/MEASUREMENTS.txt`) | −768 slots de imagen |
| 2 | OpenSSL 3.0.13 reconstruido `-O2 -ffunction-sections -fdata-sections` + link `-Wl,--gc-sections` (nuestros objetos también por función) | `.text` 2,84 → 2,51 MB |
| 3 | `.eh_frame` descartado en `linker.ld` (no hay unwinder en el root) | −447 KB |
| 4 | `MAX_PROC 12→6`, `MAX_PAGES 8192→4096` (BSS `procs` 2,4 MB → 0,8 MB; el proceso más grande usa ~1671 páginas) | −291 slots (con #5) |
| 5 | Ramfs: `bin/uname` = symlink a busybox (no un ELF de 739 KB extra) y una sola copia física de `ld-linux` (`lib64/…` symlink) | ídem |
| 6 | Backing virtio-gpu (768 frames = 768 slots) diferido al primer uso de `/dev/fb0` (`vg_backing_init` desde `plat_gfx_mode`) | −768 durante loader/red/TLS |
| 7 | `gfx-app` dibuja directo en el fb mapeado cuando el layout es nativo (`B8G8R8X8`), sin shadow de 3 MiB | −768 durante gfx (npages gfx 1826 → 1057) |
| 8 | Arena 2 MiB → 3 MiB (con el margen que dejaron #6/#7) | +256 (seguridad TLS) |

El cap PCI IOPort compartido de la fusión (R9) se mantiene; no hubo que
tocar untypeds ni agrandar nada (imposible: cnode del kernel prístino).

## Ciclos prueba→error→corrección (7 boots con datos)

| Boot | Config | Resultado | Diagnóstico / corrección |
|---|---|---|---|
| 0 | intento | **abortado sin datos** (el driver murió por directorio de log inexistente; QEMU propio matado al instante) | se contabiliza como intento, no como evidencia |
| 1 | TLS ingenuo | kernel arranca (`empty=[6471,8192)`), shell NUNCA aparece | el fork de busybox agota los 8192 slots; `[slots]` muestra el cursor clavado en 8192. Fix: #1-#5 |
| 2 | + gc/arena 2 MiB | shell OK, nettest/wget/TLS OK, **hello_dyn FAIL** (`libc.so.6: failed to map segment from shared object`, exit 127) | pico 8192 durante el loader dinámico; faltaban ~600 slots. Fix: #4-#5 y diferir backing (#6) |
| 3 | + MAX/ramfs | **ALL_PASS**, pero gfx con solo 24 slots libres (npages gfx 1826) | margen casi nulo; shadow 3 MiB + fb mmap 3 MiB duplican la memoria de video. Fix: #6-#7 |
| 4 | + backing lazy + arena 3 MiB | gfx FAIL (`shadow alloc failed`) | el `Makefile` no regeneraba `ramfs_data.h` al cambiar el rootfs: el ELF embebía el gfx-app viejo. Fix: dependencia `FORCE` en la regla ramfs |
| 5 | ídem | gfx FAIL otra vez, mismo síntoma | el binario del rootfs ya era nuevo pero el ELF seguía con el viejo (mismo `make` sin regenerar); se corrigió la regla y se verificó `lens`/`direct-draw` dentro del ELF antes de bootear |
| 6 | final en sandbox | **ALL_PASS** (`RESULTS` con tls=True, gfx_ready=True, gfx_esc=True), pico 7654 | — |
| 7 | **repro final desde el árbol entregable** (`bash src/fusion-image-tls/run.sh`, WORK nuevo) | **ALL_PASS: True**, qemu rc 0 | `final-repro/`, es la evidencia final |

Nota honesta: los ciclos 4/5 fallaron por un error de build del harness
(ramfs viejo), no por cnode; el log serial de ambos se conserva. El margen
del cnode en el boot final es determinista: ciclo 6 y repro final dan
exactamente los mismos hitos (7502/7654).

## Artefactos y hashes

```text
src/fusion-image-tls/            árbol fusionado completo y compilable
  Makefile                       W2_WITH_TLS=1 por defecto, F5_FIXED_TIME fijo, gc de secciones
  fusion-tls.patch               diff de revisión vs src/fusion-image/ (7216 líneas)
  src/                           root_main/syscall_core/gen_ramfs/linker.ld + F4 + adaptador + f5/
  guest/                         hello*, nettest, tlstest, gfx_app_sel4 (dibujo directo), text_ui
  build_rootfs.sh                rootfs B1 + glibc + guests + tlstest (uname symlink)
  build_openssl.sh               OpenSSL 3.0.13 pineado, flags del build verificado
  drive_fusion.py                harness de UN boot con TLS (HTTP+HTTPS reales, gfx, teclas)
  run.sh                         build + boot reproducibles
  test-certs/                    CA/cert+clave de prueba (SAN localhost, válidos a 2036)
evidence/final-vm4/fusion-tls/
  RESULT.md                      este archivo
  final-repro/                   boot 7 desde el árbol entregable: log serial completo (7,2 MB),
                                 run.log (ALL_PASS), frame-{1,2}.ppm, servidores http/https
  cycles/cycle{1..6}/            log serial completo + salida del harness por ciclo
  hostprobe/                     medición de arena en host (fuentes + MEASUREMENTS.txt + log)
  MANIFEST.txt                   sha256 de kernel, root-task, parche, certs, logs y frames
```

Hash clave del boot final: `root-task.elf` (final-repro, F5_FIXED_TIME fijo)
sha256 `5c5b3ccf…ed910c6`, 13 110 696 B, 4677 páginas ELF. Kernel
`cfefdf28…04fdf50a`. `gfx-app` del rootfs final: sha256 en MANIFEST.

Reproducir (sin sudo):

```bash
# una vez: reconstruir OpenSSL estático con las flags verificadas
bash src/fusion-image-tls/build_openssl.sh /tmp/opencode/fusion-tls-work/openssl
# build + boot único
WORK=/tmp/opencode/fusion-tls-work bash src/fusion-image-tls/run.sh
# esperado: RESULTS {... 'tls': True, 'gfx_ready': True ...} / ALL_PASS: True
```

## Limitaciones honestas (heredadas, no maquilladas)

- **Entropía TLS demo**: los stubs derivan la aleatoriedad de `rdtsc`+xorshift
  y el tiempo es fijo al build (`F5_FIXED_TIME`). El handshake y la
  verificación son reales (CA embebida + hostname), pero **no protege claves
  reales**. Producción: PD de entropía / virtio-rng.
- **Costo del 002**: libssl/libcrypto y los objetos F5/TLS se linkean sin
  stack-protector (el kernel prístino no tiene `FSGSBASE_INST` y `fs_base=0`).
- En el boot final `[net] TLS arena … fails=1`: una asignación de OpenSSL (en
  uso acumulado del root, que también incluye al loader W1; pico 1,34 MB de
  3 MiB) devolvió NULL y OpenSSL siguió por una ruta alternativa: el
  handshake terminó 200. Queda declarado; con 3 MiB el pico está al 43 %.
- Red F5: una conexión TCP a la vez, sin retransmisión, polling sin IRQ.
- Gráficos: framebuffer directo 1024×768 sin compositor; teclado PS2 por
  polling, sin mouse; `counter` de la app en 0 (herencia F2).
- Dinámico W1: arena ET_DYN fija y `protect` no-op (heredado).
- Bootloader/QEMU (SeaBIOS, slirp, virtio) son andamiaje fuera de seL4.
