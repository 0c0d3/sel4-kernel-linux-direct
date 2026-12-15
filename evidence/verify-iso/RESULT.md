# RESULT — TAREA C (verificación + ISO/VM)

Fecha: 2026-12-12 (08:09–08:21 -03:00). Sandbox de trabajo:
`/tmp/opencode/sel4-direct/verify`. Evidencia: esta carpeta
(`sel4-kernel-linux-direct/evidence/verify-iso/`). Sin sudo, sin instalar
paquetes, sin modificar código de A ni de B (sólo lectura de sus copias).

## Tabla por gate

| Gate | Estado | Evidencia / detalle |
|---|---|---|
| ¿Config verificable? | **FALLA** | `check-config.sh` exit 1 en TODOS los builds: prebuilt `first-build`, A-baseline, A-virtio (modificado) y A-off. `CONFIG_VERIFICATION_BUILD` disabled + `DEBUG_BUILD`/`PRINTING`/`FASTPATH` (y `IOMMU` en los builds de A). No existe ningún build `X64_verified` en la evidencia. Ver `verification-check-baseline.txt`, `verification-check-A.txt`. |
| ¿Kernel modificado compila? | **OK** | Builds de A cierran: `build-virtio/kernel.elf` sha256 `b79d9d02…`, `build-off/kernel.elf` `34006249…`, `build-baseline/kernel.elf` `20abe6ec…` (commit `6afa59fbcddffdb7029ab5559c10a0cad5caaa74`). Parche de A: `patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch` sha256 `0faa415b…`, 5 archivos +156. Ver `fingerprint-A.txt`, `fingerprint-diff.txt`. |
| ¿ISO creada? | **OK** | B: `ubuntu-direct.iso` (bootable, isolinux-xorriso) sha256 `773b0663…` (21 MB) + `rootfs.cpio.gz`/`initrd.img` sha256 `caaf1672…` (2,4 MB). Ver `iso-fingerprint.txt`. |
| ¿Boot VM? | **OK*** | B directo (kernel+initrd) y B vía ISO (`-cdrom -boot d`) llegan a `Run /init` en QEMU 8.2 (`qemu-boot.log`, `qemu-boot-iso.log`). Baseline seL4 prebuilt también bootea y corre sel4test (108 `Test … passed` hasta el test 125 al vencer los 75 s; `qemu-boot-baseline.log`). *Ver salvedades: el boot de B es con kernel Linux bzImage, no sobre seL4; el boot del kernel seL4 modificado quedó BLOQUEADO (ver abajo). |
| ¿Userspace responde? | **OK*** | Bajo el kernel Linux de B: PID1 `ubuntu-direct init`, prompt BusyBox `/ #`, y responden `hello`, `uname -a`, `id`, `pwd`, `ls /`, `cat /etc/os-release` (marcadores `C_MARKER_START/END` en ambos logs). Cero `ENOSYS`/panic/exec-failures en esas corridas. *Sobre seL4 directo: BLOQUEADO (ver abajo) — no hay loader/personality de B para correr el rootfs sobre seL4, así que las syscalls faltantes (ENOSYS) en esa ruta no pudieron medirse en esta tarea. |
| (sub) Boot del kernel seL4 modificado (A) | **BLOQUEADO** | `qemu-system-x86_64: Cannot load x86-64 image, give a 32bit one.` — QEMU rechaza el `kernel.elf` pelado; hace falta imagen multiboot2/loader para ese commit (exactamente lo anticipado en `patches/kernel-driver/NOTES.md` de A). Log: `qemu-boot-A-virtio.log`. No se pudo ver la línea del probe virtio-console. |
| (sub) Userspace de B sobre seL4 / ENOSYS en seL4 | **BLOQUEADO** | Los artefactos de B son bzImage Linux + initrd/ISO (su propio manifest lo dice: para seL4 hay que alimentar `rootfs.cpio.gz` a un personality loader, que no forma parte de esta entrega). |

## PARTE 1 — Verificación / fingerprint

- Reutilizado: `/tmp/opencode/sel4-lab/verification/scripts/check-verification-config.sh`
  y su `experiment-plan.md` (mismo criterio que el checker original).
- Creado `check-config.sh` (esta carpeta): mismo contrato
  (`gen_config.h [settings]` → `DISQUALIFIER`/`INFO`, exit 1 si descalifica,
  exit 2 si falta input), extendido con `COLOUR_PRINTING`,
  `HARDWARE_DEBUG_API`, fastpaths secundarios, `VTX`, `KernelPrinting`,
  `KernelFastpath`, `KernelIOMMU`, `KernelVerificationBuild=OFF` y
  `CMAKE_BUILD_TYPE=Debug`. Autoproebado: gen_config sintético limpio → exit 0;
  baseline real → exit 1; archivo faltante → exit 2.
- Fingerprints (`fingerprint.sh`, commit + flags + toolchain + sha256):
  - `fingerprint-baseline.txt` — prebuilt `../sel4-linux-integration/first-build`
    (kernel `cfefdf28…`, imagen `eaf74d7d…`, coinciden con su `MANIFEST.txt`).
  - `fingerprint-A-baseline.txt` / `fingerprint-A.txt` — builds de A
    (`build-baseline` sin parche; `build-virtio` con `CONFIG_VIRTIO_CONSOLE_PROBE=1`).
  - `fingerprint-diff.txt` — diff baseline→modificado: en `gen_config.h` la
    única línea nueva es `#define CONFIG_VIRTIO_CONSOLE_PROBE 1`; los sha256 de
    kernel difieren entre los tres builds; y el diff first-build→A-baseline
    muestra además `IOMMU ON`, `XSAVE`, `FSGSBASE inst`, etc. (A no partió del
    perfil verificado ni del de first-build).
