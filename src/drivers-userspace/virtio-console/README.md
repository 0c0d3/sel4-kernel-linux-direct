# virtio-console PCI probe — driver en espacio de usuario

Probe de descubrimiento de virtio-console sobre PCI (`vendor 0x1AF4`,
`device_id 0x1003` legacy / `0x1043` modern) implementado **en espacio
de usuario**, como contrapartida del probe in-kernel de
`../../patches/kernel-driver/0001-virtio-console-pci-probe-pc99.patch`
(ver también `../../patches/kernel-driver/NOTES.md`).

> **El kernel seL4 queda sin parches.** Nada en este directorio —ni
> este cambio de tarea— toca el código del kernel: no hay diffs sobre
> seL4, no hay opciones `Kernel*` nuevas y el build usa el SDK
> precompilado tal cual. El parche in-kernel sigue existiendo en
> `patches/kernel-driver/` como referencia histórica; esta carpeta es
> su reemplazo en userspace.

El escaneo y **cada línea de log son idénticos** a los del probe
in-kernel. Con el dispositivo presente, la serie muestra:

```text
virtio-console probe: scanning PCI config space for vendor 0x1af4
virtio-console probe: FOUND 00:NN.0 vendor=0x1af4 device_id=0x1003 class=0x05 BAR0=0x........ BAR1=0x........ <- virtio-console (device type 3)
virtio-console probe: 1 virtio PCI device(s), 1 virtio-console device(s) found
```

(`device_id=0x1043` si el dispositivo está en modo modern/disable-legacy;
los BAR dependen de la asignación de QEMU. Sin `-device
virtio-serial-pci` aparece el resumen con `0` consolas y el aviso
`no virtio-console present (QEMU: add -device virtio-serial-pci)`.)

## Patrón elegido: PD Microkit (x86_64/pc99), con frontend sel4test alternativo

**Primario: protection domain Microkit.** Es construible hoy
localmente: el SDK oficial 2.4.0 trae el board `x86_64_generic`
(plataforma x86_64 tipo pc99) y el
ejemplo upstream `example/x86_64_ioport` demuestra exactamente el
mecanismo necesario (un PD con caps `seL4_X86_IOPort` descritos en el
`.system`). Este entregable sigue ese ejemplo, con el escaneo PCI en
lugar del «hello!» por COM1.

**Alternativo: test sel4test** (`sel4test/virtio_console_personality.c`),
que replica el patrón ya probado en el proyecto hermano
`../../../sel4-linux-integration/src/tests/pci_personality.c`
(enumeración PCI por IOPort caps obtenidas vía `env->simple`/RPC al
driver). Se entrega autocontenido para poder copiarlo de un archivo
al árbol sel4test, como hacen los tests `fb_/ata_/rtc_personality.c`.
Ambos frontends comparten escaneo, constantes y strings con el probe
original; el de sel4test es la ruta de menor riesgo si el workspace
sel4test ya está armado, el de Microkit es un sistema mínimo
autocontenido (kernel del SDK + un PD).

Por qué x86_64 y no `qemu_virt_aarch64`: el probe original es PCI
mecanismo #1 por puertos de I/O (0xCF8/0xCFC) en pc99. En ARM64/`virt`
virtio-console aparecería como virtio-mmio o por ECAM PCIe, otro
transporte. Como la tarea es mover *esa* lógica sin cambiar el
resultado, el board correcto es `x86_64_pc99`.

### Equivalencia in-kernel → userspace

