# RESULT — TRACK C: threads/syscalls (ff-threads)

## Veredicto

**Hilos Linux reales (`CLONE_THREAD`) funcionan sobre seL4 con kernel prístino.**
Criterio cumplido en guest, con evidencia serial completa:

```
PTHREAD_OK 4 400000        # pthread_test dinámico (F4/ld.so + glibc), mutex, join
PTHREAD_OK 4 400000        # pthread_test_static (glibc estática)
CLONE3_OK tid=104 ctid=104 # clone3(CLONE_THREAD|CLONE_VM|CLONE_SETTLS|...) crudo
FUTEX_MULTI_OK 3           # 3 waiters crudos estacionados en la misma palabra, wake 3
```

No es un stub: cada hilo es un TCB seL4 propio en el **mismo VSpace** del
proceso, con TLS/FS base por hilo, `futex` con estacionamiento real
(`TCBSuspend`/`TCBResume`) y retorno correcto en hijo (`rax=0`) y padre (TID).

Kernel seL4 prístino (sin recompilar/parchear):
`sel4-linux-integration/first-build/kernel-x86_64-pc99`
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.

root-task final: sha256 `9f79c85cfe35f4c5db77eba0db884eeb9fbf1ff736802a4cf34c5aa9f1f4b1cb`
(construido desde `ff-threads.patch` aplicado a W1 prístino; el rebuild de
verificación da hash idéntico al booteado).

## Ciclos de boot (6 de 10)

| # | Log | Comandos guest | Resultado observado | Fix aplicado |
|---|---|---|---|---|
| 0 | `qemu-baseline.log` | `pthread_test`, `clone3_direct` (W1 prístino) | `PTHREAD_CREATE_FAIL idx=0 rc=38`; `CLONE3_FAIL -38`; 3 líneas `[enosys]` (clone3/clone) | Baseline: CLONE_THREAD rechazado |
| 1 | `qemu-threads-1.log` | idem | `pthread_create rc=11`; `CLONE3_FAIL -12`; kernel: `CNode ... Destination not empty` | El fault-endpoint va al slot 0 del cnode hijo, no al 1: el CPtr de mint es el índice plano y `fault_ep` se resuelve con guard de 10 bits (`slot << 44`) |
| 2 | `qemu-threads-2.log` | idem | 1er hilo corre; 2do `pthread_create rc=11` (EAGAIN) | `mmap` anónimo no fijo pasa a **lazy** (demanda por VMFault) + `gmem_*` demand-mapea; el stack pthread de 8 MiB consumía 2048 caps de frame |
| 3 | `qemu-threads-3.log` | `pthread_test 200`, `clone3_direct` | `PTHREAD_OK 4 800`; `CLONE3_OK tid=104 ctid=104`; 0 ENOSYS | Validación con 4 hilos reales |
| 4 | `qemu-threads-4-full.log` | `pthread_test` (default), `clone3_direct` | `PTHREAD_OK 4 400000`; `CLONE3_OK tid=104 ctid=104`; 0 ENOSYS | Criterio completo |
| 5 | `qemu-threads-5-static-futex.log` | `pthread_test_static`, `futex_multi` | `PTHREAD_OK 4 400000`; `FUTEX_MULTI_OK 3` (3 parks + 3 wakes en la misma uaddr) | Path estático y futex multi-waiter |

Comando QEMU (generado por `src/drive_threads.py`, idéntico en todos los ciclos):

```
qemu-system-x86_64 \
  -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
  -smp 1 -display none -serial pty -monitor none -m size=3G \
  -kernel ".../kernel-x86_64-pc99" -initrd out/root-task.elf
```

Los logs son la salida serial completa (incluido el spam `Untyped Retype:
Insufficient memory` del kernel, presente también en boots W1 exitosos).

## Tabla error → fix (código)

| Síntoma | Causa raíz | Fix |
|---|---|---|
| `clone3`/`clone` → ENOSYS | whitelist sin `CLONE_THREAD` | `do_clone()`: whitelist de hilo + `plat_thread_create()` |
| `Destination not empty` al mintear el 2do fault-endpoint | CPtr MSB-first: mint con `depth=10` usa `cptr & 0x3ff`; `TCBConfigure` fija `cspace_root_data=10` (guard 10) y resuelve `fault_ep` como `(cptr >> 44) & 0x3ff`. El hilo principal vivía en slot 0 | mint en índice plano `slot`; `fault_ep = slot << 44`; principal en slot 0 |
| 2do `pthread_create` → EAGAIN | `mmap` anónimo mapeaba 1 frame por página: stack de 8 MiB = 2048 caps → `MAX_PAGES`/caps agotados | `mmap` anónimo no fijo lazy; `vm_demand_page` mapea al tocar; `gmem_read/write` demand-mapean huecos válidos |
| `join` bloqueado para siempre | `futex_wait` devolvía `-EINTR` y el hilo quedaba corriendo/esperando sin dormir | parking real: reply + `TCBSuspend`; `futex_wake`/`clear_child_tid` → `TCBResume`; re-check post-suspend cierra lost-wakeup |
| `gettid`/`set_tid_address`/TLS compartidos | estado por proceso | `struct thread` con tid, FS/GS, tid_addr; `arch_prctl` y `gettid` por hilo |

