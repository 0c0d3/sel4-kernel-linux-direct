# ff-threads — hilos Linux reales (CLONE_THREAD) sobre la personality seL4

Base: W1 (`src/dynamic-loader/seL4-integration/`) sin cambios de F4/F2 kernel.
Este track agrega **un TCB seL4 por hilo Linux** dentro del mismo VSpace del
proceso, con TLS por hilo, `futex` con estacionamiento real y los syscalls que
Firefox ejerce antes de `--version` (seccomp/prctl/rseq/... aproximados).

Kernel seL4 **prístino**:
`sel4-linux-integration/first-build/kernel-x86_64-pc99`
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.

## Diseño

- `struct proc` sigue siendo el **proceso**: VSpace/PML4, registro de páginas,
  tabla de fds, brk, cursor mmap, señales, cwd.
- `struct thread` (nuevo, `MAX_THREADS=48`) es el **hilo**: su TCB, su slot de
  fault-endpoint con badge, su FS/GS base, su `clear_child_tid`, sus últimos
  registros. El hilo principal conserva `tid == pid`.
- El fault loop resuelve el hilo por el **badge** del fault endpoint
  (`plat_thread_by_tid(badge)`) y de ahí el proceso; escribe registros en el
  TCB del hilo que falló (no en el del proceso).
- `clone`/`clone3` con `CLONE_THREAD` crea un TCB nuevo en el **mismo**
  CSpace/VSpace (mismo cnode, PML4, IPC buffer, páginas, fds), configura
  prioridad, setea `FS` desde `tls` si viene `CLONE_SETTLS`, arranca el hijo con
  `rax=0`, `rip=rip_del_int+2`, `rsp=stack+stack_size`, y devuelve el TID al
  padre (escribe `parent_tid`/`child_tid` según flags).
- `futex`: `FUTEX_WAIT*` con valor coincidente **estaciona** el hilo. El
  dispatcher responde el syscall (wakeup espurio legal) y luego `TCBSuspend`
  del TCB; `FUTEX_WAKE*` y el `clear_child_tid` del exit hacen `TCBResume`.
  Se re-chequea la palabra tras suspender para cerrar la ventana de lost-wakeup.
- `gettid`, `set_tid_address`, `tgkill` y `arch_prctl(SET/GET_FS|GS)` son por
  hilo. `exit` (60) termina sólo el hilo si quedan vivos; `exit_group` (231)
  termina el proceso.
- `mmap` anónimo no fijo es **lazy**: reserva VA y las páginas se mapean por
  `VMFault` bajo demanda (`vm_demand_page`). Sin esto, un stack pthread de
  8 MiB consumía 2048 caps de frame y el segundo `pthread_create` fallaba con
  `EAGAIN`. `gmem_read/gmem_write` también demand-mapean huecos de regiones
  válidas.

## Límites honestos (documentados, no ocultos)

| Tema | Estado |
|---|---|
| `futex` timeout | **No implementado**: un `FUTEX_WAIT` con valor coincidente se estaciona sin timeout (los tests no usan timeouts). |
| `FUTEX_REQUEUE`/`CMP_REQUEUE`/`WAKE_OP` | Aproximación no-op (0); condvars con broadcast pueden no despertar correctamente. |
| `FUTEX_LOCK_PI` y robustos | Aproximados; no hay herencia de prioridad ni cleanup robusto. |
| `CLONE_*` de hilos | Whitelist: VM, FS, FILES, SIGHAND, THREAD, SYSVSEM, SETTLS, PARENT_SETTID, CHILD_CLEARTID, CHILD_SETTID. Otros flags → ENOSYS. `exit_signal` se ignora. |
| `execve` con más de un hilo | No mata los otros hilos (limitación); el uso actual es desde el hilo principal. |
| Señales | Modelo previo (sin entrega real de handlers); un VMFault/UserException en un hilo mata el proceso por default (SIGSEGV). |
| `seccomp(2)` / `prctl(PR_SET_SECCOMP)` | Devuelven 0 **sin instalar filtro BPF**; no hay aislamiento de sandbox. |
| `socketpair(2)` | Aproximado a un pipe unidireccional (fd[0] lee, fd[1] escribe). `socket/connect/...` siguen ENOSYS. |
| `rseq` | Registro aceptado y struct zeroed; no hay rseq real por CPU. |
| `prctl` | Opciones conocidas de Firefox con valores sensatos (`PR_CAPBSET_READ=1`, GET writes 0/50000, SET no-ops); opciones desconocidas ≤ lo listado devuelven 0; resto EINVAL. |
| `unshare` | No-op 0 (namespaces fingidos, como en W1). |
| `mprotect` | No-op: todas las páginas guest son RWX. |

## Archivos

| Archivo | Cambio |
|---|---|
| `src/syscall_core.h` | `struct thread`, `MAX_THREADS`, `ACT_THREAD_EXIT`, firmas con hilo, helpers de futex/exit. |
| `src/root_main.c` | tabla de hilos, TCB por hilo en el fault loop, `plat_thread_create`, parking futex, exit por hilo/grupo, teardown multi-TCB, mmap lazy + gmem demand. |
| `src/syscall_core.c` | `clone/clone3` con CLONE_THREAD, `gettid`/`set_tid_address`/`arch_prctl`/`tgkill` por hilo, `futex` con parking, `do_exit` hilo vs grupo, `prctl` extendido, `seccomp` stub, `socketpair` pipe. |
| `src/gen_ramfs.py` | embebe los tests de hilos (`pthread_test`, `pthread_test_static`, `clone3_direct`, `futex_multi`). |
| `src/drive_threads.py` | driver por marcadores (espera patrones, timeouts por comando). |
| `guest/pthread_test.c` | 4 hilos con mutex → `PTHREAD_OK 4 400000` (argv[1] opcional para runs cortos). |
| `guest/clone3_direct.c` | `clone3(CLONE_THREAD\|...)` crudo, estático. |
| `guest/futex_multi.c` | 3 waiters crudos en la misma palabra + wake; `FUTEX_MULTI_OK 3`. |
| `prepare_rootfs.sh` | compila los tests nuevos al rootfs. |

## Build y ejecución

```sh
# rootfs de trabajo (B1 + guests dinámicos + glibc + tests de hilos)
SB=$PWD                    # copia del árbol con work/rootfs ya preparado
make ROOTFS=$SB/work/rootfs \
  KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"

KERNEL=".../kernel-x86_64-pc99" INITRD=out/root-task.elf \
BOOT_WAIT=30 CMD_TIMEOUT=600 \
CMDS='[("pthread_test","PTHREAD_OK|PTHREAD_CREATE_FAIL"),("clone3_direct","CLONE3_OK|CLONE3_FAIL")]' \
python3 src/drive_threads.py work/logs/boot.log
```

Salidas esperadas (evidencia real en `evidence/final-vm4/threads/`):

```
PTHREAD_OK 4 400000
CLONE3_OK tid=104 ctid=104
PTHREAD_OK 4 400000        (pthread_test_static)
FUTEX_MULTI_OK 3
```
