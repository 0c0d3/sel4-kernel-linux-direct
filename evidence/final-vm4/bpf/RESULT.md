# RESULT — TRACK F: seccomp-BPF real (ff-bpf)

## Veredicto

**seccomp-BPF real y aplicado en el despacho de syscalls del guest sobre seL4,
con kernel prístino intacto.** No es un stub: el programa cBPF instalado se
valida, se guarda por hilo y se interpreta en cada syscall; las acciones se
observan en el guest (ERRNO devuelve el errno, KILL mata con SIGSYS, LOG
loguea y sigue) y un filtro inválido devuelve `EINVAL`.

Marcadores del ciclo final (`logs/bpf-boot-5.log`, 16 + shell):

```
SECCOMP_INVALID_OK   SECCOMP_A_OK      SECCOMP_B_OK      SECCOMP_C_OK
SECCOMP_KT_OK        SECCOMP_TRAP_OK   SECCOMP_LOG_OK    SECCOMP_TRACE_OK
SECCOMP_UNK_OK       SECCOMP_STACK_OK  SECCOMP_LEN_OK    SECCOMP_ALU_OK
SECCOMP_JMP_OK       SECCOMP_PRCTL_OK  SECCOMP_T_OK      SECCOMP_T2_OK
SECCOMP_ALL_DONE
CKILL_START
C_SHELL_STATUS=159
```

`C_SHELL_STATUS=159` = `128 + SIGSYS(31)` visto por la shell del guest tras
`seccomp_test ckill` (el proceso muere con SIGSYS, la shell sigue viva).

Kernel seL4 **prístino** (sólo se usa como `-kernel`; no se recompila ni se
parchea):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

root-task booteado (reproducido por patchcheck, ver abajo):

```
sha256 58980babcf64b53ddf1d5293ddddc8ad7c07e9dc22408aa2142a50ae21927891
```

## Ciclos de boot (5 de 10)

Comando exacto (igual en los 5 ciclos; `N` = 1..5, logs únicos por frente):

```sh
cd /tmp/opencode/sel4-direct7/ff-bpf
KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99" \
INITRD=out/root-task.elf BOOT_WAIT=30 CMD_TIMEOUT=600 \
CMDS='[("seccomp_test","SECCOMP_ALL_DONE"),("seccomp_test ckill; echo C_SHELL_STATUS=$?","C_SHELL_STATUS=")]' \
python3 src/drive_threads.py work/logs/bpf-boot-N.log
```

`src/drive_threads.py` genera este QEMU (mismo comando que el track threads):

```
qemu-system-x86_64 \
  -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
  -smp 1 -display none -serial pty -monitor none -m size=3G \
  -kernel ".../kernel-x86_64-pc99" -initrd out/root-task.elf
```

| # | Log | Guest | Resultado observado | Fix aplicado |
|---|---|---|---|---|
| 1 | `bpf-boot-1.log` | `seccomp_test`, `seccomp_test ckill` | `SECCOMP_INVALID_OK`, `C_SHELL_STATUS=159`; pero `wait failed pid=4..10`, `T worker=0` (sin A/B/C/KT/TRAP/LOG/T/T2) | Dos causas: `wait4` de la personality devuelve `-EINTR` tras su presupuesto de 64 yields y el test no reintentaba; `getpid()` de glibc es wrapper "infalible" y **no setea errno**, aunque el dispatcher sí devolvía `-EPERM` (log `nr=39 ERRNO(1)`). Fixes: `wait_ok` reintenta en EINTR; el test usa `syscall(SYS_getpid)`. |
| 2 | `bpf-boot-2.log` | idem | A, B, C, KT, TRAP, LOG, T, T2, INVALID OK + `C_SHELL_STATUS=159` | Ninguno (fixes del ciclo 1) |
| 3 | `bpf-boot-3.log` | idem | + `SECCOMP_PRCTL_OK` (ruta `prctl(PR_SET_SECCOMP)` + herencia en `fork`) | Test nuevo |
| 4 | `bpf-boot-4.log` | idem | + `SECCOMP_LEN_OK`, `SECCOMP_ALU_OK`, `SECCOMP_JMP_OK` | Tests de cobertura del intérprete |
| 5 | `bpf-boot-5.log` (final) | idem | + `SECCOMP_TRACE_OK`, `SECCOMP_UNK_OK`, `SECCOMP_STACK_OK`; 16 marcadores, 0 `[enosys]`, 0 TIMEOUT | Tests de acciones restantes |

