# RESULT — FIREFOX-PROBE: ¿corre Firefox sobre seL4+personality hoy?

## Veredicto (sin vueltas)

**NO. Firefox no corre sobre seL4+personality hoy — ni siquiera `firefox --version`.**

El intento real ejecutado en esta tarea (binario dinámico real del host copiado a un rootfs en sandbox, dispatcher F2 + loader dinámico W1/F4, kernel seL4 prístino, QEMU) muere en el **primer bloqueo terminal**:

```
/usr/lib/firefox/firefox-bin: error while loading shared libraries: libm.so.6: failed to map segment from shared object
[disp] pid=4 exit_group(127) exe=/usr/lib/firefox/firefox-bin
status_ffbin=127
```

Es un fallo limpio de **ld.so en runtime dentro del guest** (no un crash: en todo el boot final hay **0 `[enosys]`, 0 VMFault, 0 UserException**), al mapear un segmento de `libm.so.6` después de que el preload F4 ya había cargado las 8 objetos sin error. El mismo bloqueo, con el mismo mensaje, se reproduce por la segunda vía (`/usr/lib/firefox/firefox` stub → `execv firefox-bin`, pid 5, `status_ffstub=127`).

Ningún texto `Mozilla Firefox 162.0` apareció en el guest. Ese texto solo se obtuvo en el **host (NO-seL4)**, como control.

## Evidencia visual del intento real (GIF)

- **GIF:** `evidence/final-vm3/firefox/firefox-attempt.gif`
  - `file`: `GIF image data, version 89a, 973 x 512`, tamaño **3 587 151 bytes**
  - **sha256: `2e2c41831ed98c706b3c63a2651bd9e494326390aea3a1c941f45cd2256198b8`**
  - Generado con el pipeline del proyecto `scripts/make-terminal-gif.py --lines 1:66`
    desde `firefox-attempt-excerpt.log` (66 líneas), título en el GIF:
    *"Intento Firefox sobre seL4 - 1er bloqueo: libm.so.6 failed to map segment (exit 127)"*.
  - El excerpt proviene **solo** del boot real de esta tarea
    (`qemu-attemptA2.log`, abajo). No contiene logs de Linux bzImage, sel4test ni de otras rutas.
    Filtrado declarado: se quitaron únicamente las líneas de spam del kernel
    `Untyped Retype: Insufficient memory` (40 963 en el crudo) y el polling
    `[disp] sc pid=1/2 nr=61` (wait4). El resto es texto verbatim, en orden, sin inventar
    líneas salvo dos notas prefijadas `[excerpt-note]`. El log crudo completo está al lado
    del GIF para contrastar.
- **Log crudo completo del boot:** `evidence/final-vm3/firefox/qemu-attemptA2.log`
  (8 325 569 bytes, sha256 `fcbcc793ddffbe879a733817fcd09a4ab7e2cbe45ad0806bf85d2b7fd1b87c65`).
- **Excerpt usado para el GIF:** `evidence/final-vm3/firefox/firefox-attempt-excerpt.log`
  (sha256 `424585a22625e1138f699e7ceabac986a60bcb56b3dd7de807bd30646ee60c32`).

## 1. Inventario (host ya instalado, sin descargas ni sudo)

