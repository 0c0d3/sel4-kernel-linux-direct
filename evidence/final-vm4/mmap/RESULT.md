# RESULT — ff-mmap: precarga mínima en LD_SO

## Veredicto

**Primer bloqueo de Firefox eliminado.** En modo LD_SO, precargar solo `main` +
intérprete (en vez de toda la clausura `DT_NEEDED`) hace que `ld.so` mapee las
dependencias una sola vez. `firefox-bin` ya no muere en `libm.so.6`: entra a `main`
y el nuevo terminal es un `MOZ_CRASH` deliberado por **threads**
(`Failed to create process uptime thread.`), que es la capa siguiente.

## Ciclos

| Boot | Cambio | Resultado | Línea clave |
|---|---|---|---|
| 1 | Ninguno (reproducción, artefacto idéntico al probe: root-task `21608e2b…`) | **BLOQUEADO**: ld.so no puede mapear `libm.so.6`; firefox-bin exit 127 | `/usr/lib/firefox/firefox-bin: error while loading shared libraries: libm.so.6: failed to map segment from shared object` / `status_ffbin=127` |
| 2 | `LD_SO`: precargar solo main+interp (root-task `1c9b4ad7…`) | **AVANCE**: `objs=2`, ld.so completa la clausura, firefox-bin corre `main` y crashea al crear el thread de uptime; SIGSEGV 139 | `MOZ_CRASH(Failed to create process uptime thread.)` en `ip=1005e5fc` (`mov %rcx,(%rax)` con rax=0, rcx=0xfd) / `status_ffbin=139` |

Control en el mismo boot 2: `hello_dyn` banner + `status_hello=42` (sin regresión).
La vía stub (`/usr/lib/firefox/firefox` → execv `firefox-bin`) termina en el mismo crash.

## Diagnóstico

- Boot 1: la clausura preload de F4 (8 objetos, ~2193 páginas) convivía con los
  mmaps de ld.so en la región `0x30000000..0x38000000`; el `mmap` de `libm`
  fallaba por agotamiento en `vm_map_page_at` (doble mapeo).
- Boot 2: con `objs=2` (main+interp) desaparece el doble mapeo y el error de
  `libm`. El crash actual es intencional en código de Firefox:
  `gMozCrashReason = "MOZ_CRASH(Failed to create process uptime thread.)"; *(int*)0 = 0xfd;`
  (desensamblado de `firefox-bin` en `0x5e5e7..0x5e5fc`).

## Artefactos y hashes

- `ff-mmap.patch` (1 hunk, aplica limpio sobre W1).
- Logs completos: `qemu-boot1-repro.log` (sha256 `1f582c97…`), `qemu-boot2-preload-minimal.log` (sha256 `3e899afa…`), y los `.driver.txt` de cada boot.
- Kernel prístino `cfefdf28aa1bb247…` en ambos boots (sin parches).
- Sandbox reproducible: `/tmp/opencode/sel4-direct7/ff-mmap`.

## Siguiente capa

Threads (`CLONE_THREAD`, futex, TLS por thread) → frente `ff-threads`
(`src/firefox-bringup/threads/`). Después: clausura XPCOM/`libxul` completa
(rootfs file-backed, `ff-fs`).
