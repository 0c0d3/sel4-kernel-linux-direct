# ubuntu-userland — userspace x86_64 directo (TAREA B)

Userspace mínimo **estático** clase BusyBox/Ubuntu-direct para correr sobre
seL4+personality (y, para prueba en VM, como initramfs de un kernel Linux).
No es guest/VMM ni imagen ARM. Todo x86_64, nada dinámico (sin PT_INTERP).

## Qué hay

| Pieza | Origen local | Tamaño |
|---|---|---|
| `/bin/busybox` (+ applets `sh, ls, cat, mount, ...`) | `/usr/bin/busybox` 1.36.1, `statically linked` verificado con `file`/`ldd` | 2.124.608 |
| `/bin/hello` | propio `src/hello.c`, `gcc -static -Os`, stripped | 706.576 |
| `/bin/uname` | propio `src/uname.c` (syscall `uname(2)`) | 739.336 |
| `/bin/minish` | propio `src/sh.c`: lee líneas, builtins `echo ls cat help clear uname hello pwd exit`, resto vía `/bin/<cmd>` | 751.624 |
| `/init` | propio `src/init.c`: monta `/proc /sys /dev`, crea nodos si faltan, exec `/bin/sh` (BusyBox) con fallback a `/bin/minish`; si la shell sale, la relanza (PID 1 nunca sale) | 751.624 |

Host verificado: `gcc 13.3.0`, `xorriso 1.5.6`, `genisoimage`, `cpio 2.15`,
`grub-mkrescue`, `isolinux` (`/usr/lib/ISOLINUX/isolinux.bin` + `ldlinux.c32`),
`qemu-system-x86_64`. No se usó sudo ni se instalaron paquetes.
Detalle completo (hashes, árbol, `file` de cada binario): ver `manifest.txt`
(generado por el script; copia en el sandbox junto a los artefactos).

## Artefactos (sandbox del subagente B)

```text
/tmp/opencode/sel4-direct/userspace/out/rootfs.cpio.gz   2.413.403  sha256 caaf1672…d86d
/tmp/opencode/sel4-direct/userspace/out/initrd.img       idéntico a rootfs.cpio.gz
/tmp/opencode/sel4-direct/userspace/out/ubuntu-direct.iso 21.170.176 sha256 773b0663…e6c3
/tmp/opencode/sel4-direct/userspace/rootfs/              árbol desempaquetado
/tmp/opencode/sel4-direct/userspace/boot-iso2.log        log de boot por ISO (verificado)
/tmp/opencode/sel4-direct/userspace/boot-direct.log      log de boot -kernel/-initrd (verificado)
```

La ISO (modo `isolinux-xorriso`, booteable BIOS/CD) contiene:
`boot/vmlinuz` (copia del host `/boot/vmlinuz-6.14.0-37-generic`, 6.14),
`boot/initrd.img`, `boot/rootfs.cpio.gz`, `boot/isolinux/{isolinux.bin,ldlinux.c32,isolinux.cfg}`,
`README.txt`, `manifest.txt`. Entradas isolinux: `linux-serial` (default,
`console=tty0 console=ttyS0` → `/dev/console` preferida = ttyS0) y
`linux-vga` (orden inverso). Ojo: el orden importa, la última consola
`console=` es la preferida para `/dev/console` de PID 1/shell.

## Reconstruir (re-ejecutable, sin sudo)

```bash
sel4-kernel-linux-direct/scripts/make-ubuntu-direct-iso.sh
# opciones: --workdir DIR --out DIR --kernel PATH|--kernel none --skip-iso
# env: UBUNTU_DIRECT_WORKDIR, UBUNTU_DIRECT_OUT, KERNEL
```

Por defecto trabaja en `/tmp/opencode/sel4-direct/userspace/` (fallback
`mktemp -d`), recompila los 4 programas propios con `gcc -static`, copia el
BusyBox estático si existe (si no, `/bin/sh -> minish`), arma `rootfs/`,
genera el cpio `newc` con Python (`gen_newc.py`: owner 0:0 y nodos
`/dev/console,null,zero,tty,ttyS0,ptmx` sintetizados, porque `mknod` sin
root está denegado en el host), lo comprime con `gzip -n -9`, y produce la
ISO con xorriso (fallback genisoimage; isolinux si está, si no grub-mkrescue
—esta última rama **no** fue ejercitada, acá isolinux sí—; sin kernel:
ISO de datos con el cpio). Copia `manifest.txt` a esta carpeta.

## Qué debe hacer el subagente C

VM (probado, ambos caminos — el kernel Linux es solo andamiaje de prueba):

```bash
# A) ISO booteable (entry linux-serial por defecto):
qemu-system-x86_64 -cdrom /tmp/opencode/sel4-direct/userspace/out/ubuntu-direct.iso \
    -boot d -m 512 -display none -serial stdio
# B) kernel directo:
qemu-system-x86_64 -kernel /boot/vmlinuz-6.14.0-37-generic \
    -initrd /tmp/opencode/sel4-direct/userspace/out/initrd.img \
    -append "console=tty0 console=ttyS0" -m 512 -display none -serial stdio
```

En el prompt (`/ #` BusyBox ash; `minish` escribiendo `minish`): `hello`,
`uname -a`, `echo hola`, `ls /`, `cat /etc/os-release`, `clear`, `help`.
Esperado: banner `ubuntu-direct init (static x86_64 userspace)` y las
salidas de los logs citados. Nota: BusyBox ash avisa
`sh: can't access tty; job control turned off` en serie — inofensivo acá.

Ruta seL4+personality (sin bzImage ni isolinux): alimentar
`rootfs.cpio.gz` como ramfs/initramfs al loader de la personality; el
`/init` propio monta proc/sys/dev, asegura consola y lanza la shell.
Syscalls usadas por lo propio: `uname, mount, mknod, open/dup2, fork/execve,
waitpid, opendir/read`; de BusyBox, su set habitual de applets.

