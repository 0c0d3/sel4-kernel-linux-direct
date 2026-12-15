# SUPERVISOR — Frentes Firefox sobre seL4 (final-vm4)

Supervisor: sesión S (solo lectura). **No compilo, no booteo QEMU, no modifico sandboxes ni código.**
Ventana de supervisión: 2026-12-12T13:35-03:00 → ~14:20-03:00 (snapshots ~cada 3 min).
Sandbox auditado: `/tmp/opencode/sel4-direct7/`.
Entregas esperadas (según encargo del padre):
- `src/firefox-bringup/mmap/` + `evidence/final-vm4/mmap/` (ff-mmap)
- `src/firefox-bringup/fs/` + `evidence/final-vm4/fs/` (ff-fs)
- `src/firefox-bringup/threads/` + `evidence/final-vm4/threads/` (ff-threads)
- `src/fusion-image-tls/` + `evidence/final-vm4/fusion-tls/` (fusion-tls)
- Transversal: este `SUPERVISOR.md` + kernel prístino `cfefdf28…` + entregas viejas intactas.

## Línea base verificada (previa al monitoreo, 13:36-03:00)

| Ítem | Valor medido | Cómo |
|---|---|---|
| Kernel prístino | `sel4-linux-integration/first-build/kernel-x86_64-pc99`, **sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`**, 1.166.352 B, mtime 2026-12-08 11:12 | `sha256sum`; coincide con `evidence/final-vm/MANIFEST.txt` |
| Entregas viejas | 238 archivos en `src/{personality-dispatcher,dynamic-loader,network-tls,graphics-app,fusion-image}` + `evidence/{final-vm,final-vm2,final-vm3,final-verify}`; manifiesto agregado sha256 **`1e75014469ac783b1e4042288ee3f8ee45314b1872c4364108b19847f2392046`** guardado en `/tmp/opencode/sel4-supervisor7/baseline-sha256.txt` | `sha256sum` por archivo |
| Sandbox `sel4-direct7` | Creado 13:35:35. Al inicio solo `ff-mmap/` (semilla + `work/rootfs/` copiado) y `ff-threads/` (solo semilla, sin `work/`). **`ff-fs/` y `fusion-tls/` ausentes.** | `find/stat` |
| Procesos | Sin QEMU, sin make/gcc. Solo un `http.server` viejo (PID 1497192, `/tmp/opencode/sel4-direct6/fusion/webroot`, desde 12:51) ajeno a estos frentes. | `ps` |
| Estado Firefox previo | `evidence/final-vm3/firefox/RESULT.md`: Firefox **no corre**; primer bloqueo `libm.so.6: failed to map segment from shared object`, exit 127, 0 ENOSYS/VMFault. | lectura |

## Tabla de gates

| Frente | Gate 1 | Gate 2 | Gate 3 | Estado actual |
|---|---|---|---|---|
| **ff-mmap** | ¿error `libm… failed to map segment` eliminado? | ¿`hello_dyn` exit **42** en el mismo boot? | ¿aparece un **nuevo** error distinto (documentado)? | ⏳ EN CURSO — sandbox con rootfs Firefox stageado, sin build/boot aún |
| **ff-fs** | ¿disco **virtio-blk** leído desde guest? | ¿`libxul.so` / `dependentlibs.list` presentes y verificados (hash/tamaño)? | ¿rootfs file-backed reproducible? | ⏳ SIN SANDBOX al inicio |
| **ff-threads** | ¿`PTHREAD_OK` (clone/CLONE_THREAD/futex) en guest? | Si no: ¿stub documentado con ENOSYS honesto? | ¿sin regresión en shell? | ⏳ EN CURSO — solo semilla, sin `work/` |
| **fusion-tls** | ¿TLS **200** dentro de la imagen de fusión? | ¿qué se sacrificó (cnode/graphics/net) y está declarado? | ¿misma imagen con ALL_PASS? | ⏳ SIN SANDBOX al inicio |
| **Transversal** | kernel booteado == `cfefdf28…` | entregas viejas sin drift (hash) | sin mocks/GIFs prematuros; sin QEMU huérfanos | ✅ base OK; se revalida cada snapshot |

Criterio de **ATASCADO**: >15 min sin tocar archivos del frente, **o** ≥4 boots con el mismo error sin cambio de hipótesis. Se anotará la pregunta de desbloqueo para el padre.

---

## Snapshot 0 — 2026-12-12T13:37:10-03:00

- **ff-mmap**: EN CURSO. Sandbox creado 13:35. `work/rootfs/` (24 archivos, 12 MB) con `firefox-bin`, stub `firefox`, `dependentlibs.list`, `libm.so.6` (952.616 B), `libstdc++`, `libgcc_s`, `libpthread`, `libdl`, `libc`, `ld-linux`; sin `libxul.so`. Aún sin `logs/`, sin build, sin boot. No hay evidencia nueva del gate.
- **ff-fs**: SIN SANDBOX. No existe `/tmp/opencode/sel4-direct7/ff-fs/` ni entrega `src/firefox-bringup/fs/`.
- **ff-threads**: EN CURSO (sin actividad). Solo semilla (`Makefile`, `src/`, `guest/`, README) con mtimes preservados 12:10-12:26; sin `work/`, sin logs.
- **fusion-tls**: SIN SANDBOX. No existe `fusion-tls/` ni `src/fusion-image-tls/`.
- **Transversal**: kernel `cfefdf28…` intacto ✅. Entregas viejas: 238/238 archivos sin cambios ✅. Sin QEMU vivo. Sin GIFs nuevos (los 2 GIF de `final-vm3` son previos: graphics-label 12:49, firefox 13:14). Sin mock markers. `evidence/final-vm4/` no existía; creado por este supervisor solo para este informe.
- **Nota**: los mtimes internos del rootfs copiado son viejos (08:11-12:49) por `cp -a`; la actividad real del frente se fecha por creación de `work/` (13:35) y por logs/builds futuros.

## Snapshot 1 — 2026-12-12T13:40:22-03:00

- **ff-mmap**: EN CURSO — **baseline reproducido**, no aún un fix. Build 13:38:33 (`out/root-task.elf` 12.271.248 B, sha256 `21608e2b…`, kernel `cfefdf28…` en `out/MANIFEST.txt`). Boot QEMU vivo (PID 1526415, desde ~13:38:46). En el log `logs/qemu-baseline.log`:
  - `hello_dyn` OK: `status_hello=42` (stdout driver, 13:39:55).
  - Firefox preload OK: `[dynld-sel4] RESULT pid=4 … objs=8 errors=0` (línea 18945).
  - **Mismo error de siempre**: línea 23112 `libm.so.6: failed to map segment from shared object`; línea 23116 `exit_group(127)`; 0 `[enosys]`.
  - Conclusión parcial: el frente arrancó reproduciendo el fallo; todavía no hay evidencia de fix ni de nuevo error.
- **ff-threads**: EN CURSO — creó `work/ptest.c` y binario **host** `work/ptest` (13:37:54). El binario compila y en host da `PTHREAD_OK 4 400000 100`, pero **eso es control host glibc, NO gate seL4**. Sin build guest, sin boot, sin logs todavía.
- **ff-fs**: SIN SANDBOX (sigue ausente a las 13:40).
- **fusion-tls**: SIN SANDBOX (sigue ausente a las 13:40).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 archivos viejos sin drift ✅; 1 QEMU activo **legítimo del ff-mmap** (no huérfano); sin GIFs nuevos; sin mocks. `evidence/final-vm4/` solo contiene este informe.
- **Alerta temprana**: a 5 min del lanzamiento, 2 de 4 frentes no tienen sandbox ni actividad. No es ATASCADO aún (umbral 15 min), pero se vigila.

## Snapshot 2 — 2026-12-12T13:43:35-03:00

- **ff-mmap**: EN CURSO — mismo boot baseline (QEMU PID 1526415, 289 s, 101 % CPU). Log congelado desde 13:39:59 (4.452.046 B) porque el driver espera hasta 300 s un patrón que no llegará (`firefox-bin` ya salió 127); **no es QEMU huérfano**, es espera del driver. Sin fix ni boot nuevo todavía.
- **ff-fs**: **aparece sandbox** 13:40. Actividad 13:42:57-13:43:27 sobre `src/root_main.c` (123.989 B) y `src/syscall_core.{c,h}`. Sin build, sin boot, sin logs/evidencia. No se puede afirmar aún virtio-blk ni libxul.
- **ff-threads**: EN CURSO — **baseline real ejecutado**. Build 13:42:22 (`ff-threads-baseline/out/root-task.elf` 9.567.320 B, `MANIFEST.txt` 13:42:22; kernel `cfefdf28…`). Boot QEMU vivo desde ~13:42:46. Evidencia del fallo actual en `work/logs/qemu-baseline.log`:
  - `hello_dyn` OK: `[disp] pid=3 exit_group(42)` (línea 9861).
  - `[enosys] pid=4 exe=/bin/pthread_test nr=435 (clone3) count=1` (línea 24865) → `[disp] clone flags=3d0f00 not supported pid=4 -> ENOSYS` (24869) y `nr=56 (clone)` también ENOSYS (24870); `PTHREAD_CREATE_FAIL idx=0 rc=38` (24883); `exit_group(2)`.
  - Luego `clone3_direct` (pid=5) dispara flood `Untyped Retype: Insufficient memory` (cola del log) — segundo bloqueo a documentar.
  - **Gate PTHREAD todavía NO**: baseline falla con ENOSYS, como se esperaba; aún no hay hipótesis/fix publicados.
- **fusion-tls**: **aparece sandbox** 13:41. `proj-src/` (41 archivos) copiado de la fusión; ediciones 13:43:12-22 en `Makefile` y `src/root_main.c`. Sin build/boot/evidencia.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 viejos sin drift ✅; 3 QEMU activos, todos con driver vivo (mmap, threads; ninguno huérfano); sin GIFs nuevos; sin mocks por nombre.

## Reanudación de la supervisión (S2) — 2026-12-12T14:49-03:00

La sesión previa cortó a las 13:46 (snapshots 00-03 en `/tmp/opencode/sel4-supervisor7/`, no volcados al informe). Este supervisor retoma a las 14:39. Hueco 13:43→14:43 reconstruido de artefactos persistidos (no inventado):

| Frente | Qué pasó en el hueco | Evidencia |
|---|---|---|
| ff-mmap | Cerrado: primer bloqueo `libm… failed to map segment` eliminado; nuevo terminal `MOZ_CRASH(Failed to create process uptime thread.)` | `evidence/final-vm4/mmap/RESULT.md` (14:01) |
| ff-fs | Cerrado: virtio-blk userspace leyó `libxul.so` (191.973.944 B) desde disco y verificó SHA-256 | `evidence/final-vm4/fs/RESULT.md` (14:30) |
| ff-threads | Baseline 13:42; ciclos 1-5 entre 14:19 y 14:35; entrega 14:41-14:43 | `evidence/final-vm4/threads/` |
| fusion-tls | Ciclos 1-5 entre 14:08 y 14:42 (cycle5) | `/tmp/opencode/sel4-direct7/fusion-tls/cycles/` |
| ff-dynlib | Sandbox sembrado 14:40:55 por copia de `ff-mmap` (mtimes viejos preservados) | `stat` ctime de `/tmp/opencode/sel4-direct7/ff-dynlib` |

### Tabla de gates (al 14:49)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| ff-threads | ¿PTHREAD_OK en guest? | ✅ SÍ | `threads/logs/qemu-threads-4-full.log:10420` `PTHREAD_OK 4 400000`; `qemu-threads-5-static-futex.log:4765` `PTHREAD_OK 4 400000` (glibc estática) |
| ff-threads | ¿stub documentado? | ✅ No es stub; límites documentados | `threads/RESULT.md` (cada hilo = TCB seL4 propio, mismo VSpace); tabla de límites en `src/firefox-bringup/threads/README.md` |
| ff-threads | ¿nuevo error exacto? | ⚠️ Ninguno nuevo de gate; persiste el spam `Untyped Retype: Insufficient memory` (30.367 líneas en baseline W1; 15.853 boot4; 15.934 boot5) | `qemu-threads-5-static-futex.log:18363`; ya presente en `qemu-baseline.log` |
| fusion-tls | ¿TLS 200 en la fusión? | ✅ SÍ | `cycles/cycle5/qemu-boot.log:28354` `TLS result status=200 blen=132`; `:28370` `TLSTEST status=200 marker=1`; `:28374` `TLSTEST PASS` |
| fusion-tls | ¿qué subsistema se sacrificó? | ⚠️ gfx bajo presión de cnode (con TLS activo) | `cycle5/qemu-boot.log:40109` `GFXAPP: shadow alloc failed`; `:40117` `hw=8192 … remaining=0`; en cycle3 sí hubo `GFXAPP_READY` (`:21152`) con arena TLS de 2 MiB |
| fusion-tls | presupuesto cnode antes/después | Antes (final-vm3, TLS off): `cnode_bits=13 empty=[3741,8192)` = 4451 libres. Después (cycle5): `cnode_bits=13 empty=[4797,8192)` = 3395 libres; post-TLS `remaining=690` | `evidence/final-vm3/fusion/qemu-fusion-boot.log:50`; `cycle5/qemu-boot.log:50,28356` |
| ff-dynlib | ¿libxul mapeado desde disco sin "failed to map segment"? | ⏳ sin evidencia | Sandbox sembrado 14:40:55; sin build ni boot aún |
| ff-dynlib | ¿hello_dyn 42? | ⏳ sin evidencia | Ídem |
| ff-dynlib | ¿nuevo terminal (threads/XPCOM)? | ⏳ sin evidencia | Ídem |
| Transversal | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 14:40 → `cfefdf28aa1bb247…` |
| Transversal | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c /tmp/opencode/sel4-supervisor7/baseline-sha256.txt` (14:42) |
| Transversal | sin mocks/GIF prematuros; sin QEMU huérfanos; disco | ✅ Sin GIF nuevos (último 11:57); sin marcadores mock/fake en la evidencia; QEMU legítimo de fusion cycle5 y 0 al terminar; 28 G libres (75 %) | `pgrep -af qemu-system`, `df -h`, `find -name '*.gif'` |

**ATASCADO:** ninguno al 14:49. `ff-dynlib` lleva 8 min desde su siembra (umbral 15 min → revisar a las 14:56). `fusion-tls` acumula 2 boots con el mismo fallo de gfx (cycle4, cycle5); umbral 4.

## Snapshot 4 — 2026-12-12T14:54-03:00

- **ff-threads**: ENTREGADO (14:41-14:43), sin actividad nueva. Gates cumplidos: `PTHREAD_OK 4 400000` dinámico y estático, `CLONE3_OK tid=104 ctid=104`, `FUTEX_MULTI_OK 3`; `[enosys]`=0 en los logs finales (`qemu-threads-3/4/5`). No es stub. Riesgo residual: spam `Untyped Retype` (ya presente en baseline). **Veredicto: OK** (límites documentados).
- **fusion-tls**: ENTREGADO (14:46-14:52) y **ALL_PASS** reproducido en `cycles/cycle6` y `final-repro`: `final-repro/run.log:137-138` `ALL_PASS: True`; TLS 200 en `final-repro/qemu-fusion-tls-boot.log:28353`; `GFXAPP_READY` `:37961` (dibujo directo sin shadow, `:37943`); pico de cnode `[slots] after-teardown hw=7654 … remaining=538` `:38393`. El gfx ya no falla: el presupuesto se pagó con recortes declarados (arena 6→3 MiB, `MAX_PROC 12→6`, `MAX_PAGES 8192→4096`, backing vgpu diferido, gfx sin shadow) según `src/fusion-image-tls/README.md`. **Pendiente**: `evidence/final-vm4/fusion-tls/RESULT.md` aún no existe (el README lo referencia).
- **ff-dynlib**: **SIN ACTIVIDAD** desde la siembra 14:40:55 (14 min al cierre). Sin build, sin boot, sin entrega (`src/firefox-bringup/dynlib/` y `evidence/final-vm4/dynlib/` ausentes). Cruza el umbral de 15 min a las ~14:56.
- **ff-bpf** (nuevo frente, anunciado 14:53): **SIN SANDBOX / SIN ENTREGA**. No existe `/tmp/opencode/sel4-direct7/ff-bpf`, ni `src/firefox-bringup/bpf/`, ni `evidence/final-vm4/bpf/`. Sin evidencia de `SECCOMP_A_OK/B_OK/C_OK/INVALID_OK`, SIGSYS ni EINVAL.
- **Transversal**: kernel `cfefdf28…` intacto ✅; entregas previas 238/238 OK a las 14:54 ✅; 0 QEMU vivo ahora (ciclo6/final-repro terminaron) y ninguno huérfano; sin GIF nuevos; disco 28 G libres (75 %).

**ATASCADO:** `ff-dynlib` es candidato a ATASCADO a las 14:56 si no toca archivos. `fusion-tls` acumuló 2 boots fallidos de gfx (cycle4-5) pero cambió de hipótesis y cerró en cycle6 (ALL_PASS); no aplica. `ff-bpf` recién anunciado (0 min).

## Snapshot 5 — 2026-12-12T14:58-03:00

- **ff-dynlib**: 🔴 **ATASCADO** (criterio de inactividad). Sandbox sembrado 14:40:55 (copia de `ff-mmap`) y **ningún archivo tocado en 17 min**; sin build, sin boot, sin entrega (`src/firefox-bringup/dynlib/` y `evidence/final-vm4/dynlib/` ausentes). **Pregunta de desbloqueo para el padre:** ¿el subagente ff-dynlib sigue vivo? No hay actividad desde la siembra; ¿relanzarlo o reasignar el frente?
- **ff-bpf**: ARRANCÓ. Sandbox creado 14:56 (sembrado del árbol ff-threads con `ff-threads.patch` 14:43). Build baseline 14:56:27 (`out/root-task.elf` 9.588.336 B, `MANIFEST.txt` 14:56:28). Aún sin boot, sin logs y sin entrega (`src/firefox-bringup/bpf/`, `evidence/final-vm4/bpf/` ausentes). Gates `SECCOMP_A_OK/B_OK/C_OK/INVALID_OK`, SIGSYS y EINVAL: sin evidencia todavía.
- **fusion-tls**: ✅ **ENTREGADO COMPLETO** (14:46-14:55): `src/fusion-image-tls/` + `evidence/final-vm4/fusion-tls/{RESULT.md,MANIFEST.txt,cycles,final-repro,hostprobe}`. RESULT.md (14:55) declara **ningún subsistema sacrificado** en la config final; pico 7654/8192 (538 libres); `ALL_PASS: True` reproducido desde el árbol entregable. Sandbox sin actividad nueva desde 14:52.
- **ff-threads**: ✅ ENTREGADO y sin actividad nueva.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 entregas previas OK a las 14:54 ✅; 0 QEMU vivo; sin GIF nuevos; disco 28 G libres (75 %).

**ATASCADO:** `ff-dynlib` (desde ~14:56). `ff-bpf` lleva 2 min (umbral 15). `fusion-tls` y `ff-threads` cerrados.

## Snapshot 6 — 2026-12-12T15:01-03:00

- **ff-dynlib**: **REACTIVADO** a las 14:57:53 (el ATASCADO del snapshot 5 queda levantado). Ediciones 14:57-15:01 en `dispatcher/src/`: `ff_fs.h` (2.810 B, 14:57), `syscall_core.h` (7.940 B, 14:59), `syscall_core.c` (101.983 B, 15:00), `root_main.c` (68.269 B, 15:01). Aún sin build, sin boot y sin entrega. Los gates (libxul desde disco, `hello_dyn 42`, nuevo terminal) siguen sin evidencia.
- **ff-bpf**: sin actividad nueva desde el build baseline 14:56:27 (4,5 min). Sin boot, sin logs, sin entrega. Gates pendientes.
- **ff-threads** / **fusion-tls**: cerrados y entregados, sin actividad.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅ (último chequeo 14:54); 0 QEMU vivo; sin GIF nuevos; disco 28 G.

**ATASCADO:** ninguno. `ff-bpf` es el próximo candidato si no toca archivos antes de ~15:11.

## Snapshot 7 — 2026-12-12T15:05-03:00

- **ff-dynlib**: EN CURSO activo. Nuevo material 15:04: `block_fffs.c` (20.261 B, driver virtio-blk de ff-fs portado), `gen_ramfs.py` (8.912 B), `root_main.c` (89.486 B, creció) y build iniciado 15:04:32 (`build/dynld_adapter.o`). Todavía sin boot ni entrega; gates pendientes.
- **ff-bpf**: sin actividad desde 14:56:27 (8 min). Sin boot/logs/entrega. Umbral de ATASCADO a las ~15:11.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅; 0 QEMU vivo; sin GIF nuevos; disco 28 G.

## Snapshot 8 — 2026-12-12T15:08-03:00

- **ff-dynlib**: primer boot del port ff-fs completado 15:07 (`logs/boot1-fffs-port.log`, QEMU ya salió). Evidencia:
  - Disco FFFS servido al guest: `[fffs] image header magic=FFFSIMG1 version=1 entry_size=512 count=134 … size=387682304` (línea 56) y `status after DRIVER_OK=07` (línea 54).
  - **`hello_dyn` 42**: `[disp] pid=3 exit_group(42) exe=/bin/hello_dyn` (línea 514) y `status_hello=42` (línea 678).
  - `libxul.so` visible desde disco: `-rw-r--r-- … 191973944 … /usr/lib/firefox/libxul.so` (línea 1193); `dependentlibs.list` 189 B (línea 1186); `libxul.so` (línea 1582).
  - **Gate de mmap file-backed aún NO ejercitado**: no hubo preload de Firefox en este boot, por lo que no aparece `failed to map segment` (tampoco un mapeo exitoso de libxul desde disco que lo demuestre). Nuevo terminal (threads/XPCOM) no alcanzado.
- **ff-bpf**: sin actividad desde 14:56:27 (12 min). Sin boot/logs/entrega. Candidato a ATASCADO a las ~15:11.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅; 0 QEMU vivo tras boot1; sin GIF nuevos; disco 28 G.

## Snapshot 9 — 2026-12-12T15:12-03:00

- **ff-bpf**: 🔴 **ATASCADO** (criterio de inactividad: 15 min sin tocar archivos, último 14:56:28). Solo hay sandbox sembrado + build baseline; sin boot, sin logs, sin entrega. **Pregunta de desbloqueo para el padre:** ¿el subagente ff-bpf sigue vivo? ¿Relanzarlo o reasignar el frente?
- **ff-dynlib**: EN CURSO activo, justo en el gate de mmap file-backed: `block_mmap.c` nuevo 15:09:28 (5.349 B), ediciones 15:09-15:11 en `syscall_core.h/.c` y `root_main.c` (95.460 B), rebuild 15:11:38 (`root_main.o` 61.024 B). Sin nuevo boot aún.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅; 0 QEMU vivo; sin GIF nuevos; disco 28 G.

## Snapshot 10 — 2026-12-12T15:16-03:00

- **ff-bpf**: 🔴 ATASCADO (19 min sin tocar archivos). Sin cambios.
- **ff-dynlib**: EN CURSO; 3 boots desde el snapshot anterior, aún sin cumplir el gate de mmap file-backed:
  - boot1 `boot1-fffs-port.log` (15:07): FFFS READY, `hello_dyn` 42, `stat` de libxul OK.
  - boot2 `boot2-filemmap-firefox.log` (15:12): FFFS `READY … entries=134 image=387682304` (línea 64); `firefox-bin` llega a `exec dynamic OK` (1258) **sin** `failed to map segment`, pero el preload mínimo deja 161 relocs sin resolver (incluido `mmap`, línea 1157) y termina en `VMFault pid=4 ip=1005dc19 addr=0` (1544). No demuestra libxul mapeado desde disco.
  - boot3 `boot3-ldso-list-libxul.log` (15:14): intento de cargar `ld-linux` como main → `FAIL … rc=4294967291 (no PT_INTERP) detail=LD_SO mode but no PT_INTERP interpreter loaded errors=1` (1163).
  - Rebuild 15:14:34 (`out/root-task.elf` 12.287.640 B). Nuevo terminal (threads/XPCOM) aún no alcanzado.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅; 0 QEMU vivo; sin GIF nuevos; disco 28 G.

## Snapshot 11 — 2026-12-12T15:20-03:00

- **ff-bpf**: **REACTIVADO** 15:17:26 (el ATASCADO del snapshot 10 queda levantado). Editó `src/syscall_core.h` (9.070 B). Sin boot, sin logs y sin entrega todavía.
- **ff-dynlib**: EN CURSO; dos boots más (4 y 5), el gate de mmap file-backed sigue abierto:
  - boot4 `boot4-ldso-preload-trace-libxul.log` (15:15): primer `hello_dyn` 42 (646), pero el segundo exec dinámico muere con `/bin/hello_dyn: error while loading shared libraries: libcairo-gobject.so.2: failed to map segment from shared object` (3020) → exit 127.
  - boot5 `boot5-ldso-preload-trace-libxul-2.log` (15:17): aparecen muchos mapeos file-backed desde disco `[disp] filemap mmap pid=4 a=… n=171…183`; el error viejo cambia a uno **nuevo**: `cannot allocate symbol search list: Cannot allocate memory` (3404) → exit 127. Es avance de hipótesis, no gate cumplido.
  - Rebuild 15:16:52 (`out/root-task.elf` 12.287.640 B). Sin terminal de threads/XPCOM aún.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅; 0 QEMU vivo; sin GIF nuevos; disco 28 G libres (76 %).

## Snapshot 12 — 2026-12-12T15:24-03:00

- **ff-bpf**: EN CURSO activo. Ediciones 15:20-15:21 en `src/syscall_core.c` (118.083 B) y `src/root_main.c` (77.773 B); rebuild 15:22:03 (`out/root-task.elf` 9.592.888 B). Sin boot, sin logs, sin entrega todavía.
- **ff-dynlib**: EN CURSO activo, con 1 QEMU legítimo vivo (PID 1579964; kernel prístino; disco `/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img` read-only). boot6 `boot6-ldso-preload-trace-lazy-anon.log` (15:20): 4 `VMFault` lazy-anon resueltos por demanda y luego un bucle de `nr=202` (futex) de `pid=3` sin marcador de cierre. Nuevo material 15:22-15:23: `fsmap.c` (2.244 B), guest `rootfs/bin/fsmap` (820.824 B) y `gen_ramfs.py` (8.951 B) → ciclo siguiente en curso. Sin entrega todavía.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal**: kernel `cfefdf28…` intacto ✅; 238/238 previas OK ✅; 1 QEMU vivo legítimo (ff-dynlib), sin huérfanos; sin GIF nuevos; disco 28 G libres (76 %).

## Snapshot 13 (cierre) — 2026-12-12T15:30-03:00

- **ff-dynlib**: EN CURSO. QEMU vivo legítimo (PID 1579964, padre `drive_dynlib.py` PID 1579963, `timeout 900`): boot6 corriendo `LD_LIBRARY_PATH=/usr/lib/firefox:/lib/x86_64-linux-gnu LD_PRELOAD=/usr/lib/firefox/libxul.so LD_TRACE_LOADED_OBJECTS=1 /bin/hello_dyn` (equivalente a `ldd libxul`). Rebuild 15:27:34 (`out/root-task.elf` 13.111.048 B). Sin entrega todavía.
- **ff-bpf**: EN CURSO. Primer boot 15:26-15:27 (`work/logs/bpf-boot-1.log`): filtros inválidos → EINVAL + `SECCOMP_INVALID_OK` (4251); acciones reales ERRNO, `KILL_PROCESS -> SIGSYS` (10141), `KILL_THREAD -> SIGSYS` (11832), `TRAP -> SIGSYS` (13747), LOG permitido (13765), `SECCOMP_ALL_DONE` (15879). **No aparecen los marcadores `SECCOMP_A_OK`/`B_OK`/`C_OK`** en este boot (solo `INVALID_OK` y `ALL_DONE`). Sin entrega.
- **ff-threads** / **fusion-tls**: cerrados y entregados.
- **Transversal final**: kernel `cfefdf28aa1bb247…04fdf50a` intacto ✅; 238/238 entregas previas OK ✅; 1 QEMU vivo legítimo (ff-dynlib) sin huérfanos; sin GIF/PNG nuevos desde 13:35 ✅; disco 28 G libres (76 %).

---

## Veredicto final

