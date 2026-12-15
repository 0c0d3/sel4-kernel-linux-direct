# SUPERVISOR-REPORT — Auditoría F2 (dispatcher Linux + spawn guest / seL4)

- **Auditoría (solo lectura):** 2026-12-12 11:15–11:17 −03:00. Sin builds ni boots propios, sin sudo, sin tocar código/artefactos de F2. Única escritura: este informe.
- **Sandbox F2:** `/tmp/opencode/sel4-direct3/dispatcher`
- **Destino exigido:** `sel4-kernel-linux-direct/src/personality-dispatcher/` + `evidence/final-vm/`
- **Criterio corregido:** dispatcher COMPLETO boot→shell funcional (`init` → `/bin/sh` BusyBox; `hello/uname/id/pwd/ls/cat/echo/clear/exit`; cero ENOSYS en esos caminos), iterando boot→error→fix.

## Veredicto corto

**F2 NO está detenido en seco: está vivo e iterando (~1 boot/min), pero está estancado en un loop técnico viejo.** Lleva 74 boots y las últimas ~46 terminan igual: el guest `/init` es spawneado/cargado, ejecuta solo el preámbulo de startup de glibc (~6–9 syscalls) y muere por `VMFault addr=0x14` antes de llegar a `main` de BusyBox, al shell, o a cualquier comando del criterio. **Entrega en destino: 0 archivos.** No se recomienda matarlo/interrumpirlo ahora (está en medio de una edición), sí enviarle ya una pregunta concreta + exigir checkpoint WIP (ver §6).

## 1. Estado en disco y última actividad

### Última actividad (hora)

| Momento | Evidencia |
|---|---|
| 11:15:03 | `out/boot72.log` (12 023 B) |
| 11:15:32 | `src/root_main.c` editado (61 209 B en ese momento) |
| 11:15:47–11:15:51 | **QEMU de F2 vivo capturado en `ps`**: PID 1460118, `etime 00:14–00:18`, `timeout -k 5 20 qemu-system-x86_64 … -kernel …/kernel-x86_64-pc99 -initrd …/out/root-task.elf > out/boot73.log`; el `cmd` del padre muestra la edición previa (`0x60 → 0x400`, "range widened") + `make -j4` |
| 11:15:53 | `out/boot73.log` (12 038 B) + `out/root-task.elf` + `MANIFEST.txt` regenerados |
| 11:16:35 | `src/root_main.c` editado de nuevo (→ 62 356 B, 1 257 líneas) **durante esta auditoría** |
| 11:16:58 | **Boot 74 en curso**: bash `make …; timeout -k 5 25 qemu-system-x86_64 … > out/boot74.log`, QEMU PID 1460702 `etime 00:07` |

Es decir: hay huecos de ~20–60 s sin proceso (pensando/editando entre iteraciones, por eso un `ps` puntual a las 11:15:15 no mostró nada), pero la cadena edición→`make`→QEMU→log es continua. **No es un agente muerto; es un agente en loop.**

### Sandbox `/tmp/opencode/sel4-direct3/dispatcher` — presente

```
Makefile                       09:17  1 793 B   (41 líneas; kernel prebuildeado sel4-linux-integration/first-build/kernel-x86_64-pc99, ramfs /tmp/opencode/sel4-direct/userspace/rootfs)
src/root_main.c                11:16:35  62 356 B  1 257 líneas   ← editado en continuo (spawn seL4, fault loop, plat_fork/plat_exec)
src/syscall_core.c             10:53:40  94 718 B  1 967 líneas   ← SIN tocar desde 10:53 (los boots 52–74 ya no lo ejercitan más allá del startup)
src/syscall_core.h             09:49    6 354 B
src/syscall_names.h            09:14   10 053 B   (tabla de nombres, 462 slots)
src/gen_ramfs.py, src/linker.ld
build/ramfs_data.h             16 591 742 B (ramfs embebido)
build/root_main.o, build/syscall_core.o
out/root-task.elf              11:15  5 177 728 B (regenerado cada iteración)
out/MANIFEST.txt               11:15  701 B (SOLO en sandbox; sha256 del elf + del kernel)
out/boot1.log … boot73.log     74 logs de boot al conteo de las 11:16:58 (boot74 en curso), ~1/min desde las 09:19
out/boot31-hello.log           intento con /bin/hello en vez de /init (10:25)
work/                          copias sueltas (cnode.c, x64-vspace.c, host_harness, strace-*.txt) — no es entrega
```