| Ítem | Dato |
|---|---|
| `which firefox` | `/usr/bin/firefox` (script sh de 168 B que hace `exec /usr/lib/firefox/firefox "$@"`) |
| `/usr/lib/firefox/firefox` (stub) | ELF x86-64 ET_EXEC dinámico, PT_INTERP `/lib64/ld-linux-x86-64.so.2`, 5 520 B; NEEDED: `libpthread.so.0`, `libc.so.6`. Lee `/proc/self/exe`, agrega `-bin` y hace `execv` a `firefox-bin` |
| `/usr/lib/firefox/firefox-bin` | ELF x86-64 **ET_DYN (PIE)**, PT_INTERP `/lib64/ld-linux-x86-64.so.2`, 659 768 B, entry `0x62db8`, `BIND_NOW` |
| NEEDED directo de `firefox-bin` | **7**: `libdl.so.2`, `libstdc++.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libpthread.so.0`, `libc.so.6`, `ld-linux-x86-64.so.2` |
| Clausura `ldd firefox-bin` | 8 objetos incl. main+interp (los 7 de arriba; `libstdc++` trae `libm/libc/ld/libgcc_s`, etc.) — total ≈5,9 MiB en disco |
| `libxul.so` | **191 973 944 B (≈184 MiB)**, ET_DYN, span LOAD hasta `0xb7bc900` (≈183,7 MiB). **49 DT_NEEDED directos** |
| Clausura `ldd libxul.so` (con `LD_LIBRARY_PATH=/usr/lib/firefox`) | **89 librerías distintas** (≈47,5 MiB de dependencias **sin contar** el propio `libxul.so`): las de Mozilla (`libnss3.so`, `libnspr4.so`, `libgkcodecs.so`, `libmozsqlite3.so`, `libmozsandbox.so`, `libmozgtk.so`, `libmozwayland.so`, …) + `libgtk-3.so.0`, `libgdk-3.so.0`, `libdbus-1.so.3`, `libasound.so.2`, `libX11.so.6` y familia X11/XCB, `libwayland-client/cursor/egl`, `libfreetype/fontconfig/pango/cairo`, `libstdc++`, etc. |
| `/usr/lib/firefox` total | **335 MiB** (`libxul.so` 184 MiB + `omni.ja` ≈48 MiB + moz libs + browser/, fonts/, etc.) |
| Host `--version` (control **NO-seL4**) | `Mozilla Firefox 162.0`, exit 0. Bajo `strace` (host, NO-seL4) abre **todo** `libxul.so` y su clausura vía `dependentlibs.list` + dlopen, aunque es `--version` |

Dependencias críticas para `--version`, tal como las ejerce el host (strace en host, NO-seL4,
`inventory/host-strace-version.txt` en sandbox): el proceso hace 3 `execve`
(`/usr/bin/firefox` → stub → `firefox-bin`), abre `dependentlibs.list`, dlopen-ea uno por uno
`libnspr4/libplc4/libplds4/libmozsandbox/libgkcodecs/liblgpllibs/libnss3/.../libxul.so` y deps de
sistema (`libgtk-3`, `libdbus-1`, `libasound`, wayland/X11), y **crea threads con
`clone3(CLONE_THREAD|CLONE_VM|CLONE_SETTLS|...)` dos veces** (líneas 200 y 1177 del strace,
antes y después de cargar libxul) más un `clone(CLONE_NEWUSER)` de sondeo de sandbox.
Syscalls distintos en host `--version`: 46 (`mmap`×412, `read`×169, `openat`×119, `mprotect`×113,
`futex`×5, `clone3`×2, `clone`×1, `seccomp`×1, `unshare`×1, `pipe2`, `socket` **0** en `--version`).

Hallazgo clave del inventario: **`libxul.so` no es un DT_NEEDED de `firefox-bin`**.
`firefox-bin` lo carga en runtime (XPCOM glue lee `dependentlibs.list` y dlopen-ea). Por eso
un subconjunto "solo lo que dice `ldd firefox-bin`" nunca alcanza para `--version`: alcanza
para que ld.so arranque el proceso, y ahí termina (ver §2, y el control host de §2.3).

## 2. Intento real acotado (Attempt A) — lo ejecutado de verdad

### 2.1 Qué se copió y qué imagen se booteó (solo sandbox + evidencia)

- Sandbox exclusivo de esta tarea: `/tmp/opencode/sel4-direct6/firefox/`
  (dispatcher copiado de `src/dynamic-loader/seL4-integration/`, rootfs copiado del mejor
  disponible: `/tmp/opencode/sel4-direct5/loader-int/work/rootfs` = B1 + guests F4).
  **No se modificó** código F2/W1/W2/W3 ni el kernel en el repo: la única edición es en la
  **copia sandbox** de `gen_ramfs.py`, para embeber los ficheros nuevos en el ramfs.
- Rootfs enriquecido (Attempt A) agregó, con paths canónicos:
  `usr/lib/firefox/firefox-bin`, `usr/lib/firefox/firefox` (stub),
  `usr/lib/firefox/dependentlibs.list` (189 B, manifiesto XPCOM; sin él el binario ni ubica su dir),
  y de la clausura `ldd firefox-bin`: `lib/x86_64-linux-gnu/libdl.so.2`, `libstdc++.so.6`,
  `libm.so.6`, `libgcc_s.so.1`, `libpthread.so.0` (interp y `libc.so.6` ya estaban).
  **No** se incluyó `libxul.so` ni ninguna lib Mozilla/GTK: eso es Attempt B (§4), analizado
  estáticamente porque ni entra en los límites actuales.