| Frente | Veredicto | Evidencia principal | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-threads** | ✅ **OK** | `threads/logs/qemu-threads-4-full.log:10420` `PTHREAD_OK 4 400000` · `:13432` `CLONE3_OK tid=104 ctid=104` · `qemu-threads-5-static-futex.log:4765` `PTHREAD_OK 4 400000` · `:14198` `FUTEX_MULTI_OK 3` · `[enosys]`=0 en los 3 logs finales · patch entregado `5a3f2e05…` | Spam `Untyped Retype: Insufficient memory` (ya en baseline: 30.367 líneas); futex sin timeout/requeue/PI; `seccomp` era stub sin BPF (lo cubre ff-bpf); `execve` multi-hilo no mata hilos; señales sin entrega real | Integrar este árbol con ff-bpf y la imagen de fusión |
| **fusion-tls** | ✅ **OK** | `fusion-tls/RESULT.md` (14:55) · `final-repro/run.log:137-138` `ALL_PASS: True` · `final-repro/qemu-fusion-tls-boot.log:28353` TLS status=200 · `:37961` `GFXAPP_READY` · `:38393` pico cnode `hw=7654 … remaining=538` | Margen de cnode 538/8192; `MAX_PROC=6`, `MAX_PAGES=4096`; entropía TLS demo no apta para claves reales; TCP F5 sin retransmisión; mprotect no-op | Usar esta imagen como base de integración; vigilar el presupuesto al sumar BPF/threads |
| **ff-dynlib** | ⏳ **EN CURSO / BLOQUEADO en su gate** | boot1 `boot1-fffs-port.log:514` hello_dyn 42 · `:1193` libxul 191.973.944 B desde FFFS · boot5 `boot5-ldso-preload-trace-libxul-2.log` `[disp] filemap mmap … n=171…183` + nuevo error `cannot allocate symbol search list: Cannot allocate memory` `:3404` · boot4 `:3020` `libcairo-gobject.so.2: failed to map segment` · boot6 en curso (LD_PRELOAD libxul + LD_TRACE_LOADED_OBJECTS) | El error original `failed to map segment` reaparece en otra lib (boot4) y muta a ENOMEM de ld.so (boot5); boot6 muestra bucle de futex; sin entrega en `src/firefox-bringup/dynlib/` ni `evidence/final-vm4/dynlib/` | Cerrar el mapeo file-backed de la clausura completa de libxul y llegar a `hello_dyn 42` + terminal de threads/XPCOM; entregar patch/README/evidence |
| **ff-bpf** | ⏳ **EN CURSO** | `ff-bpf/work/logs/bpf-boot-1.log`: `:4233` filtro inválido → EINVAL · `:4251` `SECCOMP_INVALID_OK` · `:10141` KILL_PROCESS→SIGSYS · `:11832` KILL_THREAD→SIGSYS · `:13747` TRAP→SIGSYS · `:13765` LOG permitido · `:15879` `SECCOMP_ALL_DONE` | No se observaron `SECCOMP_A_OK/B_OK/C_OK`; TRAP con handler es fatal (entrega de señales no soportada); sin entrega aún | Emitir los marcadores A/B/C y entregar `src/firefox-bringup/bpf/` + `evidence/final-vm4/bpf/` |

**Transversal:** kernel prístino `cfefdf28…` intacto en todos los chequeos ✅ · entregas previas 238/238 sin drift ✅ · sin mocks detectados en la evidencia entregada (todo viene de logs seriales de QEMU reales) · sin GIF/PNG prematuros ✅ · sin QEMUs huérfanos ✅ · disco 28 G libres (76 %).

**Bitácora ATASCADO:** `ff-dynlib` marcado a las 14:58 (17 min sin archivos) y **levantado** al reanudar 14:57:53; `ff-bpf` marcado a las 15:12 (15 min) y **levantado** al reanudar 15:17:26. Ningún frente queda ATASCADO al cierre; los dos siguen iterando.

---

# Ronda 2 — ff-dynlib genérico (file-backed mmap + loader genérico)

Inicio: **2026-12-12T17:19-03:00**. Frente único activo: `ff-dynlib`
(`/tmp/opencode/sel4-direct7/ff-dynlib`). Entregables exigidos:
`src/firefox-bringup/dynlib/` y `evidence/final-vm4/dynlib/`.
Requisito extra: capacidad **genérica** (apps dinámicas glibc de Ubuntu) y al
menos **dos apps dinámicas genéricas** probadas. Ventana 15:30-17:13 no
supervisada (12 boots persistidos); se audita lo persistido y se sigue en vivo.

## Tabla de gates (Ronda 2, al abrir)

| Gate | Estado | Evidencia |
|---|---|---|
| ¿libxul y clausura mapeadas desde disco sin `failed to map segment`? | 🟡 **PARCIAL** | `boot11-generic-apps.log:2484` `FSMAP mmap /usr/lib/firefox/libxul.so len=191973944 at=0x30000000`; traza ld.so de la clausura completa con `status_list=0` (cola de boot11). La frase `failed to map segment` **no aparece** en boots 7-12 (solo en `boot1-repro-minimal-preload.log` y `boot4-ldso-preload-trace-libxul.log`, viejos). No hay aún run final con Firefox real usando libxul desde disco. |
| ¿hello_dyn 42? | ✅ SÍ | `boot11-generic-apps.log:659` `status_hello=42` |
| ¿apps genéricas dinámicas probadas? | 🟡 **2 probadas, 1 OK** | t2 (C++): `boot11:2181` `status_t2=0` (`:1415` `exec DYNAMIC pid=5 /bin/t2`). t1 (C, 5 NEEDED): `boot11:1231` `status_t1=139` (SIGSEGV), con `pthread_create`/`pthread_join` sin resolver (`boot11:869-870`). |
| ¿nuevo terminal exacto (threads/XPCOM/símbolo faltante/ENOSYS)? | 🟡 | t1: `VMFault CLASSIFY pid=4 ip=301af46d addr=1863f0d0 class=unmapped-data-or-fetch` → addr por encima del top del stack del loader `0x1863f000` (`boot11:545`) = desborde/guard. boot12 (large pages): falla del rootserver, `Caught cap fault in send phase … vm fault on data at address 0x8000101000`. Sin terminal XPCOM/threads probado aún. |
| ¿entrega presente con parche que aplica? | ❌ **NO todavía** | Solo `src/firefox-bringup/dynlib/run_qemu_dynlib.sh` (17:13). Faltan `ff-dynlib.patch`, `t1.c`, `t2.cpp`, `fsmap.c` y todo `evidence/final-vm4/dynlib/`. El script referencia esos archivos, que aún no existen. |
| Transversal | ✅ | kernel `cfefdf28…` intacto; 238/238 entregas previas OK; 0 QEMU vivo; disco 27 G libres (76 %). PNGs nuevos en `evidence/final-vm4/wayland/` (16:15-17:03) son de **otro frente**, no de ff-dynlib; no los audito. Sin GIFs nuevos. |

## Snapshot R2-1 — 2026-12-12T17:19-03:00

- **ff-dynlib**: SIN actividad en sandbox desde 16:42:37 (boot12-largepages), aunque la entrega parcial se tocó a las 17:13 (run_qemu_dynlib.sh). No hay QEMU vivo, ni driver, ni build en curso. Si no hay archivos nuevos para ~17:28 → **ATASCADO** por >15 min.
- Boots persistidos: boot7 (15:37), boot8 (15:55), boot9 (16:01), boot10 (16:06), boot11 genérico (16:32), boot12 large pages (16:42, abortado por cap fault del rootserver).
- **Pregunta de desbloqueo lista:** ¿el frente ff-dynlib sigue vivo tras boot12? La entrega está incompleta (falta el parche y la evidencia) y no hay actividad de sandbox desde las 16:42; ¿se lo relanza para cerrar t1 y la entrega, o se acepta la entrega parcial?
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; 27 G libres.

## Snapshot R2-2 — 2026-12-12T17:23-03:00

- **ff-dynlib**: **REACTIVADO** a las 17:22:49 (no llegó a los 15 min: último toque 17:13). Rebuild `dispatcher/out/root-task.elf` (9.391.872 B, 17:22:49) y boot13 en curso `logs/boot13-gmem-guard.log` (17:22:52, creciendo), QEMU vivo PID 1625419 con driver `drive_dynlib.py` como padre (timeout 240 s) → **QEMU legítimo, no huérfano**. Comando del boot: `hello_dyn` (diagnóstico gmem-guard).
- **Entrega**: sin cambios desde 17:13: solo `run_qemu_dynlib.sh`; siguen faltando el parche y la evidencia.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 1 QEMU legítimo; sin GIFs; 27 G libres.

## Snapshot R2-3 — 2026-12-12T17:27-03:00

- **ff-dynlib**: EN CURSO muy activo. boot13 `boot13-gmem-guard.log` cerró con `status_hello=42` (fix de guard gmem). Rebuild 17:25:08 y **boot14-final** en curso (`boot14-final.log`, QEMU vivo PID 1626580 con driver padre). Resultados ya visibles de boot14:
  - `status_t1=0` (t1 genérico C ahora pasa), `status_t2=0` (t2 C++).
  - `FSMAP mmap /usr/lib/firefox/libxul.so len=191973944 at=0x30000000` · `FSMAP sampled=184 bad=0 PASS` · `FSMAP munmap done` · `status_fsmap=0`.
  - `firefox-bin`: `VMFault CLASSIFY pid=7 ip=1005e5fc addr=0 … demand_err=4294967295` → `Segmentation fault` · `status_ffbin=139`. Es el terminal conocido de **threads/XPCOM** (`ip=1005e5fc` coincide con el MOZ_CRASH “Failed to create process uptime thread” documentado en `mmap/RESULT.md`).
- **Entrega**: ampliada 17:25:29 con `drive_dynlib.py`, `fsmap.c`, `t1.c`, `t2.cpp` (más `run_qemu_dynlib.sh` de 17:13). **Falta** `ff-dynlib.patch`, README y todo `evidence/final-vm4/dynlib/`.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 1 QEMU legítimo; sin GIFs; 27 G libres.

## Snapshot R2-4 — 2026-12-12T17:32-03:00

- **ff-dynlib**: boot14-final CERRÓ (`status_list=0`, `DRIVER_DONE_MARK`). Resumen del boot final persistido: `hello_dyn` 42 · `t1` 0 · `t2` 0 · `fsmap` PASS (muestreo 184/184, `bad=0`, munmap OK, exit 0) · `firefox-bin` 139 con `VMFault CLASSIFY ip=1005e5fc addr=0` (terminal de threads/XPCOM, ya documentado) · traza ld.so de la clausura de libxul `status_list=0`. Sin `failed to map segment` en este boot.
- **Entrega**: completa en fuentes y patch: `ff-dynlib.patch` (65.439 B, 17:29) + `drive_dynlib.py`, `fsmap.c`, `t1.c`, `t2.cpp`, `run_qemu_dynlib.sh`; evidencia en `evidence/final-vm4/dynlib/logs/` (boot1-14 copiados 17:29). **Verificación propia de aplicabilidad**: `patch -p1 --dry-run --forward` sobre copia de W1 en `/tmp/opencode/sel4-supervisor7/applycheck-r2` → `patch_rc=0`, 0 FAILED/Reversed (un hunk con offset -12 en `gen_ramfs.py`). Aún faltan README y RESULT.md.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-5 — 2026-12-12T17:36-03:00

- **ff-dynlib**: entrega ampliada 17:34: `src/firefox-bringup/dynlib/README.md` (4.849 B) y `evidence/final-vm4/dynlib/hashes.txt` (2.884 B). **Verificación propia**: `sha256sum -c hashes.txt` → rc=0, **23/23 hashes coinciden** (patch, fuentes, 14 logs, root-task final `c007192b…` e inputs kernel/imagen). El README documenta diseño (namespace unificado, mmap file-backed con LargePages, demote en munmap parcial), límites (`MMAP_REGION_HIGH` 1 GiB, `MAX_PAGES` 16384, `MAX_FILEMAPS` 2048) y resultado final. **Falta `evidence/final-vm4/dynlib/RESULT.md`**, que el propio README referencia.
- **Observación**: `boot9-hello-diag.log` y `boot10-final.log` son byte-idénticos (mismo sha256 `059d8899…`), así que boot10 no aporta evidencia nueva sobre boot9.
- Sandbox sin actividad nueva desde 17:26:30; 0 QEMU vivo.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; sin GIFs; disco 27 G.

## Snapshot R2-6 — 2026-12-12T17:42-03:00

- **ff-dynlib**: entrega prácticamente cerrada.
  - `evidence/final-vm4/dynlib/RESULT.md` (8.916 B, 17:36): **PASS** declarado. Resume 14 boots, límites antes/después, apps genéricas t1/t2, fmaps de libxul, y terminal de Firefox en threads (`ip=1005e5fc`, `rcx=0xfd`, `addr=0`).
  - `run_qemu_dynlib.sh` actualizado 17:37:27 (4.289 B).
  - **Hallazgo propio (consistencia)**: `hashes.txt` quedó obsoleto para ese script: lista `5fe7c273…` pero el archivo actual es `1ed241f4f3328c3ceca2885b9e87dcbd77840c1b06ce1317e4345eee91094bea`; `sha256sum -c` ahora reporta 1 suma no coincidente (las otras 22 siguen OK).
  - **Verificación propia del parche en capas** (solo lectura sobre fuentes, copia en `/tmp/opencode/sel4-supervisor7/applycheck-r2`): `ff-mmap.patch` real sobre W1 → rc=0; luego `ff-dynlib.patch --dry-run` → rc=0, 0 FAILED/Reversed (offset -12 en `gen_ramfs.py`). Confirma el “aplica limpio sobre W1+ff-mmap” del README. La afirmación de que recompila byte-idéntico (`c007192b…`) NO la puedo verificar sin compilar.
- Sandbox sin actividad desde 17:26:30; 0 QEMU vivo.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; sin GIFs; disco 27 G.

## Snapshot R2-7 — 2026-12-12T17:46-03:00

- **ff-dynlib**: sigue activo. `ff-dynlib.patch` **actualizado 17:44:38** (67.015 B; antes 65.439 B). Re-verificación propia del parche nuevo en capas (W1 + `ff-mmap.patch`): `--dry-run` rc=0, 0 FAILED/Reversed.
- **Consistencia de la entrega**: `hashes.txt` (17:34) está ahora desactualizado en **2 entradas** (`ff-dynlib.patch` y `run_qemu_dynlib.sh`); `sha256sum -c` reporta 2 sumas no coincidentes. Las otras 21 siguen OK. Si el frente no regenera `hashes.txt`, la entrega queda con hashes inconsistentes (no es evidencia falsa, sí un descuido de cierre).
- Sandbox sin actividad nueva desde 17:26:30; 0 QEMU vivo.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; sin GIFs; disco 27 G.

## Snapshot R2-8 — 2026-12-12T17:51-03:00

- **ff-dynlib**: ✅ **CERRADO / ENTREGADO**. Tras R2-7 el frente regeneró la evidencia: `run_qemu_dynlib.sh` 17:46:59, `hashes.txt` 17:47:06 y `RESULT.md` 17:47:38. **Verificación propia final**: `sha256sum -c hashes.txt` → rc=0, **24/24 coinciden** (la inconsistencia de R2-7 quedó resuelta). Veredicto: **OK** (boot14 PASS: hello 42, t1 0, t2 0, fsmap PASS 184/184, traza de clausura 0, Firefox en terminal de threads `ip=1005e5fc`; patch aplica en capas).
- **ff-final** (nuevo frente, integración final W1+mmap+dynlib+threads+bpf): sandbox `/tmp/opencode/sel4-direct7/ff-final` creado 17:49 (sembrado del dispatcher de ff-dynlib, mtimes preservados). Sin build propio, sin boot, sin logs y sin entrega (`src/firefox-bringup/final/` y `evidence/final-vm4/final/` ausentes). Gates (`shell`, `hello_dyn 42`, `PTHREAD_OK`, `SECCOMP_ALL_DONE`, `firefox-bin --version` o terminal documentado): sin evidencia todavía.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-9 — 2026-12-12T17:55-03:00

- **ff-final**: EN CURSO. 17:52:25 materializó `proj/` fusionando las ramas: `root_main.c` (117.565 B), `syscall_core.c` (123.135 B), `syscall_core.h` (10.958 B), `prepare_rootfs.sh` (2.061 B) y `merge-logs/` con los `.err` de threads y bpf a 0 bytes (sin conflictos registrados). Sin build, sin boot, sin logs de ejecución y sin entrega todavía. Gates pendientes.
- **ff-dynlib**: cerrado y entregado (R2-8), sin actividad nueva.
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-10 — 2026-12-12T17:59-03:00

- **ff-final**: sin actividad nueva desde 17:52:25 (6,5 min). Sin build, sin boot, sin entrega. Si sigue así a las ~18:07 → **ATASCADO** (>15 min).
- **Pregunta de desbloqueo lista:** ¿ff-final sigue vivo? Fusionó `proj/` a las 17:52 y no compiló ni booteó nada; ¿se lo relanza para el primer build?
- **ff-dynlib**: cerrado (R2-8).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-11 — 2026-12-12T18:03-03:00

- **ff-final**: **REACTIVADO** 18:03:25 con `proj/src/gen_ramfs.py` (9.512 B) a los 11 min de inactividad: no llegó a ATASCADO. Sin build, sin boot, sin entrega todavía. Gates pendientes.
- **ff-dynlib**: cerrado (R2-8).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-12 — 2026-12-12T18:07-03:00

- **ff-final**: EN CURSO. 18:06:33-47 preparó rootfs (`ld-linux` 236.616 B, `t1`, `t2`, `fsmap`) y arrancó el build (`build/dynld_adapter.o`, `build/dynamic_loader.o` 18:06:47). Sin boot ni entrega todavía.
- **ff-dynlib**: cerrado (R2-8).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-13 — 2026-12-12T18:11-03:00

- **ff-final**: primer boot integrado completado 18:08:36 (`logs/final-boot-1.log`, 855.329 B):
  - Shell BusyBox: ✅ (prompt y `DRIVER_DONE_MARK` al final).
  - `hello_dyn` 42: ✅ (`:890` `status_hello=42`, `:879` banner glibc dinámico).
  - `PTHREAD_OK`: ✅ (`:1946` `PTHREAD_OK 4 400000`).
  - `SECCOMP_ALL_DONE`: ✅ (`:2975`), con `SECCOMP_INVALID_OK` (`:2295`), `SECCOMP_A_OK` (`:2337`), `SECCOMP_B_OK` (`:2375`), `SECCOMP_C_OK` (`:2403`).
  - `firefox-bin --version`: ❌ no imprime versión; **nuevo terminal**: `filemap alloc frame FAILED pid=21 va=43cb3000 err=4294967196 npages=2063` → `VMFault file-demand FAILED … err=4294967284` → `pid=21 killed by VMFault addr=43cb3040 class=unmapped-data-or-fetch` · `status_ffbin=139`. Es agotamiento de frames/caps al cargar la clausura completa, distinto del terminal de threads (`ip=1005e5fc`). Aún no documentado por el frente (sin RESULT).
- **ff-dynlib**: cerrado (R2-8).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

## Snapshot R2-14 — 2026-12-12T18:14-03:00

- **ff-final**: iterando sobre el agotamiento de frames. Rebuild 18:12:16 (`proj/out/root-task.elf` 10.347.352 B) y boot2 18:13:23 (`logs/final-boot-2.log`): `status_hello=42` (887), `PTHREAD_OK 4 400000` (1943), `SECCOMP_ALL_DONE` (2973) ✅; `firefox-bin` vuelve a morir por la misma clase de error pero con **más páginas mapeadas antes de agotar**: `filemap alloc frame FAILED … npages=3104` (11983) → `VMFault CLASSIFY ip=180b03a0 addr=421d12b4 demand_err=-12` (12025) · `status_ffbin=139` (12036). Cambió la hipótesis/capacidad (2063→3104), no está ATASCADO.
- boot3 en curso (`logs/final-boot-3.log`, QEMU PID 1643899 **legítimo**: padre `drive_final.py` PID 1643894).
- **ff-dynlib**: cerrado (R2-8).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 1 QEMU legítimo; sin GIFs; disco 27 G.

## Snapshot R2-15 — 2026-12-12T18:18-03:00

- **ff-final**: boot3 terminó (`logs/final-boot-3.log`, 846.526 B) con la **misma clase de error** que boot2: `filemap alloc frame FAILED … npages=3105` (10787) → `VMFault CLASSIFY ip=180b5a0c addr=43de2004 demand_err=-12` (10810) · `status_ffbin=139` (10821). La capacidad casi no cambió respecto de boot2 (3104→3105): si boot4 repite sin nueva hipótesis → **ATASCADO** (≥4 boots con el mismo error).
- **Pregunta de desbloqueo lista:** el agotamiento de frames ocurre con ~3.105 páginas residentes del proceso Firefox; ¿la salida es subir `MAX_PAGES`/ptcache, o implementar eviction de páginas file-backed limpias, o reducir la clausura preload? El CNode del root task (~4k slots libres) parece el techo real.
- **ff-dynlib**: cerrado (R2-8).
- **Transversal**: kernel `cfefdf28…` ✅; 238/238 previas ✅; 0 QEMU; sin GIFs; disco 27 G.

---

## Veredicto Ronda 2

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-dynlib** | ✅ **OK / ENTREGADO** | `evidence/final-vm4/dynlib/RESULT.md` (PASS) · `boot14-final.log`: hello 42, t1 0, t2 0, `FSMAP sampled=184 bad=0 PASS`, `status_list=0`, Firefox 139 en threads `ip=1005e5fc` · `hashes.txt` regenerado: 24/24 OK · `ff-dynlib.patch` aplica sobre W1+`ff-mmap.patch` (dry-run rc=0) | No pude verificar el “recompila byte-idéntico” sin compilar; el terminal de Firefox es threads (otro frente); resident set limitado por CNode | Integrar en ff-final |
| **ff-final** | ⏳ **EN CURSO** | `final-boot-1.log`: shell ✅, `status_hello=42` (890), `PTHREAD_OK 4 400000` (1946), `SECCOMP_A/B/C/INVALID_OK` + `SECCOMP_ALL_DONE` (2295-2975) · `firefox-bin` no imprime versión: `filemap alloc frame FAILED … npages=2063/3104/3105` (boots 1-3) → `status_ffbin=139` | Agotamiento de frames/CNode al cargar la clausura de Firefox; 3 boots con la misma clase de error (boot2-3 sin cambio de capacidad); sin entrega | Documentar el terminal y resolver la capacidad; entregar `src/firefox-bringup/final/` + `evidence/final-vm4/final/` |
| **Transversal** | ✅ | kernel `cfefdf28…` intacto; 238/238 previas OK; sin GIFs; 0 QEMUs huérfanos | PNGs nuevos de wayland (otro frente); disco 27 G | Revalidar al cierre de ff-final |

**Bitácora ATASCADO (Ronda 2):** ff-dynlib estuvo en riesgo dos veces (17:13→17:22 y 17:37→17:44) pero se reactivó antes del umbral de 15 min; ff-final estuvo 11 min inactivo (17:52→18:03) y se reactivó. Ningún frente queda ATASCADO al cierre; ff-final es el próximo candidato si boot4 repite `npages≈3105`.

---

# Ronda 3 — ff-deadlock (deadlock de futex entre hilos en `firefox-bin --version`)

Inicio: **2026-12-12T20:18-03:00**. Frente único activo: `ff-deadlock`
(sandbox declarado `/tmp/opencode/sel4-direct7/ff-deadlock`). Entregables exigidos:
`src/firefox-bringup/deadlock/` y `evidence/final-vm4/deadlock/`.
Contexto heredado de ff-final (RESULT.md 20:14): `firefox-bin --version` no imprime
versión; el último estado serial es `futex park tid=24 uaddr=414b5990 val=108`
(`ff-final/logs/final-boot-17-full.log:16255`), con el word del lock en `0x6c`
(tid 108) y sin actividad posterior de tid 108 (creado en `:16226`).

## Tabla de gates (Ronda 3)

| Gate | Estado | Evidencia |
|---|---|---|
| ¿`DEADLOCK_STRESS_OK` en guest? | ⏳ sin evidencia | Frente sin sandbox al abrir |
| ¿`firefox-bin --version` ya no deadlockea? | ⏳ sin evidencia | Terminal heredado: `futex park tid=24 val=108` |
| ¿versión impresa o nuevo terminal exacto (ip/tid/syscall)? | ⏳ sin evidencia | — |
| ¿entrega con parche que aplica? | ⏳ sin evidencia | `src/firefox-bringup/deadlock/`, `evidence/final-vm4/deadlock/` ausentes |
| Transversal | ✅ al abrir | kernel `cfefdf28…` intacto; 238/238 previas OK; 0 QEMU; sin GIFs nuevos; 27 G libres (77 %) |

## Snapshot R3-1 — 2026-12-12T20:18-03:00

- **ff-deadlock**: **SIN SANDBOX** al abrir la ronda. No existe `/tmp/opencode/sel4-direct7/ff-deadlock`, ni `src/firefox-bringup/deadlock/`, ni `evidence/final-vm4/deadlock/`. Sin build, sin boot, sin logs. (0 min desde el inicio de la ronda.)
- **Contexto**: `ff-final` cerró su entrega a las 20:14-20:16 (`evidence/final-vm4/final/RESULT.md`; repro `ff-final-repro` 20:15-20:16 con `SKIP_BOOT=1`). El deadlock de futex es el terminal declarado del boot 17 y el objeto de este frente.
- **Transversal**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (mtime 2026-12-08 11:12) ✅; entregas previas 238/238 sin drift (`sha256sum -c` baseline, todas “La suma coincide”) ✅; 0 QEMU vivo ✅; sin GIFs nuevos (último 13:14, de final-vm3) ✅; disco 27 G libres (77 %).

## Snapshot R3-2 — 2026-12-12T20:26-03:00

- **ff-deadlock**: **SANDBOX CREADO** 20:22:54 (`/tmp/opencode/sel4-direct7/ff-deadlock`, sembrado del árbol ff-final; ff-final sigue existiendo). Primer artefacto nuevo: `logs/dead-boot-0-baseline.log` (20:24:16, 999.213 B, 13.980 líneas; QEMU ya salió).
- **Baseline reproducido** (el deadlock sigue ahí, como se esperaba):
  - `[disp] thread pid=3 tid=101 tcb=7654 ep_slot=2 …` (`:13951`) — el dueño del lock es un hilo creado por Firefox.
  - `[futex] pid=3 uaddr=414b5990 cur=65 val=65 op=9 owner=414b59a0 …` (`:13979`) con dump del word `… 65 00 …` (tid 101).
  - `[disp] futex park tid=3 uaddr=414b5990 val=101` (`:13980`, última línea del log) — el hilo principal queda estacionado esperando a tid 101, que no vuelve a entrar al dispatcher.
  - **No** aparece `DEADLOCK_STRESS_OK`, ni `status_ffbin`, ni `Mozilla Firefox`, ni un terminal nuevo. Gates 1-3 aún sin evidencia.
- **Entrega**: sin cambios; `src/firefox-bringup/deadlock/` y `evidence/final-vm4/deadlock/` siguen ausentes (gate 4 sin evidencia).
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; baseline de entregas previas 238/238, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU vivo ✅; disco 27 G (77 %).

## Snapshot R3-3 — 2026-12-12T20:30-03:00

- **ff-deadlock**: sin actividad nueva desde el baseline de 20:24:16 (6 min). Sin build, sin boot nuevo, sin logs nuevos, sin QEMU vivo. El sandbox no tiene todavía parche ni RESULT propio.
- **Gates**: siguen sin evidencia `DEADLOCK_STRESS_OK`, versión de Firefox, terminal nuevo o entrega (`src/firefox-bringup/deadlock/`, `evidence/final-vm4/deadlock/` ausentes).
- **Riesgo de ATASCADO**: si no toca archivos antes de ~20:39 (15 min desde 20:24), se marca. **Pregunta de desbloqueo lista:** ¿el subagente ff-deadlock sigue vivo tras reproducir el baseline? ¿Está analizando el log o hay que relanzarlo?
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU ✅; disco 27 G (77 %).

## Snapshot R3-4 — 2026-12-12T20:33-03:00

- **ff-deadlock**: sin actividad nueva (9 min desde el baseline 20:24:16). Sin build, sin boot, sin logs nuevos, sin QEMU vivo, sin entrega. Sigue vigente el umbral de ATASCADO a las ~20:39.
- **Gates**: sin evidencia nueva (`DEADLOCK_STRESS_OK`, versión impresa, terminal exacto, parche entregable).
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU ✅; disco 27 G (77 %).

## Snapshot R3-5 — 2026-12-12T20:36-03:00

- **ff-deadlock**: sin actividad nueva (12 min desde el baseline 20:24:16). Sin build, sin boot, sin logs nuevos, sin QEMU vivo, sin entrega. A ~3 min del umbral de ATASCADO.
- **Gates**: sin evidencia nueva.
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU ✅; disco 27 G (77 %).

## Snapshot R3-6 — 2026-12-12T20:40-03:00

