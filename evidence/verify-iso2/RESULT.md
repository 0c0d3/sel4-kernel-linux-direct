# RESULT — TAREA C2 (verificación + boot VM + comando interactivo)

Fecha: 2026-12-12 08:24–08:40 -03:00. Sandbox de trabajo:
`/tmp/opencode/sel4-direct2/verify-boot`. Evidencia: esta carpeta
(`sel4-kernel-linux-direct/evidence/verify-iso2/`). Sin sudo, sin
instalar paquetes, sin modificar código de A ni de B (sólo lectura;
A y B iban entregando en paralelo durante la corrida: A
`src/drivers-userspace/virtio-console/` + Microkit en su sandbox,
B `scripts/make-sel4-boot-image.sh` + `out/sel4-ubuntu-boot.img`).

## Tabla de gates

| Gate | Estado | Evidencia / detalle |
|---|---|---|
| ¿Kernel prístino sin parche? | **SÍ** en la ruta userspace-driver y en la imagen final de B | Driver userspace (A2): el kernel booteado es `sel4_32.elf` del SDK Microkit 2.4.0 **bit-idéntico** al precompilado upstream (`cmp` sin diferencias, sha256 `d77257b4…` en ambos) — diff vacío por identidad, sin árbol fuente del kernel tocado. Imagen final de B: kernel `first-build/kernel-x86_64-pc99` prístino prebuilt (sha256 `cfefdf28…`, ELF32 multiboot). Build-off de A1: `CONFIG_VIRTIO_CONSOLE_PROBE` disabled. El árbol `work-src` de A1 **sí** tiene el parche in-kernel staged (5 archivos, +156) pero es la demo histórica separada, **no** la usada por el driver userspace. Ver `fingerprints.txt` §A2/diffs. Matiz: el README de A dice «git diff vacío en sel4-kernel-linux-direct/» — en este repo no hay HEAD (`master` sin commits, todo untracked), así que esa prueba no aplica tal cual; la prueba fuerte es el `cmp` sha256 SDK↔build y que el parche A1 (`0faa415b…`) sigue intacto sin aplicarse a ningún kernel de esta ruta. |
| ¿Driver en userspace carga/bootea? | **SÍ** | PD Microkit x86_64 embebido en `initialiser.elf` (sha256 `e64caf07…`), PD `virtio_console_probe.elf` (sha256 `8d1a1031…`). Boot verificado por C2 de forma independiente (25 s, `-device virtio-serial-pci`): `qemu-boot-virtio-userspace.log:61-63` — `scanning… FOUND 00:04.0 vendor=0x1af4 device_id=0x1003 … 1 virtio PCI device(s), 1 virtio-console device(s) found`. Idéntico al log de A en su sandbox. Es probe de descubrimiento (sin BARs/virtqueues/IRQ), no driver completo. |
| ¿Config verificable? | **NO (FALLA)** | `check-config.sh` (copia idéntica del de `verify-iso/`, sha256 `59347955…`) exit **1** en todos: first-build prístino, build-off/baseline/virtio de A1 y second-build. Descalificadores: `CONFIG_VERIFICATION_BUILD` disabled + `DEBUG_BUILD`/`PRINTING`/`COLOUR_PRINTING`/`FASTPATH` (y `IOMMU` en builds A1). Checker autoproebado: sintético limpio exit 0, faltante exit 2. Ver `verification-checks.txt` y `fingerprints.txt`. Prístino ≠ verificado: ningún build presente es una configuración verificada publicada l4v. |
| ¿Imagen final creada? | **SÍ** | B2: `/tmp/opencode/sel4-direct2/userspace-iso/out/sel4-ubuntu-boot.img` sha256 `a6bb90e1…` (driver sel4test prebuilt reempaquetado: CPIO embebido con `sel4test-tests` stripeado + entry `init` guest B1; mismo tamaño/VAs) + `kernel-x86_64-pc99` sha256 `cfefdf28…` (copia del prístino first-build) + `ubuntu_guest_payload.h`. Generada por `scripts/make-sel4-boot-image.sh` (sha256 en `fingerprints.txt`). Nota: el `kernel.elf` ELF64 de A1 build-off es **rechazado** por QEMU `-kernel` pc99 (`Cannot load x86-64 image, give a 32bit one`, verificado por B y por `file` ELF64 vs ELF32); por eso la imagen final usa el ELF32 de first-build. |
| ¿Boot llega a shell? | **BLOQUEADO en seL4 / SÍ bajo Linux sustituto** | Imagen final B2 sobre seL4 prístino **bootea completa la suite sel4test** (`qemu-boot-final.log:1635-1636`: `144 tests passed. 59 tests disabled.` / `All is well in the universe`) pero **no llega a shell**: 0 líneas `Run /init`, `ubuntu-direct init`, `/ #`, `hello from` en ese log. El guest `/init` va embebido como entry CPIO/header, pero ningún código lo spawnea y no existe dispatcher de syscalls Linux/personality M0 en el árbol (bloqueo exacto del MANIFEST de B, confirmado por ausencia en log). Sustituto con el **mismo rootfs B1** (sha256 `caaf1672…`, el embebido por B2) bajo bzImage Linux: sí llega a shell BusyBox (`qemu-boot-shell.log` y `qemu-boot-shell-monstdio.log:417-419`: `Run /init as init process` → `ubuntu-direct init (static x86_64 userspace)` → prompt `/ #`). |
| ¿Comandos responden? | **SÍ en shell sustituto / NO en seL4 final** | Alimentados por serial: `hello`, `uname -a`, `id`, `pwd`, `ls /`, `cat /etc/os-release`, `echo` (marcadores `C_MARKER_START/END`). En `qemu-boot-shell.log` y en `qemu-boot-shell-monstdio.log` (comando exacto de RUN-VM): `hello from ubuntu-direct userspace`, `Linux (none) 6.14.0-37-generic … x86_64 GNU/Linux`, `uid=0 gid=0`, listado `/`, `ID=ubuntu-direct`. En `qemu-boot-final.log` (seL4, mismos comandos alimentados al mux mon:stdio): ninguna respuesta de guest; la suite corre y termina sin shell. |
| ¿ENOSYS observados? | **0 literales; no medibles en ruta directa** | `grep -c ENOSYS` = 0 en los 4 logs de esta carpeta. Bajo Linux sustituto no corresponde ENOSYS. En seL4 la ruta Linux-direct nunca se ejecutó (sin dispatcher), así que los ENOSYS reales de esa ruta quedan **no medibles**; los tests PAGEFAULT0004/1004 (`unknown syscall`) de sel4test pasan como faults internos de seL4, no son ENOSYS del guest. |

