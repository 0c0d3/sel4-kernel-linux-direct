# INTERFAZ F4 (dynamic loader) ↔ F2 (personality-dispatcher)

Estado al leer F2: `src/personality-dispatcher/` estaba **vacío** (verificado
2026-12-12, `ls -la` sin archivos). Este documento define por tanto la API
exacta que el loader necesita, para que la integración sea pegar-y-compilar
cuando F2 entregue. El núcleo (`dynamic_loader.{c,h}`) no depende de seL4:
todo lo específico entra por `dynld_ops_t`.

## 1. Contrato del loader (lo que F4 ya garantiza)

`dynld_load(ld, ops, opts, res)` (ver `dynamic_loader.h`):

- Parsea ELF64-LE x86_64 ET_EXEC/ET_DYN, carga **todos** los PT_LOAD del
  programa principal, del intérprete PT_INTERP y de la clausura DT_NEEDED
  (búsqueda embebida: `/lib/x86_64-linux-gnu`, `/usr/lib/x86_64-linux-gnu`,
  `/lib`, `/usr/lib`, `/lib64`, `""`; nombres con `/` se usan tal cual).
- Parsea PT_DYNAMIC completo y toda la tabla de relocaciones
  (DT_RELA **y** DT_JMPREL cuando está fuera de DT_RELA — caso real de
  libc.so.6 glibc 2.39), con tipos soportados:
  RELATIVE(8), GLOB_DAT(6), JUMP_SLOT(7), 64(1), COPY(5), PC32(2),
  PLT32(4), SIZE64(32), TLS_TPOFF64(18), IRELATIVE(37, solo in-process).
  DTPMOD64/DTPOFF64/TLSDESC(16/17/34) y cualquier otro tipo: se cuentan,
  se loguean y **cuentan como error** en modo SELF_RELOC.
- Modo `DYNL_MODE_LD_SO` (el de glibc/musl con PT_INTERP): no aplica
  relocaciones; ld.so las hace al arrancar (igual que execve). El loader
  sí exige que el *parseo* sea completo y que toda DT_NEEDED resuelva en
  el ramfs. En este modo devuelve `res->entry` = entry del **intérprete**.
- Modo `DYNL_MODE_SELF_RELOC`: aplica todo eager (JUMP_SLOT = eager
  binding) y monta TLS estático mínimo (template PT_TLS copiado, TP al
  final del bloque, `ops->set_fs`). Sin `set_fs` y con PT_TLS → error.
- Construye la pila Linux inicial: argc, argv[], envp[], auxv con
  AT_PHDR, AT_PHENT, AT_PHNUM, AT_PAGESZ(4096), AT_BASE (bias del
  intérprete), AT_FLAGS, AT_ENTRY, AT_UID/EUID/GID/EGID, AT_CLKTCK(100),
  AT_HWCAP(opcional), AT_SECURE, AT_RANDOM (16 bytes, `get_random`),
  AT_EXECFN, AT_NULL. `%rsp` 16-alineado.
- Nunca salta: devuelve `{entry, stack_top}`. Quien transfiere el control
  es la personality (en host: trampolín asm; en seL4: TCB_WriteRegisters).

## 2. Ops que la personality debe implementar sobre el VSpace hijo

```c
typedef struct dynld_ops {
    void *ctx;
    int (*read_file)(void*, const char *path, const unsigned char **buf,
                     size_t *len, void **owner);   /* ramfs embebido */
    void (*release_file)(void*, void *owner);      /* puede ser NULL */
    int (*reserve)(void*, uint64_t want, uint64_t size, int prot,
                   uint64_t *out);                  /* frames en hijo */
    int (*write_mem)(void*, uint64_t dst, const void *src, size_t len);
    int (*read_mem)(void*, uint64_t src, void *dst, size_t len);
    int (*protect)(void*, uint64_t addr, uint64_t size, int prot);
    int (*set_fs)(void*, uint64_t fsbase);          /* ver §4 */
    int (*get_random)(void*, unsigned char*, size_t);
    void (*log)(void*, const char *line);           /* serial del parent */
    uint32_t uid, gid, euid, egid; uint64_t hwcap; int secure;
} dynld_ops_t;
```

Notas de implementación seL4 (críticas):