- **ff-deadlock**: 🔴 **ATASCADO** (criterio de inactividad: 16 min sin tocar archivos; último artefacto 20:24:16). Solo existe `logs/dead-boot-0-baseline.log` (baseline del deadlock reproducido); sin build nuevo, sin boot nuevo, sin QEMU, sin parche y sin entrega.
- **Gates**: 1-4 sin evidencia (`DEADLOCK_STRESS_OK` no aparece; `firefox-bin --version` sigue en `futex park tid=3 val=101`; sin terminal nuevo; sin `src/firefox-bringup/deadlock/` ni `evidence/final-vm4/deadlock/`).
- **Pregunta de desbloqueo para el padre:** ¿el subagente ff-deadlock sigue vivo? Reprodujo el baseline a las 20:24 y no tocó más archivos en 16 min. ¿Se lo relanza (p. ej. con la instrucción de instrumentar el dispatcher para volcar el estado de tid 101) o se reasigna el frente?
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU ✅; disco 27 G (77 %).

## Snapshot R3-7 — 2026-12-12T20:43-03:00

- **ff-deadlock**: **REACTIVADO** 20:40:29 (el ATASCADO de R3-6 queda levantado; la inactividad fue de 16 min, justo sobre el umbral). Material nuevo:
  - `proj/guest/deadlock_stress.c` (4.372 B, 141 líneas, 20:40:50): stress de `pthread_mutex` con fase secuencial y fase de cadena con dos locks; línea criterio `DEADLOCK_STRESS_OK <counter> <items>`.
  - Ediciones 20:41-20:43 en `proj/src/syscall_core.h` (11.212 B) y `proj/src/root_main.c` (123.646 B). El marcador aún no está cableado en `root_main.c`.
- **Gates**: sin evidencia nueva todavía (sin build/boot del stress, sin versión de Firefox, sin terminal nuevo, sin entrega).
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU ✅; disco 27 G (77 %).

## Snapshot R3-8 — 2026-12-12T20:47-03:00

- **ff-deadlock**: EN CURSO con **boot1 del stress corriendo**. Build 20:44:30 (`proj/out/root-task.elf`, `MANIFEST.txt`; rootfs con `bin/deadlock_stress` 20:44:02). QEMU PID 1698441 **legítimo**: padre `python3 drive_final.py logs/dead-boot-1-stress.log - deadlock_stress@@DEADLOCK_STRESS_OK` (PID 1698438).
- **Gate 1 (¿`DEADLOCK_STRESS_OK` en guest?)**: 🟡 boot1 aún sin el marcador; el driver **ya registró timeout** (`logs/dead-boot-1-driver.out`: `[driver] deadlock_stress: timeout waiting 'DEADLOCK_STRESS_OK'` y luego `>>> echo DRIVER_DONE_MARK`). El log `dead-boot-1-stress.log` (3.004.684 B a las 20:47, creciendo) muestra el hang reproducido: hilos 104-107 estacionados sobre el mismo `uaddr=100041a0 val=2 cur=2 gr=4` (`:39665`, `:39690`, `:39719`, `:39744`…) con dumps `[dl] … main=0 park=1` y carreras `park-race … cur=0 suspend=0 resume=0` (`:39800`, `:39883`). Cola truncada a mitad de línea (`[futex] wa`), log aún en escritura.
- **Gates 2-4**: sin evidencia aún (este boot no ejecutó Firefox; sin entrega todavía).
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 1 QEMU vivo legítimo (no huérfano) ✅; disco 27 G (77 %).

## Snapshot R3-9 — 2026-12-12T20:51-03:00

- **ff-deadlock**: boot1 **CERRADO** 20:47:12 (`dead-boot-1-stress.log` final 3.271.982 B) **sin** `DEADLOCK_STRESS_OK` (0 ocurrencias). La fase secuencial del stress sí pasó (`STRESS seq create/join 0..3 rc=0`, `:877`-`:1071`) y el hang aparece en la fase de cadena: dumps finales con `tid=105 park=1 uaddr=100041a0` mientras 104/106/107 siguen corriendo (`:41786`-`:41793`). El driver había cortado por timeout a las 20:46:42 (`dead-boot-1-driver.out`).
- **Cambio de hipótesis**: 20:48:18-28 el frente editó `proj/src/root_main.c` y `proj/guest/deadlock_stress.c` y **rebuild** (`proj/out/root-task.elf` 20:48:28). Sin boot2 todavía, sin QEMU vivo, sin entrega.
- **Conteo de boots con el mismo error**: 1 (boot1-stress). Umbral de ATASCADO por boots repetidos: 4.
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 0 QEMU ✅; disco 27 G (77 %).

## Snapshot R3-10 — 2026-12-12T21:05-03:00

- **ff-deadlock**: EN CURSO activo; el frente pasó a instrumentar el dispatcher y correr Firefox directo.
  - **boot2** `dead-boot-2-ff-dump.log` (cerrado 21:02:15, 1.001.423 B): corre `/usr/lib/firefox/firefox-bin --version`; el driver registra `timeout waiting 'Mozilla Firefox'` y luego `timeout waiting 'DRIVER_DONE_MARK'` (`dead-boot-2-driver.out`). En el log: `futex park tid=3 uaddr=414b5990 val=100 cur=64` (`:3319`) y `val=101 cur=65` (`:13991`). Sin versión impresa.
  - **boot3** `dead-boot-3-ff-dump2.log` EN CURSO (QEMU PID 1704777 **legítimo**, padre `drive_final.py` PID 1704774, comando `firefox-bin --version@@Mozilla Firefox` + disco firefox.img read-only). El log (1 MB a las 21:04) muestra dumps `[dl]` de hilos (tid 100 `st=2` en syscall `rax=3c`, tid 101 `st=1`) y `[disp] sc pid=3 tid=101 nr=0 rip=0 …` en la cola. Aún sin desenlace.
  - Rebuild previo a boot3: `root_main.c` 21:03:23 → `root-task.elf` 21:03:24.
- **Gates**: 1 (stress) sigue sin `DEADLOCK_STRESS_OK`; 2-3 sin versión impresa (boot2 timeout, boot3 en curso); 4 sin entrega (`src/firefox-bringup/deadlock/`, `evidence/final-vm4/deadlock/` ausentes).
- **Boots con la misma clase de error (deadlock de futex)**: boot0 baseline, boot1 stress (hang), boot2 → 3; boot3 en curso. Las hipótesis sí cambian entre boots (dumps nuevos), no hay ATASCADO por repetición.
- **Transversal**: kernel `cfefdf28aa1bb247…` ✅; 238/238 previas, `baseline_fails=0` ✅; sin GIFs nuevos ✅; 1 QEMU vivo legítimo ✅; disco 27 G (77 %).

## Snapshot R3-11 (cierre) — 2026-12-12T21:09-03:00

- **ff-deadlock**: **boot3 CERRADO** 21:06 (`dead-boot-3-ff-dump2.log` 1.004.110 B; `dead-boot-3-driver.out`: timeout esperando `Mozilla Firefox` y luego `DRIVER_DONE_MARK`). Sin `Mozilla Firefox` (0 ocurrencias) y sin `DEADLOCK_STRESS_OK` (0). Secuencia del log: `futex park tid=3 … val=100 cur=64` (`:3319`), `futex park tid=3 … val=101 cur=65` (`:12684`) y luego un **terminal nuevo**: `VMFault CLASSIFY pid=3 ip=2 addr=2 class=null/small-jump fetch (corrupted ret/jmp target)` (`:13802`) → `pid=3 killed by VMFault` (`:13811`). Los mismos `ip=2 addr=2` mataron antes a pid=1 (`:5363-5372`) y pid=2 (`:8620-8629`) — posible artefacto de la instrumentación de dumps, sin documentar aún por el frente.
- Sin actividad nueva desde 21:06; 0 QEMU vivo; sin build pendiente; **sin entrega** (`src/firefox-bringup/deadlock/` y `evidence/final-vm4/deadlock/` siguen ausentes).
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅; entregas previas 238/238 (`baseline_fails=0`, 238 entradas) ✅; sin GIFs nuevos ✅; 0 QEMUs vivos ni huérfanos (todos los vistos tuvieron `drive_final.py` de padre) ✅; disco 27 G libres (77 %).

---

## Veredicto Ronda 3

| Gate | Veredicto | Evidencia |
|---|---|---|
| ¿`DEADLOCK_STRESS_OK` en guest? | ❌ **NO (aún)** | boot1 `dead-boot-1-stress.log`: 0 ocurrencias; fase secuencial OK (`:877`-`:1071` `STRESS seq create/join 0..3 rc=0`) y hang en la fase de cadena (`:41786-41793`, `tid=105 park=1 uaddr=100041a0`); driver con timeout (`dead-boot-1-driver.out`) |
| ¿`firefox-bin --version` ya no deadlockea? | ❌ **SIN PRUEBA** | boot0 baseline `:13980` `futex park tid=3 val=101`; boot2 `:3319`/`:13991` `park val=100/101`; boot3 `:3319`/`:12684` y luego VMFault `:13802`. Ningún boot imprimió versión |
| ¿Versión impresa o nuevo terminal exacto (ip/tid/syscall)? | 🟡 **Terminal nuevo, sin documentar** | boot3 `VMFault CLASSIFY pid=3 ip=2 addr=2 class=null/small-jump fetch (corrupted ret/jmp target)` (`dead-boot-3-ff-dump2.log:13802`) → `killed` (`:13811`); mismo patrón en pid=1 y pid=2 |
| ¿Entrega con parche que aplica? | ❌ **NO** | `src/firefox-bringup/deadlock/` y `evidence/final-vm4/deadlock/` no existen |
| Transversal | ✅ **OK** | kernel `cfefdf28…` intacto; 238/238 previas; sin GIFs; sin QEMU huérfanos; 27 G libres |

**Veredicto del frente: ⏳ EN CURSO.** No está ATASCADO al cierre: se marcó a las 20:40 (16 min de inactividad) y se **levantó a las 20:40:29** al reanudar; desde entonces acumula 3 boots (1 stress + 2 Firefox) con hipótesis distintas por boot (dumps nuevos, disco montado), bajo el umbral de 4 boots iguales.

**Riesgos:** (1) el `ip=2 addr=2` de boot3 puede ser un artefacto de la instrumentación `[dl]` y no un terminal real de Firefox; (2) el deadlock de futex no tiene aún un test que pase (`DEADLOCK_STRESS_OK` ausente) ni una versión impresa; (3) no hay entrega ni RESULT del frente; (4) margen de CNode/folios sigue siendo el límite de fondo de la imagen ff-final.

**Próximos pasos sugeridos:** documentar el terminal de boot3 y distinguir artefacto vs fallo real; cablear y hacer pasar `DEADLOCK_STRESS_OK` en guest; volver a correr `firefox-bin --version` con el fix de futex; entregar `src/firefox-bringup/deadlock/` (parche + README) y `evidence/final-vm4/deadlock/` (RESULT + logs + hashes).

---

# Ronda 4 — ff-page (Firefox cargando una página real)

Inicio: **2026-12-12T22:55-03:00**. Frente único declarado: `ff-page`.
Sandbox declarado: `/tmp/opencode/sel4-direct7/ff-page`. Entregables exigidos:
`src/firefox-bringup/page/` y `evidence/final-vm4/page/`.
Objetivo: red del guest (DNS/TCP) + NSS/TLS + render + screenshot PNG de
linuxfoundation.org o, mínimo, un http local servido en el guest.

## Tabla de gates (Ronda 4)

| Gate | Estado | Evidencia |
|---|---|---|
| ¿DNS/TCP desde el guest en esta imagen? | ⏳ sin evidencia | Frente sin sandbox al abrir |
| ¿TLS de NSS? | ⏳ sin evidencia | — |
| ¿PNG producido (firma, tamaño, hash)? | ⏳ sin evidencia | — |
| ¿URL cargada? | ⏳ sin evidencia | — |
| ¿nuevo terminal exacto (lib faltante, ENOSYS nr, NSS, SIGSEGV ip)? | ⏳ sin evidencia | — |
| ¿entrega `src/firefox-bringup/page/` + `evidence/final-vm4/page/`? | ⏳ sin evidencia | Ambas ausentes |
| Transversal | ✅ al abrir | kernel `cfefdf28…` intacto; 238/238 previas OK; 0 QEMU; sin GIFs nuevos; 27 G libres (77 %) |

## Snapshot R4-1 — 2026-12-12T22:55-03:00

- **ff-page**: **SIN SANDBOX**. No existe `/tmp/opencode/sel4-direct7/ff-page` (ni ninguna ruta con `*ff-page*` bajo `/tmp` o `/home/e`); no existen `src/firefox-bringup/page/` ni `evidence/final-vm4/page/`. Sin build, sin boot, sin logs. (0 min desde el inicio de la ronda.)
- **Contexto**: la actividad más reciente del árbol es del frente anterior `ff-deadlock` (entrega `src/firefox-bringup/deadlock/` y `evidence/final-vm4/deadlock/` tocadas 22:51-22:52). Nada sugiere trabajo de ff-page aún.
- **Transversal**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B, mtime 2026-12-08 11:12) ✅; entregas previas 238/238 sin drift (`sha256sum -c` baseline, rc=0) ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 27 G libres (77 %) ✅.

## Snapshot R4-2 — 2026-12-12T22:59-03:00

- **ff-page**: **SANDBOX CREADO** 22:56 (`/tmp/opencode/sel4-direct7/ff-page`, sembrado del árbol final de `ff-deadlock`; los `dead-boot-*` y builds previos están copiados con mtime preservado, no son de este frente). Primer artefacto propio: `logs/page-boot-0-repro.log` (22:57, 1.030.398 B, 14.235 líneas; QEMU ya salió, 0 QEMU vivo).
- **Boot 0 (reproducción del estado heredado)**:
  - `Mozilla Firefox 162.0` (`:13934`) · `[wr] tid=3 fd=1 len=22` (`:13935`) · `pid=3 exit_group(0) exe=/usr/lib/firefox/firefox-bin` (`:14129`) · `status_ffbin=0` (`:14233`) · `DRIVER_DONE_MARK` (última línea). El deadlock de futex heredado **ya no bloquea** `--version`.
  - 0 `[enosys]` en el log. Los numerosos `VMFault … fsr=6/4` y `gmem FAIL … demand=4294967295` van seguidos de mapeos que se resuelven (la app termina bien); no hay fault fatal.
  - `[dynld] ERROR unresolved symbol '_ZNSs4_Rep20_S_empty_rep_storageE' for reloc type=6 in /usr/lib/firefox/firefox-bin` (`:601`): no impidió arrancar, pero queda documentado.
  - **Sin intento de red ni de página**: 0 ocurrencias de http/DNS/socket/TLS/NSS/URL/PNG/screenshot. Gates 1-4 sin evidencia todavía.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` siguen ausentes.
- **Nota**: `logs/dead-boot-13-ff-pipere.png` es del frente anterior (22:17), no un screenshot de ff-page.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-3 — 2026-12-12T23:02-03:00

- **ff-page**: EN CURSO activo. Materializó a las 22:59:27 la pila de red del guest en `proj/src/f5/`: `tcpip_min.c` (31.344 B) + `.h` (7.241 B), `dns_min.c` (13.054 B) + `.h` (2.324 B), `net_api.c` (5.617 B) + `.h` (2.184 B), `virtio_net_legacy.c` (8.500 B) + `.h` (4.017 B). Luego editó `proj/Makefile` (22:59:43), `proj/src/syscall_core.h` (22:59:55) y `proj/src/root_main.c` (138.404 B, 23:01:25), que ya incluye `f5/dns_min.h` y `f5/virtio_net_legacy.h`.
- **Sin build ni boot nuevo** desde estas ediciones; QEMU no está corriendo. Gates 1-4 (DNS/TCP, TLS NSS, PNG, URL) siguen sin evidencia.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-4 — 2026-12-12T23:06-03:00

- **ff-page**: EN CURSO activo, cableando red en el kernel de usuario. `proj/src/root_main.c` 159.159 B (23:03:19) y `proj/src/syscall_core.c` 128.784 B (23:05:30). En `syscall_core.c` ya hay 36 menciones a socket/connect/sendto/recvfrom/poll: sección `/* ff-page socket errnos */` (`:103`), `read()` sobre socket vía `plat_net_recvfrom` (`:1003-1005`), `write()` vía `plat_net_sendto` (`:1104-1106`), helpers `sockaddr_in`/`msghdr` sobre memoria del guest (`:1948`).
- **Sin build nuevo** (`proj/out/root-task.elf` sigue el heredado de 22:45:49), sin boot, sin logs nuevos. Gates 1-4 sin evidencia.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-5 — 2026-12-12T23:10-03:00

- **ff-page**: EN CURSO con avance real en red del guest.
  - Build 23:07:46: `proj/out/root-task.elf` 10.410.736 B, `MANIFEST.txt` 23:07:46. Driver propio `proj/drive_page.py` (23:08:09) con virtio-net user-mode + virtio-blk read-only. Http server local en 127.0.0.1:18080 (PID 1745929, `webroot/index.html` con `FF-PAGE-MARKER`).
  - **boot1** `logs/page-boot-1-net-num.log` (23:08, 163.281 B): `[net] LINK ok ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3` (`:1457`) · `[net] connect STREAM slot=0 -> 10.0.2.2:18080 (ARP+SYN)` (`:1463`) · GET enviado (`:1475`) · HTML completo con `FF-PAGE-MARKER` recibido (`:1511-1512`). → **TCP + HTTP local desde el guest: SÍ** (el `GET / 200` del httpserver.log a las 23:08:21/38 corresponde a estos pedidos).
  - **boot2** `logs/page-boot-2-dns.log` (23:09, 223.716 B): `[net] connect DGRAM slot=0 -> 10.0.2.3:53` (`:685`) · query A `linuxfoundation.org` (`:698`) · `[net] DNS stage linuxfoundation.org -> 3.131.150.69 ok=1 rcode=0` (`:699`) · AAAA NODATA (`:704-705`) · salida estilo nslookup `Server: 10.0.2.3` / `Address: 10.0.2.3:53` (`:724-731`). → **DNS desde el guest: SÍ**. Verifiqué `proj/src/f5/dns_min.c`: construye la query A y parsea la respuesta real, **sin IPs/hosts hardcodeados** (no es mock; el rótulo `DNS-EMU` del log designa el DNS de usernet de QEMU).
  - **TLS/NSS**: sin evidencia (0 menciones TLS/SSL/NSS/443/https/cert en boot2). **PNG**: no hay PNG nuevo. **URL real cargada**: no aún (solo `--version`, HTTP local y nslookup).
  - Actividad en curso: `proj/src/root_main.c` 159.927 B a las 23:10:20; sin QEMU ni driver vivos en este instante.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-6 — 2026-12-12T23:14-03:00

- **ff-page**: EN CURSO. Rebuild 23:10 (`proj/out/root-task.elf` 10.410.736 B, `root_main.c` 160.054 B) y dos boots más:
  - **boot3** `logs/page-boot-3-dns2.log` (23:10, 107.399 B): DNS otra vez OK — `connect DGRAM -> 10.0.2.3:53` (`:809`), `DNS stage linuxfoundation.org -> 3.131.150.69 ok=1` (`:823`), y `nslookup` imprime `Name: linuxfoundation.org Address: 3.131.150.69` (`:868-869`).
  - **boot4** `logs/page-boot-4-ff-local.log` (23:13, 1.082.324 B): **primer Firefox real**, cargó desde disco `libnssutil3.so` (`:7221`), `libnss3.so` (`:7363`), `libssl3.so` (`:7924`), `libpng16.so.16` (`:10091`), `libXrender`/`xcb-render` (`:10128/10202`). Luego: `Refusing to initialize GTK+` (`:15111-15124`, mensaje setuid de gtk.org) → `VMFault CLASSIFY pid=4 ip=4361e0a0 addr=43642434 class=unmapped-data-or-fetch demand_err=4294967196` (`:15233`, -100) → `pid=4 killed by VMFault` (`:15298`) → `Segmentation fault`, `ff-rc=139`. Antes del fault: `evict give-up: nofm=0 pread=0 win=0 dirty=648 evicted=1710` con `npages=3575` (presión de páginas).
  - **Nuevo terminal exacto**: GTK no inicializa + SIGSEGV `ip=4361e0a0 addr=43642434` (esa misma ip aparece en boot 0 como VMFault resoluble, así que es una dirección real de la clausura). No hubo handshake TLS ni carga de URL.
  - **PNG**: no hay PNG nuevo (`dead-boot-13-ff-pipere.png` es del frente anterior). **URL real cargada**: no.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-7 — 2026-12-12T23:17-03:00

- **ff-page**: sin actividad nueva desde boot4 (23:13), ~4 min. Sin build, sin boot nuevo, sin QEMU ni driver vivos; probablemente analizando el crash GTK/SIGSEGV de boot4. No es ATASCADO aún (umbral 15 min → ~23:28).
- **Estado de gates**: TCP + HTTP local desde el guest ✅ (boot1) · DNS ✅ (boot2/3) · TLS/NSS ❌ sin handshake · PNG ❌ · URL real cargada ❌ · terminal nuevo ya identificado (GTK refuse + SIGSEGV `ip=4361e0a0 addr=43642434`).
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-8 — 2026-12-12T23:21-03:00

- **ff-page**: EN CURSO. Rebuild 23:19 (`root_main.c` 162.360 B, `out/root-task.elf` 10.410.808 B) y **boot5** `logs/page-boot-5-ff-local-lp.log` (23:20, 513.363 B; QEMU ya salió).
  - `[dynld-sel4] load pid=4 main=/usr/lib/firefox/firefox-bin argc=8 envc=10` y `relocs total=546 unsupported=161 apply=0 bind_now=1`.
  - Terminal distinto de boot4: **sin** SIGSEGV ni queja de GTK; `pid=4 exit_group(255)` (`:5497`), `ff-rc=255` (`:5605`), `DRIVER_DONE_MARK` (`:5770`). Backtrace de salida: `exitstk[0]=303e8a36`, `bt[0..3]=303e8bbe → 303cb1d1 → 303cb28b → 10062de1`, con `exitstk[5]=2e78786362696c67` ("glibcx."). Es una salida ordenada por error de inicialización, no un fault.
  - **PNG**: ninguno. **URL real**: sin marcador. **TLS/NSS**: sin handshake (solo librerías cargadas).
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-9 — 2026-12-12T23:25-03:00

- **ff-page**: EN CURSO. Rebuild 23:24 (`root_main.c` 162.536 B, `out/root-task.elf` 10.410.808 B) y **boot6** `logs/page-boot-6-ff-local-dbg.log` (23:25, 638.667 B; QEMU ya salió).
  - `[dynld-sel4] load pid=7 main=/usr/lib/firefox/firefox-bin argc=8 envc=10` (`:4068`) · `relocs total=546 unsupported=161` (`:4251`) · `stack base=0x184e0000 top=0x186e0000 sp=0x186dfcf0 argc=8 envc=10 … entry(main)=0x10062db8` (`:4254`) · `pid=7 execve … argc=8` (`:4258`).
  - **Nuevo terminal exacto**: `/usr/lib/firefox/libnspr4.so: unsupported version 0 of Verneed record` → `XPCOMGlueLoad error for file /usr/lib/firefox/libnspr4.so` (`:6770`) → `pid=7 exit_group(255)` (`:6814`) · `ff-rc=255` (`:6922`) · `DRIVER_DONE_MARK` (`:7087`). Es un fallo del cargador con versionado de símbolos (Verneed), distinto del SIGSEGV de boot4 y del 255 mudo de boot5.
  - **PNG**: ninguno. **URL real**: sin marcador. **TLS/NSS**: sin handshake.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-10 — 2026-12-12T23:28-03:00

- **ff-page**: EN CURSO. Rebuild 23:27 y **boot7** `logs/page-boot-7-ff-local-dbg2.log` (23:27, 517.643 B; QEMU ya salió).
  - Carga dinámica aparentemente más limpia: `[dynld-sel4] RESULT pid=4 entry=180c5530 … objs=2 errors=0` (`:2940`), `pid=4 execve … argc=8` (`:2942`).
  - **Mismo terminal que boot6**: `XPCOMGlueLoad error for file /usr/lib/firefox/libnspr4.so` (`:5521`) · `libnspr4.so: unsupported version 0 of Verneed record` (`:5522`) → `exit_group(255)` (`:5566`) · `ff-rc=255` (`:5674`).
  - Conteo de boots con el mismo error (Verneed/libnspr4): **2** (boot6, boot7); umbral de ATASCADO: 4. `root_main.c` se editó a las 23:28 (164.155 B), así que la hipótesis sigue moviéndose.
  - **PNG**: ninguno. **URL real**: sin marcador. **TLS/NSS**: sin handshake.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-11 — 2026-12-12T23:32-03:00

- **ff-page**: EN CURSO, con nuevo avance. Rebuild 23:28 y **boot8** `logs/page-boot-8-ff-local-gap.log` (23:30, 861.849 B; QEMU ya salió).
  - El error de Verneed ya no aparece: carga `libnssutil3.so` (`:5984`), `libnss3.so` (`:6071`), `libssl3.so` (`:6348`), `libmozgtk.so` (`:6436`), `libgtk-3.so.0` (`:6485`), `libpng16.so.16` (`:7939`), `libgpg-error.so.0` (`:8324`) desde disco.
  - **Nuevo terminal exacto**: `VMFault CLASSIFY pid=4 ip=10031606 addr=40 class=unmapped-data-or-fetch demand_err=4294967295` (`:10115`) → `pid=4 killed by VMFault` (`:10180`) → `Segmentation fault`, `ff-rc=139` (`:10183-10184`). `npages=3645` en el último `gmem FAIL`. Es un SIGSEGV por desreferencia casi nula (addr=0x40) en `firefox-bin` (`ip=0x10031606`), distinto de los terminals de boots 4-7.
  - **PNG**: ninguno. **URL real**: sin marcador. **TLS/NSS**: librerías cargadas, sin handshake.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; 0 QEMU vivo ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-12 — 2026-12-12T23:36-03:00

- **ff-page**: EN CURSO, primer intento de screenshot real. Rebuild 23:35 (`root_main.c` 165.390 B, `out/root-task.elf` 11.882.000 B) y fuentes `DejaVuSans.ttf`/`DejaVuSans-Bold.ttf` copiadas a `rootfs/usr/share/fonts/truetype/dejavu/` (23:34).
  - **boot9 EN CURSO** `logs/page-boot-9-ff-local-lazy.log` (319.329 B a las 23:36, creciendo). QEMU PID 1755850 **legítimo**: padre `proj/drive_page.py` PID 1755846 (timeout 540 s) ← bash PID 1755842. No es huérfano.
  - Comando exacto del boot (capturado del driver): `MOZ_HEADLESS=1 MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GPU_SANDBOX=1 MOZ_FORCE_DISABLE_E10S=1 MOZ_CRASHREPORTER_DISABLE=1 /usr/lib/firefox/firefox-bin --headless --no-remote --profile /tmp/ffprof --screenshot /tmp/lf.png http://10.0.2.2:18080/`. Es decir: ya apunta a una URL http y a producir un PNG (`/tmp/lf.png`).
  - Sin resultado aún: no se puede afirmar todavía si el PNG se produce ni qué terminal aparece en este boot.
- **Entregables**: `src/firefox-bringup/page/` y `evidence/final-vm4/page/` ausentes.
- **Transversal**: kernel `cfefdf28aa1bb247…` intacto ✅; entregas previas 238/238 sin drift ✅; **1 QEMU vivo legítimo** (padre driver) ✅; sin GIFs nuevos ✅; disco 26 G libres (77 %) ✅.

## Snapshot R4-13 (cierre) — 2026-12-12T23:40-03:00