## PARTE 1 — Verificación / fingerprints (`fingerprints.txt`, `verification-checks.txt`)

- Checker reutilizado: `evidence/verify-iso/check-config.sh` copiado
  idéntico a esta carpeta (mismo sha256 `59347955…`), extendido en su
  momento igual que en C1. Harness `boot-vm.sh` también copiado y
  adaptado (stage/feeder → `/tmp/opencode/sel4-direct2/verify-boot`).
- (a) Prístino disponible: `first-build` de `../sel4-linux-integration`
  (kernel `cfefdf28…`, imagen `eaf74d7d…`, commit kernel declarado
  `3d13332` en su MANIFEST) y A1 `build-off` (kernel.elf `34006249…`,
  `VIRTIO_CONSOLE_PROBE` disabled). Ambos `check-config` exit 1.
- (b) Parche in-kernel A1: `build-virtio` (kernel.elf `b79d9d02…`,
  `CONFIG_VIRTIO_CONSOLE_PROBE 1`); diff gen_config build-off→virtio =
  sólo esa línea OFF→1. Parche: `patches/kernel-driver/0001-…patch`
  sha256 `0faa415b…`, 5 archivos +156, árbol A1 en
  `/tmp/opencode/sel4-direct/kernel/work-src` HEAD `6afa59f…`.
- Diff vacío (userspace): ver gate 1 — `cmp` SDK↔build idéntico +
  fuentes repo↔build-src idénticas salvo `build/`, log, README y
  frontend sel4test alternativo. Ningún árbol kernel con `.git` bajo
  `sel4-direct2/` (el kernel A2 es ELF precompilado del SDK).

## PARTE 2 — Boots QEMU (timeout, logs completos en esta carpeta)

| Log | Qué | Resultado |
|---|---|---|
| `qemu-boot-final.log` | **B final**: kernel prístino `out/kernel-x86_64-pc99` + `out/sel4-ubuntu-boot.img`, mon:stdio, comandos alimentados, 120 s | Suite sel4test completa 144/59, `All is well`; **sin shell** (bloqueo arriba), 0 ENOSYS |
| `qemu-boot-shell-monstdio.log` | Sustituto shell con el comando **exacto de RUN-VM** (Linux bzImage + rootfs B1, `-nographic -serial mon:stdio`), 75 s | Llega a `/init` y prompt; hello/uname/id/ls/cat responden; 0 ENOSYS |
| `qemu-boot-shell.log` | Mismo sustituto vía harness serial stdio, 90 s | Idéntico resultado (control del harness) |
| `qemu-boot-virtio-userspace.log` | Driver userspace A2 (Microkit PD) + `virtio-serial-pci`, 25 s | Probe FOUND 00:04.0 0x1003 (líneas 61-63) |

Bloqueo exacto (seL4 → shell): el driver prebuilt reempaquetado
contiene el guest `init` en su CPIO pero nada lo spawnea, y no hay
dispatcher Linux (mount/fork/execve/uname/write…) en el árbol
(`src/personality/`, `src/runtime/` ausentes en el proyecto hermano;
único loader real carga payloads ABI seL4). Desbloqueo fuera de
alcance C2: workspace sel4test recompilado con el loader copiado por
B (`src/ubuntu-userland/personality/`) **más** escribir el dispatcher.

## Archivos (evidence/verify-iso2/)

```text
RESULT.md                        este archivo (gates)
RUN-VM.md                        comando exacto interactivo (verificado)
fingerprints.txt                 commits, flags, sha256, diffs, diff-vacío A2
verification-checks.txt          check-config exit 1 en todos + autotest
check-config.sh / fingerprint.sh / boot-vm.sh   reutilizados/adaptados
qemu-boot-final.log              B final sobre seL4 (suite completa, sin shell)
qemu-boot-shell-monstdio.log     comando RUN-VM exacto (shell responde)
qemu-boot-shell-monstdio-exit.log  Ctrl-A x verificado (exit 0 tras prompt)
qemu-boot-shell.log              control harness stdio (shell responde)
qemu-boot-virtio-userspace.log   PD userspace A2 FOUND virtio-console
```
