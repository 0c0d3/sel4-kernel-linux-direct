# SUPERVISOR — Integración final W1/W2/W3 sobre seL4 prístino (final-vm2)

Supervisor: sesión S (solo lectura + este archivo). Sin sudo, sin builds/boots propios.
Sandboxes: `/tmp/opencode/sel4-direct5/{loader-int,network-int,graphics-int,supervision}`.
Entregas esperadas:
- W1: `src/dynamic-loader/seL4-integration/` + `evidence/final-vm2/loader/`
- W2: `src/network-tls/guest-integration/` + `evidence/final-vm2/network/`
- W3: `src/graphics-app/seL4-integration/` + `evidence/final-vm2/graphics/`
- Transversal: `evidence/final-vm2/SUPERVISOR.md` (este archivo)

## Auditoría inicial — 2026-12-12T12:00:09-03:00 (snapshot 0)

### Base verificada en el proyecto (`sel4-kernel-linux-direct/`)

| Frente base | Existe | Estado honesto declarado por su propio RESULT |
|---|---|---|
| F2 dispatcher → shell BusyBox sobre seL4 | `evidence/final-vm/RESULT.md`, `qemu-dispatcher-boot.log` (4,103,203 B, sha256 `434d6c60…`), `enosys-report.txt`, `MANIFEST.txt`; fuentes en `src/personality-dispatcher/` | ✅ Completo: boot90 PTY interactivo, 2662 syscalls trazados, 39 nrs, **0 ENOSYS / 0 VMFault / 0 UserException** en rutas criterio; `exit`→respawn verificado |
| F4 loader dinámico | `src/dynamic-loader/RESULT.md` + fuentes (`dynamic_loader.c`, `hello.c`, `sel4test_personality_dyn.c`, `INTERFACE.md`) | ⚠️ Probado en **host + QEMU Linux andamiaje** (banner + exit 42); sobre seL4 **NO corría** al cierre de F4 porque F2 no existía aún. Esa es justamente la integración W1 |
| F5 red/TLS PD Microkit | `src/network-tls/RESULT.md` + `pd/net_pd.c`, `host/run_qemu_{http,tls}.sh`, logs en `src/network-tls/evidence/final-qemu-*.log` | ✅ DNS/TCP/HTTP 200 y TLS 200 **en guest PD Microkit sobre seL4 prístino** (slirp); entropía TLS demo insegura declarada (`rdtsc`+xorshift, no producción) |
| F6 ventana gráfica | `src/graphics-app/RESULT.md`, `evidence/gif/gfx-app-demo.gif` (65 KB), `capture.py` | ⚠️ Ventana real capturada por screendump QEMU pero bajo **bzImage Linux harness**, NO sobre seL4 (bloqueo F2/driver virtio-gpu userspace al cierre). Esa es la integración W3 |

### Kernel a usar en esta ruta (prístino, first-build)