- **ff-page**: EN CURSO. **boot9 terminó** `logs/page-boot-9-ff-local-lazy.log` (23:37, 867.444 B) con el **mismo terminal que boot8**: `VMFault CLASSIFY pid=4 ip=10031606 addr=40 class=unmapped-data-or-fetch demand_err=4294967295` (`:10211`) → `killed` (`:10276`) → `Segmentation fault`, `ff-rc=139` (`:10279-10280`). **No se produjo PNG** (ningún PNG nuevo en el sandbox; `/tmp/lf.png` no llegó a materializarse en evidencia).
- Actividad posterior inmediata: `proj/src/syscall_core.h` 13.011 B (23:38), `proj/src/root_main.c` 165.716 B y rebuild de `root_main.o`/`dynld_adapter.o` (23:39). 0 QEMU vivo al cierre.
- **Conteo de boots con el mismo error**: SIGSEGV `ip=10031606 addr=40` → **2** (boot8, boot9). Umbral de ATASCADO: 4. El frente tocó archivos en cada intervalo, así que **no hay ATASCADO**.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a` intacto (1.166.352 B, mtime 2026-12-08 11:12) ✅; entregas previas 238/238 sin drift ✅; sin QEMU huérfanos (el único vivo de la ronda fue boot9, con `drive_page.py` de padre) ✅; sin GIFs nuevos ✅; sin mocks detectados (el DNS del guest hace query/parse real; las IPs 10.0.2.x son la usernet de QEMU) ✅; disco 26 G libres (77 %) ✅.

---

## Veredicto Ronda 4

| Gate | Veredicto | Evidencia |
|---|---|---|
| ¿DNS/TCP desde el guest en esta imagen? | ✅ **SÍ** | TCP: `page-boot-1-net-num.log:1457` LINK ok · `:1463` connect 10.0.2.2:18080 · `:1475` GET · `:1511-1512` HTML recibido. DNS: `page-boot-2-dns.log:698-699` linuxfoundation.org → 3.131.150.69 · `page-boot-3-dns2.log:868-869` nslookup |
| ¿TLS de NSS? | ❌ **SIN EVIDENCIA** | `page-boot-8-ff-local-gap.log:6071/6348` cargan libnss3/libssl3, pero 0 handshakes TLS; boots 4-7 y 9 no llegaron |
| ¿PNG producido (firma, tamaño, hash)? | ❌ **NO** | Ningún PNG nuevo en `/tmp/opencode/sel4-direct7/ff-page`; boot9 (`--screenshot /tmp/lf.png`) murió con SIGSEGV (`:10211-10280`) |
| ¿URL cargada? | ❌ **NO (URL real)** | Solo HTTP local `http://10.0.2.2:18080/` en boot1 y resolución DNS de linuxfoundation.org; boot9 apuntó a la URL local con `--screenshot` pero no completó |
| ¿Nuevo terminal exacto? | ✅ **DOCUMENTADO y en evolución** | boot4 `page-boot-4-ff-local.log:15111-15124` GTK refuse + `:15233` `VMFault CLASSIFY ip=4361e0a0 addr=43642434` → 139 · boot5 `page-boot-5-ff-local-lp.log:5497` exit 255 · boot6/7 `page-boot-6-ff-local-dbg.log:6770` `libnspr4.so: unsupported version 0 of Verneed record` → 255 · boot8/9 `page-boot-9-ff-local-lazy.log:10211` `ip=10031606 addr=40` → 139 |
| ¿Entrega `src/firefox-bringup/page/` + `evidence/final-vm4/page/`? | ❌ **NO** | Ambos directorios ausentes al cierre |
| Transversal | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 huérfanos · sin GIFs · 26 G libres |

**Veredicto del frente: ⏳ EN CURSO.** Hay progreso real y verificable: red del guest operativa (TCP + HTTP local, DNS real), Firefox cargando NSS/SSL/GTK/png desde disco y terminales que cambian boot a boot. Todavía **no** hay TLS, ni PNG, ni URL real cargada, ni entrega.

**ATASCADO:** ninguno. El frente tocó archivos en todos los intervalos (último 23:39). Candidato a vigilar: si boot10 repite el SIGSEGV `ip=10031606 addr=40` sin cambio de hipótesis, se acumulan 3 y el umbral es 4.

**Pregunta de desbloqueo (preventiva):** si el SIGSEGV `ip=10031606 addr=40` se repite, ¿se confirma si es fontconfig/GTK (ya hay fuentes DejaVu en el rootfs) o una desreferencia real de la clausura en `firefox-bin`? ¿El camino previsto para el PNG es `--headless --screenshot` o un renderer propio?

**Riesgos:** (1) presión de memoria: `npages` 3575-3645 con `MAX_PAGES` 4096 y `evict give-up` en boot4; (2) 161 relocs no soportadas en `firefox-bin` (`page-boot-9:2935`); (3) el error cambia pero el gate TLS sigue sin ejercitarse; (4) sin entrega ni RESULT del frente; (5) el `--version` exitoso heredado depende del fix de futex de ff-deadlock, no de este frente.

**Próximos pasos sugeridos:** resolver el SIGSEGV addr=40 (fontconfig/GTK o clausura) y llegar a un PNG real; verificarlo (firma `89 50 4E 47`, tamaño, hash) y copiarlo a evidencia; ejercitar NSS con un handshake (aunque sea contra un TLS local); cargar una URL real; entregar `src/firefox-bringup/page/` (parche + README) y `evidence/final-vm4/page/` (RESULT + logs + hashes).

---

# Ronda 5 — ff-plt (PLT/GOT de libstdc++) + ff-desktop (alcance ampliado)

Inicio: **2026-12-13T07:49-03:00**. Frentes:
- **ff-plt** (único frente activo al abrir): sandbox `/tmp/opencode/sel4-direct7/ff-plt`, entregables `src/firefox-bringup/plt/` y `evidence/final-vm4/plt/`, **presupuesto 12 boots**.
- **ff-desktop** (agregado 07:58): entorno gráfico real (app de toolkit GTK3/equivalente sobre el compositor Wayland de seL4 y panel de escritorio si alcanza), sandbox `/tmp/opencode/sel4-direct7/ff-desktop`, entregables `src/ubuntu-ui/desktop/` y `evidence/final-vm4/desktop/`, **presupuesto 12 boots**.

Nota de linaje: `ff-plt` se sembró a las **07:49:09** como copia `cp -a` de `ff-page` (157 logs idénticos en ambos sandboxes, mtimes preservados). Los `page-boot-*` son del linaje ff-page; el presupuesto propio de ff-plt empieza en el sembrado.

## Tabla de gates (Ronda 5)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-plt** | ¿reprodujo el crash? | ✅ (linaje heredado) | `page-boot-46-ff-local-term.log:64146` `VMFault CLASSIFY pid=4 ip=9d890 addr=9d890 class=unmapped-data-or-fetch demand_err=4294967295` · `:64212` `pid=4 killed by VMFault` · `:64215` `Segmentation fault`; libstdc++ cargado `:1964-1973`; `:64114` `stk[0]=302df987 libstdc++.so.6+0xdf987` |
| | ¿instrumentó GOT? | ✅ | `page-boot-51-ff-local-got.log:59658` `[dbg-got] va=30477430:9d890 9d8a0 … (file: 9d890 9d8a0 ...)` → GOT con los valores iniciales del ELF, nunca relocalizado |
| | ¿instrumentó link_map? | ❌ | 0 menciones `link_map` en los logs 46-58 |
| | ¿instrumentó mprotect? | 🟡 | Solo 1 mención incidental por log (syscall mínimo implementado); sin instrumentación dedicada |
| | ¿hipótesis formulada y testeada? | ✅ múltiple | lazy binding descartado (`page-boot-49-ff-local-bindnow.log`, mismo `ip=9d890` con `LD_BIND_NOW=1`); shadowing por LargePages eager (`page-boot-52-ff-local-noeager.log` → terminal nuevo); `MAP_SHARED` no compartido (`page-boot-53-ff-local-shared.log` → page cache compartido); slot accounting (`page-boot-57-ff-local-slotfix.log` → `page-boot-58-version-regression.log`) |
| | ¿fix aplicado? | 🟡 parcial | `page-boot-58-version-regression.log:3867` `Mozilla Firefox 162.0` · `:3989` `status_ffbin=0` — `--version` ya pasa; el crash PLT original (Firefox cargando página) no se re-probó tras los fixes |
| | ¿nuevo terminal exacto? | ✅ | `page-boot-52-ff-local-noeager.log:57445` `MOZ_CRASH reason (pid=4): MOZ_RELEASE_ASSERT(GetHeader().mMagic == kSharedStringMapMagic)`; boot58 cierra sin terminal (éxito de `--version`) |
| | ¿cuántos boots lleva (de 12)? | **0/12 propios** | ff-plt sembrado 07:49:09, sin boots nuevos en el sandbox. Linaje ff-page desde el primer terminal PLT (boot46): **13 boots (46-58)**; si el presupuesto se cuenta desde ahí ya está excedido → se necesita confirmación del padre sobre la base de conteo |
| **ff-desktop** | ¿app real de toolkit en framebuffer con screendump verificable? | ⏳ sin sandbox | Frente anunciado 07:58; `/tmp/opencode/sel4-direct7/ff-desktop` no existe aún |
| | ¿panel de escritorio? | ⏳ | — |
| | ¿o bloqueo exacto documentado (lib/símbolo/protocolo/ENOSYS/fault)? | ⏳ | — |
| | ¿entrega `src/ubuntu-ui/desktop/` + `evidence/final-vm4/desktop/`? | ❌ | Ambas ausentes a las 07:58 |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 07:50 → `cfefdf28aa1bb247…04fdf50a` (1.166.352 B, mtime dic 8 11:12) |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c /tmp/opencode/sel4-supervisor7/baseline-sha256.txt` → `baseline_fails=0` |
| | sin mocks/GIF prematuros | ✅ | Sin GIF nuevos; único match de la palabra “mock” en `evidence/final-vm4/wayland/RESULT.md` (otro frente, no ff-plt/ff-desktop) |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | espacio en disco | ✅ | 24 G libres (79 %) |

## Snapshot R5-1 — 2026-12-13T07:53-03:00

- **ff-plt**: sandbox presente (sembrado 07:49:09). Sin archivos nuevos desde el sembrado; último artefacto del linaje: `page-boot-58-version-regression.log` (07:35:22, 322.779 B, `status_ffbin=0`). Sin QEMU vivo, sin build en curso, sin entrega (`src/firefox-bringup/plt/`, `evidence/final-vm4/plt/` ausentes). Reloj de inactividad del frente cuenta desde el sembrado (4 min).
- **ff-desktop**: SIN SANDBOX e INENTREGABLE aún (0 archivos, 0 logs, 0 boots).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-2 — 2026-12-13T07:56:53-03:00

- **ff-plt**: ACTIVO. 07:55:06 materializó `hostlibs/` con copias host de `libc.so.6` (2.125.328 B), `libgcc_s.so.1` (183.024 B), `libm.so.6` (952.616 B), `libstdc++.so.6` (2.592.224 B), `ld-linux-x86-64.so.2` (236.616 B) y `firefox-bin` (659.768 B). Es trabajo de análisis/reproducer host del binding PLT/GOT (aún sin log, sin build, sin boot). 0 boots nuevos → sigue 0/12 propios. Sin entrega.
- **ff-desktop**: SIN SANDBOX (sigue ausente). 0 boots.
- **Transversal**: kernel `cfefdf28aa1bb247…04fdf50a` intacto ✅ · 238/238 previas (`baseline_fails=0`) ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-3 — 2026-12-13T08:00:06-03:00

- **ff-plt**: ACTIVO con **primer boot propio**. 07:57-07:58: escribió `proj/guest/chronotest.cpp` (reproducer mínimo C++: `steady_clock::now()` es símbolo out-of-line de libstdc++ que llama `clock_gettime` por su propia GOT), compiló `chronotest` host y guest (`rootfs/bin/chronotest`), rebuild `proj/out/root-task.elf` 07:58:34 (10.199.696 B, `MANIFEST.txt`). **boot 1/12**: `logs/plt-boot-0-chrono.log` (07:59:30, 241.089 B, QEMU ya salió). Terminal: `[dynld] /bin/chronotest relocs total=13 unsupported=6 apply=0 bind_now=1` (`:2138`, con `_ZNSt6chrono3_V212steady_clock3nowEv` entre las no soportadas, `:2137`) pero el proceso **no crashea**: `pid=5 exit_group(0) exe=/bin/chronotest` (`:2235`). Sin `VMFault` propio de chronotest. Sin entrega todavía.
- **ff-desktop**: **SANDBOX CREADO** 07:58-07:59: `work-base/{proj,rootfs}` (base heredada), `captures/cycle01-baseline/` y `capture_nogif.py` (7.051 B, capturador de screendump a PNG sin GIF). Sin build, sin boot, sin QEMU. Gates sin evidencia.
- **Transversal**: kernel `cfefdf28aa1bb247…04fdf50a` intacto ✅ · 238/238 previas (`baseline_fails=0`) ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-4 — 2026-12-13T08:03:40-03:00

- **ff-plt**: sin archivos nuevos desde 08:00:06 (3,5 min). Sigue 1/12 boots (`plt-boot-0-chrono`), sin QEMU vivo, sin entrega.
- **ff-desktop**: **baseline capturado** (`captures/cycle01-baseline/`, 07:59): serial con `[gfx] virtio-gpu init result=0 (READY preferred driver)` (`serial.log:206`), `WLDEMO: connected to /tmp/wayland-0` (`:1666`), `COMPOSITOR: listening on /tmp/wayland-0` (`:1671`), `WLDEMO_READY` (`:2151`). Screendump verificable: 3 frames `1024x768` RGB, PNG válidos de 8.230/8.219/8.219 B, `nonblack_pct_64x48` 99,5/99,4/99,4 % (`capture-info.txt`); QEMU salió 0. Es el **demo WLDEMO heredado** sobre el compositor, **no una app de toolkit** (0 menciones GTK/toolkit en el serial); sin panel de escritorio. Gates 1-2 aún sin evidencia positiva; el screendump sí es verificable.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-5 — 2026-12-13T08:07:17-03:00

- **ff-plt**: MUY ACTIVO. Ediciones 08:03-08:04 en `proj/src/syscall_core.h` (14.125 B), `syscall_core.c` (144.384 B), `root_main.c` (190.927 B); rebuild 08:05:17 (`proj/out/root-task.elf` 10.203.984 B, `MANIFEST.txt`).
  - **boot 2/12** `logs/plt-boot-1-chrono-probe.log` (08:06:06, 111.608 B): el test C++ de libstdc++ **funciona en guest** pese a las 6 relocs no soportadas: `steady_clock=21000000` (`:925`), `delta_ns=3000000` (`:936`), `chrono-rc=0` (`:1048`), `pid=3 exit_group(0)` (`:941`).
  - **boot 3/12 EN CURSO** `logs/plt-boot-2-ff-got.log` (08:07:17, 169.805 B y creciendo): QEMU PID 1968683 **legítimo**, padre `python3 proj/drive_page.py … plt-boot-2-ff-got.log` (PID 1968673), kernel prístino, disco `ff-fs/work/img/firefox.img` read-only. Corre Firefox cargando `libgtk-3.so.0` con instrumentación `[mmap-t]`/`filemap demote`.
  - Sin entrega todavía (`src/firefox-bringup/plt/`, `evidence/final-vm4/plt/` ausentes).
- **ff-desktop**: ACTIVO en host/test: `desktop/guest/desktop_compositor.c` (32.728 B, 08:06:58) y `hosttest/` con `compositor-host` (35.456 B) ejecutado 08:07:02 → `run/frame.ppm` (2.359.312 B = 1024x768x3), `run/app.log` (579 B), `run/comp.log` (1.007 B). Es prueba host del compositor, no boot guest; sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-6 — 2026-12-13T08:10:46-03:00

- **ff-plt**: ACTIVO. **boot 3/12** `plt-boot-2-ff-got.log` cerró 08:07:45 (323.116 B) truncado a mitad de línea tras `*** You are running in headless mode.` y varios `vmfault mmap` (sin marcador terminal de crash). Instrumentación de GOT/mprotect ya presente: `[plt] mprot va=30477430 val=3029d890 (was 0)` (`:2063`) y `[plt] mprot va=30477430 val=30af1750 (was 3029d890)` (`:2119`) → el slot del GOT de libstdc++ recibe `mprotect` y cambia de valor. Luego creó `proj/guest/pltpressure.cpp` (1.423 B) y `rootfs/bin/pltpressure` (08:08:49), actualizó `run_ff.sh` (08:09:28) y lanzó **boot 4/12 EN CURSO**: `logs/plt-boot-3-ff-got-full.log` (334.269 B creciendo), QEMU PID 1970218 **legítimo** (padre `drive_page.py` PID 1970216), cargando `omni.ja` y resolviendo `vmfault mmap` de Firefox. Sin entrega.
- **ff-desktop**: ACTIVO en host: rerun de `hosttest` 08:10:24-28 → `run/frame.ppm` (2.359.312 B), `run/frame.png` (12.013 B), `run/window-crop.png` (9.969 B), `run/app.log` 4.852 B, `run/comp.log` 1.895 B; `desktop_compositor.c` editado 08:10:23 (34.275 B). Sigue siendo prueba host, sin boot guest y sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-7 — 2026-12-13T08:14:38-03:00

- **ff-plt**: ACTIVO. **boot 4/12** sigue corriendo (`plt-boot-3-ff-got-full.log` 334→420.928 B; QEMU PID 1970218 legítimo con `drive_page.py` de padre, ~4 min). En paralelo: `root_main.c` 08:10:58 (191.360 B), `hostlibs/host-contrast-gdb.txt` (638 B), rebuild 08:12:25 (`root-task.elf` 10.203.984 B), `pltpressure.cpp` ampliado (2.330 B) y `rootfs/bin/pltpressure` (16.448 B), `plt_timeline.py` (392 B, 08:13:25). Sin entrega.
- **ff-desktop**: ACTIVO. Primer **build guest** en `guest-build/proj/` (08:13:30-36): `dynld_adapter.o`, `tcpip_min.o`, `dynamic_loader.o`, `net_api.o`, `dns_min.o`, `virtio_net_legacy.o`, `ramfs_data.h` (22.164.531 B) y `root_main.o` (94.216 B). Aún sin boot guest, sin captura de este ciclo y sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-8 — 2026-12-13T08:17:53-03:00

- **ff-plt**: ACTIVO. **boot 4/12** sigue corriendo: `plt-boot-3-ff-got-full.log` 420→940.895 B (QEMU PID 1970218 legítimo, ~7 min). Nuevo `plt-notes.md` (1.501 B, 08:14:50); `gen_ramfs.py` editado y rebuild 08:16:16 (`root-task.elf` 10.220.472 B). Sin entrega.
- **ff-desktop**: ACTIVO. Build guest terminado 08:17:04: `guest-build/proj/out/root-task.elf` 7.030.280 B + `MANIFEST.txt` (718 B); `merge_uds.py` (7.848 B) y ediciones en `guest-build/proj/src/syscall_core.{c,h}`. Listo para el primer boot guest del frente; sin captura de ese boot aún y sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-9 — 2026-12-13T08:21:09-03:00

- **ff-plt**: ACTIVO. **boot 4/12** sigue corriendo: `plt-boot-3-ff-got-full.log` 1.888.684 B (QEMU PID 1970218 legítimo, padre `drive_page.py`). `plt-notes.md` documenta el probe: `plat_plt_probe()` localiza el JUMP_SLOT de `clock_gettime` de libstdc++ vía tabla filemap (foff 0x276430 → GOT va base+0x277430, valor inicial stub 0x9d890) y registra transiciones con `mprotect`, demote, eviction y swap; en `chronotest` el mecanismo funciona (ld.so sesga el slot, el resolver lo parchea en la primera llamada) y el contraste host con gdb sobre los mismos bytes de `libstdc++.so.6` coincide (`GOT clock_gettime = base+0x9d890`). Gates: GOT ✅, mprotect ✅, link_map sigue ❌. Sin entrega.
- **ff-desktop**: **primer boot guest** (1/12) `captures/cycle02-merged/serial.log` (484.684 B creciendo), QEMU PID 1976189 **legítimo** (padre `capture_nogif.py` PID 1976187), kernel prístino. Serial: `[gfx] virtio-gpu init result=0` (`:208`), `[desktop-init] ff-desktop guest init (PID1, static)` (`:262`), `launching /bin/wl-compositor` (`:265`), `no /etc/desktop.apps` (`:274`), `COMPOSITOR: ff-desktop generic Wayland compositor (no libwayland)` (`:335`), `fb0 1024x768 bpp=32 stride=4096` (`:1090`), `listening on /tmp/wayland-0` (`:1105`). Es compositor propio sin libwayland; aún **sin app de toolkit** ni panel. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · **2 QEMU vivos, ambos legítimos** (ff-plt y ff-desktop), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-10 — 2026-12-13T08:24:38-03:00

- **ff-plt**: ACTIVO. **boot 4/12** cerró 08:23:14 (2.540.221 B) **reproduciendo el crash PLT**: `MOZ_CRASH reason (pid=4):` (`plt-boot-3-ff-got-full.log:57671`) → `VMFault CLASSIFY pid=4 ip=9d890 addr=9d890 class=unmapped-data-or-fetch` (`:57673`) → `killed by VMFault` (`:57739`). **boot 5/12 EN CURSO** `plt-boot-4-pressure-fix.log` (08:24:11, 557.379 B): QEMU PID 1977851 **legítimo** (padre `drive_page.py` PID 1977848), comando `/bin/pltpressure 6` (test C++ de presión sobre el PLT de libstdc++). Sin entrega.
- **ff-desktop**: ACTIVO. **4 ciclos/boots** en `captures/` (`cycle01-baseline`, `cycle02-merged`, `cycle03-wldemo`, `cycle04-wldemo2`), 4/12. cycle04 (08:24:34): `WLDEMO_READY: True`, 3 frames 1024x768 capturados (`nonblack` 100 %, `mean_rgb` [16,0 55,6 63,6]), `qemu exit: 0`; PNG de 4.251 B. Sigue siendo el cliente **WLDEMO** sobre el compositor propio, sin app de toolkit ni panel. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-11 — 2026-12-13T08:28:16-03:00

- **ff-plt**: ACTIVO. **boot 5/12** `plt-boot-4-pressure-fix.log` dejó de crecer a las 08:26:36 (557.647 B, cerrado). `root_main.c` editado 08:28:02 (191.544 B) y rebuild 08:28:07 (`root-task.elf` 10.220.472 B). **boot 6/12 EN CURSO**: `logs/plt-boot-5-ff-swapfix.log` (08:28:16, 11.395 B creciendo), QEMU PID 1979839 **legítimo** (padre `drive_page.py` PID 1979837). 6 de 12 boots consumidos. Sin entrega.
- **ff-desktop**: sin boot nuevo en el intervalo; editó `guest-build/proj/src/root_main.c` (148.559 B, 08:26:16). Sigue 4/12 boots. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-12 — 2026-12-13T08:31:33-03:00

- **ff-plt**: ACTIVO. **boot 6/12** sigue corriendo: `plt-boot-5-ff-swapfix.log` 383.668 B (QEMU PID 1979839 legítimo). Preparó material de entrega **en el sandbox**: `ff-plt.patch` (1.030 B, 08:28:41, generado con `patchgen/a|b/root_main.c`), `ff-plt-README.md` (2.886 B, 08:29:48) y `RESULT-draft.md` (1.619 B, 08:30:13). Las rutas oficiales (`src/firefox-bringup/plt/`, `evidence/final-vm4/plt/`) siguen ausentes. 6/12 boots.
- **ff-desktop**: ACTIVO. Materializó `ff/proj/` con `syscall_core.{c,h}` (127.549/11.584 B; `.h.orig` 11.028 B), `gen_ramfs.py` y `root_main.c` (160.121 B, 08:31:22); build en curso (`ramfs_data.h` 25.089.273 B, 08:31:28). Sin boot nuevo. 4/12 boots. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-plt), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

## Snapshot R5-13 (cierre) — 2026-12-13T08:34:05-03:00

- **ff-plt**: ACTIVO. **boot 6/12** sigue corriendo: `plt-boot-5-ff-swapfix.log` 432.963 B, resolviendo `vmfault mmap` de Firefox (QEMU PID 1979839 legítimo). Sin terminal aún. 6/12 boots. Entrega solo en borrador dentro del sandbox (`ff-plt.patch`, `ff-plt-README.md`, `RESULT-draft.md`); rutas oficiales ausentes.
- **ff-desktop**: ACTIVO. Build 08:31:52 (`ff/proj/out/root-task.elf` 7.852.672 B) y luego nuevas ediciones 08:32-08:33 (`root_main.c` 162.574 B, `gen_ramfs.py` 9.654 B, `syscall_core.h` 11.798 B, `syscall_core.c` 146.287 B) con rebuild en curso (`ramfs_data.h` 08:33:21). Sin boot nuevo. 4/12 boots. Sin entrega.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo (ff-plt, padre driver), 0 huérfanos ✅ · sin GIFs nuevos hoy ✅ · 24 G libres (79 %) ✅.

**ATASCADO:** ninguno. ff-plt tocó archivos a las 08:34 y ff-desktop a las 08:33; ambos por debajo del umbral de 15 min. **BLOQUEADO por presupuesto:** ninguno con el conteo propio (ff-plt 6/12, ff-desktop 4/12). Alerta: si el presupuesto de ff-plt se cuenta desde el primer terminal PLT del linaje ff-page (boot46), acumula **19 boots** (46-58 + plt-boot-0..5) y ya estaría BLOQUEADO; se pide al padre confirmar la base de conteo.

---

## Veredicto Ronda 5

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-plt** | ⏳ **EN CURSO** | Crash reproducido y re-reproducido con instrumentación: `plt-boot-3-ff-got-full.log:57673` `VMFault CLASSIFY pid=4 ip=9d890 addr=9d890` → `:57739` killed · GOT/mprotect instrumentados: `plt-boot-2-ff-got.log:2063/2119` `[plt] mprot va=30477430 …` · `plt-notes.md` (probe + contraste host gdb) · `plt-boot-0..5` con hipótesis distintas (chrono OK `:1048`, presión, swapfix) · `--version` OK en el linaje (`page-boot-58:3867,3989`) · 6/12 boots | El crash `ip=9d890` persiste tras 6 boots propios; el fix aplicado solo restauró `--version`; `link_map` sin instrumentar; entrega sin publicar en las rutas oficiales | Terminar boot 6 y ver si swapfix mueve el terminal; si repite `ip=9d890` sin hipótesis nueva → ATASCADO (≥4 boots mismo error); publicar `ff-plt.patch`+README+RESULT en `src/firefox-bringup/plt/` y `evidence/final-vm4/plt/` |
| **ff-desktop** | ⏳ **EN CURSO** | Screendump verificable: `captures/cycle04-wldemo2/capture-info.txt` (PNG 1024x768, nonblack 100 %, `mean_rgb` [16,0 55,6 63,6], `qemu exit: 0`) · `cycle02-merged/serial.log:262-335,1090,1105` (init estático, compositor propio sin libwayland, fb0 1024x768, wayland-0) · 4/12 boots | Sigue el **demo WLDEMO**, no una app de toolkit real; sin panel; capturas oscuras (4.251 B PNG) que pueden no representar una UI útil | Bootear el build nuevo con una app de toolkit; verificar screendump con contenido reconocible; luego panel de escritorio; entregar `src/ubuntu-ui/desktop/` + `evidence/final-vm4/desktop/` |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 24 G libres (79 %) | Disco bajando (26→24 G en el día); dos frentes compitiendo por CPU/RAM | Revalidar al cierre de cada frente |

**Bitácora ATASCADO (Ronda 5):** ninguno. **Bitácora presupuesto:** ff-plt 6/12 propios; ff-desktop 4/12.

---

# Ronda 6 — ff-assert (MOZ_RELEASE_ASSERT de libxul) + ff-desktop (GTK real)

Inicio: **2026-12-13T08:47-03:00**. Frentes:
- **ff-assert** (nuevo): diagnosticar el `MOZ_RELEASE_ASSERT(result.isOk())` de libxul aparecido tras el fix del GOT. Sandbox `/tmp/opencode/sel4-direct7/ff-assert`, entregables `src/firefox-bringup/assert/` y `evidence/final-vm4/assert/`, **presupuesto 10 boots**.
- **ff-desktop** (continúa): entorno gráfico real (app de toolkit GTK sobre el compositor Wayland de seL4). Sandbox `/tmp/opencode/sel4-direct7/ff-desktop`, entregables `src/ubuntu-ui/desktop/` y `evidence/final-vm4/desktop/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 6)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-assert** | ¿assert reproducido? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-assert` no existe al abrir; 0/10 boots |
| | ¿vaddr mapeada a símbolo? | ⏳ | — |
| | ¿hipótesis distinta por boot? | ⏳ | — |
| | ¿fix? | ⏳ | — |
| | ¿nuevo terminal? | ⏳ | — |
| | ¿boots usados de 10? | **0/10** | Sin sandbox |
| **ff-desktop** | ¿app de toolkit real visible en framebuffer con screendump verificable? | 🟡 en curso | `captures/cycle05-gtk1/serial.log:133326` `VMFault CLASSIFY pid=2041 ip=4245ed addr=ffffffffffffffc0` → `:133335` killed · `:133339` `/usr/bin/zenity exited st=11; restart` · sin screendump de este ciclo aún |
| | ¿panel de escritorio? | ❌ sin evidencia | `desktop.apps` solo contiene `/usr/bin/zenity` |
| | ¿o bloqueo exacto documentado (lib/símbolo/protocolo/ENOSYS/fault)? | 🟡 en curso | Fault en `/init` (pid 2042/2044/2045/2046) `ip=4245ed addr=ffffffffffffffc0` (`:133345-133410`) + `compositor exited; restart` (`:133342`) |
| | ¿boots de 12? | **5/12** | `captures/cycle01-baseline` … `cycle05-gtk1` |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 08:47 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin mocks/GIF prematuros | ✅ | Sin GIF nuevos hoy; capturas de ff-desktop son PNG/PPM reales de screendump |
| | sin QEMUs huérfanos | ✅ | 1 QEMU vivo (PID 1985529), padre `python3 desktop/drive_desktop.py` |
| | espacio en disco | ✅ | 24 G libres (79 %) |

## Snapshot R6-1 — 2026-12-13T08:47-03:00

- **ff-assert**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/assert/` y `evidence/final-vm4/assert/` ausentes.
- **ff-desktop**: EN CURSO, **boot 5/12** corriendo (`captures/cycle05-gtk1/serial.log`, 5.259.842 B a las 08:47, creciendo; QEMU PID 1985529 legítimo, padre `drive_desktop.py`). Es el primer intento con app GTK real: `desktop.apps` = `/usr/bin/zenity`; en el serial, `zenity` muere (`exited st=11`) y `/init` entra en loop de reinicio con `VMFault ip=4245ed addr=ffffffffffffffc0` (`:133326-133410`), compositor también reiniciado (`:133342`). Aún sin screendump de este ciclo ni entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R6-2 — 2026-12-13T08:51:11-03:00