## Limitaciones honestas

- `minish` no tiene pipes/redirecciones/globs/quoting: tokeniza por
  espacios. Es fallback; la shell principal es BusyBox `ash`.
- Sin `/dev` poblado por el host, los nodos van sintetizados en el cpio,
  y `/init` además intenta `devtmpfs`/`mknod` en runtime (best effort).
- La ISO embebe un bzImage del host solo para la fase VM; para seL4 no aplica.
- Rama GRUB del script: presente pero no probada (en este host ganó isolinux).

## TAREA B2 — integración seL4 (rootfs + imagen booteable)

Script nuevo: `scripts/make-sel4-boot-image.sh` (raíz del proyecto).
Sandbox B2: `/tmp/opencode/sel4-direct2/userspace-iso/` (salida en `out/`).
Manifest de la corrida: `manifest-sel4-boot.txt` (copia de `out/MANIFEST.txt`).

### Formato real del loader hermano (verificado en código, no asumido)

El harness de `../sel4-linux-integration` **no** abre un cpio crudo ni una
ISO: bootea dos archivos con QEMU (`first-build/scripts/run-qemu.sh`):

```bash
qemu-system-x86_64 -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,\
-fsgsbase,-invpcid,+syscall,+lm,enforce -smp 1 -nographic -serial mon:stdio \
-m size=3G -kernel kernel-x86_64-pc99 -initrd sel4test-driver-image-x86_64-pc99
```

- El `-initrd` es un ELF64 root-task (driver) con la sección
  `._archive_cpio`: un CPIO **newc sin comprimir** cuyos entries se buscan
  por nombre (`cpio_get_file`); único entry original: `sel4test-tests`.
- El proceso de tests define `_cpio_archive[1]` dummy
  (`src/tests/exec_personality.c:26-34`): **un hijo no puede abrir el
  rootfs por nombre**. El único loader de ELF ajeno que existe embebe el
  guest como `unsigned char[]` en un header (`exec_payload.h`; patrón
  análogo `linux_guest_image.h` en
  `src/sel4test-linux-personality/CMakeLists.txt`) y lo carga con
  `elf_newFile()` + `sel4utils_elf_load()` (ET_EXEC fijo < 2³², sin
  relocaciones ni PT_INTERP). Ese payload habla **ABI seL4**
  (`seL4_Send` al endpoint), no ABI Linux.
- El loader Linux M0 citado en `sel4-linux-integration/README.md` y
  `docs/STATUS.md` (`src/personality/elf_load.*`, `src/runtime/
  guest_process.c`, dispatch `write/brk/arch_prctl/uname/exit`) **no
  está en el árbol** (find/grep sobre todo el proyecto hermano, 2026-12-12).

### Adaptación aplicada por el script (sin tocar el proyecto hermano)

1. Desempaqueta `rootfs.cpio.gz` de B1 y extrae `/init` (ELF64 ET_EXEC
   estático, sin PT_INTERP, entry `0x401cf0`).
2. Genera `out/ubuntu_guest_payload.h` con `/init` embebido en el formato
   exacto de `exec_payload.h` (`UBUNTU_GUEST_PAYLOAD_LEN/ENTRY` + array).
3. Reempaqueta la sección `._archive_cpio` **dentro del mismo ELF driver**:
   stripea el entry `sel4test-tests` (3.091.752 → 1.318.344 B, mismos
   PT_LOAD/entry) y agrega el entry `init` (751.624 B). Tamaño de sección,
   VAs, phdrs y shdrs intactos (diff confinado a la sección; verificado).
   Salida: `out/sel4-ubuntu-boot.img` (= el `-initrd` driver reempaquetado)
   + `out/kernel-x86_64-pc99` (kernel prístino copiado).
4. Kernel por defecto: el par matcheado de `first-build` (ELF32 multiboot
   pc99). El build-off de A1 (`build-off/kernel.elf`) es ELF64 y QEMU lo
   rechaza para pc99: `Cannot load x86-64 image, give a 32bit one`
   (verificado). Acepta `--kernel PATH` para forzar otro.
5. Copia adaptada del loader real en `personality/
   ubuntu_exec_personality.c` (sandbox del proyecto nuevo; patrón
   EXEC0001 sin parches seL4, entry desde el ELF). **No compilada** en B2:
   no hay workspace sel4test en el host. El script trae la rama
   `--rebuild-with-workspace DIR` (experimental, no ejercitada) con el
   patrón de `install-tests.sh` para cuando exista workspace.

Verificación B2 (logs en el sandbox `work/`): con kernel first-build +
imagen reempaquetada, QEMU llegó a `Test suite passed. 144 tests passed.
59 tests disabled. / All is well in the universe` en <90 s (timeout 88;
EXEC0001 passed) — misma cuenta que el par prístino publicado. O sea: el
driver reempaquetado bootea y el guest `init` queda **presente** en su
CPIO y como header embebido, pero **ningún código lo spawnea**.

### Bloqueo exacto (no se ejecuta la shell Ubuntu sobre seL4 todavía)

Falta el dispatcher de syscalls Linux sobre el fault endpoint (y un
driver que spawnee `init` por nombre). Sin eso, `/init` de B1 (glibc:
`mount/mknod/uname/fork/execve/waitpid/write`) faulta en su primer
syscall Linux: el payload de EXEC0001 no es un traductor Linux, es un
programa seL4 nativo. Desbloqueo: recompilar sel4test con
`ubuntu_exec_personality.c` + header generado **y** escribir ese
dispatcher. El boot formal completo queda para el subagente C con el par
de archivos de `out/` y el comando QEMU del manifest.