- `../sel4-linux-integration/first-build/kernel-x86_64-pc99`
- sha256 = `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
- Coincide con `evidence/final-vm/MANIFEST.txt` (F2) y con el citado en F6 ciclo 1.
- ⚠️ Distinción obligatoria: el repo contiene el parche histórico
  `patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch` (probe PCI
  read-only, OFF por defecto). **Ese parche NO forma parte de esta ruta**:
  ningún frente W1/W2/W3 puede aplicarlo ni contar un kernel parcheado como
  “prístino”. Fingerprint de referencia adicional (build X64_verified distinto):
  `evidence/final-verify/fingerprint-verified.txt`.
- Gate transversal de kernel: hash del ELF booteado == `cfefdf28…` (o fingerprint
  equivalente documentado con diff vacío), declarado en la evidencia de cada frente.

### Estado al inicio (12:00 -03)

- Sandboxes: solo existe `/tmp/opencode/sel4-direct5/network-int/` (vacío, creado 12:00:11);
  `loader-int/` y `graphics-int/` aún no existen. Sin directorio `evidence/final-vm2/` previo.
- Procesos: **ningún** `qemu-system`/`make`/`gcc`/`ninja` vivo al snapshot.
- Entregas W1/W2/W3: ninguna (`seL4-integration/`, `guest-integration/`, `final-vm2/{loader,network,graphics}` ausentes).

## GATES de aceptación (por frente)

### W1 — Loader dinámico sobre seL4 (sin kernel Linux)
- [ ] `hello` dinámico glibc (ET_DYN + PT_INTERP, cargado por el loader F4 integrado)
      imprime su banner y termina con **exit limpio** (código esperado declarado en su RESULT) en un boot QEMU con kernel **seL4 prístino** `cfefdf28…` como `-kernel` (o imagen equivalente fingerprintada), dispatcher F2 como root task, **sin bzImage Linux en el camino**.
- [ ] Log de boot completo en `evidence/final-vm2/loader/` con hash/tamaño, que muestre: spawn por F2, carga PT_DYNAMIC/DT_NEEDED, banner, `exit_group` del guest.
- [ ] Lista explícita de **ENOSYS residuales** y de **relocs no soportados** del boot (conteo + nrs/tipos), o declaración “0” si aplica. Todo syscall no servido debe ser `-ENOSYS` logueado, nunca fallo silencioso presentado como OK.
- [ ] Etiquetado honesto: si el boot usó Linux andamiaje en algún ciclo intermedio, ese log no cuenta para el gate; solo cuenta el boot seL4.
- [ ] Kernel sin parches: hash/fingerprint del kernel booteado en su evidencia, igual a `cfefdf28…`.

### W2 — Red/TLS desde el guest shell (dispatcher F2, no solo PD aislado)
- [ ] Guest shell (BusyBox sobre F2/seL4) **resuelve DNS** contra host local/slirp (log con nombre→IP).
- [ ] Guest hace **HTTP 200** contra servidor real en host local (no mock que genere la respuesta): log con status, título/body marcador y log del servidor si existe.
- [ ] **TLS 200** si aplica, con la **limitación de entropía declarada** en su RESULT (demo `rdtsc`+xorshift heredada de F5 o mejorada con virtio-rng): nunca presentar esa entropía como segura para producción.
- [ ] Ruta declarada con honestidad: PD Microkit `net_pd` reutilizado íntegro, o socket/userspace vía F2 — pero el criterio es que lo invoque el guest derivado de F4/F5 sobre seL4, no un harness host.
- [ ] Kernel sin parches (hash `cfefdf28…` o fingerprint del `sel4_32.elf`/initialiser Microkit si esa es la imagen, declarado).

### W3 — Gráficos sobre seL4
- [ ] **Screendump no-negro** (PPM/PNG) de una ventana **dibujada por el guest sobre seL4** (no SeaBIOS, no fbcon del harness Linux): estadísticas del frame (resolución, % nonblack, diffs) en su evidencia.
- [ ] Log serial/monitor que ate screendump ↔ proceso guest (identidad del binario y del device: virtio-gpu-pci userspace o VGA std según ruta elegida).
- [ ] **GIF etiquetado honesto**: título/leyenda dentro o junto al GIF que diga sobre qué kernel corrió cada toma; prohibido presentar el GIF F6 de harness Linux como “seL4”.
- [ ] Kernel sin parches: hash/fingerprint declarado.

### Transversal (todos los frentes)
- [ ] Kernel **sin parches en esta ruta**: sha256 del ELF booteado == `cfefdf28aa1bb247…` (W1/W3/F2) o fingerprint documentado equivalente (W2 Microkit), + diff vacío si se declara clon del árbol.
- [ ] **Nada de mocks presentados como VM real**: todo servidor/peer/dispositivo simulado debe estar declarado como tal (como hizo F5 con `peer.py`); los logs de andamiaje Linux no cuentan como evidencia seL4.
- [ ] Cada frente deja en su directorio de evidencia: log(s) de boot con timestamps, RESULT con tabla ciclo→error→corrección, y comandos exactos de reproducción/boot final.
- [ ] Sin sudo en la reproducción; rutas de sandbox declaradas.

## Seguimiento (snapshots)

<!-- snapshots appended below -->

### Snapshot 0 — 2026-12-12T12:00:09-03:00
- W1 loader: EN CURSO (iter 0, último error: — sandbox `loader-int/` aún inexistente; sin procesos QEMU/build)
- W2 red/TLS: EN CURSO (iter 0, último error: — sandbox `network-int/` creado 12:00:11, vacío; sin procesos)
- W3 gráficos: EN CURSO (iter 0, último error: — sandbox `graphics-int/` aún inexistente; sin procesos)
- Transversal: base F2/F4/F5/F6 verificada; kernel `cfefdf28…` confirmado; entregas final-vm2 ausentes.

### Snapshot 1 — 2026-12-12T12:02:51-03:00
- W1 loader: EN CURSO (iter 0, último error: — sin archivos en `loader-int/`, sin procesos QEMU/build)
- W2 red/TLS: EN CURSO (iter 0, último error: — `network-int/` sigue vacío; sin procesos)
- W3 gráficos: EN CURSO (iter 0, último error: — sin archivos en `graphics-int/`, sin procesos)
- Nota: grep de errores sobre sandboxes/entregas = vacío (paths con espacio partido por el script en el listado de logs;SUPERVISOR.md sin errores). <15 min desde lanzamiento: no aplica ATASCADO.

### Snapshot 2 — 2026-12-12T12:04:56-03:00
- W1 loader: EN CURSO (iter 0, último error: — sin archivos aún en `loader-int/`; sin procesos)
- W2 red/TLS: EN CURSO (iter 1, último error: — copió dispatcher F2 + stack F5 a `network-int/disp/src/f5/` (12:03:55), `nettest.c` 12:04:12, binario `rootfs/bin/nettest` 12:04:21, edita `root_main.c`/`syscall_core.h` 12:04:30-47; sin QEMU vivo en el snapshot)
- W3 gráficos: EN CURSO (iter 0-1, último error: — staging en `graphics-int/work/` (rootfs + dispatcher, mtimes preservados por copia); sin archivos nuevos propios ni procesos aún)
- Entregas en proyecto: ninguna todavía.

### Snapshot 3 — 2026-12-12T12:07:00-03:00
- W1 loader: EN CURSO (iter 1, último error: — staging F2 en `loader-int/dispatcher/` + `f2-pristine/`; incorporó `dynamic_loader.c/.h` 12:06:50; sin procesos ni logs aún)
- W2 red/TLS: EN CURSO (iter 1, último error: — último toque `syscall_core.c` 12:05:59 y `root_main.c` 12:05:44 (ediciones propias sobre F2/F5); sin QEMU vivo en snapshot)
- W3 gráficos: EN CURSO (iter 1, último error: — edición propia `graphics-int/work/dispatcher/root_main.c` 12:06:43; sin procesos ni logs aún)
- Entregas en proyecto: ninguna todavía. Grep de “errores” = solo strings de código copiado (enosys_ret/VMFault en fuentes), no errores de boot.

### Snapshot 4 — 2026-12-12T12:09:23-03:00
- W1 loader: EN CURSO (iter 1, último error: — sin log de boot aún; construyó `hello_dyn`/`uname_dyn` + `libc.so.6`/`ld-linux` en rootfs 12:07:52, adaptador `dynld_adapter.c` 12:08:53, `root_main.c` 12:09:17)
- W2 red/TLS: EN CURSO (iter 1, último error: — sin log de boot aún; nuevo lote de edición `syscall_core.c` 12:09:16 tras pausa 12:05:59→12:09:16)
- W3 gráficos: EN CURSO (iter 1, último error: `[disp] alloc cnode err 4294967195` + `[boot] FATAL create init objects err=4294967195` en `graphics-int/captures/cycle1-probe/serial.log`; también `[gfx] devpage skip-to failed err=8` / `[gfx] Bochs LFB map FAILED err=8 (pattern skipped)`; screendumps ciclo1 en `captures/cycle1-probe/` 12:09:19-21, GIF probe 2,5 KB — NO cuenta aún como gate. Kernel declarado en su MANIFEST: `cfefdf28…` ✅)

### Snapshot 5 — 2026-12-12T12:12:26-03:00
- Procesos vivos: `make`×2 + `cc1` (builds W1/W2 en curso, etime 00:33–00:47 al snapshot); sin QEMU en ese instante.
- W1 loader: EN CURSO (iter 1, último error: — `logs/build1.log`: gen_ramfs parcheó libc 565/565 y ld.so 55/55 sitios syscall→`int 0xC8`, compilando `syscall_core.o` 12:11:53+)
- W2 red/TLS: EN CURSO (iter 1, último error: — `logs/build-0.log` compilando objetos F5 (`tcpip_min.o` `dns_min.o` `net_api.o` `virtio_net_legacy.o`) 12:12:09–26; hay un warning con `^~` en el log, sin error fatal visto)
- W3 gráficos: EN CURSO (iter 2, último error: mismo ciclo1 `[boot] FATAL create init objects err=4294967195` / `[gfx] Bochs LFB map FAILED err=8`; ya corrigiendo: `fbinfo.c` 12:11:27, `root_main.c` 12:12:10, `syscall_core.h` 12:12:25)
- Entregas en proyecto: ninguna todavía.

### Snapshot 6 — 2026-12-12T12:14:39-03:00 (verificado 12:15:56)
- W1 loader: EN CURSO (iter 1 boot, último error: — **boot1 OK en sandbox** `loader-int/logs/boot1.log` 12:13:50: banner `hello from dynamic glibc binary on seL4 personality loader`, `[disp] pid=3 exit_group(42) exe=/bin/hello_dyn`, `uname_dyn exit_group(7)`, 0 líneas `[enosys]`; relocs: hello_dyn total=11 unsupported=0, ld.so total=3 unsupported=0, libc total=147 unsupported=0; kernel en MANIFEST `cfefdf28…` ✅. **Pendiente: entrega a `src/dynamic-loader/seL4-integration/` + `evidence/final-vm2/loader/` con RESULT/ENOSYS-residual — aún no copiado al proyecto**)
- W2 red/TLS: EN CURSO (iter 1 boot FAIL, último error: `NETTEST dns sendto=-1 errno=9` / `NETTEST r1 connect 10.0.2.2:33883 = -1 errno=9` / `NETTEST FAIL` en `network-int/logs/iter-1.log` 12:14:24; build-0 link error previo (`__isoc99_sscanf`/`strtol` sin definir) ya resuelto en build-1 12:12:52; QEMU del boot terminó, sin procesos al verificar 12:15:56)
- W3 gráficos: EN CURSO (iter 2, último error: ciclo1 `[boot] FATAL create init objects err=4294967195` + `[gfx] Bochs LFB map FAILED err=8`; corrigiendo activamente: `syscall_core.c` tocado 12:15:51, `root_main.c` 12:12:10)

### Snapshot 7 — 2026-12-12T12:18:14-03:00
- Procesos: `make` vivo (etime 00:04, build W1).
- W1 loader: EN CURSO (iter 2 en preparación, último error: — tras boot1 OK sigue iterando: `hello_nopie` en rootfs 12:16:43, `gen_ramfs.py` 12:17:11, `logs/build2.log` 12:18:10)
- W2 red/TLS: EN CURSO (iter 2 en preparación, último error: `NETTEST dns sendto=-1 errno=9` / `connect … = -1 errno=9` de iter-1; tocó `root_main.c` 12:17:11, sin boot2 aún)
- W3 gráficos: EN CURSO (iter 2 en preparación, último error: ciclo1 `FATAL create init objects err=4294967195` / `Bochs LFB map FAILED err=8`; incorporó guest `gfx_app.c`/`text_ui` 12:16:26–12:18:10 y edits a `gen_ramfs.py`/`syscall_core.c` 12:15:56–12:16:19)
- Entregas en proyecto: ninguna todavía. Ningún frente con gap >15 min ni error repetido ≥4 boots.

### Snapshot 8 — 2026-12-12T12:20:49-03:00 (verificado 12:21:01)
- W1 loader: EN CURSO (iter 2 boot OK en sandbox, último error: — `boot2.log` 12:20:15: además de `hello_dyn`, `hello_nopie` (ET_EXEC) banner `hello from dynamic no-pie glibc binary on seL4 personality loader` + `exit_group(43)`, `uname_dyn exit_group(7)`; 0 líneas `[enosys]`; relocs unsupported=0 en los 3 objetos. Edita `dynld_adapter.c` 12:20:49. Pendiente entrega al proyecto)
- W2 red/TLS: EN CURSO (iter 2 boot OK parcial, último error: — `iter-2.log`: `NETTEST dns localhost -> 127.0.0.1 OK dns_ok=1` vía puente DNS del dispatcher→stack F5 (declarado en log como `DNS-EMU … resolving via F5`, respuesta real desde 10.0.2.3:53), `r1 … status200=1 marker=1`, body `W2-NET-MARKER`, `http1_ok=1`; servidor real: `GET / HTTP/1.0 200` 12:19:38. **TLS aún no ejercitado en iter-2** (sin r2/TLS en el log; ningún `QEMU` vivo al snapshot). Pendiente TLS 200 o declaración de no-aplica + entropía)
- W3 gráficos: EN CURSO (iter 2 captura OK en sandbox, último error: — ciclo1 superado; `cycle2-gfx/`: guest pid=2 `/bin/gfx-app` execve por dispatcher, `GFXAPP_READY fb=1024x768`, teclas RIGHT/DOWN/SPACE/Q/R con `pos=` cambiante en serial; screendumps VGA std 1024×768 nonblack=100 % (mean RGB ~13/51/66), diff frame2→frame3=24,8 %, GIF 50.949 B. ⚠️ Notas honestas a verificar en su RESULT: (a) el dibujo es sobre **VGA std/Bochs LFB mapeado por el dispatcher**, la cara `gpu0` virtio-gpu quedó casi negra (nonblack 1,3 %, 640×480) — no venderlo como virtio-gpu; (b) diff frame1→frame2=0,0 % pese a teclas y `counter=0` en todos los eventos — ya probando `voff.c` 12:21:02, probablemente ciclo3. Pendiente entrega + GIF etiquetado honesto)
- Todos con actividad en los últimos ~2 min; ninguno ATASCADO. Entregas en proyecto: ninguna todavía.

### Snapshot 9 — 2026-12-12T12:23:21-03:00 (verificado 12:23:31)
- QEMU vivo al snapshot (etime 00:19, boot W2 iter-4 en curso).
- W1 loader: EN CURSO (iter 3 = boot “final” en sandbox, último error: — `boot3-final.log` 12:22:43 (7.054.475 B): `hello_dyn` banner+`exit_group(42)`, `uname_dyn exit_group(7)`, `hello_nopie` banner+`exit_group(43)`; 0 `[enosys]`; relocs unsupported=0 (11/13/5 + 3 + 147). Gate técnico cumplido en sandbox; pendiente copia/entrega al proyecto)
- W2 red/TLS: EN CURSO (iter 3 PASS DNS+HTTP, iter 4 corriendo, último error: — `iter-3.log`: `NETTEST PASS` con r1 (poll) y r2 (epoll; `epoll_wait=-1 errno=9` pero recv obtuvo body 200 `status200=1 marker=1` — iter-4 probablemente corrige epoll) — DNS localhost→127.0.0.1 OK y HTTP 200 ×2 contra server real (`GET / 200` ×2 en `iter-3-httpserver.log`). **TLS: sin evidencia aún en W2** (nettest ejercita HTTP plano; si no lo agrega, debe declararlo no-aplica-en-guest-shell con la entropía F5 como limitación, no darlo por hecho))
- W3 gráficos: EN CURSO (iter 3 en preparación, último error: — sin boot nuevo; `voff` 12:21:23 + edición `root_main.c` 12:22:47 tras ciclo2 OK-parcial)

### Snapshot 10 — 2026-12-12T12:25:54-03:00
- Procesos: `make`×2 + `cc1`×2 vivos (builds W1 `patchtest/` y W3); sin QEMU al verificar.
- W1 loader: EN CURSO (iter 4 verificación, último error: — builds en `loader-int/patchtest/` 12:25:46 aprox. tras boot3-final OK; aún sin entrega al proyecto)
- W2 red/TLS: EN CURSO (iter 4 PASS, último error: — `iter-4.log`: `NETTEST PASS` con epoll ya corregido (`epoll_wait=1 errno=0`), **y wget de BusyBox desde la shell guest** imprime el marcador `W2-NET-MARKER` con `wget-num-rc=0` (server real: `GET / HTTP/1.1 200` 12:24:01). DNS+HTTP desde shell guest: cumplido en sandbox. **TLS sigue sin evidencia en W2**)
- W3 gráficos: EN CURSO (iter 4, último error: `[vgpu] submit TIMEOUT … GET_DISPLAY_INFO failed` / `[gfx] virtio-gpu init result=4294967291 (FAILED - Bochs fallback…)` en ciclos 3-4 (`cycle3-virtio` 12:24, `cycle4-virtio2` 12:25) — la ventana se dibuja por **fallback VGA std/Bochs**, no por virtio-gpu; frames/GIF idénticos en tamaño a ciclo2. Editando `root_main.c` 12:25:43. Debe declararlo así en RESULT/GIF, no como virtio-gpu)
- Entregas en proyecto: solo este `SUPERVISOR.md` (ningún frente copió aún; todos activos en los últimos ~2 min → nadie ATASCADO)

### Snapshot 11 — 2026-12-12T12:27:58-03:00 (W1 verificado 12:28:34)
- W1 loader: **ENTREGADO (gate OK)** — entregó `src/dynamic-loader/seL4-integration/` (fuentes + `f2-dynld-integration.patch`, sin tocar `src/personality-dispatcher/`) y `evidence/final-vm2/loader/` (`qemu-loader-boot.log` final, boots 1-2, `build{1,2,3}.log`, `enosys-report.txt`, `RESULT.md`, `MANIFEST.txt`). Verificación del supervisor: sha256 kernel = `cfefdf28…` ✅, sha256 log final = `1b556449…` coincide con su tabla de hashes, 0 líneas `[enosys]` en el log copiado, banner+`exit_group(42)` en el log, relocs 161 total / 0 unsupported (residual DT_RELR/DTPMOD/TLSDESC solo en modo SELF_RELOC, declarado), ENOSYS residual por construcción listado (incl. `CLONE_THREAD`→ENOSYS). Incluye rebuild limpio vía patch aplicado a copia F2 (patchtest).
- W2 red/TLS: EN CURSO (iter 5 TLS, último error: —); tras DNS+HTTP PASS (iter4 con wget), inició frente TLS: `tlstest.c` 12:27:07, `bin/tlstest` 12:27:17, `webroot_tls/`, `logs/build-tls{0,1}.log` 12:27:36-47. Boots TLS por venir en el próximo snapshot.
- W3 gráficos: EN CURSO (iter 5, último error: `cycle5-virtio3` capturó el lado gpu0 virtio-gpu con frames casi negros (PNG 1.360 B, GIF 1.402 B) — ese ciclo NO es la ventana; sigue investigando virtio-gpu (`root_main.c` 12:27:52, build vivo). La ventana gate ya existe vía fallback Bochs en ciclos 2-4; la entrega debe usar esas tomas etiquetadas VGA/Bochs, no las gpu0 de ciclo5)

### Snapshot 12 — 2026-12-12T12:30:38-03:00 (verificado 12:30:43)
- Procesos: QEMU vivo (etime 01:44 — el boot halted de W2 iter-5 esperando timeout) + `make`.
- W1 loader: **ENTREGADO (gate OK)** (sin cambios; ver Snapshot 11)
- W2 red/TLS: EN CURSO (iter 5 TLS FAIL en boot, último error textual: `ERROR: can't add another cap, all 8192 (=2^CONFIG_ROOT_CNODE_SIZE_BITS) slots used` → `boot_sys failed … halting...` en `network-int/logs/iter-5.log` 12:28:54; el build TLS engordó `root-task.elf` de 6.010.024 B (iter4) a 12.204.016 B (`build-tls2.log`, OpenSSL enlazado en el dispatcher) y desborda el root CNode de 8192 slots. HTTPS server real quedó `READY 36559` esperando; el drive llegó a enviar comandos a un guest ya halted. Iter 1 de este error — no ATASCADO, pero es **el bloqueo técnico actual de W2-TLS**: desbloqueo sugerido si itera sin éxito: mover el cliente TLS al proceso guest `tlstest` (como hizo F5 en el PD) en vez de enlazar OpenSSL en el root-task del dispatcher, o reducir caps del root-task)
- W3 gráficos: EN CURSO→ENTREGA EN CURSO (iter 8, último error: — ciclo8-final-virtio aparentemente **resuelve virtio-gpu**: qemu `-vga none -device virtio-gpu-pci`, serial `[vgpu] GET_DISPLAY_INFO resp=1101 scanout0 1280x800 enabled=1` + `[gfx] virtio-gpu init result=0 (READY preferred driver)`, frames `target=gpu0` 1024×768 nonblack=100 % con diffs ya entre frame1→2. Copió entrega al proyecto 12:30:10-30: `src/graphics-app/seL4-integration/` (guest+dispatcher+`capture.py`+`build.sh`/`run.sh`+`dispatcher-integration.diff`) y `evidence/final-vm2/graphics/` (frames ciclo8 + subdir `bochs-fallback-cycle2/` + `gfx-sel4-demo.gif` 50.949 B). ⚠️ A verificar al leer su RESULT: que el GIF/etiqueta distinga ciclo8 (virtio-gpu vía gpu0) de las tomas Bochs fallback, y que la ventana de ciclo8 sea del guest (serial `GFXAPP_READY`) y no del probe del dispatcher. Aún sin `RESULT.md` en evidencia al snapshot)