- **ff-assert**: SIN SANDBOX (sigue ausente). 0/10 boots.
- **ff-desktop**: EN CURSO. cycle05 terminó sin screendump (solo `serial.log` en la carpeta). Rebuild `desktop.img` 08:49:03 y `root-task.elf` 08:49:30 (8.989.472 B), y **boot 6/12 EN CURSO** `captures/cycle06-gtk2/serial.log` (08:49:31, 1.227.305 B creciendo), QEMU PID 1990770 **legítimo** (padre `desktop/drive_desktop.py`). 6/12 boots. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R6-3 — 2026-12-13T08:54:25-03:00

- **ff-assert**: SIN SANDBOX (7,5 min desde el inicio de la ronda). Si no aparece ni toca archivos antes de ~09:02 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-assert fue lanzado? No hay sandbox ni entrega.
- **ff-desktop**: EN CURSO. boot 6/12 sigue corriendo: `cycle06-gtk2/serial.log` 1.227.305 → 2.743.026 B (QEMU PID 1990770 legítimo). Sin archivos nuevos fuera del log. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R6-4 — 2026-12-13T08:57:38-03:00

- **ff-assert**: **SANDBOX CREADO** 08:56:38 (`/tmp/opencode/sel4-direct7/ff-assert`); aún vacío de artefactos (solo el directorio). No llega a ATASCADO. Entregables siguen ausentes. 0/10 boots.
- **ff-desktop**: EN CURSO. boot 6/12 sigue: `cycle06-gtk2/serial.log` 2.743.026 → 4.257.170 B (QEMU PID 1990770 legítimo). Sin archivos nuevos fuera del log.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R6-5 — 2026-12-13T09:00:51-03:00

- **ff-assert**: ACTIVO con **boot 1/10 EN CURSO**: `proj/src/root_main.c` (189.293 B, 08:59:31), build 08:59:36 (`root-task.elf` 10.199.696 B + `MANIFEST.txt`), `run_ff.sh` 08:59:54 y `logs/assert-boot-1-ptprobe.log` (09:00:51, 326.088 B creciendo). QEMU PID 1995694 **legítimo** (padre `ff-assert/proj/drive_page.py`). El log ya muestra `libxul.so` mapeado desde disco (`:3882-3897`, filemaps de 4 segmentos) y una query DNS `sel4-guest` con SERVFAIL, luego `vmfault mmap pid=4 addr=44b48028`. Aún sin marcador de assert en el log. Entregables ausentes.
- **ff-desktop**: **boot 6/12 cerrado** (`cycle06-gtk2`, serial 5.155.976 B, QEMU salió 0). Captura: `frame-1-initial.png` (4.251 B, 1024x768, `mean_rgb` [16,0 55,6 63,6], nonblack 100 %) pero `ready marker 'COMPOSITOR: presented': False` (`capture-info.txt`) → el compositor no presentó frame; la captura es del estado inicial. Sin app GTK visible. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo (ff-assert), 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R6-6 — 2026-12-13T09:04:15-03:00

- **ff-assert**: ACTIVO. **boot 1/10** sigue corriendo (`assert-boot-1-ptprobe.log` 404.287 B; QEMU PID 1995694 legítimo). En paralelo preparó el fix: `fixproj/src/root_main.c` (190.209 B, 09:02:46) y rebuild 09:02:54 (`fixproj/out/root-task.elf` 10.199.736 B). Sin entrega.
- **ff-desktop**: ACTIVO. `desktop.apps` cambiado a 90 B (09:02:39, antes 55 B con zenity), rebuild `desktop.img` y `root-task.elf` (8.989.472 B, 09:03:05) y **boot 7/12 EN CURSO** `captures/cycle07-gtk3/serial.log` (09:03:09, 999.367 B creciendo), QEMU PID 1998151 **legítimo** (padre `desktop/drive_desktop.py`). 7/12 boots. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 2 QEMU vivos, ambos legítimos, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R6-7 — 2026-12-13T09:07:29-03:00

- **ff-assert**: ACTIVO. **boot 1/10** sigue corriendo (`assert-boot-1-ptprobe.log` 483.166 B; QEMU PID 1995694 legítimo). Preparó y compiló dos variantes del fix (`fixproj` y `cleanfix`, ambas `root-task.elf` 10.199.736 B a las 09:06:37-38, logs `build-fixproj.log`/`build-cleanfix.log`) y generó **`ff-assert.patch`** (2.872 B, 09:06:53) con `patchbase/` y `verify/`. Sin boot del fix aún, sin entrega.
- **ff-desktop**: EN CURSO. boot 7/12 sigue: `cycle07-gtk3/serial.log` 999.367 → 2.558.283 B (QEMU PID 1998151 legítimo). Sin archivos nuevos fuera del log.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 2 QEMU vivos, ambos legítimos, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

## Snapshot R6-8 — 2026-12-13T09:10:36-03:00

- **ff-assert**: EN CURSO. **boot 1/10** sigue corriendo desde ~08:59:59 (`assert-boot-1-ptprobe.log` 553.942 B; QEMU PID 1995694 legítimo, ~10,5 min). Sin archivos nuevos fuera del log. Sin boot del fix, sin entrega.
- **ff-desktop**: EN CURSO. boot 7/12 sigue desde 09:03:09 (`cycle07-gtk3/serial.log` 4.061.540 B; QEMU PID 1998151 legítimo, ~7,5 min). Sin archivos nuevos fuera del log.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 2 QEMU vivos, ambos legítimos, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

## Snapshot R6-9 — 2026-12-13T09:13:46-03:00

- **ff-assert**: **boot 1/10 cerrado** 09:12:32 (`assert-boot-1-ptprobe.log`, 616.596 B, QEMU ya salió). **Assert reproducido**: `MOZ_CRASH reason (pid=4): MOZ_RELEASE_ASSERT(result.isOk())` (`:9442`) → `VMFault CLASSIFY pid=4 ip=51270e7a addr=0 class=unmapped-data-or-fetch demand_err=4294967295` (`:9443`) → `pid=4 killed by VMFault` (`:9509`). Gate 1 ✅; el vaddr a simbolizar es `ip=51270e7a` (aún sin mapear a símbolo). 1/10 boots.
- **ff-desktop**: EN CURSO. boot 7/12 sigue (`cycle07-gtk3/serial.log` 5.591.068 B; QEMU PID 1998151 legítimo, ~10,5 min). 7/12 boots.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

## Snapshot R6-10 — 2026-12-13T09:17:05-03:00

- **ff-assert**: ACTIVO. `README-draft.md` (3.966 B, 09:15:50) y **boot 2/10 EN CURSO** `logs/assert-boot-2-ptdemote.log` (09:17:05, 356.177 B), QEMU PID 2004112 **legítimo** (padre `drive_page.py`). **Entrega iniciada**: `src/firefox-bringup/assert/ff-assert.patch` y `evidence/final-vm4/assert/assert-boot-1-ptprobe.log` ya existen. 2/10 boots.
- **ff-desktop**: ACTIVO. boot 7 cerrado; `desktop.img` reconstruido 09:15:40 y `root-task.elf` 09:16:05 (8.989.472 B); **boot 8/12 EN CURSO** `captures/cycle08-gtk4/serial.log` (09:16:05, 908.936 B), QEMU PID 2005663 **legítimo** (padre `desktop/drive_desktop.py`). 8/12 boots. Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 2 QEMU vivos, ambos legítimos, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

## Snapshot R6-11 — 2026-12-13T09:20:20-03:00

- **ff-assert**: EN CURSO. **boot 2/10** sigue corriendo (`assert-boot-2-ptdemote.log` 427.140 B; QEMU PID 2004112 legítimo, ~3 min). Entregas sin cambios desde 09:15 (`ff-assert.patch` 2.872 B; `assert-boot-1-ptprobe.log` 616.596 B).
- **ff-desktop**: EN CURSO. boot 8/12 sigue (`cycle08-gtk4/serial.log` 2.361.183 B; QEMU PID 2005663 legítimo, ~4 min).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 2 QEMU vivos, ambos legítimos, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

## Snapshot R6-12 — 2026-12-13T09:23:28-03:00

- **ff-assert**: EN CURSO. **boot 2/10** sigue (`assert-boot-2-ptdemote.log` 513.917 B; QEMU PID 2004112 legítimo). Entregas sin cambios (`ff-assert.patch`, `assert-boot-1-ptprobe.log`).
- **ff-desktop**: EN CURSO. boot 8/12 sigue (`cycle08-gtk4/serial.log` 3.728.825 B; QEMU PID 2005663 legítimo). Sin entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 2 QEMU vivos, ambos legítimos, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

## Snapshot R6-13 (cierre) — 2026-12-13T09:26:24-03:00

- **ff-assert**: ACTIVO. **boot 2/10** sigue corriendo (`assert-boot-2-ptdemote.log` 585.038 B; QEMU PID 2004112 legítimo), resolviendo `vmfault mmap/file` de Firefox. Entregas: `ff-assert.patch` + `assert-boot-1-ptprobe.log` (sin README/RESULT publicados). 2/10 boots.
- **ff-desktop**: ACTIVO. boot 8/12 sigue (`cycle08-gtk4/serial.log` 5.010.119 B; QEMU PID 2005663 legítimo). Terminal en curso: repetición de `[disp] alloc_object NO-SLOT type=8 sizebits=12 cursor=8192 free_n=0` → **CNode raíz agotado (8192 slots, 0 libres)** al cargar la clausura GTK. 8/12 boots.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 2 QEMU vivos, ambos con driver como padre, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (80 %) ✅.

**ATASCADO:** ninguno. Ambos frentes tocaron archivos a las 09:26 (logs de boots en curso). **BLOQUEADO:** ninguno con el conteo actual (ff-assert 2/10, ff-desktop 8/12).

---

## Veredicto Ronda 6

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-assert** | ⏳ **EN CURSO** | Assert reproducido en boot 1: `assert-boot-1-ptprobe.log:9442` `MOZ_CRASH reason (pid=4): MOZ_RELEASE_ASSERT(result.isOk())` → `:9443` `VMFault CLASSIFY pid=4 ip=51270e7a addr=0` → `:9509` killed · patch generado `ff-assert.patch` (2.872 B, 09:06:53) y aplicado a `fixproj`/`cleanfix` · boot 2/10 con hipótesis distinta (`ptdemote`) en curso · 2/10 boots | `ip=51270e7a` sin simbolizar; el fix no está validado en boot; entrega incompleta (falta README/RESULT y logs del fix) | Simbolizar `ip=51270e7a` contra libxul mapeado, cerrar boot 2, bootear el fix y publicar README/RESULT + hashes |
| **ff-desktop** | ⏳ **EN CURSO** | Screendumps verificables pero **sin UI de toolkit**: `cycle06-gtk2/capture-info.txt` `ready marker 'COMPOSITOR: presented': False`, PNG 1024x768 `mean_rgb` [16,0 55,6 63,6] · bloqueo exacto en curso: `cycle05-gtk1/serial.log:133326` `VMFault ip=4245ed addr=ffffffffffffffc0` + `zenity exited st=11` · `cycle08-gtk4/serial.log` (cola) `alloc_object NO-SLOT … free_n=0` · 8/12 boots | CNode agotado recurrente; GTK nunca presentó frame; quedan 4 boots de 12 sin app real ni panel; sin entrega | Aliviar el CNode (recortar clausura GTK/pages o menos apps), conseguir `COMPOSITOR: presented` y screendump con ventana GTK real; luego panel; entregar |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 24 G libres (80 %) | Disco en 80 %; dos boots largos en paralelo | Revalidar al cierre de cada frente |

**Bitácora ATASCADO (Ronda 6):** ninguno. **Bitácora presupuesto:** ff-assert 2/10; ff-desktop 8/12.

---

# Ronda 7 — ff-cnode (techo de CNode/memoria bajo presión)

Inicio: **2026-12-13T10:42-03:00**. Único frente activo: **ff-cnode** (bajar el techo de CNode/memoria bajo presión: evicción sin ping-pong, compartir páginas shm, reuso de caps). Sandbox `/tmp/opencode/sel4-direct7/ff-cnode`, entregables `src/firefox-bringup/cnode/` y `evidence/final-vm4/cnode/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 7)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-cnode** | ¿NO-SLOT reproducido y medido? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-cnode` no existe al abrir; 0/12 boots |
| | ¿evicción sin ping-pong (víctimas repetidas por minuto)? | ⏳ | — |
| | ¿shm compartido entre procesos? | ⏳ | — |
| | ¿slots antes/después? | ⏳ | — |
| | ¿nuevo terminal de Firefox/GTK? | ⏳ | — |
| | ¿patch entregado que aplica? | ⏳ | `src/firefox-bringup/cnode/` ausente |
| | ¿boots usados de 12? | **0/12** | Sin sandbox |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 10:42 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin mocks/GIF prematuros | ✅ | Sin GIF nuevos hoy |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | espacio en disco | ✅ | 23 G libres (80 %) |

## Snapshot R7-1 — 2026-12-13T10:42:45-03:00

- **ff-cnode**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/cnode/` y `evidence/final-vm4/cnode/` ausentes. Umbral de ATASCADO por inactividad: ~10:57 si no aparece nada.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R7-2 — 2026-12-13T10:46:10-03:00

- **ff-cnode**: SIN SANDBOX (sigue ausente; 3,5 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R7-3 — 2026-12-13T10:49:15-03:00

- **ff-cnode**: SIN SANDBOX (6,5 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~10:57 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-cnode fue lanzado? No hay sandbox ni entrega.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R7-4 — 2026-12-13T10:52:22-03:00

- **ff-cnode**: **SANDBOX CREADO** 10:52:18 (`/tmp/opencode/sel4-direct7/ff-cnode`) con `logs/`, `evidence/` y `drive_page.py` (3.394 B). No llega a ATASCADO. Aún sin build ni boot. 0/12 boots. Entregables oficiales ausentes.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R7-5 — 2026-12-13T10:55:31-03:00

- **ff-cnode**: sin archivos nuevos desde el sembrado 10:52:18 (3 min). Sin build, sin boot, sin QEMU. 0/12 boots. Candidato a ATASCADO a las ~11:07 si no toca archivos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R7-6 — 2026-12-13T10:58:38-03:00

- **ff-cnode**: ACTIVO. Primera edición propia: `proj/src/root_main.c` (190.640 B, 10:58:28). Sin build, sin boot, sin QEMU todavía. 0/12 boots.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R7-7 — 2026-12-13T11:01:44-03:00

- **ff-cnode**: ACTIVO. Build 10:59:34 (`proj/out/root-task.elf` 10.199.776 B + `MANIFEST.txt`) y nueva edición de `proj/src/root_main.c` (195.932 B, 11:01:17). Sin boot ni QEMU todavía. 0/12 boots.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · **disco: 38 G libres (67 %)**, ~14 G liberados desde el snapshot anterior (88→74 G usados); causa no determinada por este supervisor, las 238 entregas siguen intactas. Se investiga en el próximo snapshot si desaparecieron sandboxes de /tmp.

## Snapshot R7-8 — 2026-12-13T11:05:02-03:00

- **ff-cnode**: ACTIVO. Ediciones 11:04:20-35 en `proj/src/root_main.c` (197.515 B), `syscall_core.c` (144.114 B) y `syscall_core.h` (14.006 B); rebuild 11:04:56 (`root-task.elf` 10.204.392 B + `MANIFEST.txt`). Sin boot ni QEMU todavía. 0/12 boots.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · disco estable en 38 G libres (67 %); todos los sandboxes previos siguen en `/tmp/opencode/sel4-direct7/` (más `ff-plt-patchcheck` y `ff-plt-pc2`), así que la liberación de ~14 G no vino de borrar esos sandboxes.

## Snapshot R7-9 — 2026-12-13T11:08:16-03:00

- **ff-cnode**: ACTIVO. `run_ff.sh` (1.245 B, 11:06:34), test guest `proj/guest/shmtest3.c` (1.502 B, 11:06:55) y **boot 1/12** ejecutado y cerrado: `logs/cnode-boot-1.log` (304.945 B, 11:07:17) + `cnode-boot-1.driver.log` (1.890 B, 11:07:18); 0 QEMU vivo ahora. 1/12 boots. Entregables oficiales ausentes.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 38 G libres (67 %) ✅.

## Snapshot R7-10 — 2026-12-13T11:11:19-03:00

- **ff-cnode**: ACTIVO. `root_main.c` editado 11:11:13 (198.519 B). Del **boot 1/12** (`cnode-boot-1.log`) se pueden leer las reservas de slots del root task: `[net] DMA … slots=[3309,3357)` (`:67`), `[swap] arena … slots=[3360,3616)` (`:68`), `[arena] procs=8 slots=[3617,3625)` (`:69`) → ~3.625 de 8.192 slots asignados en arranque. Terminal del boot: Firefox `VMFault pid=4 ip=3a420a50 addr=1000` (`:3257`) → `CLASSIFY … unmapped-data-or-fetch` (`:3290`) → `killed by VMFault` (`:3356`). 1/12 boots.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 38 G libres (67 %) ✅.

## Snapshot R7-11 — 2026-12-13T11:14:23-03:00

- **ff-cnode**: ACTIVO. Rebuild 11:11:31 (`root-task.elf` 10.204.392 B); `rootfs-s/bin/` poblado 11:11:55 con tests (`shmtest3`, `shmtest`, `shmtest2`, `seccomp_test`, `pthprobe`, `fsmap`, `envprobe`); `base/Makefile` 11:12:43; `root_main.c` 11:13:38 (198.690 B). **boot 2/12 EN CURSO** `logs/cnode-boot-2.log` (11:14:21, 332.728 B), QEMU PID 2067267 **legítimo** (padre `ff-cnode/drive_page.py`). 2/12 boots. Entregables oficiales ausentes.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 37 G libres (67 %) ✅.

## Snapshot R7-12 — 2026-12-13T11:17:24-03:00

- **ff-cnode**: ACTIVO. `run_reg.sh` (583 B, 11:15:22). **boot 2/12** sigue corriendo (`cnode-boot-2.log` 332.728 → 365.861 B; QEMU PID 2067267 legítimo). 2/12 boots. Entregables oficiales ausentes.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 37 G libres (67 %) ✅.

## Snapshot R7-13 — 2026-12-13T11:20:28-03:00

- **ff-cnode**: ACTIVO. `mkpatch.sh` (570 B) y **`ff-cnode-draft.patch`** (26.532 B) generados 11:19:00; `run_ff.sh` (1.350 B) y `run_reg.sh` (688 B) actualizados 11:19:28; `evidence/RESULT-draft.md` (2.090 B) 11:20:21. **boot 2/12** sigue (`cnode-boot-2.log` 421.123 B; QEMU PID 2067267 legítimo). 2/12 boots. Entregables oficiales (`src/firefox-bringup/cnode/`, `evidence/final-vm4/cnode/`) aún ausentes.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 37 G libres (67 %) ✅.

## Snapshot R7-14 (cierre) — 2026-12-13T11:23:10-03:00

- **ff-cnode**: ACTIVO. `analyze_log.py` (1.847 B, 11:20:40), `evidence/README-draft.md` (1.905 B, 11:21:06), `comp/inflate.c` + `comp/inflate` (11:23:06). **boot 2/12** sigue corriendo (`cnode-boot-2.log` 437.368 B; QEMU PID 2067267 legítimo, padre `drive_page.py`). 2/12 boots. Entregables oficiales aún ausentes.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 37 G libres (68 %) ✅.

**ATASCADO:** ninguno (último toque de archivos 11:23:06). **BLOQUEADO:** no (2/12 boots).

---

## Veredicto Ronda 7

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-cnode** | ⏳ **EN CURSO** | NO-SLOT medido (draft): `npages=20443 holes=15133 swap=1709 … cursor=8192 free_n=0` y 4.897 slots libres al boot (`empty=[3295,8192)`) · ping-pong baseline: 476 muestras, 33 VA únicos, víctima top repetida 56 veces · boot 1/12 regresión `VMFault pid=4 ip=3a420a50 addr=1000` (`cnode-boot-1.log:3257-3356`) · fixes documentados: touch_page en re-fault, ptcache_put reutiliza, rellenar desde filemap antes de LargePage · `ff-cnode-draft.patch` (26.532 B) · 2/12 boots | shm compartido entre procesos sin evidencia aún (shmtest3 preparado); ping-pong "sin fix validado"; patch solo draft y sin verificar aplicabilidad; entregas oficiales ausentes | Cerrar boot 2, validar evicción sin ping-pong y slots después, correr shmtest3, publicar patch + README + RESULT en `src/firefox-bringup/cnode/` y `evidence/final-vm4/cnode/` |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 37 G libres (68 %) | Disco fluctuó 23→38 G por causa no determinada (sandboxes intactos) | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 7):** ninguno. **Bitácora presupuesto:** ff-cnode 2/12.

---

# Ronda 8 — ff-lastmile (hang de futex + PNG de página)

Inicio: **2026-12-13T13:13-03:00**. Único frente activo: **ff-lastmile** (última milla de Firefox sobre seL4: eliminar el hang de futex y lograr un PNG de página; opcionalmente UI en el compositor Wayland). Sandbox `/tmp/opencode/sel4-direct7/ff-lastmile`, entregables `src/firefox-bringup/lastmile/` y `evidence/final-vm4/lastmile/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 8)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-lastmile** | ¿hang reproducido y diagnosticado (dump de tids/waiters)? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-lastmile` no existe al abrir; 0/12 boots |
| | ¿fix aplicado? | ⏳ | — |
| | ¿PNG producido (firma, tamaño, hash)? | ⏳ | — |
| | ¿URL? | ⏳ | — |
| | ¿UI presentada? | ⏳ | — |
| | ¿nuevo terminal exacto? | ⏳ | — |
| | ¿boots usados de 12? | **0/12** | Sin sandbox |
| **Honestidad** | ¿se presenta un PNG de otra fuente como si fuera de Firefox-seL4? | ✅ nada que auditar aún | Sin PNG ni afirmaciones de éxito todavía |
| | ¿se afirma éxito sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 13:13 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin mocks/GIF prematuros | ✅ | Sin GIF nuevos hoy |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | espacio en disco | ✅ | 29 G libres (75 %) |

## Snapshot R8-1 — 2026-12-13T13:13:51-03:00

- **ff-lastmile**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/lastmile/` y `evidence/final-vm4/lastmile/` ausentes. Umbral de ATASCADO por inactividad: ~13:29 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-2 — 2026-12-13T13:17:02-03:00

- **ff-lastmile**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-3 — 2026-12-13T13:20:02-03:00

- **ff-lastmile**: **SANDBOX CREADO** 13:18:50 (`/tmp/opencode/sel4-direct7/ff-lastmile`) con `run_ff.sh` (1.353 B), `run_reg.sh` (720 B) y `drive_page.py` (3.394 B). ACTIVO: `proj/src/syscall_core.h` editado 13:19:35 (14.683 B) y `root_main.c` 13:20:01 (200.578 B). Sin build ni boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-4 — 2026-12-13T13:23:04-03:00

- **ff-lastmile**: ACTIVO. Build 13:21-13:22 (`proj/out/root-task.elf` 5.204.408 B + `MANIFEST.txt`, 13:22:13) y **boot 1/12 EN CURSO** `logs/lastmile-boot-1.log` (13:23:04, 292.518 B), QEMU PID 2138083 **legítimo** (padre `ff-lastmile/drive_page.py`). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG ni claims aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-5 — 2026-12-13T13:26:11-03:00

- **ff-lastmile**: ACTIVO. `mkpatch-lastmile.sh` (863 B, 13:24:20) y `evidence/lastmile/elf-lastmile-boot-1.sha256` (89 B, 13:24:29) en el sandbox. **boot 1/12** sigue corriendo (`lastmile-boot-1.log` 346.724 B; QEMU PID 2138083 legítimo). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-6 — 2026-12-13T13:29:13-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue (`lastmile-boot-1.log` 366.612 B; QEMU PID 2138083 legítimo). El log ya traza futex con tids/waiters: `[futex] wake tid=4 uaddr=52a0f480 nr=1 -> 0` (`:4490`), `[futex] park-request tid=122 uaddr=faa46874 val=0` (`:4492`) → `[disp] futex park tid=122 … cur=0 gr=4` (`:4493`), `[disp] futex wake tid=122 … e=0` (`:4496`). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-7 — 2026-12-13T13:32:15-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue corriendo (`lastmile-boot-1.log` 432.120 B; QEMU PID 2138083 legítimo, ~9 min). Sin archivos nuevos fuera del log. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-8 — 2026-12-13T13:35:18-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue (`lastmile-boot-1.log` 432.120 → 436.760 B, crecimiento lento; QEMU PID 2138083 legítimo, ~12 min). Sin archivos nuevos fuera del log. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-9 — 2026-12-13T13:38:18-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue (`lastmile-boot-1.log` 462.579 B; QEMU PID 2138083 legítimo, ~15 min). Sin archivos nuevos fuera del log. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-10 — 2026-12-13T13:41:19-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue (`lastmile-boot-1.log` 482.820 B; QEMU PID 2138083 legítimo, ~18 min). Sin archivos nuevos fuera del log. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-11 — 2026-12-13T13:44:22-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue (`lastmile-boot-1.log` 530.619 B; QEMU PID 2138083 legítimo, ~21 min). Sin archivos nuevos fuera del log. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-12 — 2026-12-13T13:47:24-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12** sigue (`lastmile-boot-1.log` 553.064 B; QEMU PID 2138083 legítimo, ~24 min). Sin archivos nuevos fuera del log. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin PNG ni claims aún.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R8-13 (cierre) — 2026-12-13T13:50:27-03:00

- **ff-lastmile**: ACTIVO. **boot 1/12** sigue corriendo (`lastmile-boot-1.log` 590.270 B; QEMU PID 2138083 legítimo, padre `drive_page.py`, ~27 min). La cola muestra `[disp] vmfault mmap pid=4 addr=100dcc008 …` resolviendo mapeos de Firefox, sin terminal final. 1/12 boots. Entregables oficiales ausentes.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

**ATASCADO:** ninguno (el log del boot crece y QEMU está vivo). **BLOQUEADO:** no (1/12 boots).

---

