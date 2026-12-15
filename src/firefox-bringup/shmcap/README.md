# ff-shmcap.patch - caps de MAP_SHARED y agotamiento del CNode raíz

Base: **ff-gecko** (`src/firefox-bringup/gecko/ff-gecko.patch` aplicado sobre
ff-clock). El parche toca sólo `src/root_main.c`, `src/syscall_core.c` y
`src/syscall_core.h`; no toca el kernel.

```
cd proj && patch -p1 < ff-shmcap.patch
make -j3 ROOTFS=<rootfs>
```

Kernel seL4 **prístino** en los 12 boots:
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
(`sel4-linux-integration/first-build/kernel-x86_64-pc99`). No se recompiló ni
parcheó.

## Qué cambia

1. **Un master de page cache por (inodo, página) de página shm con refcount**
   (`shm_cache` en `root_main.c`): la clave pasa a ser `(dyn_id, ino, page_off)`
   -antes `(dyn_id, page_off)`-, así un slot de `dynnode` reutilizado no sirve
   datos del inodo anterior. `refs` cuenta los mapeos vivos de cada página.
2. **Liberación al invalidar el inodo** (`vm_shm_forget_dyn`, llamado desde
   `dyn_new_node` y `unlink`): cuando no quedan mapeos, el master se borra. El
   master **no** se borra al desmapear la última vista: es la page cache y debe
   sobrevivir, igual que en Linux (un `mmap` posterior tiene que ver lo escrito
   por el anterior). Un intento de escribirla de vuelta al fichero y liberarla
   en refs=0 (ciclos 1-8) perdía datos cuando la longitud del `dynnode` no
   cubre toda la página y producía crashes tempranos; quedó descartado.
3. **`mapped=1` al registrar la vista**: `page_map_guest()` corre antes de
   `add_page()`, así que el pageent quedaba con `mapped=0` y `vm_unmap_page()`
   se saltaba `Page_Unmap`; la base lo ocultaba porque `delete_cap` finalizaba
   el cap mapeado. Con masters retenidos ese cap quedaba mapeado y el
   siguiente `Page_Map` fallaba con -601.
4. **Contabilidad y censo**: `shm_of_slot[8192]` (slot raíz -> entrada shm),
   contadores de mints/vistas liberadas/owner unmaps/masters borrados, y
   `[pstat3]` con desglose por proceso, distribución de refs y comparación
   **cap<->paddr** con `PageGetAddress` (evidencia de que la vista y el master
   resuelven la misma página física).
5. **Teardown de un fork fallido** (`plat_fork`): todas las rutas de error
   posteriores a crear el hijo hacen `fork_fail` -> se decrementan los fds
   heredados y `proc_teardown_objects(child)`. Antes, un hijo a medio copiar
   quedaba vivo con sus páginas y caps de TCB/CNode/PML4: en el censo era
   `pid=5 npages=4251 caps=4251`, ~3.750 slots del CNode.

## Modelo de caps (límite del kernel prístino)

`Page_Map` sobre un frame cap ya mapeado no crea un segundo mapeo: el ASID/mapeo
vive en el cap (ver el comentario de `win_begin` en `root_main.c`). Por eso no
se puede mapear **el mismo** cap de una página física en dos vspaces: cada
mapeo necesita un cap derivado (`CNode_Mint`). El mínimo contable es
1 cap por mapeo vivo + 1 master por página en la page cache. La CNode raíz
tiene 8192 slots fijados por el kernel (`cnode_bits=13`); no se puede agrandar
sin recompilar el kernel, cosa que este track no hace.

## Test

`shmcap_test.c` ejercita alias RW->RO de una misma página de shm, desmapeo de
la vista que originó el master, remapeo (persistencia de page cache),
write-through entre vistas, visibilidad tras `fork`+`open`, y un mapeo de
1 MiB/256 páginas. Se compila estático y se embebe agregándolo a la whitelist
de `gen_ramfs.py`; el ELF final entregado **no** lo embebe (el workload final
es Firefox). En el boot 3 dio PASS en alias, ciclo de vida y 1 MiB.

## Mediciones

Base (control, boot 5, mismo sandbox y workload):
`pagecaps=5301 ptcaps=55 tcbcaps=42 proccaps=16 shm=534 free_n=0`
-> `MOZ_CRASH(failed to map shared memory)` a los 179 s.

Con este parche: ver `evidence/final-vm4/shmcap/RESULT.md` (tabla de los 12
ciclos, censo antes/después y terminal final).