### Snapshot 13 — 2026-12-12T12:32:51-03:00 (verificado 12:33:03)
- W1 loader: **ENTREGADO (gate OK)** (sin cambios)
- W2 red/TLS: EN CURSO (iter 6, último error textual TLS: `[net] TLS BLOCKED no FSGSBASE in CPUID (wrfsbase unavailable; OpenSSL needs %fs canary)` + `TLSTEST syscall9999=-1 errno=95` / `TLSTEST FAIL` en `iter-6.log` — el flag QEMU `-fsgsbase` del cpu F2 bloquea el canario `%fs` que OpenSSL necesita; iter-5 previo había muerto antes en boot por caps (8192) con el root-task TLS de 12,2 MB, pero **iter-6 ya booteó con ese mismo tamaño** y completó DNS+HTTP PASS + `wget http://10.0.2.2` rc=0 + `wget http://localhost` 200 (4 GET 200 en `iter-6-httpserver.log`, incl. 12:32:29). Desbloqueo concreto si sigue fallando: boot TLS con `+fsgsbase` en `-cpu` (así lo resolvió F5 con TCB falso+wrfsbase) o TCB falso en el guest; el cap-error de iter-5 no se repitió en iter-6. HTTPS server real `READY 45289` sigue sin recibir el ClientHello)
- W3 gráficos: **ENTREGADO con OBSERVACIÓN de etiquetado (gate técnico OK)** — RESULT en `src/graphics-app/seL4-integration/RESULT.md` (12:31:29) honesto en ciclos 1-8 y limitaciones; hashes de evidencia verificados por el supervisor (`gfx-sel4-demo.gif` sha `001478ff…`, frame-1 `92053636…`, coinciden con su RESULT) y serial entregado con init virtio-gpu completa (`GET_DISPLAY_INFO resp=1101`, `TRANSFER_TO_HOST_2D/RESOURCE_FLUSH resp=1100`, `virtio-gpu init result=0 READY`). Screendump frame-1 visto por el supervisor: ventana real del guest sobre fondo, 1024×768. ⚠️ **Defecto de etiqueta detectado**: dentro de la ventana se lee `driver: userspace Bochs VBE (seL4 root task)` — cadena **fija** `GFX_DRIVER_LABEL` en `guest/gfx_app_sel4.c:24` de la fase Bochs, no actualizada al pasar a virtio-gpu; y su RESULT (línea ~60) afirma que la ventana dice `driver: userspace virtio-gpu PCI…`, lo cual **no coincide con el frame entregado**. El transporte real del boot final sí fue virtio-gpu (QEMU `-vga none`, screendump `target=gpu0`, serial vgpu OK), así que el gate de screendump se cumple; pero el texto en ventana y esa frase del RESULT deben corregirse (re-capturar con label virtio-gpu o enmendar el RESULT) antes de presentar el GIF como evidencia virtio-gpu sin asteriscos. Nota menor: no hay copia de RESULT/MANIFEST dentro de `evidence/final-vm2/graphics/` (el RESULT vive en `seL4-integration/`)