## Veredicto Ronda 8

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-lastmile** | ⏳ **EN CURSO** | Sandbox 13:18:50 (`run_ff.sh`, `run_reg.sh`, `drive_page.py`) · build `root-task.elf` 5.204.408 B (13:22:13) · **boot 1/12** en curso con tracing futex de tids/waiters: `lastmile-boot-1.log:4490` wake tid=4 · `:4492` park-request tid=122 · `:4493` `futex park tid=122 … gr=4` · `:4496` `futex wake tid=122 … e=0` · cola `vmfault mmap pid=4` (sin terminal) · 1/12 boots | Un solo boot de ~27 min sin terminal aún; sin fix aplicado ni validado; sin PNG/URL/UI; sin entrega; si repite el mismo hang 4 veces sin cambiar hipótesis → ATASCADO | Cerrar boot 1, volcar el dump de waiters, aplicar fix, bootear de nuevo, producir PNG con firma/tamaño/hash verificable y entregar `src/firefox-bringup/lastmile/` + `evidence/final-vm4/lastmile/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmaciones de éxito en la evidencia; nada que auditar todavía | Que un PNG de otra fuente se cuele en la entrega final | Al aparecer PNG: verificar procedencia (screendump del QEMU del frente, hash y timestamp) antes de aceptarlo |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 29 G libres (75 %) | Un boot largo más puede consumir el presupuesto de tiempo | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 8):** ninguno. **Bitácora presupuesto:** ff-lastmile 1/12.

---

# Ronda 9 — ff-lastmile (continúa) + ff-doq (DoQ en Firefox)

Inicio: **2026-12-13T14:19-03:00**. Frentes:
- **ff-lastmile** (continúa): última milla de Firefox sobre seL4 (hang de futex → PNG de página). Sandbox `/tmp/opencode/sel4-direct7/ff-lastmile`, entregables `src/firefox-bringup/lastmile/` y `evidence/final-vm4/lastmile/`, **presupuesto 12 boots**.
- **ff-doq** (nuevo): investigar/implementar DoQ en Firefox con el endpoint de AdGuard. Sandbox `/tmp/opencode/firefox-doq`; entregables en `/home/e/Documentos/Proyecto predeterminado/firefox-ev-signer/`: `docs/DOQ.md`, `patches/doq-draft.patch`, `evidence/`. **Sin QEMU.**

## Tabla de gates (Ronda 9)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-lastmile** | ¿hang diagnosticado? | 🟡 parcial | boot 1 cerrado por timeout del driver (`lastmile-boot-1.driver.log`: `timeout waiting 'ls-done'` y `'DRIVER_DONE_MARK'`); loop `futex park/wake tid=144` (`lastmile-boot-1.log:9414-9456`); dump de historia `[dl] h[5] nr=1 ret=38` (ENOSYS) en la cola |
| | ¿fix? | ⏳ sin validar | `root_main.c` editado 14:05:37 y rebuild 14:05:50; boot 2 en curso |
| | ¿PNG producido (firma/hash/procedencia)? | ❌ | Ningún PNG nuevo en el sandbox |
| | ¿boots de 12? | **2/12** | boot 1 (cerrado 14:03), boot 2 (desde 14:06) |
| | ¿entregables publicados? | ❌ | `src/firefox-bringup/lastmile/` y `evidence/final-vm4/lastmile/` ausentes |
| **ff-doq** | ¿endpoint de AdGuard documentado? | 🟡 parcial | `README.md:43` menciona “AdGuard runs a DoQ endpoint” sin URI aún; `docs/DOQ.md` no existe |
| | ¿reachability verificada o bloqueo exacto? | ⏳ | Sin verificación registrada todavía |
| | ¿diseño con archivos de la fuente real (archivo:línea)? | ⏳ | `docs/DOQ.md` ausente |
| | ¿patch en borrador coherente? | ⏳ | `patches/doq-draft.patch` ausente |
| | ¿se declara que no se compiló? | 🟡 | `README.md` (14:18) declara “No compiled fork” y que el build está bloqueado en este entorno |
| **Honestidad** | ¿algo se presenta como probado sin serlo? | 🟡 a vigilar | README dice “Screenshots (all real, from the sandbox)” para PNGs de un Firefox 162 host con omni.ja inyectado, no del fork compilado; el propio README lo aclara después (“No compiled fork”) |
| | ¿capturas de host como si fueran del fork? | 🟡 a vigilar | Mismas capturas: son host Firefox 162, no un binario del fork |
| **Transversal** | entregas previas sin modificar | ✅ 238/238 (+ baseline propio de `firefox-ev-signer`: 38 archivos) | `sha256sum -c baseline-sha256.txt` → `baseline_fails=0`; `/tmp/opencode/sel4-supervisor7/evsigner-baseline-r9.txt` |
| | sin QEMUs huérfanos | ✅ | 1 QEMU vivo (ff-lastmile, padre `drive_page.py`) |
| | sin GIFs | ✅ | Sin GIF nuevos hoy |
| | espacio en disco | ✅ | 29 G libres (75 %) |

## Snapshot R9-1 — 2026-12-13T14:19:37-03:00

- **ff-lastmile**: EN CURSO. **boot 1/12 cerrado por timeout** del driver a las 14:03 (`lastmile-boot-1.driver.log`: `[driver] done: timeout waiting 'DRIVER_DONE_MARK'`), con el hang visible: loop `[disp] futex park tid=144 uaddr=103643870 val=0 cur=0 gr=4` / `futex wake … e=0` (`lastmile-boot-1.log:9414-9456`) y dump `[dl] h[3] nr=1 ret=1 … h[5] nr=1 ret=38 … h[7] nr=83 ret=-17`. Luego editó `root_main.c` (14:05:37), `drive_page.py` (14:05:46), rebuild 14:05:50 y lanzó **boot 2/12** (14:06), vivo ahora: `lastmile-boot-2.log` 437.856 B, QEMU PID 2160075 **legítimo** (padre `drive_page.py`), con el mismo patrón `futex park tid=120` + `vmfault mmap pid=4`.
- **ff-doq**: **SIN SANDBOX** `/tmp/opencode/firefox-doq` al abrir, pero ACTIVO en el repo de entregables: `firefox-ev-signer/README.md` actualizado 14:18:47 declarando DoQ “Not implemented by Firefox”, el endpoint de AdGuard y el build bloqueado. `docs/DOQ.md` y `patches/doq-draft.patch` aún no existen. Sin QEMU (correcto para este frente).
- **Honestidad**: sin PNG nuevos; el README ya declara “No compiled fork” y que las capturas existentes son de un Firefox 162 sandbox (host), no de un binario compilado del fork.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-2 — 2026-12-13T14:23:30-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 476.481 B; QEMU PID 2160075 legítimo). Sin archivos nuevos fuera del log. 2/12 boots. Entregables ausentes.
- **ff-doq**: sin archivos nuevos desde el README 14:18:47 (3 min); `docs/` solo tiene `FORK-PLAN.md`; baseline del repo 38/38 sin cambios. Sin QEMU (correcto).
- **Honestidad**: sin PNG nuevos ni claims nuevos.
- **Transversal**: 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-3 — 2026-12-13T14:26:34-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 527.198 B; QEMU PID 2160075 legítimo). Sin archivos nuevos fuera del log. 2/12 boots. Entregables ausentes.
- **ff-doq**: **SANDBOX CREADO** 14:26:23 (`/tmp/opencode/firefox-doq`). Primeras sondas de reachability al endpoint de AdGuard:
  - `evidence/doq-udp-probe.log`: `dns.adguard-dns.com:853 -> 94.140.15.15`; datagrama QUIC con versión no soportada → respuesta de 35 bytes: **Version Negotiation** con versiones ofrecidas `['00000001', '2aca2a6a', '6b3343cf']` → hay listener QUIC. No se intentó handshake DoQ (ALPN `doq`) por falta de stack QUIC, y el script lo declara.
  - `evidence/doq-dot-probe.log`: DoT con `dig +tls` a `dns.adguard-dns.com:853` → NOERROR, respuesta real de `94.140.14.14` para `example.com` (172.66.147.243 / 104.20.23.154).
  - Reachability: 🟡 **QUIC listener y TLS verificados**; DoQ a nivel DNS (ALPN/mensaje) aún no. Son sondas de host, no de Firefox.
- **Honestidad**: sondas de host correctamente etiquetadas; no se afirma soporte DoQ de Firefox ni handshake completo.
- **Transversal**: 238/238 previas ✅ · baseline `firefox-ev-signer` 38/38 ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-4 — 2026-12-13T14:29:50-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 549.096 B; QEMU PID 2160075 legítimo). 2/12 boots. Entregables ausentes.
- **ff-doq**: ACTIVO. Nuevo `evidence/doq-doh-probe.log` (615 B, 14:26:53) además de las sondas UDP/853 y DoT. `docs/` sigue solo con `FORK-PLAN.md` y `patches/` con el patch EV previo; `docs/DOQ.md` y `patches/doq-draft.patch` aún no existen. Baseline del repo 38/38 sin cambios.
- **Honestidad**: sondas de host etiquetadas como tales; sin capturas nuevas del fork.
- **Transversal**: 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-5 — 2026-12-13T14:32:59-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 586.273 B; QEMU PID 2160075 legítimo). 2/12 boots. Entregables ausentes.
- **ff-doq**: ACTIVO, ya leyendo la fuente real de Firefox: `src/netwerk/dns/moz.build` (3.221 B), `src/netwerk/socket/neqo_glue/src/lib.rs` (133.793 B), `src/netwerk/test/gtest/moz.build` (3.912 B) a las 14:30:40; `doq-source-read.sh` + `evidence/doq-source-read.log` (9.002 B, 14:31:05); `make-excerpts.py` + `evidence/doq-rfc9250-excerpt.txt` (20.666 B); `doq-tooling.sh` + `evidence/doq-adguard-providers.txt` (1.085 B) + `doq-tooling.log` (1.352 B). Sonda DoH adicional: `dig +https` a `94.140.15.15:443` → NOERROR (respuesta real para example.com). `docs/DOQ.md` y `patches/doq-draft.patch` aún no existen. Baseline del repo 38/38 sin cambios.
- **Honestidad**: sondas de host etiquetadas; ninguna captura nueva presentada como del fork.
- **Transversal**: 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-6 — 2026-12-13T14:36:11-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 605.168 B; QEMU PID 2160075 legítimo). 2/12 boots. Entregables ausentes.
- **ff-doq**: ACTIVO. `docs/DOQ.md` (21.400 B) creado 14:35:26 **en el sandbox** (`/tmp/opencode/firefox-doq/docs/`), aún no publicado en `firefox-ev-signer/docs/`. Contenido auditado (lectura): endpoint AdGuard documentado (`quic://dns.adguard-dns.com`, 94.140.14.14/94.140.15.15, `DOQ.md:63-69`); reachability con evidencia (`:76-96`; DoT y DoH con respuesta DNS real, QUIC listener vía Version Negotiation); diseño con fuente real `archivo:línea` (`TRR.cpp:134/215/238/298`, `neqo_glue/src/lib.rs:535-537`, `neqo-transport/src/connection/mod.rs:366`, etc., `:154-197`); sección “Qué se verificó acá (y qué no)” (`:400-410`); declara explícitamente **“El patch no se compiló”** (`:13`, `:323`). Baseline del repo 38/38 sin cambios.
- **Honestidad**: sin claims de éxito no soportados; el documento separa verificado (sondas de host) de no verificado (patch sin compilar, Rust sin `cargo`).
- **Transversal**: 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-7 — 2026-12-13T14:39:36-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 605.168 → 1.206.559 B; QEMU PID 2160075 legítimo). 2/12 boots. Entregables ausentes.
- **ff-doq**: ACTIVO. Preparando el patch en borrador: árboles `a/`/`b/` con `netwerk/dns/TRRService.cpp` (50.092 B cada uno) y `netwerk/socket/neqo_glue/cbindgen.toml` (981 B) a las 14:39:23. `docs/DOQ.md` aún solo en sandbox; `patches/doq-draft.patch` todavía no publicado. Baseline del repo 38/38 sin cambios.
- **Honestidad**: sin capturas nuevas; DOQ.md sigue declarando “no compilado”.
- **Transversal**: 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-8 — 2026-12-13T14:42:42-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 1.206.559 → 2.261.813 B; QEMU PID 2160075 legítimo). 2/12 boots. Entregables ausentes.
- **ff-doq**: ACTIVO. Patch en borrador tomando forma en `a/`/`b/`: `b/netwerk/socket/neqo_glue/src/lib.rs` (133.858 B, 14:40:37), nuevos `b/netwerk/dns/DoQFraming.{h,cpp}` (1.871/1.758 B, 14:41:16), `b/netwerk/socket/neqo_glue/src/doq.rs` (11.689 B, 14:41:38), `NeqoDoQConn.h` (2.377 B), `moz.build` a/b (687→708 B) y `cbindgen.toml` (996 B). Coherente con el diseño de DOQ.md. `docs/DOQ.md` y el patch siguen solo en el sandbox; baseline del repo 38/38 sin cambios.
- **Honestidad**: sin capturas nuevas; el trabajo se presenta como borrador no compilado.
- **Transversal**: 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-9 — 2026-12-13T14:45:53-03:00

- **ff-lastmile**: EN CURSO. **boot 2/12** sigue (`lastmile-boot-2.log` 2.261.813 → 3.322.095 B; QEMU PID 2160075 legítimo). 2/12 boots. Entregables ausentes.
- **ff-doq**: ACTIVO. Patch en borrador: `b/netwerk/dns/DoQTransaction.h` (2.517 B, 14:44:07) y `DoQTransaction.cpp` (9.353 B, 14:44:57). **Drift del baseline ev-signer**: 6 archivos previos modificados en bloque a las 14:44:28 por el propio frente (`SUPERVISOR.md`, `evidence/RESULT.md`, `evidence/SHA256SUMS`, `extension/README.md`, `evidence/extension-run.log`, `extension-run-2.log`), con `SHA256SUMS` regenerado junto a los cambios → no es drift externo, es actualización del repo por su frente. `docs/DOQ.md` y `patches/doq-draft.patch` siguen sin publicarse en las rutas oficiales.
- **Honestidad**: sin capturas nuevas; nada se presenta como probado en el fork.
- **Transversal**: 238/238 previas del sandbox seL4 ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-10 — 2026-12-13T14:49:07-03:00

- **ff-lastmile**: **boot 2/12 cerrado** 14:46:33 (`lastmile-boot-2.log` 3.562.738 B; `lastmile-boot-2.driver.log` 1.914 B, 14:46:34); QEMU ya salió. 2/12 boots. Sin archivos nuevos después (2,5 min); entregables ausentes.
- **ff-doq**: ACTIVO. Verificación de aplicabilidad del borrador: árbol `apply-check/` con los archivos parcheados (`TRRServiceBase.{cpp,h}`, `TRRService.cpp`, `neqo_glue/{cbindgen.toml,moz.build,NeqoDoQConn.h,src/doq.rs,src/lib.rs}`, `test/gtest/{moz.build,TestDoQFraming.cpp}`) y `evidence/doq-patch-check.log` (1.863 B, 14:48:41). `docs/DOQ.md` y `patches/doq-draft.patch` aún no publicados en `firefox-ev-signer/`.
- **Honestidad**: sin capturas nuevas; el patch sigue declarado como borrador no compilado.
- **Transversal**: 238/238 previas del sandbox seL4 ✅ · ev-signer: 6 archivos propios del frente actualizados (esperado, no drift externo) · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

## Snapshot R9-11 (cierre) — 2026-12-13T14:51:59-03:00

- **ff-lastmile**: **boot 2/12 cerrado por timeout** igual que boot 1: `lastmile-boot-2.driver.log` → `timeout waiting 'ls-done'` y `[driver] done: timeout waiting 'DRIVER_DONE_MARK'`; log 3.562.738 B. Sin QEMU vivo, sin archivos nuevos desde 14:49:07, sin PNG, sin entregables. 2/12 boots.
- **ff-doq**: ACTIVO. `evidence/doq-patch-check.log` (1.376 B, 14:50:08) actualizado: `patch --dry-run -p1` sobre copia fresca de originales 164.0a1 → **dry-run exit=0** (18 archivos), **apply exit=0** y `diff -r apply-check b` → **IDENTICAL**; el intento `g++ -fsyntax-only` falla por headers de Firefox ausentes, documentado en el propio log. `evidence/doq-adguard-resolution.log` (758 B, 14:50:32) y `docs/DOQ.md` actualizado 14:50:49 (21.959 B, sigue solo en sandbox).
- **Transversal final**: 238/238 entregas previas del sandbox seL4 (`baseline_fails=0`) ✅ · ev-signer con 6 archivos propios actualizados por el frente (no drift externo) · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 29 G libres (75 %) ✅.

**ATASCADO:** ninguno (últimos toques: ff-lastmile 14:46:34, ff-doq 14:50:49). **BLOQUEADO:** ninguno (ff-lastmile 2/12 boots).

---

## Veredicto Ronda 9

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-lastmile** | ⏳ **EN CURSO** | boot 1 y 2 cerrados por timeout del driver (`lastmile-boot-1.driver.log`/`lastmile-boot-2.driver.log`: `timeout waiting 'ls-done'` + `'DRIVER_DONE_MARK'`) · hang con loop `futex park/wake tid=144` (`lastmile-boot-1.log:9414-9456`) y dump `[dl] h[5] nr=1 ret=38` · rebuild 14:05:50 · 2/12 boots | 2 boots con el mismo hang sin fix validado; sin diagnóstico de causa raíz publicado; sin PNG; sin entregables; a 4 boots iguales → ATASCADO | Instrumentar el waiters dump completo, identificar el tid que nunca despierta, aplicar fix y re-bootear; luego PNG verificable y entrega |
| **ff-doq** | ⏳ **EN CURSO** (sin QEMU, correcto) | Endpoint AdGuard documentado (`DOQ.md:63-69`, `quic://dns.adguard-dns.com`) · reachability: QUIC Version Negotiation (`doq-udp-probe.log`), DoT y DoH con respuesta DNS real (`doq-dot-probe.log`, `doq-doh-probe.log`) · diseño con fuente real `archivo:línea` (`DOQ.md:154-197`) · patch dry-run aplica 18 archivos y reproduce el draft (`doq-patch-check.log`, `IDENTICAL`) · declara “El patch no se compiló” (`DOQ.md:13,323`) | Handshake DoQ real (ALPN `doq`) no ejercitado; patch no compilado (sin toolchain); `docs/DOQ.md` y `patches/doq-draft.patch` aún no publicados en las rutas oficiales | Publicar DOQ.md y doq-draft.patch en `firefox-ev-signer/`, sumar el log de apply-check a evidence y regenerar SHA256SUMS |
| **Honestidad** | ✅ **Sin hallazgos nuevos** | DOQ.md separa verificado (sondas host) de no verificado; log de patch check documenta el fallo de g++ en vez de ocultarlo · las capturas EV previas son de un Firefox 162 host y el README declara “No compiled fork” | Que en la entrega final se citen las sondas de host como si fueran DoQ probado en Firefox/fork | Reauditar DOQ.md y README al publicarse |
| **Transversal** | ✅ **OK** | 238/238 previas del sandbox seL4 · ev-signer: 6 archivos propios actualizados 14:44:28 con `SHA256SUMS` regenerado · 0 QEMUs huérfanos · sin GIFs nuevos · 29 G libres (75 %) | Disco en 75 %; logs de boots largos de ff-lastmile creciendo | Revalidar al cierre de cada frente |

**Bitácora ATASCADO (Ronda 9):** ninguno. **Bitácora presupuesto:** ff-lastmile 2/12; ff-doq no usó QEMU (por diseño).

---

# Ronda 10 — ff-lastmile (hang de futex → PNG → UI)

Inicio: **2026-12-13T16:18-03:00**. Frente activo: **ff-lastmile**. Sandbox `/tmp/opencode/sel4-direct7/ff-lastmile`, entregables `src/firefox-bringup/lastmile/` y `evidence/final-vm4/lastmile/`, **presupuesto 12 boots**. Al abrir: **5/12** (boots 1-4 cerrados, boot 5 en curso).

## Tabla de gates (Ronda 10)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-lastmile** | ¿boots usados (de 12)? | **5/12** | `lastmile-boot-1..4.log` cerrados; `lastmile-boot-5.log` en curso (16:18, 4.703.726 B) |
| | ¿el hang se repite con la misma hipótesis o cambió? | ✅ cambió por boot | `evidence/lastmile/NOTES.md` tabla: boot1 instrumentación (tid=144 parkeado sin wake) · boot2 traza `[M]` (poll infinito) · boot3 watchdog unpark + fix sign-extension de poll · boot4 `FUTEX_WAIT` temporizado + `REQUEUE` despierta → **progreso**: DNS portal-detection y TCP/HTTP real a 151.101.x.91:80 · boot5 mismo ELF `ee2ca558…` con prefs de captive-portal/connectivity off |
| | ¿hubo fix aplicado y validado? | 🟡 parcial | Fixes aplicados (poll timeout, futex requeue/timed wait); boot4 validó progreso de red pero no el gate final; boot5 en curso |
| | ¿PNG producido (firma, tamaño, hash, procedencia del screendump)? | ❌ | Ningún PNG en el sandbox; el driver aún espera `ls-done`/`DRIVER_DONE_MARK` |
| | ¿entregables publicados (patch/README/RESULT/logs)? | ❌ | Rutas oficiales ausentes; solo hay borradores en el sandbox (`evidence/lastmile/NOTES.md`, `boot-3.patch`, `boot-4.patch`, sha256) |
| **Honestidad** | ¿algún PNG presentado sin verificar que salga del QEMU del frente? | ✅ sin PNG | No hay PNG que auditar |
| | ¿éxito afirmado sin evidencia? | ✅ sin hallazgos | NOTES.md declara “en curso” y cortes documentados (boot3 cortado a ~18 min) |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 16:18 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | 1 QEMU vivo (PID 2217985), padre `drive_page.py` |
| | sin GIFs | ✅ | Sin GIF nuevos hoy |
| | espacio en disco | ✅ | 28 G libres (75 %) |

## Snapshot R10-1 — 2026-12-13T16:18:00-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** corriendo (`lastmile-boot-5.log` 4.703.726 B), QEMU PID 2217985 **legítimo** (padre `drive_page.py`), con prefs nuevas que desactivan captive-portal/connectivity (`lastmile-boot-5.driver.log`). Historial: boot3 cerrado 15:12:35 (20,3 MB; driver con `OSError: [Errno 5]` al enviar por pty), boot4 cerrado 16:08:21 (39,2 MB; driver por timeout pero con progreso de red documentado en NOTES.md), boot5 desde 16:12:33. 5/12 boots. Sin PNG ni entregables publicados.
- **Honestidad**: sin PNG ni claims de éxito; NOTES.md documenta hipótesis y cortes por boot.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 28 G libres (75 %) ✅.

## Snapshot R10-2 — 2026-12-13T16:21:24-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 4.703.726 → 9.057.832 B; QEMU PID 2217985 legítimo). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 28 G libres (75 %) ✅.

## Snapshot R10-3 — 2026-12-13T16:24:27-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 9.057.832 → 12.847.172 B; QEMU PID 2217985 legítimo). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 28 G libres (75 %) ✅.

## Snapshot R10-4 — 2026-12-13T16:27:26-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 12.847.172 → 16.599.285 B; QEMU PID 2217985 legítimo). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 28 G libres (75 %) ✅.

## Snapshot R10-5 — 2026-12-13T16:30:26-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 16.599.285 → 20.329.619 B; QEMU PID 2217985 legítimo, ~18 min). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 28 G libres (76 %) ✅.

## Snapshot R10-6 — 2026-12-13T16:33:28-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 20.329.619 → 23.494.351 B; QEMU PID 2217985 legítimo, ~21 min). Cola del log: traza por mensaje `[M] 265705 pre tid=105 nr=232 a1=f a2=39880b80 a3=20` → `dsp … ret=1 act=0` → `reply`; el dispatcher procesa mensajes (no está mudo), en bucle de `nr=232`. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (77 %) — los logs de boots largos crecen de a decenas de MB.

## Snapshot R10-7 — 2026-12-13T16:36:44-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 23.494.351 → 27.459.124 B; QEMU PID 2217985 legítimo, ~24 min). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (77 %) ✅.

## Snapshot R10-8 — 2026-12-13T16:39:43-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 27.459.124 → 31.240.912 B; QEMU PID 2217985 legítimo, ~27 min). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (77 %) ✅.

## Snapshot R10-9 — 2026-12-13T16:42:45-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 31.240.912 → 35.059.921 B; QEMU PID 2217985 legítimo, ~30 min). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (77 %) ✅.

## Snapshot R10-10 — 2026-12-13T16:45:47-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 35.059.921 → 38.821.603 B; QEMU PID 2217985 legítimo, ~33 min). Sin archivos nuevos fuera del log. 5/12 boots. Sin PNG ni entregables.
- **Honestidad**: sin PNG ni claims nuevos.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (77 %) ✅.

## Snapshot R10-11 (cierre) — 2026-12-13T16:48:51-03:00

- **ff-lastmile**: EN CURSO. **boot 5/12** sigue (`lastmile-boot-5.log` 42.593.378 B; QEMU PID 2217985 legítimo, padre `drive_page.py`, ~36 min). El frente tiene además un bash transitorio propio (PID 2235582) esperando 900 s para grepear `[net]`/`connect STREAM` del log; no es un QEMU. 5/12 boots. Sin PNG ni entregables.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (77 %) ✅.

**ATASCADO:** ninguno (el log del boot crece y las hipótesis cambiaron boot a boot). **BLOQUEADO:** no (5/12 boots).

---

## Veredicto Ronda 10

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-lastmile** | ⏳ **EN CURSO** | `NOTES.md` (sandbox) documenta 5 boots con hipótesis distintas: tid=144 parkeado sin wake (boot1) → poll infinito (boot2) → watchdog unpark + fix sign-extension (boot3) → `FUTEX_WAIT` temporizado + `REQUEUE` despierta (boot4, **con progreso**: DNS portal-detection y TCP/HTTP real a 151.101.x.91:80) → prefs captive-portal off (boot5, en curso, `lastmile-boot-5.log` 42,6 MB) · drivers de boot1/2: timeout esperando `ls-done`/`DRIVER_DONE_MARK` · 5/12 boots | Boot 5 lleva ~36 min sin terminal; aún sin PNG; entregables solo en borrador dentro del sandbox (`NOTES.md`, `boot-3.patch`, `boot-4.patch`, sha256); si boot 5 repite sin hipótesis nueva y se acumulan 4 → ATASCADO; a 12 boots sin resultado → BLOQUEADO | Cerrar boot 5 con evidencia de `[net]`/`connect STREAM`; si hay progreso, forzar la URL `http://10.0.2.2:18080/` y producir `/tmp/lf.png`, verificarlo (firma/tamaño/hash/procedencia) y publicar patch/README/RESULT/logs |
| **Honestidad** | ✅ **Sin hallazgos** | Sin PNG en el sandbox ni en entregas; `NOTES.md` declara resultados parciales, el corte de boot3 a ~18 min y que boot5 está en curso | Que un PNG host se cuele al publicar la entrega final | Al aparecer PNG: verificar que provenga del screendump del QEMU del frente (hash, timestamp, monitor) |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 26 G libres (77 %) | Logs de boots de decenas de MB consumiendo disco (28→26 G en la ronda) | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 10):** ninguno. **Bitácora presupuesto:** ff-lastmile 5/12.

---

# Ronda 11 — ff-clock (reloj real + serial/eventfd/wait4 → PNG)

Inicio: **2026-12-14T05:15-03:00**. Único frente activo: **ff-clock** (reloj real REALTIME/MONOTONIC/BOOTTIME + serial con buffer, eventfd y wait4; después, PNG de Firefox). Sandbox `/tmp/opencode/sel4-direct7/ff-clock`, entregables `src/firefox-bringup/clock/` y `evidence/final-vm4/clock/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 11)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-clock** | ¿relojes separados (evidencia de valores por tipo)? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-clock` no existe al abrir; 0/12 boots |
| | ¿serial/eventfd/wait4 corregidos? | ⏳ | — |
| | ¿regresión hello_dyn/fsmap/--version? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/hash/procedencia)? | ⏳ | — |
| | ¿boots usados de 12? | **0/12** | Sin sandbox |
| | ¿entregables publicados? | ❌ | `src/firefox-bringup/clock/` y `evidence/final-vm4/clock/` ausentes |
| **Honestidad** | ¿algún PNG presentado sin procedencia verificable? | ✅ nada que auditar aún | Sin PNG |
| | ¿éxito afirmado sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 05:15 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos desde 2026-12-13 00:00 |
| | espacio en disco | ✅ | 26 G libres (78 %) |

## Snapshot R11-1 — 2026-12-14T05:15:57-03:00