- `reserve(want!=0)`: reservar frames con `vka_alloc_frame` y mapearlos en
  el VSpace **hijo** en `want` (con el patrón de proceso de
  `exec_personality.c`: `process_config_noelf` + CSpace/VSpace propios +
  `sel4utils_configure_process_custom`). `want==0` (ET_DYN): la personality
  mantiene un cursor de arena (p. ej. base `0x0000700000000000`, bump por
  objeto) y mapea ahí; el loader calcula el bias como `out - min_vaddr`.
- `read_mem/write_mem` remotos: mapear temporalmente el frame destino en
  el VSpace del parent (o usar el helper de copia entre vspaces de
  sel4utils si se fija versión), copiar, desmapear. Nunca asumir que el
  puntero guest es válido en el parent.
- `protect`: en seL4 los derechos de página son inmutables tras mapear;
  `protect` = desmapear rangos y remapear los mismos frames con los
  derechos nuevos (RX para texto, RW datos, R rodata). El loader ya pide
  prot por segmento tras copiar (páginas separadas con `-z separate-code`).
- `read_file`: tabla embebida generada en build (mismo patrón que
  `exec_payload.h`): entradas por path exacto
  `/hello_dyn`, `/lib64/ld-linux-x86-64.so.2`,
  `/lib/x86_64-linux-gnu/libc.so.6`, `/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2`.
  `/etc/ld.so.cache` es **opcional**: verificado en iter-5 que ld.so
  arranca sin cache (cae a los directorios trusted por defecto). Si
  `read_file` falla, devolver <0: el loader prueba el siguiente directorio
  de búsqueda y, si agota, falla con `DYNL_ERR_FILE_NOT_FOUND` (no simula).

## 3. Transferencia de control (spawn)

Tras `dynld_load()==DYNL_OK` la personality debe:

1. `seL4_TCB_WriteRegisters(child_tcb, IP|SP|FLAGS|GP, ...)` con
   IP=`res.entry`, SP=`res.stack_top`, GP[rdx]=0 (`rtld_fini=NULL`, igual
   que hace Linux execve), FLAGS con IF=1.
2. Reanudar el hilo hijo. El hijo entra a `_dl_start` (ld.so) o a `_start`
   del principal (SELF_RELOC) con la pila tal cual.

API sugerida que F2 expone a F4 (nombres libres, semántica fija):

```c
/* en personality-dispatcher: crea hijo, carga con dynld_load, arranca */
int linux_personality_spawn_dyn(const char *main_path_in_ramfs,
                                const char *const *argv,
                                const char *const *envp,
                                seL4_CPtr fault_ep,   /* endpoint de faults del hijo */
                                seL4_CPtr exit_ep);   /* MR0 = código de salida */
/* loop del parent: bloquea en fault_ep, emula UNA syscall/fault, reanuda.
   Devuelve 1 si el hijo terminó (exit_code), 0 si reanudó, <0 error. */
int linux_personality_service_one_fault(int *exit_code_out);
```

## 4. Dispatcher de syscalls Linux (lo que F2 debe servir)

El hijo ejecuta `syscall` (x86_64). En seL4 eso llega al parent como
**fault** en el fault endpoint del hijo (fault de syscall desconocido:
`rax`=número Linux, resto de registros en el mensaje de fault según la
codificación de seL4 x86_64). El dispatcher debe:

1. Leer registros del hijo (cap TCB del hijo en el CSpace del parent).
2. Ejecutar la llamada contra el ramfs/consola/heap del §5.
3. Escribir `rax` = resultado (o `-errno`, convención Linux `-4095..-1`).
4. Avanzar RIP en 2 (longitud de `syscall`) y reanudar.

VMFaults (fetch/datos): todos los PT_LOAD ya están mapeados por el
loader; un VMFault solo puede venir del crecimiento de heap/mmap del
guest (§5). Si el dispatcher no lo reconoce, debe responder el fault con
error y registrarlo — nunca reanudar en loop.

Superficie mínima verificada contra el arranque real de
`ld-linux-x86-64.so.2` + `hello_dyn` (glibc 2.39, Ubuntu 24.04):