### Snapshot 14 — 2026-12-12T12:35:17-03:00 (verificado 12:35:28)
- W1 loader: **ENTREGADO (gate OK)** (sin cambios)
- W3 gráficos: **ENTREGADO con OBSERVACIÓN de etiquetado** (sin cambios desde Snapshot 13; entrega completa en proyecto)
- W2 red/TLS: EN CURSO (iter 7, último error: `[net] TLS BLOCKED no FSGSBASE in CPUID (wrfsbase unavailable; OpenSSL needs %fs canary)` + `TLSTEST FAIL errno=95` — **mismo error en iter-6 e iter-7 (2 boots)**; iter-7 ya corrió con `-cpu …,+fsgsbase,…,level=13` (editado en `drive_net.py:28` 12:33:42, QEMU vivo al snapshot) y aun así el chequeo reporta sin FSGSBASE. DNS+HTTP PASS repetido en iter-7 (`NETTEST PASS`, wget IP y localhost 200 ×4 GET en server log). No ATASCADO todavía (<4 boots con el mismo error, actividad cada ~2 min), pero el desbloqueo obvio `+fsgsbase` ya no bastó: **pregunta concreta para el padre→W2**: ¿el chequeo lee el CPUID real del guest, un flag emulado por el dispatcher (¿handler syscall9999?), o el bit está enmascarado por el modelo Nehalem/kernel FSGSBase del first-build? Ruta alternativa probada en este proyecto: **W1 demostró que `arch_prctl(SET_FS)` del guest funciona vía dispatcher F2** (TLS de ld.so/glibc sobre seL4) — un `tlstest` enlazado con OpenSSL freestanding que fije el TCB/canario por `arch_prctl` (como el TCB falso de F5) en vez de exigir `wrfsbase` evadiría el chequeo. Si iter-8/9 repiten FSGSBASE sin cambiar de hipótesis, pasará a ATASCADO con esta evidencia)