| Probe in-kernel | Este driver (userspace) |
|---|---|
| `out32(0xCF8, addr)` / `in32(0xCFC)` en ring 0 | `seL4_X86_IOPort_Out32/In32` sobre una cap IOPort (Microkit: `microkit_x86_ioport_write/read_32`) |
| `printf()` al canal serie del kernel | Escritura polling a COM1 (16550) vía su propia cap IOPort; en sel4test, `printf()` de la suite |
| Hook `platAddDevices()` en `hardware.c` | `init()` del PD Microkit / cuerpo del `DEFINE_TEST` en sel4test |
| Opción `KernelVirtioConsoleProbe` (apagada por defecto) | Elementos `<ioport>` del `.system` (Microkit) o cap pedida al driver por RPC (sel4test) |
| Sin BARs mapeadas, sin IRQs | Igual: sin BARs mapeadas, sin IRQs |

## Capabilities necesarias

Descubrimiento-only, igual que el original. Nada más que esto:

| Capability | Para qué | Cómo se obtiene |
|---|---|---|
| **IOPort 0xCF8–0xCFF** (`seL4_X86_IOPort`, id 0) | PCI config mechanism #1: escribir CONFIG_ADDRESS y leer CONFIG_DATA | Microkit: elemento `<ioport id="0" addr="0xcf8" size="8">` en `.system`; la herramienta emite la cap desde el IOPortControl del rootserver/initialiser. sel4test: `simple_get_IOPort_cap()` y, como en este árbol solo autoriza COM1, fallback RPC `RpcMessage_ioport_tag` al driver (mismo código que `pci_personality.c`) |
| **IOPort 0x3F8–0x3FF** (`seL4_X86_IOPort`, id 1) | Log por serie COM1 (polling del registro LSR/THR) | Microkit: `<ioport id="1" addr="0x3f8" size="8">`. (Con `VC_USE_COM1_SERIAL=0` se puede quitar y loguear por `microkit_dbg_puts()`) |

Explícitamente **no** se necesita ni se concede:

- **MMIO/BARs**: BAR0/BAR1 solo se *leen* de config space y se
  imprimen; nunca se mapean. Un driver virtio real necesitaría caps
  de frame sobre el rango físico de la BAR (device untyped) — fuera
  de alcance aquí, como en el probe in-kernel.
- **IRQ**: descubrimiento sin interrupciones. Un driver real
  agregaría un canal `<irq>` en el `.system` — fuera de alcance aquí.

En sel4test la limitación es la ya documentada por el proyecto
hermano (`fb_personality.c`): el proceso de tests no recibe untyped
de dispositivo, así que mapear la BAR desde ahí no es posible hoy;
para un probe de solo-lectura de config space eso no hace falta.

## Archivos

```text
virtio_console_probe_core.h/.c   núcleo portable del escaneo (sin seL4),
                                 callbacks de transporte/log; compila
                                 con gcc de host (gcc -fsyntax-only)
virtio_console_probe.c           frontend PD Microkit: transporte IOPort
                                 (0xCF8/0xCFC), log por COM1, init/notified
virtio_console_probe.system      descripción del sistema Microkit
                                 (un PD, dos <ioport>, sin canales)
Makefile                         build Microkit (patrón upstream
                                 x86_64_ioport) + targets syntax/qemu
sel4test/virtio_console_personality.c
                                 frontend alternativo sel4test
                                 autocontenido (patrón pci_personality.c)
README.md                        este archivo
```

Referencias consultadas antes de escribir (no modificadas):
el parche in-kernel y sus `NOTES.md`;
`../../../lfs-on-sel4/src/virtio/virtio_pci.h` y
`virtio_pci_legacy.h/.c` (su `TODO(seL4)` de IOPort caps es literalmente
lo que aquí se implementa, y su esqueleto PCIe legacy confirma
puertos 0xCF8/0xCFC e IDs 0x1000+n); y
`../../../sel4-linux-integration/src/tests/pci_personality.c` /
`fb_personality.c` (mecanismo IOPort+RPC real y funcionando en ese
árbol: 144 tests verdes según su `BUILD.md`).

## Cómo se construye (Microkit)

