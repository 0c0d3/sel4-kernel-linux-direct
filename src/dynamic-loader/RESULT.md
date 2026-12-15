# RESULT — F4 loader dinámico Linux x86_64

Fecha: 2026-12-12. Sandbox de trabajo: `/tmp/opencode/sel4-direct4/loader`
(logs `logs/iter-N.log`, `logs/iter-N-*.log`). Entrega:
`src/dynamic-loader/` (este directorio). Kernel seL4 **prístino**, sin tocar;
`src/personality-dispatcher/` (F2) **sin modificar** (estaba vacío al iniciar).

## Resumen honesto

- **El núcleo del loader funciona de punta a punta** sobre host y sobre un
  boot QEMU con kernel Linux usado **solo como andamiaje** (mismo rol que B1
  en este proyecto): `hello_dyn` (glibc, ET_DYN, PT_INTERP) imprime su banner
  cargado por nuestro loader (parseo PT_DYNAMIC, carga de segmentos del
  binario **y** del intérprete, clausura DT_NEEDED, pila Linux con auxv,
  salto a `_dl_start` de ld.so) y sale con código **42**.
- **Sobre seL4 el binario dinámico todavía NO corre**: falta el dispatcher
  de syscalls de F2 y no hay workspace sel4test en el host para compilar la
  personality. Esto está bloqueado a propósito y documentado abajo con la
  API exacta que F2 debe entregar (`INTERFACE.md`). No se fingió ningún éxito.

## Binarios

| Binario | Cómo | file / INTERP |
|---|---|---|
| `hello_dyn` | `gcc -O2 hello.c` (host) | `ELF 64-bit LSB pie executable, dynamically linked, interpreter /lib64/ld-linux-x86-64.so.2`; `ldd`: `libc.so.6 => /lib/x86_64-linux-gnu/libc.so.6` |
| `hello_self` | `gcc -nostdlib ... -Wl,--no-dynamic-linker -lfoo` (fixture de test, `selftest/`) | ET_DYN **sin PT_INTERP**, DT_NEEDED `libfoo.so` — ejercita el modo SELF_RELOC |
| variante musl | — | **No construida: no existe `musl-gcc` en el host** (`which musl-gcc` vacío). Solo glibc, como permite el criterio. |

## Tabla binario × ciclo × resultado

Ciclo = boot/ejecución → capturar error → corregir. Logs en el sandbox.

| # | Entorno | Binario | Resultado | Error capturado → corrección |
|---|---------|---------|-----------|------------------------------|
| 1 | QEMU seL4 prístino + driver prebuilt (`kernel-x86_64-pc99` + `sel4test-driver-image`, timeout 75 s) | — (sin guest) | ⚠️ Kernel/baseline OK, guest **no spawneado**. Log: suite en curso (test 124, `qemu exit=124`) | F2 vacío + sin workspace sel4test → el guest Linux no puede correr sobre seL4. Corrección de diseño: núcleo portable por ops + `INTERFACE.md`. (`logs/iter-1-sel4-boot.log`) |
| 2 | Host, `loader_test parse` | `hello_dyn` | ✅ PASS (parseo/carga/tally, rc=0) | (a) macro `ADDAUX` colisionaba con campos `.k/.v` → parámetros renombrados; (b) débiles indefinidos contaban como error → semántica ELF: débil no resuelto = 0; (c) JMPREL de libc.so.6 está **fuera** de DT_RELA (147 relocs reales, no 86) → se procesan ambos rangos; (d) TPOFF64 con symidx=0 (TLS local anónimo) → caso local; (e) `error_detail` residual tras tally → save/restore. (`logs/iter-2.log`) |
| 3 | Host, `dynld_run ./hello_dyn` | `hello_dyn` | ✅ **PASS**: banner + exit 42 | `_start` no-naked leía argc corrupto (`usage`, rc=2) → `_start` naked asm; escapes `%%rsp` en asm extendido. (`logs/iter-3.log`) |
| 4 | Host, `loader_test selftest` + `dynld_run --self-reloc` | `hello_self` + `libfoo.so` | ✅ PASS: slot JUMP_SLOT == `dynld_lookup(foo)`; ejecutado imprime `selfreloc foo=43`, exit 7 | Fórmula TLS_TPOFF64 errónea (usaba `-memsz` del módulo) → corregida a `-tls_total + mod_offset + st_value` (variante I). Arrays argv/envp 64→256. (`logs/iter-4.log`) |
| 5 | QEMU x86_64, kernel Linux host `vmlinuz-6.14.0-37-generic` **como andamiaje** + initramfs con `/init=dynld_run` | `hello_dyn` | ✅ PASS: `Run /init as init process` → banner → `child exited code=42` → `reboot: Power down` | Faltaba main por defecto al ser PID 1 → `/hello_dyn`; `/dev/console` creado por PID1 (mknod). **Este boot NO es seL4**: prueba la lógica del loader, no la personality. (`logs/iter-5-qemu-scaffold.log`, `logs/iter-5.log`) |
| 6a | QEMU seL4 prístino (mismo par que iter-1, timeout 200 s) | — (sin guest) | ⚠️ Baseline completo: `Test suite passed. 144 tests passed. 59 tests disabled.` / `All is well in the universe` — pero **ningún** guest Linux spawneado | Bloqueo exacto = dispatcher F2 inexistente + sin workspace (ver residuales). El kernel no es el problema. (`logs/iter-6-sel4-boot.log`) |
| 6b | Host, `make test && make selftest && make run` desde este directorio | `hello_dyn`, `hello_self` | ✅ PASS los tres (rc=0) | `CURDIR` con espacio (`Proyecto predeterminado`) rompía `selftest` → rutas relativas en el Makefile. (`logs/iter-6-build.log`, `logs/iter-6b.log`) |