### Snapshot 15 (final de la corrida de supervisión) — 2026-12-12T12:43:08-03:00
- Los tres frentes entregaron en el proyecto y ya no hay procesos QEMU/build vivos.
- W2 red/TLS: **ENTREGADO, TLS BLOQUEADO-declarado (no ATASCADO)**: entregó `src/network-tls/guest-integration/` (patch puente de sockets, `nettest.c`, `tlstest.c`, `drive_net.py`, `https_server.py`, `README.md`, `run_qemu_net.sh`) y `evidence/final-vm2/network/` (`RESULT.md`, `serial-final.log`, logs de servers). Verificado: `serial-final.log` sha256 `5499fd3d…` == log iter-9 del sandbox. Su RESULT declara con causa exacta el bloqueo TLS: kernel first-build con `CONFIG_FSGSBASE_MSR=1` y `CONFIG_FSGSBASE_INST` disabled → `wrfsbase` da `#UD` (excepción 0x6) y mata el hilo `rootserver`; TCG tampoco reporta CPUID.7 EBX[9] en los modelos probados (boots 6-8 con gate limpio errno 95; boot 9 sin gate capturó el `#UD`). Entropía demo heredada de F5 (`rdtsc`+xorshift, tiempo fijo) declarada no apta para claves reales. Evolución del bloqueo en esta supervisión: iter5 caps 8192 (resuelto reduciendo arena OpenSSL) → iter6-8 gate FSGSBASE (3 boots mismo error, con `+fsgsbase`/`qemu64` ya intentados) → iter9 cambió de hipótesis, retiró el gate y capturó el `#UD` exacto, cerrando con declaración honesta. Por eso **no** se marca ATASCADO: hubo progreso diagnóstico y entrega dentro de la corrida. DNS por red lo prueba `nettest` (query UDP al puente emulador que resuelve vía F5 contra slirp 10.0.2.3:53); el `wget http://localhost` resolvió vía `/etc/hosts` del rootfs — ambos declarados en su RESULT.
- Transversal verificado al cierre: kernel booteado en los 3 frentes = `cfefdf28…` (re-hasheado 12:43:08); `src/personality-dispatcher/` original intacto (todos los mtimes 11:54:34, los frentes trabajaron sobre copias en sus sandboxes); ningún mock presentado como VM real (puentes/emulaciones declarados: DNS-emu de W2, `/dev/fb0` emulado + driver en root-task de W3, andamiaje QEMU declarado por los tres). Único asterisco de honestidad: la etiqueta de driver dentro de la ventana W3 (ver Snapshot 13).