- **ff-clock**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/clock/` y `evidence/final-vm4/clock/` ausentes. Umbral de ATASCADO por inactividad: ~05:31 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-2 — 2026-12-14T05:19:10-03:00

- **ff-clock**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-3 — 2026-12-14T05:22:15-03:00

- **ff-clock**: SIN SANDBOX (6 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~05:31 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-clock fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-4 — 2026-12-14T05:25:19-03:00

- **ff-clock**: **SANDBOX CREADO** y ACTIVO: `proj/src/syscall_core.h` (15.643 B, 05:24:50) y `proj/src/root_main.c` (207.902 B, 05:25:05) editados. No llega a ATASCADO. Sin build ni boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-5 — 2026-12-14T05:28:26-03:00

- **ff-clock**: ACTIVO. `proj/src/root_main.c` 207.902 → 213.956 B (05:27:55). Sin build ni boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-6 — 2026-12-14T05:31:36-03:00

- **ff-clock**: ACTIVO. `proj/src/syscall_core.c` (150.878 B) y `syscall_core.h` (15.550 B) editados 05:31:22. Sin build ni boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-7 — 2026-12-14T05:34:41-03:00

- **ff-clock**: ACTIVO, primer build en curso: `syscall_core.c` 155.797 B y `.h` 15.624 B (05:33:57-05:34:16), objetos `dynld_adapter.o`/`root_main.o`/`syscall_core.o` compilados 05:34:21-29, `proj/out/` creado 05:34:32. Sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-8 — 2026-12-14T05:37:49-03:00

- **ff-clock**: ACTIVO. Build cerrado 05:35:42 (`proj/out/root-task.elf` 5.213.512 B + `MANIFEST.txt`); `run_clock_reg.sh` (1.171 B) y `run_clock_ff.sh` (1.670 B) 05:36:54; servidor HTTP local con `www/index.html` (227 B) + `http.log` (60 B) 05:37:04. **boot 1/12 EN CURSO**: `logs/clock-reg-1.log` (05:37:13, 237.620 B), QEMU PID 2545155 **legítimo** (padre `ff-clock/drive_page.py`). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-9 — 2026-12-14T05:40:58-03:00

- **ff-clock**: EN CURSO. **boot 1/12** vivo (`clock-reg-1.log` 350.638 B, última escritura 05:38:03; QEMU PID 2545155 legítimo). En paralelo `root_main.c` editado 05:39:36 (214.386 B). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-10 — 2026-12-14T05:44:18-03:00

- **ff-clock**: EN CURSO. Boot 1 cerrado (`.log.time` 05:42:57); rebuild 05:43:26 (`root-task.elf` 5.213.512 B) y **boot 2/12 EN CURSO** `logs/clock-reg-2.log` (05:43:31, 352.859 B), QEMU PID 2547921 **legítimo** (padre `drive_page.py`). `mkpatch-clock.sh` + **`ff-clock.patch`** (40.961 B) generados 05:43:58 en el sandbox. 2/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

## Snapshot R11-11 (cierre) — 2026-12-14T05:47:07-03:00

- **ff-clock**: EN CURSO. Boot 2 cerrado (`.log.time` 05:46:16); `root_main.c` editado 05:46:02 (214.739 B), rebuild 05:46:32 y **boot 3/12 EN CURSO** `logs/clock-ff-3.log` (05:47:04, 4.186 B), QEMU PID 2549648 **legítimo** (padre `drive_page.py`); es el primer boot de Firefox. Dato relevante en boot 2: `[dynld] ERROR unresolved symbol 'clock_gettime' for reloc type=7 in /usr/lib/firefox/firefox-bin (loc=0x100a1b88)` (`clock-reg-2.log:840`). 3/12 boots. Entregables oficiales ausentes (`ff-clock.patch` 40.961 B solo en sandbox).
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 26 G libres (78 %) ✅.

**ATASCADO:** ninguno (archivos tocados a las 05:47). **BLOQUEADO:** no (3/12 boots).

---

## Veredicto Ronda 11

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-clock** | ⏳ **EN CURSO** | Sandbox 05:24-05:25 · build `root-task.elf` 5.213.512 B (05:35:42) · boots: `clock-reg-1.log` (cerrado 05:42:57), `clock-reg-2.log` (cerrado 05:46:16), `clock-ff-3.log` (en curso 05:47, primer Firefox) · `ff-clock.patch` (40.961 B, 05:43:58) · `clock-reg-2.log:840` `[dynld] ERROR unresolved symbol 'clock_gettime' … in firefox-bin` · 3/12 boots | Sin evidencia volcada aún de relojes separados por tipo ni de serial/eventfd/wait4 corregidos; sin regresión hello_dyn/fsmap/--version publicada; sin PNG; entregables solo en sandbox | Volcar los valores por tipo de reloj en un log corto, validar serial/eventfd/wait4, correr regresión y luego PNG; publicar patch/README/RESULT en `src/firefox-bringup/clock/` y `evidence/final-vm4/clock/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmaciones de éxito; la evidencia existente son logs seriales del QEMU del frente | Que el PNG final no tenga procedencia verificable | Al aparecer PNG: firmar/tamanar/hashear y verificar que venga del screendump del QEMU del frente |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 26 G libres (78 %) | Disco en 78 % | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 11):** ninguno. **Bitácora presupuesto:** ff-clock 3/12.

---

# Ronda 12 — ff-gecko (deadlock de arranque Gecko/GLib)

Inicio: **2026-12-14T11:35-03:00**. Único frente activo: **ff-gecko** (romper el deadlock de arranque Gecko/GLib que deja a Firefox idle con 41 hilos parkeados en futexes sobre seL4). Sandbox `/tmp/opencode/sel4-direct7/ff-gecko`, entregables `src/firefox-bringup/gecko/` y `evidence/final-vm4/gecko/`, **presupuesto 10 boots**.

## Tabla de gates (Ronda 12)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-gecko** | ¿deadlock reproducido con dump de tids/waiters? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-gecko` no existe al abrir; 0/10 boots |
| | ¿dueño del lock/condvar identificado? | ⏳ | — |
| | ¿una hipótesis distinta por boot? | ⏳ | — |
| | ¿fix aplicado y validado? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/hash/procedencia)? | ⏳ | — |
| | ¿boots usados de 10? | **0/10** | Sin sandbox |
| | ¿entregables publicados? | ❌ | `src/firefox-bringup/gecko/` y `evidence/final-vm4/gecko/` ausentes |
| **Honestidad** | ¿PNG presentado sin procedencia verificable? | ✅ nada que auditar aún | Sin PNG |
| | ¿éxito afirmado sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 11:35 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 25 G libres (78 %) |

## Snapshot R12-1 — 2026-12-14T11:35:16-03:00