## Qué hace el loader (verificado)

- Parseo ELF64 ET_EXEC/ET_DYN de binario **e intérprete**, carga PT_LOAD
  (copia filesz, zero bss, protect RX/R/RW por segmento), PT_TLS registrado.
- Clausura DT_NEEDED recursiva con search path embebido
  (`/lib/x86_64-linux-gnu`, `/usr/lib/x86_64-linux-gnu`, `/lib`, `/usr/lib`,
  `/lib64`, `""`; `/` en el nombre = tal cual). En el host resolvió
  `libc.so.6` y deduplicó `ld-linux-x86-64.so.2` (SONAME).
- Relocaciones: tally completo en modo LD_SO (3 objetos, 161 relocs,
  0 no soportados tras las correcciones) y **aplicación eager** en modo
  SELF_RELOC: RELATIVE, GLOB_DAT, JUMP_SLOT, 64, COPY, PC32/PLT32,
  SIZE64, TLS_TPOFF64, IRELATIVE (solo in-process). Resolución de símbolos
  por hash GNU y SysV + scan; débiles indefinidos → 0 (semántica ELF);
  símbolos locales/TLS directos por su `st_value`.
- TLS inicial mínimo (SELF_RELOC): template copiado, TP al final del bloque
  estático, `set_fs`/arch_prctl. Verificado ejecutando con TLS initial-exec.
- Pila Linux: argc/argv/envp + auxv AT_PHDR/AT_PHENT/AT_PHNUM/AT_PAGESZ/
  AT_BASE/AT_FLAGS/AT_ENTRY/AT_UID/EUID/GID/EGID/AT_CLKTCK/AT_HWCAP/
  AT_SECURE/AT_RANDOM/AT_EXECFN/AT_NULL; arrays 256; `%rsp` 16-alineado;
  transferencia con `%rdx=rtld_fini=NULL` como execve.

## Residual — bloqueos exactos para correr sobre seL4 (no fingidos)

1. **F2 no entregó**: `src/personality-dispatcher/` vacío al iniciar F4
   (verificado con `ls -la`). Sin su spawn ni su loop de faults no hay
   forma de atender un solo `syscall` del guest en seL4. La API exacta
   que falta está en `INTERFACE.md` §3-§5 (tabla de syscalls con Nr,
   semántica mínima, heap del guest, ramfs embebido).
2. **Sin workspace sel4test en el host** (`find` sin árbol sel4test; solo
   imágenes prebuilt). Por eso `sel4test_personality_dyn.c` es un
   adaptador de referencia **no compilado**, con los `TODO(F2)` marcados;
   el patrón de proceso sí copia el verificado de `exec_personality.c`.
   (Hay red a github —`git ls-remote` OK— pero sincronizar el manifest +
   escribir el dispatcher excede el alcance de F4 y es trabajo de F2.)
3. **Syscalls del arranque de ld.so sin servir en seL4** hasta que exista
   el dispatcher: `arch_prctl(SET_FS)`, `mmap/mprotect/brk` (heap §5),
   `openat` sobre ramfs, `uname`, `prlimit64`, `rseq→ENOSYS` tolerado,
   captura de `write(1)` como banner y de `exit_group` como código de
   salida. Todo `-ENOSYS`+log documentado en INTERFACE §4.
4. **Limitaciones del modo SELF_RELOC** (no afectan al modo LD_SO):
   DTPMOD64/DTPOFF64/TLSDESC no soportados (cuentan como error); los
   símbolos versionados se buscan por nombre ignorando la versión; glibc
   completa en SELF_RELOC fallaría por su modelo TLS global-dynamic — por
   eso el modo principal con glibc es LD_SO.
5. `AT_HWCAP=0` y sin vDSO (`AT_SYSINFO_EHDR` ausente): glibc usa variantes
   baseline y syscalls directas; correcto pero sin optimizar.
6. `clone/fork/execve/wait4`: fuera de alcance (ENOSYS en la interfaz);
   `hello_dyn` no los necesita.

## Reproducción

```bash
cd src/dynamic-loader
make test       # parseo/carga de hello_dyn glibc
make selftest   # reloc eager + TLS ejecutando hello_self (foo=43)
make run        # banner + exit 42 vía ld.so, en el host
make scaffold   # QEMU andamiaje Linux (NO seL4): banner + powerdown
make sel4-boot  # seL4 prístino: suite sel4test (baseline; guest pendiente F2)
```

Logs de los 6 ciclos: `/tmp/opencode/sel4-direct4/loader/logs/iter-*.log`.
Meta seL4 (`hello` dinámico imprime y sale limpio **sin kernel Linux**):
**no alcanzada** por los bloqueos 1-3 de arriba; el loader en sí está
probado (ciclos 2-5) y la integración queda definida en `INTERFACE.md`.