## Cierre / tabla final de gates

| Gate | W1 loader | W2 red/TLS | W3 gráficos | Transversal (kernel prístino / sin mocks) |
|---|---|---|---|---|
| Hello/guest sobre seL4 sin Linux | ✅ **OK** — `hello_dyn` banner + `exit_group(42)` (+`uname_dyn` 7, `hello_nopie` 43), 0 ENOSYS ejercidos, relocs 161/0 unsupported, residuales listados | — | — | ✅ kernel `cfefdf28…` en los 3 boots finales |
| DNS + HTTP 200 contra host local | — | ✅ **OK** — DNS real (nettest vía puente) + HTTP 200 (nettest 2 rondas + BusyBox `wget` IP y `localhost`, rc=0) vs `http.server` real | — | ✅ servidor real en host (logs de server en evidencia) |
| TLS 200 (entropía declarada) | — | ❌ **BLOQUEADO-declarado** — `#UD` en `wrfsbase`: kernel `FSGSBASE_MSR` sin `FSGSBASE_INST`; entropía demo F5 declarada no productiva. Código enlazado (`syscall9999`), no funcional en guest | — | ⚠️ no se vendió TLS como OK en ninguna parte |
| Screendump no-negro + GIF honesto | — | — | ✅ **OK con observación** — ventana guest 1024×768 nonblack 100 % vía virtio-gpu userspace (`-vga none`, screendump gpu0, diff 24,8 %), GIF `gfx-sel4-demo.gif` (sha verificado). ⚠️ El texto *dentro* de la ventana dice “Bochs VBE” (label fija de la fase fallback) y el RESULT de W3 lo cita mal: corregir label o enmendar esa frase antes de difundir el GIF como “virtio-gpu” sin asterisco | ✅ GIF de tomas seL4 reales (no el de harness F6), fallback Bochs guardado aparte y etiquetado |
| Estado | **ENTREGADO** | **ENTREGADO (TLS bloqueado-declarado)** | **ENTREGADO (obs. de etiqueta)** | **OK** salvo asterisco W3 |