## Tabla error → fix (código)

| Síntoma | Causa raíz | Fix |
|---|---|---|
| `wait failed pid=N` con el hijo ya muerto | `wait4` (syscall_core.c) itera 64 `plat_yield()` y devuelve `-EINTR` si el hijo tarda bajo TCG | El test reintenta `waitpid` mientras `errno == EINTR` (comportamiento Linux estándar) |
| `A getpid` falla aunque el dispatcher loguea `ERRNO(1)` | El wrapper `getpid` de glibc no consulta el retorno negativo (syscall "infalible"): no setea `errno` | El test llama `syscall(SYS_getpid)` (wrapper genérico que sí setea errno) |
| `T worker=0` | Mismo motivo (errno no seteado en el hilo) | idem |
| El filtro nuevo no aparecía tras recompilar el guest | `build/ramfs_data.h` sólo depende de `src/gen_ramfs.py`, no del contenido del rootfs | `rm -f build/ramfs_data.h` antes de `make` (documentado en el README de la entrega) |

## Acciones soportadas

| Acción (`ret & 0xffff0000`) | Comportamiento en esta personality | Evidencia guest |
|---|---|---|
| `SECCOMP_RET_ALLOW` (0x7fff0000) | sigue | todos los tests |
| `SECCOMP_RET_ERRNO` (0x00050000) | devuelve `-(data & 0xffff)` | `SECCOMP_A_OK`, `SECCOMP_B_OK`, `SECCOMP_STACK_OK`; log `nr=39 ERRNO(1)` / `ERRNO(13)` |
| `SECCOMP_RET_LOG` (0x7ffc0000) | loguea y sigue | `SECCOMP_LOG_OK`; log `nr=110 LOG (allowed)` |
| `SECCOMP_RET_TRAP` (0x00030000) | SIGSYS; sin entrega del handler → acción fatal con core (documentado) | `SECCOMP_TRAP_OK` (WTERMSIG=SIGSYS) |
| `SECCOMP_RET_KILL_THREAD` (0x00000000) | mata el hilo con SIGSYS (core) | `SECCOMP_KT_OK` (caso mono-hilo) |
| `SECCOMP_RET_KILL_PROCESS` (0x80000000) | mata todos los hilos del proceso con SIGSYS (core) | `SECCOMP_C_OK`, `SECCOMP_UNK_OK`, `C_SHELL_STATUS=159` |
| `SECCOMP_RET_TRACE` (0x7ff00000) | sin tracer → `ENOSYS` (como el kernel) | `SECCOMP_TRACE_OK` |
| `SECCOMP_RET_USER_NOTIF` (0x7fc00000) | sin listener → `ENOSYS` | no testeado (mismo camino que TRACE) |
| acción desconocida | tratada como `KILL_PROCESS` (como el kernel) | `SECCOMP_UNK_OK` |

Con varios filtros gana la acción más restrictiva
(`KILL_PROCESS > KILL_THREAD > TRAP > ERRNO > USER_NOTIF > TRACE > LOG > ALLOW`);
para acciones iguales gana el filtro más nuevo (`SECCOMP_STACK_OK`:
ERRNO(13) sobre ERRNO(1)).

## Intérprete cBPF

