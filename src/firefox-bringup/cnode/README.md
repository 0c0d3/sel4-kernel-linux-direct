# ff-cnode — presión de CNode y memoria del dispatcher (base ff-assert)

Parche del dispatcher sobre **ff-assert** (ff-page + ff-plt + ff-assert) que
ataca el techo del CNode raíz del root task: **8192 caps, fijado por el kernel
prístino** (`cnode_bits=13`, `empty=[X,8192)` al boot). Bajo la carga de
Firefox (libxul, hilos, IPC shm) el CNode se llenaba, la evicción entraba en
ping-pong y Firefox moría en el thrash de swap.

## Mecanismos (todos medidos, ver tabla)

1. **LRU real** (`touch_page`): cada fault/remap/swap-in refresca la edad de la
   página (preservando el bit *dirty*). Antes la víctima recién re-mapeada
   conservaba su edad vieja y la evicción la volvía a elegir.
2. **Promoción de chunks** (`promote_chunk`): un chunk de 2 MiB fragmentado
   (PageTable + hasta 512 entradas de 4 KiB: frames, swap, holes) se colapsa de
   nuevo en **una** LargePage. Copia los contenidos a la ventana LargePage,
   repuebla desde el filemap las páginas que un demote previo dejó sin frame,
   desmapea los 4 KiB del guest, desmapea la PageTable e instala la LargePage
   (1 cap por 512 páginas). Es la inversa del `vm_demote_large` de ff-assert.
3. **mmap sin solape** (`vm_mmap_pick`): el cursor de `mmap` no fijo salta
   rangos ya ocupados (incluidas LargePages) en vez de mapear encima y forzar
   un demote de 2 MiB.
4. **ptcache con reutilización** (`ptcache_put`): el cache de PT/PD/PDPT
   reutiliza entradas liberadas; antes `nptcache` crecía hasta `MAX_PTCACHE` y
   después todo mapeo de tabla fallaba con -300.
5. **ramfs comprimido** (deflate + `ff_inflate`): la imagen del root task es
   ~40% del CNode fijo (1 cap por página de 4 KiB de imagen). Los archivos se
   guardan comprimidos y se expanden al primer uso en una arena de
   LargePages (8 caps por 16 MiB).
6. **dyn_pool de 16 MiB en arena** (antes 1 MiB en BSS): los archivos
   dinámicos (/dev/shm, /tmp) compartían un pool fijo de 1 MiB que se agotaba
   con el perfil/IPC de Firefox (`fallocate ret=-ENOSPC`).

## Aplicar

```sh
cd <dispatcher ff-assert>          # layout: Makefile en la raíz, fuentes en src/
patch -p1 < ff-cnode.patch
make ROOTFS=<rootfs>               # gcc + qemu-system-x86_64 en el host
```

El parche aplica limpio a la base ff-assert y reproduce byte a byte el ELF
booteado (`4c88a181…`, ver `hashes.txt` de la evidencia).

## Medición (Firefox, imagen integrada, kernel prístino)

| Medición | Base ff-assert | ff-cnode | Δ |
|---|---|---|---|
| Slots libres al boot (`empty=[X,8192)`) | 4897 | 6373 | **+1476** |
| root-task.elf | 10.199.736 B | 5.204.232 B | −49 % |
| `.rodata` (ramfs embebido) | 10.012.948 B | 5.009.936 B | −5,0 MB |
| `.bss` (dyn_pool 1 MiB → arena) | 2.824.512 B | 1.782.752 B | −1,04 MB |
| `alloc_object NO-SLOT` (líneas de log, 1/256) | 1251 (~320k fallos) | **0** | −100 % |
| `pstat` en presión | `npages=20443 holes=15133 swap=1709 large=154 4k(zero=3295 file=148 ipc=1) ptcache=66 cursor=8192 free_n=0` | ciclo 2: `npages=9561 holes=8938 large=243 4k(zero=39 file=337 ipc=1) swap=0 free_n=852` | 4K: 3443→377 |
| Evicciones de páginas | 121.601 en 30 min (≈4053/min) | **0** | −100 % |
| Swap out/in (contadores) | ~215k / ~217k | 0 / 0 | −100 % |
| Faults anon (último contador) | 231.425 | <1.025 | −99 % |
| Ping-pong | 476 muestras de evicción → 33 VA únicos (víctima top ×56) | sin evicciones | eliminado |
| shm entre dos procesos | no soportado/colapsa | `shmtest3`: hijo ve `PARENT-MAGIC`, padre ve `CHILD-WROTE` (pool de 3 MiB) | ✅ |
| Terminal Firefox | VMFault `ip=ffe2a4c0` en thrash de swap (CNode lleno) | hang de futex tras ~31 min de ejecución (`tid=144` park en `0x103643874`, sin wake 19 min) | deja de morir por CNode |

Regresión en el mismo ELF final (boot `cnode-reg-4`): `hello_dyn` = 42,
`shmtest2` = dos vistas coherentes, `shmtest3` = shm cross-proceso,
`fsmap` = `FSMAP sampled=184 bad=0 PASS`, `firefox-bin --version` =
`Mozilla Firefox 162.0`.

## Límites conocidos

- El CNode raíz no se puede agrandar: el kernel prístino fija `cnode_bits=13`
  y el guard del CNode raíz (51 bits) impide direccionar caps de un CNode hijo
  como *service cap* (intento previo documentado en
  `evidence/final-vm4/final/RESULT.md`). Por eso el trabajo baja caps por
  recurso (LargePages, compresión de imagen) en vez de ampliar el CNode.
- Las vistas `MAP_SHARED` (PG_SHM) y el buffer IPC no se promueven: deben
  seguir aliasadas a su frame maestro.
- El arena de swap (512 MiB = 256 LargePages) es finito; las páginas sucias
  que no entran quedan fijas (`evict give-up … dirty=N`).
- La expansión del ramfs usa una arena de 16 MiB (8 caps); el rootfs medido
  (15,0 MB) entra completo.
- La imagen FF-FS del guest es un input externo (`firefox.img`); el rootfs
  embebido se documenta en la evidencia.
