# childcap - presupuesto de caps del proceso hijo (ff-childcap)

Base: **ff-marionette** (`src/firefox-bringup/marionette/ff-marionette.patch`,
a su vez sobre ff-untyped). Kernel seL4 **prístino**
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`, sin
recompilar ni parchear. Sandbox: `/tmp/opencode/sel4-direct7/ff-childcap`.
Sin sudo/apt/descargas. Sin GIF.

Entregables: este parche (`ff-childcap.patch`) y
`evidence/final-vm4/childcap/` (logs seriales completos, censo, tabla de
ciclos, hashes).

## Veredicto

**El CNode raíz no era el límite del hijo.** El hijo del browser moría por un
bug del dispatcher, no por falta de slots: `plat_exec` borraba `fs_base`
antes de resolver el path, y cuando el exec fallaba (binarios auxiliares que
viven sólo en la imagen FF-FS: gfxtest, crashreporter) el proceso seguía
corriendo con `fs_base=0`; la siguiente escritura de `errno` de libc
(`mov %eax,%fs:(%rcx)`, `rcx=-0xd8`) faultaba en `0xffffffffffffff28` y
`MOZ_CRASH`. Con el fix (restaurar la TLS si el exec falla) el hijo sale con
127 como en Linux, sin VMFault.

Medido además: `free_n=1` **no** significa CNode lleno. `free_n` es el
tamaño de la free-list; los slots disponibles son
`(empty.end - cursor) + free_n` = **2748** en el fork del browser. El
agotamiento real de otros tracks ocurría con `cursor=8192`. El censo del hijo
en ese fork era de 1078 caps (1042 frames + 32 tablas + TCB/CNode/PML4 + 1 TCB de hilo).

Sobre eso se implementó el ataque (d), copia perezosa por snapshot en swap:
el hijo arranca con **531 caps** en vez de 1078 y sólo materializa un frame
cuando toca la página. Los ataques (a) y (c) quedan documentados con el
modelo de caps (no ahorran slots), y (b) no es viable con el padre vivo.

`NewSession` sigue sin responder: Marionette queda en
`DEBUG Waiting for initial application window`
(`browser-idle-startup-tasks-finished`), el hilo principal del browser sigue
vivo ciclando futexes y Firefox nunca llega a lanzar el proceso de contenido
(no hay fork de proceso de contenido en ningún boot). No hay PNG. La
regresión sí pasa en todos los boots: `hello_dyn=42`, `FSMAP PASS`,
`Mozilla Firefox 162.0`.

## Censo del hijo (boots 1-6)

`[caps]` cuenta por proceso todos los caps del CNode raíz: 1 por frame
mapeado (un span LargePage cuenta 1), 1 por tabla de páginas cacheada
(PT/PD/PDPT), 1 TCB por hilo vivo y los objetos del proceso (TCB/CNode/PML4;
el frame de IPC ya está contado como frame mapeado).

Fork del browser (pid 8 -> hijo, `fork-enter` con el árbol ya grande):

| Medición | Boot 2 (eager) | Boot 3 (lazy, ataque d) |
|---|---|---|
| páginas del padre | 12067 | 13071 |
| spans copiados | 191 (97792 pág.) | 189 (96768 pág.) |
| páginas 4 KiB copiadas | 847 | 325 |
| páginas 4 KiB **perezosas** | 0 | **523** |
| páginas file-backed compartidas (re-fault) | 98 spans + 214 4k | 98 spans + 214 4k |
| páginas cero -> hueco | 258 | 255 |
| caps del hijo (frames + PT + obj) | 1042 + 32 + 4 = **1078** | 515 + 12 + 4 = **531** |
| `pagecaps` totales tras el fork | 3408 | 2662 |
| `ptcaps` / `tcbcaps` / `objcaps` | 108 / 42 / 18 | 67 / 42 / 15 |
| `cursor` / `free_n` | 6233 / 1 | 5444 / 1 |
| **slots disponibles** | 1960 | 2748 |

El hijo sigue siendo el mayor consumidor individual de slots en el pico, pero
el padre (1605 caps) y el propio root task (1923 slots fijos al boot: untyped,
arenas de swap/rama/pages, ventanas, tablas del vspace raíz) pesan más.

## Ataques probados

### (a) COW / páginas compartidas

No ahorra slots. En seL4 x86-64 el cap de frame mapeado lleva el ASID en el
propio cap (`cap_vm_attributes`): un mismo cap no puede mapearse en dos
vspaces, y cada mapeo vivo exige un cap derivado (`CNode_Mint`). Una COW
seguiría necesitando 1 cap por página mapeada en el hijo; sólo ahorra frames
físicos, no slots. Lo que sí ahorra slots es **no mapear**: las páginas
file-backed limpias ya se comparten por re-fault desde el filemap (0 caps en
el hijo, medido: 98 spans + 214 páginas 4k en el fork del browser), y el
ataque (d) extiende la misma idea a las páginas privadas.

### (b) Revocar caps del padre mientras corre el hijo

No es viable. El padre está vivo con 38 hilos y 1605 caps de página que son
su working set; revocarlas exige desmapear (y respaldar) su espacio mientras
otros hilos lo usan. La máquina de evicción ya reclama páginas file-backed
limpias bajo presión. No se implementó: no hay un estado seguro donde el
padre no necesite sus mapeos.

### (c) CNode propio del proceso hijo

**Bloqueado para caps de servicio, útil para caps que resuelve el kernel.**
El CNode raíz tiene radix 13 y guard 51 (`64-13`), así que un CPtr se consume
entero en el primer nivel (guard+radix = 64): tras resolver el slot del raíz
no quedan bits para descender a un CNode hijo. Un cap guardado en el CNode
hijo no puede ser nunca el *service cap* de una invocación del dispatcher.
`CNode_SetGuard` no existe en este kernel; `CNode_Mint` copia guard/radix del
cap fuente; `TCBConfigure` sólo cambia el guard del cspace root del TCB (no el
del dispatcher). Por eso tampoco sirve mover el TCB del hijo al CNode hijo
(el dispatcher necesita invocarlo: resume, registros).

Sí sirve para caps que resuelve el **kernel** al entregar faults: el CNode
hijo tiene radix 10 (1024 slots) y el TCB del hijo lleva guard 10, de modo que
el CPtr del fault endpoint es `slot << 44` (10 guard + 10 radix + 44). Cada
hilo gasta 1 slot del CNode hijo en vez de 1 del raíz: pid 8 tenía 38 hilos =
38 slots ahorrados por 1 (el cap del CNode).

Un "chroot" del CSpace del propio dispatcher (TCBConfigure sobre su propio
TCB para cambiar el cspace root a un CNode hijo y volver) permitiría en
teoría direccionar esos caps, a costa de una invocación por operación y del
riesgo de matar al dispatcher; no se implementó porque las mediciones
muestran que el CNode no es el límite.

### (d) Demanda perezosa real (snapshot en swap)

Implementado. En `fork_copy_eager`, una página privada de 4 KiB con contenido
ya no se materializa en el hijo: su contenido se copia al arena de swap y el
hijo queda con una entrada `PG_SWAP`. El fault del hijo la restaura (camino
`vm_map_page_at` existente) y el exec libera los slots sin restaurarlas.
Correctitud: el snapshot es la imagen de fork (escrituras posteriores del
padre no se filtran), y las páginas que el hijo no toca cuestan 0 slots.

Medición: 523 páginas perezosas en el fork del browser; caps del hijo
1078 -> 531; slots disponibles 1960 -> 2748. Las 325 páginas 4k que siguen
eager son vistas `PG_SHM` (MAP_SHARED), que se dejan como estaban para no
cambiar su contabilidad.

## Tabla error -> fix

| Error observado | Causa raíz | Fix |
|---|---|---|
| `VMFault ip=30eeed4d addr=ffffffffffffff28 fsr=6` en el hijo forkeado, `fs=0`, seguido de `MOZ_CRASH` | `plat_exec` borraba `fs_base/gs_base/tid_addr` antes de resolver el path; un exec fallido (binario sólo en FF-FS) dejaba al proceso sin TLS y la escritura de `errno` de libc (`%fs:-0xd8`) faultaba | guardar la TLS y restaurarla en todos los caminos de fallo del exec; sólo el exec exitoso la reemplaza |
| `free_n=1` interpretado como "CNode lleno" | `free_n` es el tamaño de la free-list, no los slots restantes | medir `(empty.end - cursor) + free_n`: 2748 disponibles en el fork |

## Límites conocidos

- CNode raíz: 8192 slots fijados por el kernel prístino (`cnode_bits=13`);
  no se agranda sin recompilar.
- El proceso de contenido de Firefox no se lanza en ningún boot de este
  track; Marionette espera `browser-idle-startup-tasks-finished` y no llega
  a `NewSession`. No hay PNG.
- El fork eager de spans LargePage sigue siendo eager: un span es 1 cap, y
  hacerlo perezoso exigiría 512 entradas de swap por span.