- Build en sandbox OK (`build-attemptA.log`): `root-task.elf` 12 271 248 B,
  sha256 `21608e2bc3e25c5382cd512c2faf68aab7dfeb1bf2af8239379618a7aef4d677`.
  Kernel seL4 prístino `.../first-build/kernel-x86_64-pc99`,
  sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a` (sin parches).
- Boot QEMU (mismo comando que el loader W1: 1 CPU Nehalem, 3 GiB, `-kernel` seL4 + `-initrd root-task.elf`,
  serial PTY) con driver paciente en sandbox. Secuencia tecleada en la shell del guest:
  `hello_dyn` (control), `/usr/lib/firefox/firefox-bin --version`, `/usr/lib/firefox/firefox --version`.

### 2.2 Resultado en el guest (verbatim del log crudo, líneas `grep -n`)

Control sano en el mismo boot (el loader F4/W1 funciona para guests chicos):

```
9857:hello from dynamic glibc binary on seL4 personality loader
[3232-ish] [disp] pid=3 exit_group(42) ...  →  status_hello=42
```

Preload F4 de `firefox-bin` (8 objetos) en el guest:

```
18945:[dynld-sel4] RESULT pid=4 entry=180c5530 main_entry=10062db8 sp=1a490e20 main_bias=10000000 interp_bias=180a6000 brk=100a6000 objs=8 errors=0
[disp] exec dynamic OK pid=4 /usr/lib/firefox/firefox-bin entry(interp)=180c5530
```

(`objs=8 errors=0`; el tally registra además 5 relocs `DTPMOD64/DTPOFF64` en
`libstdc++.so.6` y 1 en `libgcc_s.so.1`, **no fatales** en modo LD_SO: F4 los difiere a ld.so
y restaura el estado de error por objeto — ver `dynamic_loader.c` tally LD_SO.)

**Primer bloqueo terminal (directo, pid 4), líneas 23112/23116/23280 del crudo:**

```
/usr/lib/firefox/firefox-bin: error while loading shared libraries: libm.so.6: failed to map segment from shared object
[disp] pid=4 exit_group(127) exe=/usr/lib/firefox/firefox-bin
status_ffbin=127
```

Traza de syscalls del pid 4 en el crudo (solo 35 líneas `sc`): ld.so alcanza a abrir y mapear
`/etc/ld.so.cache`(ausente, fallback a directorios trusted), `libdl.so.2`, `libstdc++.so.6`
(`openat`×5, `mmap`×11 en total) y muere en el `mmap` de segmento de `libm.so.6`, antes de
`arch_prctl`/TLS de `main`, antes de hilos y antes de XPCOM. No hay línea `alloc_object FAILED`
ni error de `Page_Map` logueado: el sub-paso exacto dentro de `vm_map_page_at()` que devuelve
error **no está instrumentado** en el dispatcher (silencioso), así que el mecanismo fino es
hipótesis marcada en §3; el hecho terminal (mensaje ld.so + exit 127) es directo del log.

Segunda vía (stub, pid 5) — mismo final, y además prueba que el camino
`execve` desde un proceso dinámico anda:

```
28837:[dynld-sel4] RESULT pid=5 ... main=/usr/lib/firefox/firefox ... objs=4 errors=0   (stub ET_EXEC)
32060:[disp] exec DYNAMIC pid=5 /usr/lib/firefox/firefox-bin ...                         (execv del stub)
38789:[dynld-sel4] RESULT pid=5 ... objs=8 errors=0
42932:/usr/lib/firefox/firefox: error while loading shared libraries: libm.so.6: failed to map segment from shared object
42936:[disp] pid=5 exit_group(127) exe=/usr/lib/firefox/firefox-bin
43105:status_ffstub=127
```

Conteos del boot final completo: **0 `[enosys]`, 0 VMFault, 0 UserException**, 40 963 líneas de
spam `Insufficient memory` (presente también en boots W1 exitosos previos: es ruido de retries
de untyped, no el fallo de Firefox).

### 2.3 Controles en host (etiquetados NO-seL4, no son evidencia seL4)

- Host, binario completo: `firefox --version` → `Mozilla Firefox 162.0` (exit 0). **NO-seL4.**
- Host, copia aislada de la Attempt A (`.../work/rootfs/usr/lib/firefox/firefox-bin --version`
  corrido en el host): `XPCOMGlueLoad error for file .../libnspr4.so: cannot open shared object
  file ... Couldn't load XPCOM.` (exit 255). **NO-seL4.** Este control predice la *siguiente*
  capa tras resolver el `libm` en guest (§3, capa 2), pero no la reemplaza: en seL4 ni siquiera
  se llegó a ese mensaje.

