# RUN-VM — comando exacto para usar la VM interactivamente

Verificado en esta sesión (TAREA C2, 2026-12-12): el comando de abajo
es, argumento por argumento, el que booteó en
`qemu-boot-shell-monstdio.log` (sólo se omite el `timeout 75` del
harness automático, que no hace falta para uso interactivo).

## 1) VM con shell (interactiva) — copy-paste

```bash
qemu-system-x86_64 \
  -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
  -smp 1 -nographic -serial mon:stdio -m size=2048M -no-reboot \
  -kernel /boot/vmlinuz-6.14.0-37-generic \
  -append "console=ttyS0,115200 panic=-1 loglevel=7" \
  -initrd /tmp/opencode/sel4-direct/userspace/out/rootfs.cpio.gz
```

Artefactos (sha256 verificados): kernel Linux bzImage del host
`39cc3d97…`, rootfs/initrd de B `caaf1672…` (2,4 MB, idéntico al
`rootfs.cpio.gz` de B2 en
`/tmp/opencode/sel4-direct2/userspace-iso/work/rootfs.cpio.gz`).
Sin sudo. QEMU 8.2.2.

### Qué esperar / login

No hay login: PID 1 (`ubuntu-direct init`, userspace estático de B)
sube directo a shell root. Esperar ~10–20 s hasta ver:

```text
[    8.5…] Run /init as init process
ubuntu-direct init (static x86_64 userspace)
...
BusyBox v1.36.1 … built-in shell (ash)
sh: can't access tty; job control turned off   <- inofensivo en serie
/ #
```

El aviso `can't access tty` es esperado (consola serie sin job control).

### Comandos de prueba (teclear directo tras `/ #`)

El foco inicial del mux `mon:stdio` es la **serie del guest** (verificado:
al arrancar, las líneas van a la shell sin prefijo). Escribir:

```bash
hello
uname -a
id; pwd
ls /
cat /etc/os-release
echo hola
```

Esperado: `hello from ubuntu-direct userspace`,
`Linux (none) 6.14.0-37-generic … x86_64 GNU/Linux`, `uid=0 gid=0`,
listado raíz (`bin dev etc init …`), `ID=ubuntu-direct`.

### Salir / cambiar de foco (mux de QEMU)

- **Salir de QEMU**: `Ctrl-A` y después `x` (en terminal: Ctrl+A x).
  Verificado: tras el prompt, `Ctrl-A x` termina QEMU con exit 0 antes
  de cualquier timeout (`qemu-boot-shell-monstdio-exit.log`).
- **Monitor ⇄ serie**: `Ctrl-A c` alterna el foco. Si ves el prompt
  `(qemu)` es que estás en el monitor: `Ctrl-A c` vuelve a la shell.
- Ayuda del mux: `Ctrl-A h`.

## 2) Imagen final de B sobre seL4 prístino (sin shell — suite sel4test)

Mismo estilo, verificado en `qemu-boot-final.log` (aquí sí hacen
falta los 120 s del harness sólo para capturarla en archivo; en
interactivo es dejarla correr):

```bash
qemu-system-x86_64 \
  -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
  -smp 1 -nographic -serial mon:stdio -m size=3072M -no-reboot \
  -kernel /tmp/opencode/sel4-direct2/userspace-iso/out/kernel-x86_64-pc99 \
  -initrd /tmp/opencode/sel4-direct2/userspace-iso/out/sel4-ubuntu-boot.img
```

Kernel prístino first-build (ELF32, sha256 `cfefdf28…`) + imagen
driver reempaquetada de B (sha256 `a6bb90e1…`). Resultado esperado:
la suite sel4test corre completa y termina con
`Test suite passed. 144 tests passed. 59 tests disabled.` /
`All is well in the universe`. **No hay shell ni login**: el guest
`init` va embebido pero nada lo spawnea (bloqueo documentado en
`RESULT.md`). Salir igual: `Ctrl-A x`.

## 3) Driver virtio-console en userspace (A2, Microkit)

Verificado en `qemu-boot-virtio-userspace.log`:

```bash
qemu-system-x86_64 \
  -cpu qemu64,+fsgsbase,+pdpe1gb,+xsaveopt,+xsave \
  -machine pc -m 1G -display none -serial mon:stdio \
  -device virtio-serial-pci,id=virtio0 \
  -kernel /tmp/opencode/sel4-direct2/driver-userspace/build-src/build/sel4_32.elf \
  -initrd /tmp/opencode/sel4-direct2/driver-userspace/build-src/build/initialiser.elf
```

Con `-device virtio-serial-pci` la serie muestra al instante
`virtio-console probe: FOUND 00:04.0 vendor=0x1af4 device_id=0x1003 …`.
Kernel `sel4_32.elf` bit-idéntico al SDK upstream (sha256 `d77257b4…`).
Sin el `-device` extra imprime el resumen con `0` consolas. Salir:
`Ctrl-A x` (verificado también con esta forma `-display none`:
QEMU termina con exit 0 tras el FOUND).