| Op | Estado | Evidencia |
|---|---|---|
| `LD W ABS` (`ld [k]`) sobre nr/arch/ip/args | sí (k 4-alineado y < 64) | `SECCOMP_A_OK` (nr), `SECCOMP_B_OK` (arch + args[0]) |
| `LD W LEN` | sí (= 64) | `SECCOMP_LEN_OK` |
| `JMP JEQ/JGT/JGE/JSET` con jt/jf, `JMP JA` | sí | `SECCOMP_JMP_OK`, `SECCOMP_B_OK`, `SECCOMP_ALU_OK` |
| `ALU AND OR XOR ADD SUB MUL DIV MOD LSH RSH NEG` | sí | `SECCOMP_ALU_OK` |
| `RET K` | sí | todos |
| `MISC TAX/TXA` | aceptadas por la validación | no ejercitadas por los tests |

`arch` que ve el filtro: `AUDIT_ARCH_X86_64` = `0xc000003e` (el filtro B mata si
no coincide; B sobrevive, así que coincide).

## Validación (estilo `seccomp_check_filter`)

| Regla | Error |
|---|---|
| `len` 1..4096 | `EINVAL` |
| última instrucción `RET` | `EINVAL` (`SECCOMP_INVALID_OK`) |
| saltos `pc+1+jt/jf` dentro de rango | `EINVAL` (`SECCOMP_INVALID_OK`) |
| op conocida | `EINVAL` (`SECCOMP_INVALID_OK`) |
| `ld [k]` alineado y `< sizeof(seccomp_data)` | `EINVAL` |
| `div/mod` constante por 0 | `EINVAL` |
| total por hilo ≤ 32768 insns | `ENOMEM` |
| sin `PR_SET_NO_NEW_PRIVS` (no hay CAP_SYS_ADMIN real) | `EACCES` (`SECCOMP_INVALID_OK`) |
| flags != 0 (TSYNC/LOG/NEW_LISTENER) | `EINVAL` |

## Límites (honestos)

- `SECCOMP_FILTER_FLAG_TSYNC`/`LOG`/`NEW_LISTENER` no soportados → `EINVAL`.
- `SECCOMP_MODE_STRICT` no soportado → `EINVAL`.
- `SECCOMP_RET_TRAP` no entrega el handler de la personality (mata con SIGSYS
  + core); no hay `si_call_addr`/`si_syscall` como en Linux.
- `KILL_THREAD` multi-hilo: usa el camino `ACT_THREAD_EXIT` del track threads
  (el hilo queda parkeado y los demás siguen); el test guest sólo cubre el caso
  mono-hilo (proceso muere). No se estresó la distinción multi-hilo.
- Sin tracer ni notificador: TRACE/USER_NOTIF → `ENOSYS`.
- Pool fijo de 16384 instrucciones y 64 objetos filtro; una copia por
  `fork`/`clone(CLONE_THREAD)` (sin refcount, se liberan al terminar el hilo).
- El dispatcher loguea **toda** acción no-ALLOW (útil para evidencia, verboso
  para un sandbox en producción).

## Patchcheck (la entrega aplica limpia y reproduce el binario booteado)

```sh
cp -a src/dynamic-loader/seL4-integration /tmp/.../w1
cd /tmp/.../w1 && patch -p1 < ff-threads.patch && patch -p1 < ff-bpf.patch
make ROOTFS=<rootfs con seccomp_test> KERNEL=".../kernel-x86_64-pc99" -j3
sha256sum out/root-task.elf
# 58980babcf64b53ddf1d5293ddddc8ad7c07e9dc22408aa2142a50ae21927891  == booteado
```

`ff-bpf.patch` es contra la base usada = árbol `ff-threads` (W1 + threads);
debe aplicarse **después** de `ff-threads.patch`. El diff del árbol resultante
contra el de trabajo es idéntico (salvo el archivo `ff-threads.patch` en sí).
Logs: `logs/patch-apply.log`, `logs/build-patchcheck.log`.

## Evidencia

Hashes completos en `hashes.txt`. Logs seriales completos por ciclo en
`logs/bpf-boot-{1..5}.log` (incluyen el spam `Untyped Retype: Insufficient
memory` del kernel, presente también en los boots exitosos de W1/threads).
No se generó GIF.