También hubo un primer boot de sondeo (Attempt A1, driver con esperas cortas de 6 s) que se
cortó en pleno tally de relocs de `libstdc++.so.6` al terminar QEMU el driver: no alcanzó
ningún terminal y **no se usa** como evidencia; el boot citado arriba (A2) repitió con espera
por patrón hasta el terminal real.

## 3. Bloqueantes por capa (en orden de aparición) y esfuerzo estimado

### Capa 1 — loader/libs en runtime: doble mapeo F4-preload + ld.so agota recursos de frames/caps → **PRIMER BLOQUEO (observado)**

- **Hecho:** en guest, el `mmap` de segmento de `libm.so.6` hecho por ld.so devuelve error;
  ld.so imprime `failed to map segment` y sale 127. F4 ya había dejado **vivas** las copias
  preload de las 8 objetos en la arena `0x10000000..0x20000000` (2 193 páginas incl. stack de
  2 MiB: main 166 + interp 58 + libc 530 + libstdc++ 638 + libm 233 + resto), y ld.so vuelve a
  mapear cada dependencia por path en la región mmap `0x30000000..0x38000000`. Ambas copias
  conviven en el registro de páginas del proceso (`struct proc.pages`, `MAX_PAGES`, caps de
  frames en el root CSpace).
- **Hipótesis (marcada, no hecho):** el `vm_map_page_at()` que falla podría ser
  `slot_alloc()==0` (el `return -100` de `alloc_object` es silencioso; slots libres al boot:
  `empty=[4165,8192)` = 4 027 caps para *todo* el sistema: frames de todos los procesos +
  PD/PDPT/PT + TCBs), o `add_page`/`page_map_guest` silenciosos. No hay línea `alloc_object FAILED`.
  El mecanismo accionable es el mismo para cualquiera de las tres: el doble mapeo duplica el
  consumo de frames/caps por proceso dinámico.
- **Esfuerzo para resolverla: días (2–5)**, con fundamento: hay que (a) instrumentar el
  sub-paso que falla en `vm_map_page_at` (horas), y (b) elegir diseño: no precargar en F4 las
  dependencias que ld.so remapea (solo main+interp, dejando que ld.so busque en el ramfs —
  ojo: `/usr/lib/firefox` no está en los directorios trusted de ld.so, haría falta
  `LD_LIBRARY_PATH`/cache), o liberar las copias preload al entregar a ld.so, o agrandar
  cnode/páginas. Cada boot de prueba tarda ~1–4 min por el tally+spam serial (57 s solo en el
  preload de `firefox-bin` en TCG), iteración lenta pero acotada. Es trabajo sobre copia
  sandbox de W1/F2, no del kernel.

### Capa 2 — loader/libs: clausura XPCOM/`libxul` inalcanzable con los límites actuales

- **Hecho estático:** `libxul.so` solo (sin deps) necesita span 183,7 MiB = 47 037 páginas.
  Límites vigentes medidos en código: arena F4 256 MiB con gaps de 128 MiB + 4 MiB/objeto;
  `DYNL_MAX_OBJECTS=32` y `DYNL_MAX_NEEDED=16` (`dynamic_loader.h`) vs 90 objetos de clausura
  y 49 NEEDED de libxul (22 en `libgtk-3`); región mmap del guest 128 MiB < span de libxul;
  `MAX_PAGES=8192` (32 MiB de registro) por proceso; 4 027 slots de caps libres en total;
  `/usr/lib/firefox` son 335 MiB que `gen_ramfs.py` embebería como arrays C (con `objdump -d`
  por ELF). Con cualquiera de esos límites, cargar la clausura completa es imposible sin
  rediseño (no es un "agregar un .so más").
- **Predicción con control host:** resuelta la capa 1, el siguiente terminal esperable en
  guest sería el de XPCOM glue (`libnspr4.so` no está en la Attempt A; el control host §2.3
  muestra exactamente ese mensaje), y detrás, cada dependencia de la clausura de 89.
- **Esfuerzo: semanas**, porque exige rediseño de cómo entra el rootfs (initrd file-backed con
  demanda de páginas desde el módulo, no arrays C embebidos) + subir límites de caps/páginas/
  arena + búsqueda de libs de Mozilla por ld.so. No es una tarea de una tarde.