`find … -printf '%T@ %p' | sort -n | tail -5` (11:16): `root_main.c 11:16:35` > `root-task.elf/MANIFEST.txt 11:15:33` > `boot73.log 11:15:53`. Todo el trabajo vive **solo en el sandbox**.

### Destino exigido — ausente (0 archivos)

| Carpeta | Estado `stat` |
|---|---|
| `src/personality-dispatcher/` | **Vacía.** Creada 08:46:23, jamás escrita (mtime = creación). |
| `evidence/final-vm/` | **Vacía** salvo este informe. Creada 08:46:23, jamás escrita por F2. |

Ausentes en ambas: fuentes (`root_main.c`, `syscall_core.c`, `Makefile`), ELF, `MANIFEST.txt`, `iter-*.log`, `enosys-report.txt` (o equivalente), cualquier log QEMU. F2 **nunca copió nada a destino** — si su sesión se pierde, se pierde el 100 % del trabajo salvo el sandbox en `/tmp`. Buscado también en sandbox: no existe ningún `*enosys*`, `*iter*` ni `*report*` como archivo.

## 2. Actividad viva

- A las 11:15:47 y 11:16:58 sí había QEMU/make de F2 corriendo (etime de segundos, porque usa `timeout -k 5 20/25` por boot). A las 11:15:15 y 11:16:17 no: estaba entre iteraciones.
- Cadencia reciente: boot67 11:10 → boot68 11:11 → boot69 11:12 → boot70 11:12 → boot71 11:14 → boot72 11:15 → boot73 11:15 → boot74 11:16. **~1 boot/min, sostenido.**
- Conclusión: **vivo, no colgado ni esperando I/O externa.** El problema no es inactividad, es falta de progreso (ver §4).

## 3. Cobertura real de código (estática, en sandbox)

Método: `grep 'case N:'` + lectura de cuerpos en `src/syscall_core.c` (1967 líneas) y `root_main.c`.

- **175 `case` únicos** en el `switch (nr)` de `syscall_dispatch()` de un universo de 462 (`syscall_names.h`).
- **Stubs puros `-ENOSYS` (8 números):** `15 rt_sigreturn`, `78 getdents` (viejo), `205 set_thread_area`, `211 get_thread_area`, `275 splice`, `276 tee`, `277 sync_file_range`, `278 vmsplice`. Todos vía `enosys_ret()` (L1963 `default:` también devuelve ENOSYS: los otros ~287 números no listados caen ahí).
- **ENOSYS condicionales dentro de casos "implementados":** `clone/clone3` con flags fuera de la máscara permitida (L1098–1101, 1114–1116; y en `root_main.c` L906 `plat_fork`: `child_stack != 0 → return -38`), `futex` ops no contempladas (L1689), `fcntl` cmds no contempladas (L1235), `mremap` que crece sin `MREMAP_MAYMOVE` (L996).
- **Triviales `return 0`** (no-op deliberado o mínima): `109 setpgid`, `116 setgroups`, `162 sync`, `187 readahead`, `203 sched_setaffinity`, `221 fadvise64`, familia `chown` "existence-checked no-op", etc. (`24 sched_yield` sí hace `plat_yield()`).
- **`enosys_ret`/`enosys_dump` existen en código** (L66–92, contador + log `[enosys]`/`[enosys-report]`), pero **en 74 logs esas líneas aparecen 0 veces** y **no hay `enosys-report.txt`**: nunca llegó a un punto donde el dump se ejecute/registre.

**Implementadas con cuerpo sustantivo para el criterio** (presentes como `case`, pendientes de probar): `0 read`, `1 write`, `2 open`, `257 openat` (`do_openat`), `9 mmap`, `12 brk`, `56/57/58 clone/fork/vfork` + `435 clone3`, `59 execve`/`322 execveat`, `61 wait4`, `60/231 exit/exit_group`, `202 futex` (parcial), `16 ioctl` (parcial: TCGETS→`-ENOTTY`, FIONREAD…), `213/291 epoll_create(1)`, `232/233/281 epoll_wait/ctl/pwait`, `7/271 poll/ppoll`, `23/270 select/pselect6`, `217 getdents64`, `262 newfstatat`, `267 readlinkat`, `63 uname`, `79 getcwd`, `80 chdir`, `39 getpid`, `102/104 getuid/getgid`, `186 gettid`.

