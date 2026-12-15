# TAREA A — Primer experimento in-kernel: probe PCI de virtio-console (pc99/x86_64)

Parche: `0001-virtio-console-pci-probe-pc99.patch` (1 parche, 5 archivos, +156 líneas)

## Base exacta

- Clon (shallow) en sandbox `/tmp/opencode/sel4-direct/kernel/work-src`:
  `git clone --depth 1 https://github.com/seL4/seL4.git work-src`
- Commit base: `6afa59fbcddffdb7029ab5559c10a0cad5caaa74`
  (`6afa59f x86: fix TSC frequency on boxes with a broken PIT`)
- El parche se verificó con `git apply --check` sobre un worktree prístino
  de ese commit: aplica limpio.

## Qué se metió en el kernel

Un **probe de descubrimiento-only (read-only)** de virtio sobre PCI, en la
plataforma `pc99`/`x86_64`, apagado por defecto:

| Archivo | Cambio |
|---|---|
| `src/drivers/virtio/console_probe.c` (nuevo) | Escanea PCI config space (método 1, puertos `0xCF8`/`0xCFC` vía `in32`/`out32` de pc99) buscando vendor `0x1AF4`. Para cada virtio encontrado imprime BDF, device_id, class y BAR0/BAR1 por `printf()` (canal serie 16550 existente). Marca `0x1003` (legacy) / `0x1043` (modern) como virtio-console (tipo 3). |
| `src/drivers/virtio/config.cmake` (nuevo) | `config_option(KernelVirtioConsoleProbe VIRTIO_CONSOLE_PROBE … DEFAULT OFF DEPENDS "KernelPlatPC99;NOT KernelVerificationBuild")` + `add_sources(… console_probe.c)` si está ON. |
| `include/drivers/virtio-console.h` (nuevo) | Declara `virtio_console_probe()` solo si `CONFIG_VIRTIO_CONSOLE_PROBE`. |
| `src/arch/x86/config.cmake` | Incluye el config de arriba. **Necesario**: `src/drivers/config.cmake` solo se procesa dentro del bloque `KernelDTSList` de `config.cmake` (plataformas con device tree); en pc99 nunca corre. Se sigue el precedente de `KernelIOMMU`. |
| `src/plat/pc99/machine/hardware.c` | En `platAddDevices()`: `virtio_console_probe()` bajo `#ifdef CONFIG_VIRTIO_CONSOLE_PROBE`. Ese punto ya corre con el serial inicializado (vía `cmdline_parse`) y después de cargar los módulos de boot. |

Nota de plataforma: en pc99 no existe driver en `src/drivers/serial/`; el
16550 vive en `src/plat/pc99/machine/io.c`. Por eso el probe usa PCI config
space en vez de MMIO temprano: no necesita mapear ningún BAR antes del boot.

## Qué NO se hizo (alcance honesto)

- **No** se mapea ningún BAR y **no** se lee/escribe ningún registro virtio
  más allá de config space. No hay virtqueues, ni lecturas/escrituras de
  puertos, ni envío de caracteres al dispositivo.
- **No** hay manejo de interrupciones, ni caps para userspace, ni registro
  de un dispositivo seL4: el hallazgo solo se imprime en el log del kernel.
- **No** es virtio-mmio (eso sería la plataforma ARM `virt`); en pc99/QEMU
  el dispositivo aparece como PCI (`-device virtio-serial-pci`).
- **No** es un driver de GPU/WiFi/USB ni consola utilizable: el objetivo de
  esta fase era solo probar que código nuevo entra al kernel, compila como
  subsistema in-kernel opcional y reporta por el canal de debug existente.
- **No** es kernel verificado: la opción depende de
  `NOT KernelVerificationBuild`. Activa = build no-verificado. Sin activarla,
  el código no se compila (verificado abajo: 0 strings en el ELF "off").

## Cómo se activa

```bash
cmake -S . -B build-virtio -G Ninja \
  -DKernelPlatform=pc99 -DKernelSel4Arch=x86_64 \
  -DKernelVerificationBuild=OFF \
  -DKernelDebugBuild=ON -DKernelPrinting=ON \
  -DKernelVirtioConsoleProbe=ON \
  -DKernelOptimisation="-O2"
ninja -C build-virtio kernel.elf
```