### Capa 3 — syscalls/procesos: threads (`CLONE_THREAD`) inexistentes en la personality

- **Hecho (código + host):** el dispatcher rechaza `clone`/`clone3` con flags fuera de una
  whitelist que excluye `CLONE_THREAD` (0x10000) y, en `clone3`, también `stack_size != 0`
  → `-ENOSYS` (`syscall_core.c` casos 56/435). El modelo F2 es 1 TCB por proceso
  (`MAX_PROC=12`), sin VM compartida entre "hilos". En host, `--version` crea threads vía
  `clone3 CLONE_THREAD` *antes* de cargar libxul (jemalloc/`pthread_create` de `firefox-bin`).
- **Esfuerzo: semanas.** Threads reales = N TCBs compartiendo VM/files/señales/TLS, con
  scheduling en un root task single-threaded que hoy atiende faults de un proceso por vez.
  Sin esto, aunque cargaran todas las libs, `firefox-bin` no completa su arranque básico.

### Capa 4 — syscalls varios usados por Firefox

- `seccomp` (317): sin caso → `-ENOSYS`. En host `--version` el sondeo seccomp falla igual
  (no fatal ahí), pero el sandbox de contenidos lo requiere (ver capa 7).
- `prctl` (157): opciones no listadas → `-EINVAL` (p. ej. `PR_SET_SECCOMP`, `PR_CAPBSET_READ`
  que en host devuelven 1). `unshare` (272) devuelve 0 no-op para cualquier flag (namespaces fingidos).
- Sockets (`socket/connect/bind/listen/accept`): sin casos en este dispatcher → `-ENOSYS`
  por default. Esta imagen no integra la pila de red/TLS en desarrollo en otra línea.
- Otros usados por `--version` en host sí están implementados (`mmap/mprotect/brk/futex/
  clone3-(fork)/arch_prctl/getrandom/rseq/...`), varios aproximados (eventfd como pipe, etc.).
- **Esfuerzo: días–semanas** según syscall (seccomp real con BPF es semana+ sola).

### Capa 5 — red/TLS

- NSS de Firefox requiere sus propias libs versionadas (`NSS_3.101+`… el `libnss3.so` del
  sistema ni siquiera cumple las versiones que pide `libxul.so`, ver warning de `ldd` en
  inventario); sin sockets (capa 4) ni store de certificados en ramfs, no hay TLS posible.
  Para `--version` en host no se abre red, así que esta capa **no** bloquea el primer
  `Oops` de `--version`, pero sí cualquier navegación.
- **Esfuerzo: semanas** (integrar sockets + stack + NSS propio + certs).

### Capa 6 — GPU/display/Wayland/GTK

- La clausura trae GTK3/GDK/Wayland/X11/ALSA (`libgtk-3`, `libwayland-*`, `libX11`, `libasound`):
  en esta imagen no hay `/dev/dri`, ni servidor Wayland/X, ni compositor; `ioctl` fuera de
  termios de consola devuelve `-ENOTTY`.
- Matiz honesto: para `--version` el host **no** conecta a ningún display (strace sin sockets
  de X/Wayland en esa ruta): alcanza con que las libs *carguen*. Por eso display/GPU no es el
  primer bloqueo de `--version`, pero sí lo es de "una ventana", headless o no
  (`MOZ_HEADLESS`/screenshot remoto necesita igual todo el stack de render/IPC).
- **Esfuerzo: semanas–meses** para ventana real; días–semanas solo para que el dlopen de GTK
  no muera si se acepta headless sin inicializar display (depende de código Mozilla, no de este probe).

### Capa 7 — sandbox/IPC de contenidos

- `libmozsandbox.so` está en la clausura; Firefox multiproceso crea procesos de contenido con
  user/pid/net namespaces + seccomp-bpf + IPC por sockets/pipes. Acá: namespaces son no-op,
  seccomp es ENOSYS, sockets no existen, `MAX_PROC=12`/`MAX_FD=64`.
  Hay bookkeeping de sondeo en host (`clone NEWUSER` + `unshare NEWPID`) ya en `--version`.
- **Esfuerzo: semanas–meses.** Es, en la práctica, reimplementar gran parte del sandbox de
  Firefox sobre la personality, o correr con el sandbox desactivado (`MOZ_DISABLE_*`/
  `firefox --no-remote` no alcanza: el modelo de procesos de contenido es estructural).

### Resumen de orden