## Syscalls del inventario Firefox (estado)

| Syscall | Estado en este árbol | Límite |
|---|---|---|
| `clone3`/`clone` + `CLONE_THREAD` | **Real**: TCB nuevo, mismo VSpace, stack, TLS, TID padre/hijo, `CHILD_CLEARTID` | `exit_signal` ignorado; `execve` con varios hilos no los mata |
| `futex` WAIT/WAKE | **Real** (park/wake); 3 waiters probados | timeout, requeue, PI y robustos aproximados/no-op |
| `gettid`, `set_tid_address`, `tgkill`, `arch_prctl` FS/GS | Por hilo | entrega de señales sin handler real |
| `exit` / `exit_group` | Hilo vs proceso | wait4 sólo de procesos |
| `seccomp` (317), `prctl(PR_SET_SECCOMP)` | Devuelve 0 | **Sin BPF**: no hay aislamiento de sandbox |
| `prctl` | Opciones de Firefox con valores sensatos (`CAPBSET_READ=1`, GET writes, SET no-ops) | opciones desconocidas → EINVAL |
| `unshare` | 0 no-op | namespaces fingidos |
| `rseq` | Aceptado, struct zeroed | sin rseq por CPU |
| `pipe2` / `socketpair` | `pipe2` existente; `socketpair` = pipe unidireccional | `socket/connect/...` siguen ENOSYS |
| `getrandom` | PRNG determinista existente | no es CSPRNG |
| `mprotect` | No-op (RWX) | sin W^X |
| `mmap` anónimo | **Lazy** + demanda | `munmap` libera lo mapeado |

`[enosys]` en caminos ejercidos de los ciclos finales: **0**.

## Contra qué se midió

- Contexto: `evidence/final-vm3/firefox/RESULT.md` y
  `inventory/host-strace-syscall-counts.txt` (host, NO-seL4: `clone3` ×2 con
  `CLONE_THREAD|CLONE_VM|CLONE_SETTLS`, `futex` ×5, `seccomp` ×1, `prctl` ×16,
  `unshare` ×1, `pipe2` ×1).
- Este track no intenta Firefox completo (el primer bloqueo de `firefox-bin
  --version` es ld.so/libm en capa 1, ya documentado en final-vm3): entrega el
  soporte de threads/syscalls y el test pthread real; la integración ejecutará
  Firefox. No se genera GIF.

## Evidencia (hashes)

| Archivo | sha256 |
|---|---|
| `logs/qemu-baseline.log` | `5f4135fa8cab645ec81691f7ff96d0e1ec510c5a55cd69950d1025ba47d04389` |
| `logs/qemu-threads-1.log` | `7358b97b4cd2304a19bd3ce5f2cc3de02226bc5bceb87a4f57da2e8ee3bff1f3` |
| `logs/qemu-threads-2.log` | `f46329669ad13209991092dd22327dbf94acc0534c60acf3b4b3731fd583c1ac` |
| `logs/qemu-threads-3.log` | `432e6e6c0bd758cac5ae5647ff5d75a059eb239a403bf796afd7ef5593735b37` |
| `logs/qemu-threads-4-full.log` | `5633d7e2cb9a57463d9424ba59fb3eb4405d718a0f6506dd23a61f4472f6d48e` |
| `logs/qemu-threads-5-static-futex.log` | `a8452c5df746d14aa273037ff65759c1a0a0db9eacf8e119cd2a6af1205fb201` |
| `logs/build-patchcheck-final.log` | `bff54b391ed3be8273a74b4db6672c1444da399797eee15fcff6af11aef75d62` |
| `ff-threads.patch` | ver `hashes.txt` |

`ff-threads.patch` aplicado a W1 prístino (`patch -p1`): OK; árbol resultante
idéntico al de trabajo (`diff -r`: idéntico); build reproduce
`root-task.elf` sha256 `9f79c85c...` (el booteado).

## Repro

```sh
SB=/tmp/opencode/sel4-direct7/ff-threads
# 1) aplicar la entrega sobre W1 prístino
cp -a src/dynamic-loader/seL4-integration /tmp/w1
cd /tmp/w1 && patch -p1 < .../src/firefox-bringup/threads/ff-threads.patch
# 2) build (rootfs ya preparado en $SB/work/rootfs)
make ROOTFS=$SB/work/rootfs KERNEL=".../kernel-x86_64-pc99"
# 3) boot dirigido
KERNEL=".../kernel-x86_64-pc99" INITRD=out/root-task.elf BOOT_WAIT=30 CMD_TIMEOUT=600 \
CMDS='[("pthread_test","PTHREAD_OK|PTHREAD_CREATE_FAIL"),("clone3_direct","CLONE3_OK|CLONE3_FAIL")]' \
python3 src/drive_threads.py work/logs/boot.log
```