| Nr | Nombre | Semántica mínima para hello |
|----|--------|------------------------------|
| 0/1 | read/write | fd 1 → serial/log del parent (banner observable); fd 0 → EOF |
| 2/257 | open/openat | buscar en ramfs por path (§2); dirfd AT_FDCWD o fd de dir |
| 3 | close | ok |
| 5/262 | fstat/newfstatat | st_mode/size del ramfs; `/proc/self/exe` → ENXIO vale |
| 8/17 | lseek/pread64 | sobre fds del ramfs |
| 9 | mmap | heap del guest (§5); MAP_FIXED sobre heap; anon/file |
| 10/11 | mprotect/munmap | sobre heap del guest (ld.so protege RELRO) |
| 12 | brk | heap del guest (puede devolver ENOMEM: ld.so cae a mmap) |
| 13/14/15 | rt_sigaction/rt_sigprocmask/rt_sigreturn | almacenar máscara; rt_sigreturn → error usado solo si hay señal |
| 21/89/22 | access/readlink/pipe | `/proc/self/exe` → path de argv[0] o error; pipe → ENOSYS/ENFILE |
| 25/28 | mremap/madvise | ENOSYS/EINVAL aceptable para hello (ld.so lo tolera) |
| 35 | nanosleep | devolver 0 (o dormir vía timer seL4) |
| 56/57/59 | clone/fork/execve | **ENOSYS** en este alcance (hello es single-process); loguear como bloqueo si F5/F6 los necesitan |
| 60/231 | exit/exit_group | terminar: enviar código por exit_ep, suspender hijo (meta observable) |
| 61/62 | wait4/kill | ENOSYS |
| 63 | uname | rellenar `utsname` Linux 5.x `x86_64` (glibc decide features por versión) |
| 72 | fcntl | F_GETFD/F_SETFD básicos; resto EINVAL |
| 78/79/80 | getcwd/getppid/getpgrp | getcwd → "/"; resto 1 |
| 99 | sysinfo | 1 cpu, RAM del guest heap |
| 102/104/105/106/107/108 | getuid/getgid/getpid... | uid/gid del spawn; getpid → 1 |
| 158 | arch_prctl | **SET_FS (0x1002)**: guardar fsbase y aplicarlo al TCB hijo (registro FS base x86_64) o vía TCB_WriteRegisters; ARCH_GET_FS/SET_GS análogos |
| 186/218/273 | gettid/set_tid_address/set_robust_list | gettid→1; guardar punteros, devolver 0 |
| 202 | futex | FUTEX_WAIT→ETIMEDOUT/ENOSYS dejaría a ld.so colgado si lo usa en init: hello no lo usa en arranque; implementar WAIT/WAKE mínimo sobre heap si bloquea |
| 204 | sched_getaffinity | máscara de 1 CPU |
| 228 | clock_gettime | CLOCK_MONOTONIC/REALTIME desde timer seL4 (o contador) |
| 302 | prlimit64 | devolver límites anchos (RLIMIT_STACK = stack_size del loader) |
| 304/305 | set_robust_list/rseq(334) | rseq → **ENOSYS** es tolerado por glibc (desactiva rseq); set_robust_list → 0 |
| 318 | getrandom | rellenar desde entropía del parent |

Todo lo no listado: `-ENOSYS` y **log con número** (cuenta como bloqueo
explícito en RESULT, jamás éxito fingido).

## 5. Heap del guest (mmap/brk del dispatcher)

- Reservar en el VSpace hijo una región de heap disjunta de todo lo que
  mapeó el loader (los biases quedan en `dynld_obj_t.bias[]`; la pila está
  en `res.stack_top`). Región sugerida: 256 MiB bajo la pila o sobre el
  último objeto, alineada a página, anotada en el contexto del dispatcher.
- Los frames los aporta el parent (pool vka) y se mapean bajo demanda en
  `mmap` (no en VMFault, más simple y suficiente para ld.so).
- `brk` sobre el mismo heap: mantener `brk_cur`; ENOMEM si excede.

## 6. Criterio de aceptación conjunto F2+F4

Boot QEMU seL4 (kernel prístino + imagen con la personality): el serial
muestra `[dynld] RESULT entry=...` y luego el banner de `hello_dyn`
(`hello from dynamic glibc binary...`), y el parent observa exit code
42 (=`return 42` de hello) por exit_ep. Hasta que F2 entregue §4, ese
último paso está bloqueado a propósito (ver RESULT.md, iter-1/iter-6).

## 7. Archivos

- `dynamic_loader.{c,h}` — núcleo portable (F4, este directorio).
- `sel4test_personality_dyn.c` — adaptador sel4test de referencia contra
  esta interfaz (**no compilado**: no hay workspace sel4test en el host;
  reproducir el patrón de creación de proceso de `exec_personality.c`).
- `loader_host.c` / `loader_test.c` — harness host/scaffold nostdlib y
  tests unitarios que sí se compilan y corren hoy (`make test`, `make run`).