**Faltantes evidentes vs criterio:** como `case`, ninguno de los críticos (`openat/mmap/clone/execve/wait4/futex/ioctl/epoll`) falta. El faltante real es dinámico, no estático: **ninguno de esos nr se ve jamás en los logs de boot** (ver §4). Fuera del subconjunto shell, todo el resto (red, sockets, io_uring, etc.) cae en `default → -ENOSYS`, aceptable para el criterio si el shell funcionara.

## 4. Evidencia de boot: hasta dónde llegó de verdad

Búsqueda en los 74 logs (`Run /init`, prompt, comandos, ENOSYS-report):

| Hito | Resultado |
|---|---|
| Guest spawneado sobre seL4 (`[disp] load_elf pid=1 … verify OK`) | ✅ desde boot16–18 (09:32 aprox.) |
| `[disp] started /init pid=1 WriteRegisters err=0` | ✅ en **55 boots** |
| `Run /init` (salida del propio guest) | ❌ **0 veces** |
| Prompt `/ #` | ❌ **0 veces** |
| `BusyBox` (banner/salida del guest) | ❌ **0 veces** |
| Respuestas a `hello/uname/id/pwd/ls/cat/echo/clear/exit` | ❌ **0** (la única mención de "hello" es el nombre `/bin/hello` en `boot31-hello.log`, que también murió) |
| `[enosys-report]` / lista ENOSYS por iteración | ❌ **0 líneas en logs; no existe archivo** |
| `pid=1 killed by VMFault` | ❌ en **46 boots** (y contando) |

**Syscall nr realmente vistos en logs en toda la historia** (solo 11 válidos): `12 brk`, `158 arch_prctl`, `218 set_tid_address`, `273 set_robust_list`, `334 rseq`, `302 prlimit64`, y esporádicos `267 readlinkat`, `318 getrandom`, `165 mount`, `5 fstat` (boot31, con `/bin/hello`), `0 read` (boot24). Nunca: `openat`, `mmap`, `write` a un shell, `execve` de un segundo programa, `clone`, `wait4`, `futex`, `epoll_*`. Es decir, **el dispatcher nunca fue ejercitado más allá del preámbulo de startup de glibc**; `syscall_core.c` (tocado por última vez 10:53) lleva ~20 boots sin poder probarse.

Línea de tiempo:

- **boot1–17 (09:19–09:56):** FATAL en creación de objetos/carga (`alloc endpoint`, `create init objects`, `exec load err=4294967284`). Todavía no spawnea.
- **boot18 (09:57):** primer `[disp] started /init`.
- **boot24–25 (10:09):** debugging del dispatch: boot25 es un loop de ~248 syscalls con nr basura (`18446744073709551578`, ret `-38`).
- **boot26 (10:10):** primera secuencia limpia: `brk → arch_prctl → set_tid_address → set_robust_list → rseq → prlimit64`.
- **boot27 (10:11) → boot73 (11:15):** **mismo final en casi todos**: esa secuencia (+ a veces `readlinkat/getrandom` o `mount`) y `pid=1 killed by VMFault addr=14`. El "mejor" caso reciente es boot60 (11:03), que llegó un paso más (`302 prlimit64 → 165 mount`) y murió igual. Los boots 66–74 incluso registran menos progreso (solo `rsp_scan nr=334`): F2 está experimentando con la recuperación del nr/RIP tras la fault (`root_main.c`, p. ej. ensanchar la búsqueda PLT/GOT de `0x60` a `0x400` a las 11:15:32) sin superar el punto de boot60.

### Último error / bloqueo textual (boot73, el último cerrado al auditar)

```
[disp] started /init pid=1 WriteRegisters err=0
[disp] entering fault loop pid1 exists, next_pid=2
[disp] at273 rsp=27fffde0 [rsp]=404964
[disp] rsp_scan nr=334 rsp-slot val=404964 wrapper=42cf40
[disp] VMFault pid=1 ip=0 addr=14 prefetch=4378718 fsr=27fffde0 regmr=[1 1 0 4] buf=[0 14 42d05e 27fffde0 246 0 4bcca0 c00000] exe=/init
[disp] VMFault TCBread err=0 rip=1 rsp=27fffe50 rax=cc0 … rdi=4bcca0 … fs=4bc380
[disp] pid=1 killed by VMFault addr=14
qemu-system-x86_64: terminating on signal 15 from pid … (timeout)
```

(Carácter común en boot27–73: `addr=0x14` —dereferencia de puntero ~nulo `+0x14`—, con `ip=0/1` o RIP corrupto tipo `43c5d6`, `rax=cc0`.) Síntoma secundario previo al spawn, en cada boot: ~28× `Untyped Retype: Insufficient memory (1 * 4096 bytes needed, 0 bytes available)` del kernel seL4.