(`KernelPrinting=ON` es necesaria para ver la salida; sin ella `printf()`
es un no-op en seL4 y el probe no imprime. `KernelDebugBuild` ya trae
printing por defecto cuando no hay verification build, pero se pasa
explícito para que el comando sea autocontenido.)

## Build (evidencia de esta sesión, sandbox)

Toolchain local: `gcc 13.3.0`, `cmake 3.28.3`, `ninja 1.11.1`, `dtc`
presente pero no usado en x86; **sin clang** (no se necesitó; build GCC).

Dependencias Python faltantes al principio (errores literales, todos
pre-patch, resueltos solo dentro del sandbox con un venv en
`/tmp/opencode/sel4-direct/kernel/venv`, sin sudo ni paquetes de sistema):

```text
ModuleNotFoundError: No module named 'jinja2'        (invocation_header_gen.py)
ModuleNotFoundError: No module named 'yaml'          (config_gen.py, en el venv)
tools/xmllint.sh: línea 14: xmllint: orden no encontrada
ModuleNotFoundError: No module named 'ply'           (bitfield_gen.py)
ModuleNotFoundError: No module named 'typing_extensions'  (umm.py)
```

Workaround sandbox (NO forma parte del parche): venv con
`pip install jinja2 pyyaml ply typing_extensions lxml` y un shim
`xmllint` en el venv que valida solo well-formedness XML con lxml (no el
XSD). Con `PATH=<venv>/bin:$PATH`, los tres builds cierran:

| Build | Resultado |
|---|---|
| `build-baseline` (sin parche, probe no existía) | `kernel.elf` OK |
| `build-off` (con parche, `KernelVirtioConsoleProbe` ausente) | `kernel.elf` OK; `gen_config.h`: `/* disabled: CONFIG_VIRTIO_CONSOLE_PROBE */`; 0 strings `virtio-console probe` en el ELF |
| `build-virtio` (con parche, `=ON`) | `kernel.elf` OK (1,3 MB); `gen_config.h`: `#define CONFIG_VIRTIO_CONSOLE_PROBE 1`; símbolo `virtio_console_probe` presente (`nm`) y strings del probe en el ELF |

SHA256 de `build-virtio/kernel.elf`:
`b79d9d023b862a67b560725170321729fb10814a6838211035d100c0b433c402`
SHA256 del parche: `0faa415b0850a3ef23750652059d03d8bdd26c25815b72b536503cc6ef57d5b5`

## Qué debería pasar en QEMU (esperado, no ejecutado como boot formal)

El booteo formal con imagen/rootserver es del subagente C. Dato local
honesto: `qemu-system-x86_64 -kernel build-virtio/kernel.elf` con QEMU 8.2
rechaza la imagen pelada: `qemu-system-x86_64: Cannot load x86-64 image,
give a 32bit one.` — hace falta el harness de boot habitual de seL4
(multiboot2/loader + al menos 1 módulo de boot, porque `platAddDevices()`
corre después de cargarlos). Con ese harness y, p.ej.:

```bash
qemu-system-x86_64 -machine pc -m 256M \
  -device virtio-serial-pci,id=virtio0 \
  ... (kernel + módulo rootserver/sel4test según harness)
```

se espera en la serie del kernel:

```text
virtio-console probe: scanning PCI config space for vendor 0x1af4
virtio-console probe: FOUND 00:NN.0 vendor=0x1af4 device_id=0x1003 class=0x05 BAR0=0x........ BAR1=0x........ <- virtio-console (device type 3)
virtio-console probe: 1 virtio PCI device(s), 1 virtio-console device(s) found
```

(`device_id=0x1043` si el dispositivo va en modo modern/disable-legacy;
los valores de BAR dependen de la asignación de QEMU, no se predicen. Sin
`-device virtio-serial-pci` debe aparecer el resumen con `0` consolas y el
aviso "no virtio-console present …".)

## Revertir

El parche es aditivo salvo los dos hooks mínimos; alcanza con no pasar
`-DKernelVirtioConsoleProbe=ON` para volver al comportamiento baseline en
un build nuevo (directorio de build separado). Quitar el parche:
`git apply -R 0001-virtio-console-pci-probe-pc99.patch` en el árbol.