**¿Alguno ATASCADO? No.** Ningún frente quedó ≥15 min sin tocar archivos/procesos ni repitió el mismo error ≥4 boots sin cambiar de hipótesis: W2 llegó a 3 boots con el mismo gate FSGSBASE (iter6-8) pero el iter9 cambió el enfoque, capturó la causa exacta y entregó la declaración; el bloqueo TLS remanente es de configuración de kernel (FSGSBASE), no de parálisis del trabajador. Queda como trabajo futuro explícito (sugerido por el propio W2): handshake en hilo worker con `FS_BASE` por `TCBWriteRegisters` (vía MSR, soportada por este kernel) o TLS en el binario guest vía `arch_prctl` (probado por W1 para ld.so) — decisión del padre, no bloquea la integración DNS/HTTP.

### Recomendación de integración (orden W1 → W2 → W3)

Integrar/presentar en este orden, porque cada capa se apoya en la anterior (W1 prueba el spawn dinámico sobre F2; W2 reutiliza ese dispatcher con puente de sockets; W3 reutiliza el dispatcher con driver gráfico en root-task). Ojo: son **tres imágenes root-task alternativas** (cada frente parte de su copia modificada de F2), no una única imagen fusionada — presentarlas como tres boots demostrativos, no como un solo sistema con loader+red+GPU a la vez.

Comandos de boot final para dar al usuario (los de cada RESULT entregado; rutas tal cual):

```bash
# W1 — loader dinámico (banner + exit 42, 0 ENOSYS)
make -C src/dynamic-loader/seL4-integration ROOTFS=/tmp/opencode/sel4-direct5/loader-int/work/rootfs
python3 src/dynamic-loader/seL4-integration/src/drive_pty.py qemu-loader-boot.log

# W2 — red desde la shell guest (DNS + HTTP 200; el modo tls documenta el bloqueo #UD esperado)
bash src/network-tls/guest-integration/run_qemu_net.sh http

# W3 — ventana sobre seL4 (virtio-gpu; screendump + GIF en evidence/final-vm2/graphics/)
bash src/graphics-app/seL4-integration/run.sh
```

Kernel para los tres: `sel4-linux-integration/first-build/kernel-x86_64-pc99` (sha256 `cfefdf28aa1bb247…`, sin parches — el parche histórico `patches/kernel-driver/` no interviene en esta ruta). Pendiente menor sugerido al padre antes de difundir: corregir la etiqueta `GFX_DRIVER_LABEL` de W3 a virtio-gpu y re-capturar, o anotar el asterisco junto al GIF.