- **ff-gecko**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/gecko/` y `evidence/final-vm4/gecko/` ausentes. Umbral de ATASCADO por inactividad: ~11:50 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-2 — 2026-12-14T11:38:29-03:00

- **ff-gecko**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/10 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-3 — 2026-12-14T11:41:33-03:00

- **ff-gecko**: SIN SANDBOX (6 min desde el inicio). 0/10 boots. Si no aparece ni toca archivos antes de ~11:50 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-gecko fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-4 — 2026-12-14T11:44:41-03:00

- **ff-gecko**: SIN SANDBOX (9,4 min desde el inicio). 0/10 boots. A ~5 min del umbral de ATASCADO (11:50).
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-5 — 2026-12-14T11:47:52-03:00

- **ff-gecko**: SIN SANDBOX (12,6 min desde el inicio). 0/10 boots. Umbral de ATASCADO a las ~11:50.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-6 — 2026-12-14T11:50:57-03:00

- **ff-gecko**: **SANDBOX CREADO** 11:50:37 (`/tmp/opencode/sel4-direct7/ff-gecko`) con `logs/`, `evidence/`, `drive_page.py` (3.497 B), `ffextract.py` (2.489 B), `shim.c` (3.552 B), `analyze_log.py` (1.847 B) y `run_clock_final.sh` (1.793 B, heredado del frente ff-clock). Materializó a los ~15,3 min del inicio de la ronda: cruzó el umbral por ~20 s; dada la actividad inmediata **no se marca ATASCADO** (se deja constancia).
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-7 — 2026-12-14T11:54:14-03:00

- **ff-gecko**: ACTIVO. `proj/src/syscall_core.h` (15.982 B, 11:53:28) y `proj/src/root_main.c` (220.269 B, 11:54:13) editados. Sin build ni boot todavía. 0/10 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-8 — 2026-12-14T11:57:26-03:00

- **ff-gecko**: ACTIVO. Ediciones 11:56:03-31 (`syscall_core.c` 158.496 B, `root_main.c` 226.221 B), build 11:56:42 (`root-task.elf` 5.217.968 B + `MANIFEST.txt`) y driver propio `run_gecko.py` (3.406 B, 11:57:18). Sin boot todavía. 0/10 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-9 — 2026-12-14T12:00:39-03:00

- **ff-gecko**: EN CURSO. **boot 1/10** cerrado 11:58:45 (`gecko-boot-1.log` 180.680 B; `boot-1.driver.log` 490 B). Luego `symbolize.py` (2.291 B, 11:59:23), `run_boot.sh` (1.629 B) y `run_gecko.py` actualizado 12:00:21. **boot 2/10 EN CURSO**: `logs/gecko-boot-2.log` (12:00:39, 45.046 B), QEMU PID 2773112 **legítimo** (padre `ff-gecko/run_gecko.py`). 2/10 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-10 — 2026-12-14T12:03:55-03:00

- **ff-gecko**: EN CURSO. **boot 2/10 cerrado** 12:02:27 (`gecko-boot-2.log` 805.783 B; `boot-2.driver.log` 508 B: `found 'ZM_GECKO_STALL_END' … elapsed 109s`). Dump de tids/waiters presente y simbolizado (`symbolize.py` 12:03:39 → `boot-2.symbolized.txt` 34.008 B, 12:03:46): `[dl] idle=200 live=41 parked=41 deadlines=8` (`gecko-boot-2.log:8784`), `:8789-8790` idle=200/1000 con 41/41; resumen `[G] summary live=41 parked=41 distinct_uaddr=36 loop=22380 idle=20000 fxseq=2232` (`:8792`). Simbolización: `XRE_GetBootstrap@@libxul.so+0x1c3d5e0`, `g_type_register_static_simple`, `glib_binary_age+0x16458`, `__glib_assert_msg+0x28`, etc. **El deadlock de 41 hilos parkeados quedó reproducido con dump.**
  - **PNG del boot 1: NO verificado.** El driver reportó `found 'ZM_PNG_END'` a los 9 s (`boot-1.driver.log`), pero en `gecko-boot-1.log` no encuentro el payload PNG (`iVBORw0KGgo` ausente) ni hash/archivo PNG; a 9 s del prompt es sospechosamente rápido y el marcador también aparece en el eco del comando (`:1781`). No lo cuento como PNG producido.
- **Honestidad**: se descarta el marcador PNG de boot 1 por no ser verificable; el stall dump sí es evidencia real del deadlock.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

## Snapshot R12-11 (cierre) — 2026-12-14T12:08:04-03:00

- **ff-gecko**: ACTIVO. `boot-2.dump.txt` (33.600 B, 12:05:52) y `analyze_dump.py` (4.270 B, 12:07:57) — post-procesa el dump del deadlock. 0 QEMU vivo ahora. 2/10 boots. Entregables oficiales ausentes.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (78 %) ✅.

**ATASCADO:** ninguno (archivos tocados a las 12:07:57). **BLOQUEADO:** no (2/10 boots).

---

## Veredicto Ronda 12

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-gecko** | ⏳ **EN CURSO** | Deadlock reproducido con dump: `gecko-boot-2.log:8784` `[dl] idle=200 live=41 parked=41 deadlines=8` · `:8792` `[G] summary live=41 parked=41 distinct_uaddr=36 loop=22380 idle=20000 fxseq=2232` · simbolizado `boot-2.symbolized.txt`: `XRE_GetBootstrap@@libxul.so+0x1c3d5e0`, `g_type_register_static_simple`, `__glib_assert_msg+0x28` · dump post-procesado `boot-2.dump.txt` (33.600 B) + `analyze_dump.py` · 2/10 boots | Dueño del lock/condvar aún no identificado con certeza (muchos `no-sym`); sin fix; PNG no verificado (marcador de boot 1 a 9 s, sin payload ni hash); entregables ausentes | Cerrar la simbolización del waiter principal, identificar el tid dueño del lock/condvar, aplicar fix y re-bootear; recién después PNG verificable y entrega |
| **Honestidad** | ✅ **Sin hallazgos** | Descarté el `ZM_PNG_END` de boot 1: no hay payload PNG (`iVBORw0KGgo` ausente) ni hash/archivo; el marcador figura en el eco del comando (`gecko-boot-1.log:1781`) y el driver lo dio por bueno a los 9 s | Que el driver vuelva a dar por bueno un marcador del eco como si fuera salida real | Usar un marcador que no aparezca en el comando enviado (p. ej. sufijo aleatorio) y exigir hash del PNG |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 25 G libres (78 %) | Disco en 78 % | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 12):** el sandbox apareció a los ~15,3 min del inicio de la ronda (cruce del umbral por ~20 s); dada la actividad inmediata no se marca ATASCADO, queda constancia. **Bitácora presupuesto:** ff-gecko 2/10.

---

# Ronda 13 — ff-shmcap (caps compartidas de MAP_SHARED/shm)

Inicio: **2026-12-14T15:17-03:00**. Único frente activo: **ff-shmcap** (evitar que las páginas MAP_SHARED/shm entre procesos agoten el CNode raíz de seL4: compartir frame caps, liberar al desmapear, medir; después boot de Firefox). Sandbox `/tmp/opencode/sel4-direct7/ff-shmcap`, entregables `src/firefox-bringup/shmcap/` y `evidence/final-vm4/shmcap/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 13)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-shmcap** | ¿terminal reproducido y censo medido? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-shmcap` no existe al abrir; 0/12 boots |
| | ¿un cap por página física compartida o duplicación? | ⏳ | — |
| | ¿caps liberados al cerrar? | ⏳ | — |
| | ¿slots antes/después? | ⏳ | — |
| | ¿regresión? | ⏳ | — |
| | ¿nuevo terminal? | ⏳ | — |
| | ¿boots de 12? | **0/12** | Sin sandbox |
| | ¿patch entregado que aplica? | ⏳ | `src/firefox-bringup/shmcap/` ausente |
| **Honestidad** | ¿se afirma shm coherente sin prueba? | ✅ nada que auditar aún | Sin entregas |
| | ¿éxito sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 15:17 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 25 G libres (79 %) |

## Snapshot R13-1 — 2026-12-14T15:17:45-03:00

- **ff-shmcap**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/shmcap/` y `evidence/final-vm4/shmcap/` ausentes. Umbral de ATASCADO por inactividad: ~15:33 si no aparece nada.
- **Honestidad**: sin material que auditar (ni entregas ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (79 %) ✅.

## Snapshot R13-2 — 2026-12-14T15:21:01-03:00

- **ff-shmcap**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (79 %) ✅.

## Snapshot R13-3 — 2026-12-14T15:24:06-03:00

- **ff-shmcap**: SIN SANDBOX (6 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~15:33 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-shmcap fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 25 G libres (79 %) ✅.

## Snapshot R13-4 — 2026-12-14T15:27:09-03:00

- **ff-shmcap**: **SANDBOX CREADO** 15:24:31 (`/tmp/opencode/sel4-direct7/ff-shmcap`, por ahora solo `logs/`). No llega a ATASCADO. Sin build ni boot. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-5 — 2026-12-14T15:30:15-03:00

- **ff-shmcap**: ACTIVO. Ediciones 15:28:49-15:29:11 (`root_main.c` 234.832 B, `syscall_core.h` 16.230 B, `syscall_core.c` 160.560 B), build 15:29:18 (`root-task.elf` 5.222.288 B + `MANIFEST.txt`), `run_shm.sh` y `run_gecko.py` 15:29:59. **boot 1/12 EN CURSO**: `logs/shmcap-boot-1.log` (15:30:15, 61.030 B), QEMU PID 2872031 **legítimo** (padre `ff-shmcap/run_gecko.py`). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin entregas ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-6 — 2026-12-14T15:33:24-03:00

- **ff-shmcap**: boot 1/12 cerrado 15:31:03 (`shmcap-boot-1.log` 385.824 B; QEMU ya salió). Cola con dump `[disp] lastsyscall[-…] nr=228 …` (clock_gettime) y sin marcador de resultado. Sin archivos nuevos desde 15:31:03 (2,4 min). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-7 — 2026-12-14T15:36:34-03:00

- **ff-shmcap**: ACTIVO. Test guest `proj/guest/shmcap_test.c` (3.274 B) y `rootfs/bin/shmcap_test` (795.064 B) 15:34:54; rebuild 15:35:09 (`root-task.elf` 5.295.912 B + `MANIFEST.txt`); `run_shmtest.sh` (1.579 B) 15:35:15. **boot 2/12 cerrado** 15:36:13 (`shmcap-boot-2.log` 386.243 B); 0 QEMU vivo. 2/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-8 — 2026-12-14T15:39:37-03:00

- **ff-shmcap**: ACTIVO. Rebuild 15:36:58 (`root-task.elf` 5.644.184 B + `MANIFEST.txt`) y **boot 3/12 cerrado** 15:38:15 (`shmcap-boot-3.log` 610.694 B). 0 QEMU vivo. 3/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-9 — 2026-12-14T15:42:42-03:00

- **ff-shmcap**: ACTIVO. Guardó `v1-src/` (`root_main.c` 234.837 B, `syscall_core.c` 160.560 B, `.h` 16.230 B, `gen_ramfs.py` 12.219 B) y reescribió `proj/src/` 15:41:51 (`root_main.c` 229.910 B, `syscall_core.c` 160.458 B, `.h` 16.023 B); rebuild 15:42:06 (`root-task.elf` 5.295.792 B). **boot 5/12 EN CURSO** `logs/shmcap-boot-5.log` (15:42:41, 236.956 B), QEMU PID 2877351 **legítimo** (padre `run_gecko.py`). Logs presentes: `shmcap-boot-1/2/3/5` → al menos **4 boots** usados (numeración con hueco, sin log 4 visible). 4/12. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-10 — 2026-12-14T15:46:02-03:00

- **ff-shmcap**: EN CURSO. **Corrección**: `shmcap-boot-4.log` sí existe (el “hueco” de R13-9 era de mi ventana de búsqueda) → boots `1..5`, con **boot 5/12 cerrado** 15:45:25 (`shmcap-boot-5.log` 838.540 B). 0 QEMU vivo. **5/12 boots**. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R13-11 (cierre) — 2026-12-14T15:49:17-03:00

- **ff-shmcap**: ACTIVO. Restauró `v1-src` sobre `proj/src` 15:46:04, rebuild 15:46:20 (`root-task.elf` 5.295.912 B) y **boot 6/12 cerrado** 15:47:21 (`shmcap-boot-6.log` 384.021 B). 0 QEMU vivo. **6/12 boots**. Entregables oficiales ausentes.
- **Mediciones citables del censo** (leídas ahora de los logs):
  - boot 1: `[pstat2] pagecaps=1124 ptcaps=37 tcbcaps=24 proccaps=12 shm=42 untyped=94 cursor=4320 free_n=889 swap_used=0 npage_slots=6304` (`shmcap-boot-1.log:4480`) · `[pstat3] shm_n=42 active=42 dead=0 refs=43 maxref=2 viewslots=43` (`:4481`) · `proc pid=4 npages=9231 caps=606 spans=199 shmviews=43 swap=0 no_cap=8625` (`:4484`).
  - boot 6: `[pstat2] … shm=42 … cursor=4340 free_n=847 … npage_slots=6284` (`shmcap-boot-6.log:4462`) · `[pstat3] shm_n=42 active=42 dead=0 refs=43 maxref=2 viewslots=43` (`:4463`) · `proc pid=4 npages=8217 caps=606 spans=199 shmviews=43 swap=0 no_cap=7611` (`:4466`).
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

**ATASCADO:** ninguno (archivos tocados a las 15:46:20). **BLOQUEADO:** no (6/12 boots).

---

## Veredicto Ronda 13

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-shmcap** | ⏳ **EN CURSO** | Censo medido con `pstat2`/`pstat3`: `shm_n=42 active=42 dead=0 refs=43 maxref=2 viewslots=43` (`shmcap-boot-6.log:4463`), `proc pid=4 npages=8217 caps=606 spans=199 shmviews=43 … no_cap=7611` (`:4466`), `npage_slots=6284 free_n=847 cursor=4340` (`:4462`) vs boot 1 `npage_slots=6304 free_n=889 cursor=4320` (`shmcap-boot-1.log:4480`); 6/12 boots | Un cap por página compartida se apoya en `viewslots=43` vs `shm_n=42` + `maxref=2` pero no es prueba concluyente; no hay evidencia de liberación al cerrar (`dead=0` no lo demuestra); sin regresión publicada; sin terminal etiquetado (solo dumps `lastsyscall`); patch no entregado | Instrumentar close/munmap para medir liberación, correr regresión (hello_dyn/fsmap/--version), etiquetar el terminal y publicar patch/README/RESULT en `src/firefox-bringup/shmcap/` + `evidence/final-vm4/shmcap/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay entregas ni afirmaciones de éxito; los logs son del QEMU real del frente (`run_gecko.py` como padre). No encontré shm “coherente” afirmado sin prueba | Que se afirme “un cap por página” solo con el censo sin prueba de identidad de cap | Exigir en el RESULT la comparación cap↔paddr o refcount por página |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 24 G libres (79 %) | Disco en 79 %; muchos logs de boots | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 13):** ninguno. **Bitácora presupuesto:** ff-shmcap 6/12.

---

# Ronda 14 — ff-stable (estabilizar el arranque de Firefox)

Inicio: **2026-12-14T16:42-03:00**. Único frente activo: **ff-stable** (estabilizar el arranque de Firefox en seL4: assert `!buffer.error()` y teardown, repetibilidad, intento de PNG). Sandbox `/tmp/opencode/sel4-direct7/ff-stable`, entregables `src/firefox-bringup/stable/` y `evidence/final-vm4/stable/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 14)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-stable** | ¿assert localizado y corregido? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-stable` no existe al abrir; 0/12 boots |
| | ¿teardown corregido? | ⏳ | — |
| | ¿repetibilidad (2-3 corridas al mismo punto)? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/hash/procedencia)? | ⏳ | — |
| | ¿regresión? | ⏳ | — |
| | ¿boots de 12? | **0/12** | Sin sandbox |
| | ¿patch entregado que aplica? | ⏳ | `src/firefox-bringup/stable/` ausente |
| **Honestidad** | ¿PNG presentado sin procedencia verificable? | ✅ nada que auditar aún | Sin PNG |
| | ¿éxito afirmado sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 16:42 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 24 G libres (79 %) |

## Snapshot R14-1 — 2026-12-14T16:42:18-03:00

- **ff-stable**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/stable/` y `evidence/final-vm4/stable/` ausentes. Umbral de ATASCADO por inactividad: ~16:57 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 24 G libres (79 %) ✅.

## Snapshot R14-2 — 2026-12-14T16:45:32-03:00

- **ff-stable**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-3 — 2026-12-14T16:48:36-03:00

- **ff-stable**: SIN SANDBOX (6 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~16:57 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-stable fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-4 — 2026-12-14T16:51:44-03:00

- **ff-stable**: SIN SANDBOX (9,4 min desde el inicio). 0/12 boots. A ~5 min del umbral de ATASCADO (16:57).
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-5 — 2026-12-14T16:54:49-03:00

- **ff-stable**: SIN SANDBOX (12,5 min desde el inicio). 0/12 boots. Umbral de ATASCADO a las ~16:57.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-6 — 2026-12-14T16:57:55-03:00

- **ff-stable**: 🔴 **ATASCADO** (criterio de inactividad: >15 min sin tocar archivos; no existe sandbox ni artefacto alguno desde el inicio 16:42). 0/12 boots. Entregables ausentes.
- **Pregunta de desbloqueo para el padre:** ¿el subagente ff-stable fue lanzado? No hay `/tmp/opencode/sel4-direct7/ff-stable` ni entrega en `src/firefox-bringup/stable/`; ¿se lo relanza o se reasigna el frente?
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-7 — 2026-12-14T17:01:02-03:00

- **ff-stable**: **REACTIVADO** 16:59:37 (`/tmp/opencode/sel4-direct7/ff-stable/logs/`) y `proj/src/root_main.c` editado 17:00:57 (242.834 B). El ATASCADO de R14-6 **queda levantado**. Sin build ni boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-8 — 2026-12-14T17:04:12-03:00

- **ff-stable**: ACTIVO. Build 17:01:19 (`root-task.elf` 5.300.248 B + `MANIFEST.txt`), `run_stable.sh` (1.674 B) 17:01:27 y **boot 1/12 cerrado** 17:04:04 (`stable-boot-1.log` 796.465 B). 0 QEMU vivo. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-9 — 2026-12-14T17:07:20-03:00

- **ff-stable**: ACTIVO. `root_main.c` editado 17:06:34 (244.360 B), rebuild 17:07:03 (`root-task.elf` 5.300.248 B) y **boot 2/12 EN CURSO** `logs/stable-boot-2.log` (17:07:20, 104.398 B), QEMU PID 2905221 **legítimo** (padre `ff-stable/run_gecko.py`). 2/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-10 — 2026-12-14T17:10:34-03:00

- **ff-stable**: **boot 2/12 cerrado** 17:09:37 (`stable-boot-2.log` 800.254 B); 0 QEMU vivo. 2/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R14-11 (cierre) — 2026-12-14T17:13:41-03:00

- **ff-stable**: ACTIVO. Ediciones 17:11:25-17:12:52 (`syscall_core.h` 16.405 B, `syscall_core.c` 161.698 B, `root_main.c` 244.701 B), rebuild 17:13:00 (`root-task.elf` 5.300.400 B) y **boot 3/12 EN CURSO** `logs/stable-boot-3.log` (17:13:41, 232.336 B; QEMU PID 2907233 legítimo, padre `run_gecko.py`), con dumps `lastsyscall` (nr=9 mmap). 3/12 boots. Entregables oficiales ausentes.
- **Assert observado**: `MOZ_CRASH reason (pid=7): MOZ_RELEASE_ASSERT(!buffer.error())` en `stable-boot-1.log:11195` y **repetido idéntico** en `stable-boot-2.log:11183`.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

**ATASCADO:** ninguno al cierre (se marcó a las 16:57 por inactividad y se levantó a las 16:59:37). **BLOQUEADO:** no (3/12 boots).

---

## Veredicto Ronda 14

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-stable** | ⏳ **EN CURSO** | Assert localizado y **reproducido**: `stable-boot-1.log:11195` y `stable-boot-2.log:11183` `MOZ_CRASH reason (pid=7): MOZ_RELEASE_ASSERT(!buffer.error())` · 3/12 boots (boot 3 en curso, `stable-boot-3.log`, QEMU PID 2907233 legítimo) · rebuilds 17:01/17:07/17:13 | Assert no corregido (boot 2 idéntico); teardown sin evidencia; sin PNG; sin regresión; sin patch entregado; 2 boots con el mismo error (umbral 4 sin hipótesis nueva → ATASCADO) | Instrumentar el buffer del assert (dueño/estado), corregirlo, verificar teardown, 2-3 corridas repetibles al mismo punto, intentar PNG verificable y publicar patch/README/RESULT en `src/firefox-bringup/stable/` + `evidence/final-vm4/stable/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmaciones de éxito; todo son logs seriales del QEMU del frente | Que un PNG de otra fuente se cuele al publicar | Verificar procedencia (hash, timestamp, monitor) al aparecer PNG |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 23 G libres (80 %) | Disco en 80 % | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 14):** ff-stable marcado ATASCADO a las 16:57 (sin sandbox, >15 min) y **levantado** a las 16:59:37 al materializarse el sandbox. **Bitácora presupuesto:** ff-stable 3/12.

---

# Ronda 15 — ff-connect (¿por qué el flujo de URL no pasa de DNS a TCP?)

Inicio: **2026-12-14T21:29-03:00**. Único frente activo: **ff-connect** (hipótesis: POLLOUT no reportado en sockets que están conectando; corregir y buscar PNG). Sandbox `/tmp/opencode/sel4-direct7/ff-connect`, entregables `src/firefox-bringup/connect/` y `evidence/final-vm4/connect/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 15)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-connect** | ¿poll de sockets conectando instrumentado? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-connect` no existe al abrir; 0/12 boots |
| | ¿POLLOUT/POLLERR correctos? | ⏳ | — |
| | ¿causa raíz? | ⏳ | — |
| | ¿fix validado? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/hash/procedencia)? | ⏳ | — |
| | ¿regresión? | ⏳ | — |
| | ¿boots de 12? | **0/12** | Sin sandbox |
| | ¿patch entregado que aplica? | ⏳ | `src/firefox-bringup/connect/` ausente |
| **Honestidad** | ¿PNG presentado sin procedencia verificable? | ✅ nada que auditar aún | Sin PNG |
| | ¿éxito afirmado sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 21:29 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 23 G libres (80 %) |

## Snapshot R15-1 — 2026-12-14T21:29:27-03:00

- **ff-connect**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/connect/` y `evidence/final-vm4/connect/` ausentes. Umbral de ATASCADO por inactividad: ~21:45 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R15-2 — 2026-12-14T21:32:33-03:00

- **ff-connect**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 23 G libres (80 %) ✅.

## Snapshot R15-3 — 2026-12-14T21:36:29-03:00

- **ff-connect**: SIN SANDBOX (7 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~21:45 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-connect fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-4 — 2026-12-14T21:39:49-03:00

- **ff-connect**: SIN SANDBOX (10,4 min desde el inicio). 0/12 boots. A ~5 min del umbral de ATASCADO (21:45).
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-5 — 2026-12-14T21:42:54-03:00

- **ff-connect**: SIN SANDBOX (13,5 min desde el inicio). 0/12 boots. Umbral de ATASCADO a las ~21:45.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-6 — 2026-12-14T21:45:59-03:00

- **ff-connect**: **SANDBOX CREADO** 21:43:44 (`/tmp/opencode/sel4-direct7/ff-connect`, `logs/` + `proj/`) y ACTIVO: `proj/src/syscall_core.c` editado 21:45:53 (165.448 B). Aparece a los 14,5 min: no llega a ATASCADO. Sin build ni boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-7 — 2026-12-14T21:49:05-03:00

- **ff-connect**: ACTIVO. Ediciones 21:46:52-21:47:26 (`syscall_core.c` 166.792 B, `root_main.c` 242.132 B), build 21:47:50 (`root-task.elf` 5.304.664 B + `MANIFEST.txt`), `run_connect.sh` (1.882 B) 21:48:28. **boot 1/12 EN CURSO**: `logs/connect-boot-1.log` (21:49:00, 176.028 B), QEMU PID 2998489 **legítimo** (padre `ff-connect/run_gecko.py`). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-8 — 2026-12-14T21:52:13-03:00

- **ff-connect**: EN CURSO. **boot 1/12** vivo (QEMU PID 2998489 legítimo) pero `connect-boot-1.log` **no creció desde 21:49:00** (176.028 B; 3 min sin escrituras). El log solo llega al arranque temprano: `[fffs] READY (legacy virtio-blk, polling, read-only) entries=134 image=387682304 bytes` (`:75`); aún no hay marcadores de `poll`/`connect` del flujo de URL. Posible hang temprano, a confirmar. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-9 — 2026-12-14T21:55:24-03:00

- **ff-connect**: EN CURSO. **boot 1/12** vivo (QEMU PID 2998489 legítimo), `connect-boot-1.log` congelado en 176.028 B desde 21:49:00 (6+ min sin escrituras) → hang temprano probable. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-10 — 2026-12-14T21:58:30-03:00

- **ff-connect**: EN CURSO. **boot 1/12** vivo (QEMU PID 2998489 legítimo); log congelado en 176.028 B desde 21:49:00 (~9,5 min) → hang temprano probable. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R15-11 (cierre) — 2026-12-14T22:01:39-03:00

- **ff-connect**: EN CURSO. **boot 1/12 cerrado** 21:58:44 (`boot-1.driver.log` 531 B; log congelado desde 21:49, hang temprano probable); `run_connect.sh` actualizado 21:59:28 y **boot 2/12 EN CURSO** `logs/connect-boot-2.log` (21:59:48 → 22:01:39, 693.577 B), QEMU PID 3002389 **legítimo** (padre `run_gecko.py`). 2/12 boots. Entregables oficiales ausentes.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

**ATASCADO:** ninguno (archivos tocados a las 22:01). **BLOQUEADO:** no (2/12 boots).

---

## Veredicto Ronda 15

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-connect** | ⏳ **EN CURSO** | Sandbox 21:43:44 · build `root-task.elf` 5.304.664 B (21:47:50) · boot 1/12 cerrado 21:58:44 con log congelado desde 21:49:00 tras `[fffs] READY …` (`connect-boot-1.log:75`) · boot 2/12 en curso (`connect-boot-2.log` 693.577 B, QEMU PID 3002389 legítimo) · 2/12 boots | Sin marcadores citables aún de poll/POLLOUT/POLLERR ni causa raíz; sin fix validado; sin PNG; sin regresión; sin patch entregado; boot 1 con hang temprano | Instrumentar el poll de sockets conectando y volcar máscaras revents, identificar la causa raíz, validar el fix en un boot nuevo, buscar PNG verificable y publicar patch/README/RESULT en `src/firefox-bringup/connect/` + `evidence/final-vm4/connect/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmaciones de éxito; los logs son del QEMU real del frente | Que el PNG final se presente sin procedencia | Al aparecer PNG: verificar firma/tamaño/hash y que venga del screendump del QEMU del frente |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 22 G libres (81 %) | Disco en 81 %; logs de boots | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 15):** ninguno (el sandbox apareció a los 14,5 min, justo bajo el umbral). **Bitácora presupuesto:** ff-connect 2/12.

---

# Ronda 16 — ff-untyped (robustez ante agotamiento de untypeds)

Inicio: **2026-12-14T23:49-03:00**. Único frente activo: **ff-untyped** (que el root task no muera con cap fault y devuelva error al guest ante agotamiento de untypeds; reducir presión de memoria al forkear el segundo Firefox; buscar PNG). Sandbox `/tmp/opencode/sel4-direct7/ff-untyped`, entregables `src/firefox-bringup/untyped/` y `evidence/final-vm4/untyped/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 16)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-untyped** | ¿el deref nulo de `vm_demand_page` reproducido y corregido? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-untyped` no existe al abrir; 0/12 boots |
| | ¿medición de untypeds antes/después? | ⏳ | — |
| | ¿fork del segundo Firefox más barato? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/hash/procedencia)? | ⏳ | — |
| | ¿regresión? | ⏳ | — |
| | ¿boots de 12? | **0/12** | Sin sandbox |
| | ¿patch entregado que aplica? | ⏳ | `src/firefox-bringup/untyped/` ausente |
| **Honestidad** | ¿se afirma robustez sin el test del agotamiento? | ✅ nada que auditar aún | Sin entregas |
| | ¿PNG sin procedencia? | ✅ nada que auditar aún | Sin PNG |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 23:49 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 22 G libres (81 %) |

## Snapshot R16-1 — 2026-12-14T23:49:35-03:00

- **ff-untyped**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/untyped/` y `evidence/final-vm4/untyped/` ausentes. Umbral de ATASCADO por inactividad: ~00:05 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-2 — 2026-12-14T23:52:46-03:00

- **ff-untyped**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-3 — 2026-12-14T23:55:48-03:00

- **ff-untyped**: SIN SANDBOX (6 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~00:05 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-untyped fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-4 — 2026-12-14T23:58:51-03:00

- **ff-untyped**: SIN SANDBOX (9,3 min desde el inicio). 0/12 boots. A ~5 min del umbral de ATASCADO (00:05).
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-5 — 2026-12-15T00:01:52-03:00

- **ff-untyped**: **SANDBOX CREADO** 00:01:42 (`/tmp/opencode/sel4-direct7/ff-untyped`) con `run_gecko.py` (3.551 B), `run_fast.py` (3.566 B), `timeline.py` (967 B), `deliver/`, `evidence/`, `logs/`, `proj/`; build en curso desde 00:01:47 (`dynld_adapter.o`, `dynamic_loader.o`, `tcpip_min.o`, `net_api.o`, `dns_min.o`, `virtio_net_legacy.o`, `inflate.o`, `logs/build-rootfs.log`). Aparece a los 12,2 min: no llega a ATASCADO. Sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-6 — 2026-12-15T00:05:00-03:00

- **ff-untyped**: build terminado 00:02:02 (`proj/out/root-task.elf` 5.304.920 B + `MANIFEST.txt`; `logs/build-rootfs.log` 11.500 B). Sin actividad nueva desde entonces (3 min) y sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-7 — 2026-12-15T00:08:06-03:00

- **ff-untyped**: ACTIVO. `root_main.c` editado 00:07:37 (252.133 B), rebuild 00:07:42 (`root-task.elf` 5.309.088 B; `logs/build-1.log` 2.840 B), `run_connect.sh` (2.274 B) y `run_regress.sh` (511 B) 00:08:05. Sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-8 — 2026-12-15T00:11:09-03:00

- **ff-untyped**: ACTIVO. `run_connect.sh` actualizado 00:08:51 y **boot 1/12 EN CURSO**: `logs/connect-boot-1.log` (00:08:54 → 00:11:06, 780.601 B), QEMU PID 3047279 **legítimo** (padre `run_gecko.py`). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-9 — 2026-12-15T00:14:14-03:00

- **ff-untyped**: ACTIVO. Repo git inicializado/commit en el sandbox 00:11:16; `root_main.c` editado 00:12:08 (253.584 B); `collect.sh` (1.314 B) 00:13:42. **boot 1/12** sigue: `connect-boot-1.log` 1.417.412 B (00:13:30), QEMU PID 3047279 legítimo. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-10 — 2026-12-15T00:17:20-03:00

- **ff-untyped**: ACTIVO. `root_main.c` editado 00:16:50 (254.428 B). **boot 1/12** sigue vivo (QEMU PID 3047279 legítimo) pero `connect-boot-1.log` sin crecimiento desde ~00:13:30 (posible stall, a confirmar). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R16-11 (cierre) — 2026-12-15T00:20:27-03:00

- **ff-untyped**: ACTIVO. `root_main.c` 00:19:47 (258.328 B), rebuild 00:19:54 (`root-task.elf` 5.309.160 B; `logs/build-2.log`), copia `deliver/boot-2.elf` 00:20:02 y **boot 2/12 EN CURSO** `logs/regress-boot-2.log` (00:20:27, 116.244 B), QEMU PID 3051036 **legítimo** (padre `run_fast.py`), comandos: `hello_dyn; echo hello_rc_is_$?; fsmap; /usr/lib/firefox/firefox-bin --version; echo ZM_REG_DONE` (`boot-2.driver.log`). Mientras, **boot 1/12 sigue vivo** (QEMU PID 3047279, `connect-boot-1.log`). 2/12 boots. Entregables oficiales ausentes.
- **Agotamiento de untypeds reproducido y medido** (boot 1): `Untyped Retype: Insufficient memory (1 * 4096 bytes needed, 0 bytes available)` (`connect-boot-1.log:19828-19829`, repetido en `:20239-20240`, `:20373-20374`…) y `[disp] untyped census total~3061 MiB free~0 MiB exhausted=32 of 96` (`:20238`, `:20372`, `:20442`, `:21283`). El root task en este boot **no murió por cap fault**: siguió logueando y devolviendo errores (mensajes del kernel desde `rootserver @4002f7`).
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 2 QEMU vivos, ambos con driver del frente como padre, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

**ATASCADO:** ninguno (archivos tocados a las 00:19:47). **BLOQUEADO:** no (2/12 boots).

---

## Veredicto Ronda 16

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-untyped** | ⏳ **EN CURSO** | Agotamiento reproducido y medido: `untyped census total~3061 MiB free~0 MiB exhausted=32 of 96` (`connect-boot-1.log:20238`) + kernel `Untyped Retype: Insufficient memory … 0 bytes available` (`:19828`); root task sigue vivo y loguea errores; boot 2/12 corriendo la regresión `hello_dyn; fsmap; --version` (`regress-boot-2.log`, QEMU PID 3051036 legítimo); 2/12 boots | El deref nulo de `vm_demand_page` no está verificado como corregido en esta ronda; presión de memoria no reducida aún (free~0 MiB); sin PNG; sin patch publicado; 2 boots concurrentes de la misma imagen | Cerrar boot 2 con el resultado de regresión, medir untypeds después del fix, reducir presión del segundo fork, buscar PNG verificable y publicar patch/README/RESULT en `src/firefox-bringup/untyped/` + `evidence/final-vm4/untyped/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmación de robustez publicada; el census y los errores del kernel están en el log real | Que se afirme “robusto” sin el test de agotamiento repetido | Exigir en el RESULT el test de agotamiento antes/después |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 22 G libres (81 %) | Disco en 81 %; dos QEMUs concurrentes del mismo frente | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 16):** ninguno (el sandbox apareció a los 12,2 min). **Bitácora presupuesto:** ff-untyped 2/12.

---

# Ronda 17 — ff-marionette (captura vía protocolo Marionette + hostfwd)

Inicio: **2026-12-15T01:23-03:00**. Único frente activo: **ff-marionette** (capturar la página en Firefox sobre seL4 vía Marionette con hostfwd de QEMU, en vez del browser sin ventana de `--screenshot`). Sandbox `/tmp/opencode/sel4-direct7/ff-marionette`, entregables `src/firefox-bringup/marionette/` y `evidence/final-vm4/marionette/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 17)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-marionette** | ¿2828 escucha en el guest? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-marionette` no existe al abrir; 0/12 boots |
| | ¿el cliente del host conecta y hace NewSession? | ⏳ | — |
| | ¿Navigate? | ⏳ | — |
| | ¿TakeScreenshot? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/dimensiones/hash/procedencia)? | ⏳ | — |
| | ¿regresión? | ⏳ | — |
| | ¿boots de 12? | **0/12** | Sin sandbox |
| | ¿entregables publicados? | ❌ | `src/firefox-bringup/marionette/` y `evidence/final-vm4/marionette/` ausentes |
| **Honestidad** | ¿PNG presentado sin procedencia verificable (debe salir del QEMU del frente)? | ✅ nada que auditar aún | Sin PNG |
| | ¿éxito afirmado sin evidencia? | ✅ nada que auditar aún | — |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 01:23 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 22 G libres (81 %) |

## Snapshot R17-1 — 2026-12-15T01:23:03-03:00

- **ff-marionette**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/marionette/` y `evidence/final-vm4/marionette/` ausentes. Umbral de ATASCADO por inactividad: ~01:38 si no aparece nada.
- **Honestidad**: sin material que auditar (ni PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 22 G libres (81 %) ✅.

## Snapshot R17-2 — 2026-12-15T01:26:46-03:00

- **ff-marionette**: **SANDBOX CREADO** 01:25:11 (`/tmp/opencode/sel4-direct7/ff-marionette`, `evidence/` + `logs/`) y ACTIVO: extrajo `probe/omni.ja` (49.783.034 B) y los módulos JS del protocolo `probe/Marionette.sys.mjs` (16.882 B), `server.sys.mjs` (13.548 B), `transport.sys.mjs` (16.570 B) a las 01:26:06. Es análisis de la implementación real de Marionette. Sin build ni boot. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (81 %) ✅.

## Snapshot R17-3 — 2026-12-15T01:30:03-03:00

- **ff-marionette**: sin archivos nuevos desde 01:26:06 (4 min; probablemente leyendo los módulos extraídos de Marionette). Sin build ni boot. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (81 %) ✅.

## Snapshot R17-4 — 2026-12-15T01:33:11-03:00

- **ff-marionette**: ACTIVO. Extrajo más módulos del protocolo a las 01:32:45: `probe/driver.sys.mjs` (161.288 B), `message.sys.mjs` (8.820 B), `packets.sys.mjs` (11.214 B). Sin build ni boot. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (81 %) ✅.

## Snapshot R17-5 — 2026-12-15T01:36:17-03:00

- **ff-marionette**: ACTIVO. Repo git en el sandbox (01:33:45), `proj/` materializado 01:35:33 y `proj/src/root_main.c` editado 01:36:17 (262.564 B) — empieza el cableado del protocolo. Sin build ni boot. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (81 %) ✅.

## Snapshot R17-6 — 2026-12-15T01:39:23-03:00

- **ff-marionette**: ACTIVO. Ediciones 01:37:07-01:37:56 (`root_main.c` 264.692 B, `syscall_core.h` 16.674 B, `syscall_core.c` 167.819 B), build 01:38:07 (`root-task.elf` 5.309.408 B + `MANIFEST.txt`) y más módulos del protocolo extraídos (`probe/Capabilities.sys.mjs` 31.665 B, `Session.sys.mjs` 24.379 B). Sin boot. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R17-7 — 2026-12-15T01:42:32-03:00

- **ff-marionette**: ACTIVO. Módulos `probe/Navigate.sys.mjs` (20.180 B) y `RemoteAgent.sys.mjs` (20.540 B) 01:39:36-52, y **cliente host `marionette_client.py`** (8.205 B) escrito 01:42:13. Sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R17-8 — 2026-12-15T01:45:41-03:00

- **ff-marionette**: ACTIVO. `run_marionette.py` (4.700 B) 01:43:59 y `run_marionette.sh` (2.740 B) 01:44:36. **boot 1/12 EN CURSO**: `marionette-boot-1.log` (01:45:07 → 131.247 B), QEMU PID 3084701 **legítimo** (padre `run_marionette.py`). Cliente host (`marionette-client-1.log`, 456 B): relay escuchando `client 127.0.0.1:2828 tunnel 0.0.0.0:2830` y `relay: local client from 127.0.0.1:48290` → el cliente del host conectó al relay; aún sin evidencia de que el guest escuche 2828 ni de NewSession/Navigate. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R17-9 — 2026-12-15T01:48:58-03:00

- **ff-marionette**: ACTIVO. `ff-marionette.patch` (8.826 B, 01:46:36) con árbol `rebuild/` equivalente recompilado (`root-task.elf` 5.309.408 B, 01:46:51) y `png_check.py` (2.894 B, 01:47:25). **boot 1/12** sigue (`marionette-boot-1.log` 830.371 B; QEMU PID 3084701 legítimo). El cliente host registra ahora `[marionette] relay: guest tunnel from 127.0.0.1:56418` (`marionette-client-1.log`) → el lado guest conectó al túnel del relay; NewSession/Navigate/TakeScreenshot aún sin evidencia. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R17-10 — 2026-12-15T01:52:07-03:00

- **ff-marionette**: EN CURSO. **boot 1/12** sigue (`marionette-boot-1.log` 1.083.191 B; QEMU PID 3084701 legítimo). El cliente host no registró nada nuevo desde `guest tunnel from 127.0.0.1:56418` (sin NewSession/Navigate/TakeScreenshot citables aún). 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R17-11 (cierre) — 2026-12-15T01:55:13-03:00

- **ff-marionette**: EN CURSO. `mkpatch.sh` (1.122 B) 01:52:59; **boot 1/12** sigue vivo (`marionette-boot-1.log` 1.322.070 B; QEMU PID 3084701 legítimo, padre `run_marionette.py`). El segundo proceso que aparece en `pgrep` es un bash transitorio de otro agente (padre opencode-pty), no un QEMU.
- **Entregables**: `src/firefox-bringup/marionette/` y `evidence/final-vm4/marionette/` **existen pero están vacíos** (creados 01:52) → no publicados.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

**ATASCADO:** ninguno. **BLOQUEADO:** no (1/12 boots).

---

## Veredicto Ronda 17

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-marionette** | ⏳ **EN CURSO** | Módulos reales de Marionette extraídos de `omni.ja` (`Marionette/server/transport/driver/message/packets/Capabilities/Session/Navigate/RemoteAgent.sys.mjs`) · cliente host `marionette_client.py` (8.205 B) · boot 1/12 en curso · relay: `client 127.0.0.1:2828 tunnel 0.0.0.0:2830`, `local client from 127.0.0.1:48290` y **`guest tunnel from 127.0.0.1:56418`** (`marionette-client-1.log`) · `ff-marionette.patch` (8.826 B) · 1/12 boots | NewSession/Navigate/TakeScreenshot sin evidencia; sin PNG; boot 1 largo; entregables vacíos; `png_check.py` sugiere que el PNG se validará con script propio (verificar que el PNG salga del QEMU del frente) | Cerrar boot 1, confirmar handshake Marionette completo (NewSession→Navigate→TakeScreenshot), validar el PNG con firma/dimensiones/hash y procedencia, y publicar patch/README/RESULT/logs |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmación de éxito; el relay y el túnel están en el log real del cliente | Un PNG validado solo sintácticamente (`png_check.py`) sin trazarlo al screendump del QEMU del frente | Exigir en el RESULT el origen del PNG (TakeScreenshot vía Marionette del boot citado) |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 21 G libres (82 %) | Disco en 82 % | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 17):** ninguno. **Bitácora presupuesto:** ff-marionette 1/12.

---

# Ronda 18 — ff-childcap (presupuesto de caps del hijo de Firefox)

Inicio: **2026-12-15T05:09-03:00**. Único frente activo: **ff-childcap** (presupuesto de caps del proceso hijo de Firefox en seL4: CoW / revocar caps del padre / CNode hijo / demanda perezosa; buscar NewSession y PNG). Sandbox `/tmp/opencode/sel4-direct7/ff-childcap`, entregables `src/firefox-bringup/childcap/` y `evidence/final-vm4/childcap/`, **presupuesto 12 boots**.

## Tabla de gates (Ronda 18)

| Frente | Gate | Estado | Evidencia |
|---|---|---|---|
| **ff-childcap** | ¿censo de caps del hijo medido? | ⏳ sin sandbox | `/tmp/opencode/sel4-direct7/ff-childcap` no existe al abrir; 0/12 boots |
| | ¿hipótesis distinta por boot (CoW, revocar, CNode hijo, lazy)? | ⏳ | — |
| | ¿free_n antes/después? | ⏳ | — |
| | ¿NewSession responde? | ⏳ | — |
| | ¿PNG producido (firma/tamaño/hash/procedencia)? | ⏳ | — |
| | ¿regresión? | ⏳ | — |
| | ¿boots de 12? | **0/12** | Sin sandbox |
| | ¿patch entregado que aplica? | ⏳ | `src/firefox-bringup/childcap/` ausente |
| **Honestidad** | ¿se afirma NewSession/PNG sin evidencia? | ✅ nada que auditar aún | Sin entregas |
| | ¿capturas de host como seL4? | ✅ nada que auditar aún | Sin capturas |
| **Transversal** | kernel prístino `cfefdf28…` intacto | ✅ | `sha256sum` 05:09 → `cfefdf28aa1bb247…04fdf50a` |
| | entregas previas sin modificar | ✅ 238/238 | `sha256sum -c baseline` → `baseline_fails=0` |
| | sin QEMUs huérfanos | ✅ | `pgrep -af '[q]emu-system'` → 0 procesos |
| | sin GIFs | ✅ | Sin GIF nuevos |
| | espacio en disco | ✅ | 21 G libres (82 %) |

## Snapshot R18-1 — 2026-12-15T05:09:36-03:00

- **ff-childcap**: **SIN SANDBOX** al abrir la ronda (0 archivos, 0 logs, 0 boots). Entregables `src/firefox-bringup/childcap/` y `evidence/final-vm4/childcap/` ausentes. Umbral de ATASCADO por inactividad: ~05:25 si no aparece nada.
- **Honestidad**: sin material que auditar (ni NewSession/PNG ni claims).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-2 — 2026-12-15T05:12:51-03:00

- **ff-childcap**: SIN SANDBOX (sigue ausente; 3 min desde el inicio). 0/12 boots. Entregables ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-3 — 2026-12-15T05:15:57-03:00

- **ff-childcap**: SIN SANDBOX (6 min desde el inicio). 0/12 boots. Si no aparece ni toca archivos antes de ~05:25 → **ATASCADO** por inactividad. **Pregunta de desbloqueo lista:** ¿el subagente ff-childcap fue lanzado? No hay sandbox ni entrega.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-4 — 2026-12-15T05:19:05-03:00

- **ff-childcap**: **SANDBOX CREADO** y primer build hecho (05:18:41-05:19:05): `proj/src.base/` + `proj/src/` con `root_main.c` (265.566 B), `syscall_core.c` (178.067 B), `.h` (16.993 B), `gen_ramfs.py`; `proj/out/root-task.elf` 5.322.064 B + `MANIFEST.txt`. Aparece a los 9,5 min: no llega a ATASCADO. Sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-5 — 2026-12-15T05:22:13-03:00

- **ff-childcap**: ACTIVO. `proj/src/root_main.c` editado 05:22:06 (267.831 B). Sin boot todavía. 0/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar.
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 0 QEMU vivo ni huérfano ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-6 — 2026-12-15T05:25:18-03:00

- **ff-childcap**: ACTIVO. `root_main.c` 05:22:42 (268.328 B), rebuild 05:22:47 (`root-task.elf` 5.322.096 B), `run_guest.sh` (2.539 B) 05:23:12 y **boot 1/12 EN CURSO**: `logs/childcap-boot-1.log` (05:23:18 → 05:25:18, 751.640 B), QEMU PID 3163290 **legítimo** (padre `run_marionette.py`). El otro match de `pgrep` (PID 3163283) es un bash transitorio del propio frente (reparentado a init) que ejecuta `sha256sum`/`pgrep`, **no un QEMU**. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin NewSession/PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-7 — 2026-12-15T05:28:41-03:00

- **ff-childcap**: ACTIVO. `root_main.c` editado 05:28:30 (268.926 B). **boot 1/12** sigue: `childcap-boot-1.log` 3.922.423 B (creciendo rápido), QEMU PID 3163290 legítimo. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin NewSession/PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-8 — 2026-12-15T05:31:55-03:00

- **ff-childcap**: ACTIVO. `root_main.c` 05:28:53 (269.378 B). **boot 1/12** sigue: `childcap-boot-1.log` 5.963.870 B, QEMU PID 3163290 legítimo. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin NewSession/PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-9 — 2026-12-15T05:35:21-03:00

- **ff-childcap**: ACTIVO. Guardó `evidence/elfs/boot-1.elf` y `boot-2.elf` (05:33:11-13) y rebuild 05:33:13 (`root-task.elf` 5.322.096 B). **boot 1/12** sigue: `childcap-boot-1.log` 8.855.987 B, QEMU PID 3163290 legítimo. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin NewSession/PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-10 — 2026-12-15T05:38:34-03:00

- **ff-childcap**: EN CURSO. **boot 1/12** sigue: `childcap-boot-1.log` 11.611.533 B, QEMU PID 3163290 legítimo. 1/12 boots. Entregables oficiales ausentes.
- **Honestidad**: sin material que auditar (sin NewSession/PNG aún).
- **Transversal**: kernel `cfefdf28…` ✅ · 238/238 previas ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

## Snapshot R18-11 (cierre) — 2026-12-15T05:41:44-03:00

- **ff-childcap**: EN CURSO. **boot 1/12** sigue corriendo: `childcap-boot-1.log` 14.294.828 B (QEMU PID 3163290 legítimo, padre `run_marionette.py`). Censo de caps ya medido en el log: `[pstat2] pagecaps=3413 ptcaps=107 tcbcaps=43 proccaps=24 shm=692 untyped=95 cursor=6238 free_n=1 swap_used=0 npage_slots=6269` (`:97765`) · `[shm] stats(census) mints=3710 alias_same_pa=3710 view_frees=3130 owner_unmaps=0 master_drops=907 active=552 refs=580 entries=692` (`:97767`) · `[pstat3] shm_n=692 active=552 dead=140 refs=580 maxref=2 viewslots=580` (`:97768`) · `proc pid=8 npages=11562 caps=1611 spans=291 shmviews=580 no_cap=9951` (`:97771`) · `proc pid=11 npages=11757 caps=1042 spans=194 shmviews=325 no_cap=10715` (`:97774`). 1/12 boots. Entregables oficiales ausentes.
- **Transversal final**: kernel prístino `cfefdf28aa1bb247…04fdf50a` intacto (1.166.352 B) ✅ · 238/238 entregas previas (`baseline_fails=0`) ✅ · 1 QEMU vivo legítimo, 0 huérfanos ✅ · sin GIFs nuevos ✅ · 21 G libres (82 %) ✅.

**ATASCADO:** ninguno (archivos tocados a las 05:33 y boot creciendo). **BLOQUEADO:** no (1/12 boots).

---

## Veredicto Ronda 18

| Frente | Veredicto | Evidencia | Riesgos | Próximo paso |
|---|---|---|---|---|
| **ff-childcap** | ⏳ **EN CURSO** | Censo de caps medido: `free_n=1` con `npage_slots=6269` (`childcap-boot-1.log:97765`); shm `mints=3710 alias_same_pa=3710 view_frees=3130 master_drops=907 active=552` (`:97767`); hijo `pid=8 npages=11562 caps=1611 spans=291 shmviews=580 no_cap=9951` (`:97771`) y `pid=11 npages=11757 caps=1042 shmviews=325` (`:97774`); 1/12 boots | `free_n=1`: al borde del agotamiento; una sola hipótesis/boot aún (no hay comparación); sin NewSession ni PNG; sin regresión; sin patch entregado | Cerrar boot 1, comparar `free_n` antes/después de la hipótesis, probar NewSession y TakeScreenshot, verificar el PNG y publicar patch/README/RESULT en `src/firefox-bringup/childcap/` + `evidence/final-vm4/childcap/` |
| **Honestidad** | ✅ **Sin hallazgos** | No hay PNG ni afirmación de NewSession/PNG; las capturas no existen aún | Que NewSession se afirme sin respuesta real del guest | Exigir en el RESULT el log del handshake y del TakeScreenshot |
| **Transversal** | ✅ **OK** | kernel `cfefdf28…` intacto · 238/238 previas · 0 QEMUs huérfanos · sin GIFs nuevos · 21 G libres (82 %) | Disco en 82 %; logs de boot de 14 MB | Revalidar al cierre del frente |

**Bitácora ATASCADO (Ronda 18):** ninguno (el sandbox apareció a los 9,5 min). **Bitácora presupuesto:** ff-childcap 1/12.