Requisitos: `x86_64-linux-gnu-gcc/ld` (presentes en esta máquina),
`make`, QEMU x86_64 para correr. El SDK 2.4.0 oficial
(`microkit-sdk-2.4.0-linux-x86-64.tar.gz`, release 2.4.0 de
github.com/seL4/microkit) va **solo dentro del sandbox** de esta
tarea (`/tmp/opencode/sel4-direct2/driver-userspace/`), sin sudo ni
paquetes de sistema. En una máquina limpia:

```bash
curl -L -o microkit-sdk-2.4.0-linux-x86-64.tar.gz \
  https://github.com/seL4/microkit/releases/download/2.4.0/microkit-sdk-2.4.0-linux-x86-64.tar.gz
tar xf microkit-sdk-2.4.0-linux-x86-64.tar.gz   # deja microkit-sdk-2.4.0/
# desde esta carpeta:
make BUILD_DIR="$PWD/build" \
     MICROKIT_SDK="$PWD/../microkit-sdk-2.4.0" \
     MICROKIT_BOARD=x86_64_generic MICROKIT_CONFIG=debug
```

Nota (esta sesión): si la ruta del checkout contiene espacios
(`Proyecto predeterminado`), make rompe las rutas de destino con
espacios (`No hay ninguna regla para construir el objetivo
'predeterminado/...'`). Por eso el build de abajo se hizo desde una
copia de las fuentes en el sandbox sin espacios,
`/tmp/opencode/sel4-direct2/driver-userspace/build-src/`. En un
checkout sin espacios el comando de arriba funciona tal cual.

Targets útiles:

```bash
make BUILD_DIR=$PWD/build MICROKIT_SDK=... syntax   # gcc -fsyntax-only (host + SDK)
make BUILD_DIR=$PWD/build MICROKIT_SDK=... qemu     # boot corto con virtio-serial-pci
```

El target `qemu` equivale a:

```bash
qemu-system-x86_64 -cpu qemu64,+fsgsbase,+pdpe1gb,+xsaveopt,+xsave \
  -machine pc -m 1G -display none -serial mon:stdio \
  -device virtio-serial-pci,id=virtio0 \
  -kernel build/sel4_32.elf -initrd build/initialiser.elf
```

(la imagen de 32 bits `sel4_32.elf` es el loader que usa el ejemplo
upstream `x86_64_ioport` para pc99; no es un kernel parcheado).

### Evidencia de esta sesión

Sandbox exclusivo: `/tmp/opencode/sel4-direct2/driver-userspace/`
(SDK descargado solo ahí, sin sudo ni paquetes de sistema;
SHA-256 del tarball del SDK:
`10bc305713965a01e52b6c7567cea4952b0cc4dde4befa2e6e72b8dce2715f6b`).
Fuentes copiadas a `build-src/` (sin espacios en la ruta, ver nota
de arriba) y build exacto ejecutado:

```bash
make BUILD_DIR=/tmp/opencode/sel4-direct2/driver-userspace/build-src/build \
     MICROKIT_SDK=/tmp/opencode/sel4-direct2/driver-userspace/microkit-sdk-2.4.0 \
     MICROKIT_BOARD=x86_64_generic MICROKIT_CONFIG=debug
# -> build_exit=0
# MICROKIT|CAPDL SPEC: number of root objects = 41, spec footprint = 6.16 KiB
# MICROKIT|INITIAL TASK: memory size = 248 KiB
# MICROKIT|BOOT MODULE: image file size = 228.00 KiB
# build/virtio_console_probe.elf   116K  sha256 8d1a1031ed8a142ef3c5901a7604ff10ba67dfd3b99c2d3e130fc1a967e5f35f
# build/initialiser.elf            228K  sha256 e64caf078694352693bdfa4092e827379e41abd8daf965d471a2714fc9baa7a0
# build/sel4_32.elf (kernel del SDK, sin parches) sha256 d77257b4d88d7c2f6041c8a777575f47e3a828c826a89012870498b631e9cf1a
```