| # | Capa | ¿Observado en guest? | Esfuerzo |
|---|---|---|---|
| 1 | ld.so runtime: `mmap` de segmento de `libm.so.6` falla (doble mapeo preload+runtime) | **Sí, terminal exit 127** | días |
| 2 | Clausuras XPCOM/`libxul` (89 libs, caps/límites) | No (no se llegó); control host lo predice | semanas |
| 3 | Threads `CLONE_THREAD` | No (no se llegó); código + host lo prueban | semanas |
| 4 | syscalls (seccomp/prctl/sockets/…) | No (0 ENOSYS ejercidos hasta morir en capa 1) | días–semanas |
| 5 | Red/TLS | No | semanas |
| 6 | GPU/display/Wayland | No (en `--version` ni haría falta display) | semanas–meses |
| 7 | Sandbox/IPC multiproceso | No | semanas–meses |

## 4. Ruta mínima siguiente (qué haría falta, en orden)

Para que **`firefox-bin --version` imprima `Mozilla Firefox 162.0` en seL4**:

1. **Instrumentar y resolver la capa 1** (días): loguear en `vm_map_page_at` qué sub-paso
   falla y eliminar el doble mapeo (preload F4 solo main+interp y que ld.so cargue deps desde
   el ramfs, con `LD_LIBRARY_PATH=/usr/lib/firefox` o cache, verificando que la búsqueda de
   ld.so por path funciona contra el ramfs del dispatcher). Re-testear hasta que ld.so complete
   la carga de las 8 objetos y entre a `main` de `firefox-bin`.
2. **Meter la clausura XPCOM completa sin morir en los límites** (semanas, rediseño):
   rootfs servido desde el initrd (no arrays C), límites de caps/páginas/arena/región-mmap
   dimensionados para ≥184 MiB de libxul + 89 deps, `DYNL_MAX_OBJECTS/NEEDED` compatibles o
   que sea ld.so (no F4) quien resuelva la clausura en runtime vía dlopen — que es como
   Firefox ya funciona en Linux.
3. **Threads** (semanas): `clone3/clone` con `CLONE_THREAD|CLONE_VM|CLONE_SETTLS` reales
   (o al menos el subconjunto que glibc/Mozilla ejercen antes de `--version`), con TLS y
   `futex` coherentes entre threads.
4. Recién ahí, `--version` debería poder completar el camino que en host termina en
   `write(1,"Mozilla Firefox 162.0\n")` + `exit_group(0)`.

Para **una ventana headless** (screenshot/`--headless --screenshot`): todo lo anterior **más**
display/GPU software o Wayland headless funcional, sandbox de contenidos (o modo
monoproceso aceptado por la build), sockets locales (IPC) y perfil escribible. Clase de
esfuerzo: **meses**, no días. Este probe no lo intentó: la imagen muere en la capa 1.

## 5. Repro (resumen; copias en sandbox, repo intacto)

```sh
SB=/tmp/opencode/sel4-direct6/firefox
# dispatcher+rootfs de sandbox ya armados en $SB/dispatcher y $SB/work/rootfs
make -C $SB/dispatcher ROOTFS=$SB/work/rootfs     # -> out/root-task.elf (sha 21608e2b...)
INITRD=$SB/dispatcher/out/root-task.elf python3 $SB/drive_firefox.py $SB/logs/qemu-attemptA2.log
# GIF (solo desde el log real de arriba):
python3 scripts/make-terminal-gif.py --input evidence/final-vm3/firefox/firefox-attempt-excerpt.log \
  --output evidence/final-vm3/firefox/firefox-attempt.gif \
  --title "Intento Firefox sobre seL4 - 1er bloqueo: libm.so.6 failed to map segment (exit 127)" --lines 1:66
```

Artefactos en `evidence/final-vm3/firefox/`: `RESULT.md` (este), `firefox-attempt.gif`,
`qemu-attemptA2.log`, `firefox-attempt-excerpt.log`, `build-attemptA.log`, `drive-attemptA2.stdout`,
`inventory/` (extractos de `file`/`ldd`/wrapper y conteo de syscalls host).
Sandbox completo (dispatcher/rootfs/logs/drives) en `/tmp/opencode/sel4-direct6/firefox/`.

**Sin capturas ajenas:** no se incluye ninguna captura/GIF de Firefox bajo Linux bzImage ni
del host como si fueran seL4. El único texto de host citado (`Mozilla Firefox 162.0`,
error XPCOMGLue) está etiquetado explícito NO-seL4 donde aparece.