## 5. Diagnóstico

- **Actividad vs estancamiento:** actividad reciente **sí** (edición 11:16:35, boot74 en curso 11:16:58); progreso **no**: ~46 boots con el mismo `VMFault addr=0x14` desde boot27 (10:11), >1 hora de loop sin superar la secuencia de startup. `syscall_core.c` intacto desde 10:53 ⇒ el cuello de botella ya no es "agregar syscalls".
- **Bloqueo probable (interno a F2, en `root_main.c`):** el manejo de faults del guest al arrancar: tras las primeras syscalls de glibc (`rseq`/`prlimit64`…), el guest cae con RIP≈0/1 o dirección `0x14` y el fault loop **mata al pid 1 incondicionalmente** (`root_main.c` L1192) en vez de demand-paging o reanudar con el RIP/RSP correctos post-syscall. Que F2 esté raspando la pila buscando return-addresses/`rsp_scan` y ensanchando rangos PLT sugiere que sospecha del resume tras `UnknownSyscall` (RIP tras `syscall`, registro de `rseq`…). Hipótesis a confirmar por él — esta auditoría no ejecuta nada.
- **No es dependencia externa:** usa kernel prebuildeado (`sel4-linux-integration/first-build/kernel-x86_64-pc99`, en `Makefile`/`MANIFEST.txt`) y ramfs existente (`/init` estático de 751 624 B en `/tmp/opencode/sel4-direct/userspace/rootfs`). Sin evidencia de necesitar workspace sel4test (F4/F5), ni decisión del usuario, ni sudo. Lo que le falta es destrabar su propio fault/resume o pedir revisión de esa zona.

## 6. Estimación de avance y recomendación

**Avance honesto contra el criterio completo: ~15–25 % efectivo** (≈20 %).

- Spawn seL4 + carga ELF de `/init` + primeras syscalls de startup: logrado (eso es el ~20 %).
- Código de dispatcher escrito en sandbox: 175 nr con `case`, 8 stubs puros ENOSYS — pero **cero ejercitado** más allá de `brk/arch_prctl/set_tid_address/set_robust_list/rseq/prlimit64`. Cobertura estática ≈35 % de la tabla de 462; cobertura *probada en boot*: 11 nr.
- Boot→shell, prompt `/ #`, los 9 comandos, cero ENOSYS en esos caminos: **0 % probado**.
- Entrega en `src/personality-dispatcher/` + `evidence/final-vm/`: **0 %** (ambas vacías).

**Recomendación: dejarlo seguir, pero YA con pregunta concreta + checkpoint obligatorio; intervenir solo si no despega.**

1. **No interrumpirlo en seco ahora:** está a mitad de iteración (boot74 en vuelo, edición 11:16:35). Cortarlo perdería contexto (aunque todo está en disco en el sandbox).
2. **Enviarle de inmediato:**
   - P1 (raíz): «¿Cuál es tu hipótesis raíz del `VMFault addr=0x14 ip=0/1` tras `rseq/prlimit64` (boot27–73), y qué evidencia la distingue de un bug de resume post-`syscall` (RIP/RSP) vs demand-paging/`fs_base` vs corrupción por `rseq`? ¿Por qué el fault loop mata al pid 1 en vez de reanudar?»
   - P2 (regresión): «boot60 llegó a `mount` (nr165) y boot66–73 ni eso (solo `rsp_scan nr=334`): ¿qué diff de `root_main.c` separó boot60 de boot73? Vuelve a ese punto como baseline.»
   - P3 (checkpoint): «Copia AHORA a destino un WIP aunque no bootee: fuentes actuales → `src/personality-dispatcher/`, `boot60.log`+`boot73.log`+`MANIFEST.txt` → `evidence/final-vm/`, y deja constancia de 46× `VMFault addr=14` como bloqueo actual.»
3. **Límite sugerido:** si en los próximos ~10 boots no supera la secuencia de boot60 (llegar a `openat`/`write` de `/init`), escalar: que la sesión principal revise con él la zona de fault/resume de `root_main.c` (~L1160–1197) en vez de seguir girando. No parece necesitar nada de F4/F5 ni decisión del usuario.

---
*Auditoría de solo lectura sobre `/tmp/opencode/sel4-direct3/dispatcher` y las carpetas destino, 2026-12-12 11:15–11:17 −03:00. F2 seguía activamente iterando (boot74 en curso al cierre) mientras se escribía este informe.*