Verificaciones previas también ejecutadas en esta sesión:

- `gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror
  virtio_console_probe_core.c/.h` (host) → OK; el mismo chequeo del
  frontend contra los headers del SDK (`-std=gnu11`, porque los
  headers de seL4 usan `asm`) → OK. Ambos vía `make ... syntax`.
- Harness host del núcleo con un PCI falso en el sandbox → imprime
  exactamente la línea
  `virtio-console probe: FOUND 00:03.0 vendor=0x1af4 device_id=0x1003 class=0x05 BAR0=0xfee00000 BAR1=0x00000000 <- virtio-console (device type 3)`
  y `2 virtio PCI device(s), 1 virtio-console device(s) found`.
- `sel4test/virtio_console_personality.c`: `gcc -fsyntax-only`
  contra stubs mínimos de sel4test en el sandbox → OK (no es un
  build completo del workspace sel4test).

Boot corto de demostración (15 s, `timeout`, sin boot largo ni
verificación formal), con la serie capturada a archivo:

```bash
timeout 15 qemu-system-x86_64 \
  -cpu qemu64,+fsgsbase,+pdpe1gb,+xsaveopt,+xsave \
  -machine pc -m 1G -display none -monitor none \
  -serial file:qemu-serial.log \
  -device virtio-serial-pci,id=virtio0 \
  -kernel build/sel4_32.elf -initrd build/initialiser.elf
```

Serie literal obtenida (1 ocurrencia, tras
`MON|INFO: Microkit Monitor started!`):

```text
virtio-console probe: scanning PCI config space for vendor 0x1af4
virtio-console probe: FOUND 00:04.0 vendor=0x1af4 device_id=0x1003 class=0x07 BAR0=0x0000c041 BAR1=0xfebb1000 <- virtio-console (device type 3)
virtio-console probe: 1 virtio PCI device(s), 1 virtio-console device(s) found
```

Es decir: el PD en userspace encuentra el mismo dispositivo que
encontraría el probe in-kernel, sin tocar el kernel. Kernel
prístino verificado en esta sesión: `git diff` vacío en
`sel4-kernel-linux-direct/` y el SHA-256 del parche in-kernel
existente sigue siendo el registrado en su `NOTES.md`
(`0faa415b0850a3ef23750652059d03d8bdd26c25815b72b536503cc6ef57d5b5`);
esta tarea solo escribió en `src/drivers-userspace/virtio-console/`
y en el sandbox.

## Ruta sel4test (alternativa)

Con el workspace del proyecto hermano ya armado
(`../../../sel4-linux-integration/scripts/build-sel4test.sh`):

```bash
cp sel4test/virtio_console_personality.c \
   <sel4-work>/projects/sel4test/apps/sel4test-tests/src/tests/
(cd <sel4-work>/build && cmake . && ninja)
# correr la suite agregando a la invocación de QEMU/simulate:
#   -device virtio-serial-pci,id=virtio0
```

El test pasa si el escaneo IOPort completa sin errores de invocación
(haya o no dispositivo en esa corrida); con el dispositivo, la serie
muestra la línea `FOUND ... device_id=0x1003` igual que el probe
in-kernel. En esta sesión el frontend sel4test se verificó con
`gcc -fsyntax-only` contra stubs mínimos de los headers de sel4test
(vka/simple/rpc/helpers) en el sandbox — no se hizo un build
completo del workspace sel4test.

## Alcance honesto (qué NO es)

- No es un driver virtio-console utilizable: no mapea BARs, no usa
  virtqueues, no envía/recibe caracteres por los puertos del
  dispositivo ni maneja IRQ. Es el probe de descubrimiento original,
  movido de ring 0 a un PD.
- No toca virtio-mmio (ARM) ni PCIe ECAM: es PCI mecanismo #1 x86,
  como el original.
- No requiere ni produce cambios en el kernel (ver arriba).