- Resultado de verificación: **ningún** build es una configuración verificada
  publicada (todos `VERIFICATION_BUILD=OFF`). El chequeo es una heurística de
  flags: aun sin descalificadores, la correspondencia de prueba
  (commit×flags×toolchain vs l4v) debería verificarse aparte.

## PARTE 2 — ISO + boot en VM

Harness creado: `boot-vm.sh` (modos `sel4|linux|iso|auto`, `--timeout`,
`--serial stdio|mon:stdio`, `--input-file` con delay para alimentar al sh,
stagea symlinks sin espacios). Hallazgos del harness, con evidencia:

1. QEMU 8.2 trunca rutas con espacios (`Proyecto predeterminado`) en
   `-kernel/-initrd` aunque argv va correctamente citado → se stagean
   symlinks en `/tmp/...` y el log registra el mapping.
2. Con `console=ttyS0 console=tty0` el `/dev/console` de B queda en VGA y por
   serial no se ve userspace (`qemu-boot-B-direct-tty0-first.log`: kernel llega
   a `Run /init` y nada más). B corrigió el orden en su ISO
   (`console=tty0 console=ttyS0`, etiqueta `linux-serial` por defecto).
3. `-serial stdio` choca con `-nographic` (stdio ya usado por el mux);
   intento preservado en `qemu-boot-B-direct-stdio-conflict.log`; corregido
   usando `-display none -monitor none`.

Corridas (todas con `timeout`, exit 124 = guest idle al vencer el plazo):

| Log | Qué | Resultado |
|---|---|---|
| `qemu-boot.log` | B directo: `-kernel vmlinuz -initrd rootfs.cpio.gz`, 90 s, comandos al sh | Llega a userspace, sh responde (hello/uname/id/ls/cat OK), sin ENOSYS/panic |
| `qemu-boot-iso.log` | B ISO: `-boot d -cdrom ubuntu-direct.iso`, 75 s, comandos al sh | Idéntico resultado vía isolinux |
| `qemu-boot-baseline.log` | Prebuilt seL4 + imagen sel4test, 75 s | Bootea, sel4test avanza hasta test 125 (108 passed); suite incompleta por timeout (esperado 144/59) |
| `qemu-boot-A-virtio.log` | `build-virtio/kernel.elf` + imagen sel4test + `virtio-serial-pci`, 60 s | BLOQUEADO inmediato: QEMU no carga el ELF pelado (ver arriba) |
| `qemu-boot-B-direct-tty0-first.log` | B directo con `console=tty0` preferente | Sin salida de userspace por serial (diagnóstico de consola) |

Comandos alimentados al sh (`b-test-cmds.txt`): `echo C_MARKER_START`, `hello`,
`uname -a`, `id; pwd`, `ls /`, `cat /etc/os-release`, `echo C_MARKER_END` — todos
con salida correcta en `qemu-boot.log` y `qemu-boot-iso.log`.

Nota de alcance: el boot de B usa el bzImage Linux 6.14.0-37-generic del host
que B incluyó en la ISO/staging — prueba el userspace de B bajo Linux, **no**
userspace corriendo directamente sobre seL4 (eso requiere el personality
loader, fuera de los artefactos entregados por B). ENOSYS medido: ninguno bajo
Linux (esperado); bajo seL4: no medible en esta tarea (BLOQUEADO).

## Archivos de evidencia

```text
evidence/verify-iso/
  RESULT.md                    (este archivo)
  check-config.sh              checker de configuración verificable (adaptado)
  fingerprint.sh               generador de fingerprints
  boot-vm.sh                   harness QEMU (sel4/linux/iso)
  b-test-cmds.txt              comandos enviados al sh de B
  fingerprint-baseline.txt     prebuilt first-build
  fingerprint-A-baseline.txt   build-baseline de A (sin parche)
  fingerprint-A.txt            build-virtio de A (modificado) + diff git
  fingerprint-diff.txt         diffs de gen_config + sha256 comparados
  iso-fingerprint.txt          hashes/tipo de ISO, vmlinuz y rootfs de B
  verification-check-baseline.txt
  verification-check-A.txt     checker exit 1 en baseline/virtio/off/first-build
  artifact-search.log          búsquedas de artefactos A/B (3 pasadas, con tiempos)
  boot-baseline-summary.txt    conteo de tests del baseline
  qemu-boot.log                B directo (kernel+initrd) — principal
  qemu-boot-iso.log            B vía ISO
  qemu-boot-baseline.log       prebuilt seL4 (sel4test)
  qemu-boot-A-virtio.log       intento kernel modificado (bloqueado por loader)
  qemu-boot-B-direct-tty0-first.log, qemu-boot-B-direct-stdio-conflict.log
                               intentos diagnósticos preservados
```

## Bloqueos y próximo paso sugerido

1. **Boot del kernel modificado**: construir la imagen multiboot2/loader del
   commit `6afa59f` (p.ej. sel4test de ese árbol) y bootear con
   `-device virtio-serial-pci` para capturar el probe de A.
2. **Userspace sobre seL4**: falta el loader/personality que tome
   `rootfs.cpio.gz` de B como ramfs sobre seL4 (A o B); recién ahí se miden
   ENOSYS reales de la ruta directa.
3. **Config verificable**: ningún build actual califica; haría falta un build
   desde el perfil `X64_verified` del commit fijado, sin variants.
