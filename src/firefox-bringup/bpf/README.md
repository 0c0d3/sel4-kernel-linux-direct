# ff-bpf — seccomp-BPF real sobre seL4 (kernel prístino)

Implementación real de `seccomp(2)` con intérprete cBPF y aplicación en el
despacho de syscalls de la personality seL4. Un filtro instalado con
`seccomp(SECCOMP_SET_MODE_FILTER, 0, &prog)` o
`prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog)` se valida, se guarda por
hilo y se evalúa sobre `struct seccomp_data` **antes** de ejecutar cada
syscall; la acción devuelta (ALLOW/ERRNO/LOG/TRAP/KILL_PROCESS/KILL_THREAD) se
respeta. Sin filtro no hay overhead (chequeo de puntero nulo).

Kernel seL4 prístino (sólo `-kernel`, no se recompila):
`sel4-linux-integration/first-build/kernel-x86_64-pc99`
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.

## Archivos

| Archivo | Contenido |
|---|---|
| `ff-bpf.patch` | Cambios sobre la base `ff-threads` (W1 + threads): intérprete cBPF, acciones, instalación, herencia/liberación, tests. |
| `seccomp_test.c` | Test guest (copia del `guest/seccomp_test.c` que embebe el patch). |
| `README.md` | Este documento. |

El patch toca: `src/syscall_core.c` (seccomp completo), `src/syscall_core.h`
(`struct thread`: filtros + no_new_privs), `src/root_main.c` (herencia en
fork/clone, liberación), `src/gen_ramfs.py` y `prepare_rootfs.sh` (embebe el
test), `README.md` del árbol y `guest/seccomp_test.c` (nuevo).

## Requisitos

`gcc`/`ld` x86_64, `python3`, `qemu-system-x86_64` (sólo para bootear), y un
rootfs B1 (`/tmp/opencode/sel4-direct/userspace/rootfs` por defecto en el
Makefile). Sin sudo, sin paquetes, sin descargas.

## Aplicar

El patch es contra el árbol `ff-threads`, que a su vez es W1 + `ff-threads.patch`:

```sh
cp -a src/dynamic-loader/seL4-integration /tmp/ff-bpf
cd /tmp/ff-bpf
patch -p1 < src/firefox-bringup/threads/ff-threads.patch
patch -p1 < src/firefox-bringup/bpf/ff-bpf.patch
```

## Build

```sh
SB=/tmp/ff-bpf
# 1) rootfs de trabajo con el guest test (compila todos los guests del track)
./prepare_rootfs.sh /tmp/opencode/sel4-direct/userspace/rootfs "$SB/work/rootfs"
#    (o sólo el test:)
# gcc -O2 -static -no-pie -pthread -o "$SB/work/rootfs/bin/seccomp_test" "$SB/guest/seccomp_test.c"
# 2) root-task
cd "$SB"
rm -f build/ramfs_data.h     # el Makefile no depende del contenido del rootfs
make ROOTFS="$SB/work/rootfs" \
  KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99" -j3
```

## Ejecutar

```sh
KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99" \
INITRD=out/root-task.elf BOOT_WAIT=30 CMD_TIMEOUT=600 \
CMDS='[("seccomp_test","SECCOMP_ALL_DONE"),("seccomp_test ckill; echo C_SHELL_STATUS=$?","C_SHELL_STATUS=")]' \
python3 src/drive_threads.py work/logs/bpf-boot.log
```

Salida esperada (guest serial; evidencia real en
`evidence/final-vm4/bpf/logs/bpf-boot-5.log`):

```
SECCOMP_INVALID_OK
SECCOMP_A_OK
SECCOMP_B_OK
SECCOMP_C_OK
SECCOMP_KT_OK
SECCOMP_TRAP_OK
SECCOMP_LOG_OK
SECCOMP_TRACE_OK
SECCOMP_UNK_OK
SECCOMP_STACK_OK
SECCOMP_LEN_OK
SECCOMP_ALU_OK
SECCOMP_JMP_OK
SECCOMP_PRCTL_OK
SECCOMP_T_OK
SECCOMP_T2_OK
SECCOMP_ALL_DONE
CKILL_START
C_SHELL_STATUS=159        # 128 + SIGSYS: el proceso murió, la shell siguió
```

## Qué prueba cada marcador

| Marcador | Prueba |
|---|---|
| `SECCOMP_INVALID_OK` | sin NNP → EACCES; salto fuera de rango / sin RET final / op desconocida → EINVAL; `SECCOMP_GET_ACTION_AVAIL` conocido → 0 y desconocido → EOPNOTSUPP |
| `SECCOMP_A_OK` | `getpid` → ERRNO(EPERM) y `write`/`exit` siguen funcionando |
| `SECCOMP_B_OK` | chequeo de `arch` (≠ X86_64 → KILL) y de argumento (`write(fd=1)` → ERRNO(EPERM), fd 2 ando) |
| `SECCOMP_C_OK` | `KILL_PROCESS` observado por el padre: `WTERMSIG == SIGSYS` |
| `SECCOMP_KT_OK` | `KILL_THREAD` (caso mono-hilo) |
| `SECCOMP_TRAP_OK` | `TRAP` → SIGSYS (sin entrega de handler, documentado) |
| `SECCOMP_LOG_OK` | `LOG` sigue y el dispatcher loguea `nr=110 LOG (allowed)` |
| `SECCOMP_TRACE_OK` | `TRACE` sin tracer → ENOSYS |
| `SECCOMP_UNK_OK` | acción desconocida → KILL_PROCESS |
| `SECCOMP_STACK_OK` | apilado: para acciones iguales gana el filtro más nuevo (ERRNO(13)) |
| `SECCOMP_LEN_OK` | `LD W LEN` = 64 |
| `SECCOMP_ALU_OK` | cadena AND/OR/XOR/ADD/SUB/MUL/DIV/MOD/LSH/RSH/NEG |
| `SECCOMP_JMP_OK` | JGT/JGE/JSET con jt/jf |
| `SECCOMP_PRCTL_OK` | ruta `prctl(PR_SET_SECCOMP, FILTER)` y herencia del filtro en `fork` |
| `SECCOMP_T_OK` | un filtro instalado en un hilo no afecta a otro |
| `SECCOMP_T2_OK` | `clone(CLONE_THREAD)` hereda el stack de filtros del que llama |

## Límites

- `SECCOMP_FILTER_FLAG_TSYNC`/`LOG`/`NEW_LISTENER` → EINVAL; `SECCOMP_MODE_STRICT` → EINVAL.
- `TRAP` no entrega el handler de la personality: mata con SIGSYS + core.
- `TRACE`/`USER_NOTIF` sin tracer/listener → ENOSYS.
- `KILL_THREAD` multi-hilo usa el camino de salida de hilo del track threads
  (no testeado en guest más que el caso mono-hilo).
- Pool fijo: 16384 instrucciones y 64 filtros; total por hilo ≤ 32768 insns.

Detalle completo, tabla de ciclos y hashes: `evidence/final-vm4/bpf/RESULT.md`.
