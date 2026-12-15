# ff-stable.patch - arranque repetible de Firefox sobre seL4

Base: **ff-shmcap** (`src/firefox-bringup/shmcap/ff-shmcap.patch` aplicado sobre
ff-gecko). El parche toca sólo `src/root_main.c`, `src/syscall_core.c` y
`src/syscall_core.h`; no toca el kernel (seL4 prístino,
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`).

```
cd proj && patch -p1 < ff-stable.patch
make -j3 ROOTFS=<rootfs>
```

Verificado en limpio: sobre una copia nueva de ff-gecko con `ff-shmcap.patch`
aplicado, este parche aplica sin rechazos y el build produce el mismo ELF que
el booteado (`67d65b0f37f730dfc16cf4716161a5d53ff7a284999677331efcf051f38b6b2d`).

## Qué corrige

1. **Ciclo de vida de `dynnode`** (`syscall_core.c/h`): `unlink()` liberaba el
   slot del inodo en el acto aunque quedaran fds abiertos sobre él, y el slot se
   reutilizaba para otro fichero con otro `ino`. Un fd viejo (p. ej. el
   read-only congelado de un shm) pasaba a apuntar al fichero nuevo y
   `vm_mmap_shared_shm()` creaba masters nuevos `(dyn_id, ino, page_off)` en vez
   de reutilizar los de la página real: el segundo mapeo de la misma shm veía
   datos de otro fichero. Firefox leía un SharedMap partido y moría en
   `MOZ_RELEASE_ASSERT(!buffer.error())` (dom/ipc/SharedMap.cpp:225).
   Ahora `unlink()` sólo marca el nodo como muerto (`unlinked`) y el slot se
   libera cuando el último `openfile` hace `of_release()`. Los nodos muertos no
   aparecen en lookups, getdents, rename ni rmdir. `link()` copia el contenido
   en vez de compartir el buffer del nodo origen.
2. **Arena de ficheros dinámicos reciclada** (`syscall_core.c`): la arena era
   bump-only, así que cada `ftruncate`/`fallocate` de `/dev/shm` o `/tmp`
   perdía su buffer para siempre. Firefox llegaba a los 16 MiB a los ~400 s con
   sólo 3,4 MiB de caps vivos y moría en `SharedFontList`
   (`MOZ_CRASH("failed to create shared memory")`, fallocate ENOSPC). Ahora los
   bloques liberados se reciclan por clase de tamaño (potencias de dos) y la
   arena es de 32 MiB. Un buffer sólo se libera si lo asignó la arena
   (`owned`), y las asignaciones son siempre del tamaño de su clase.
3. **Masters huérfanos de shm** (`root_main.c`): cuando el inodo de una entrada
   de la page cache ya no existe (slot liberado o reutilizado con otro `ino`),
   el master se borra al llegar a `refs==0` en vez de quedar cacheado para
   siempre.
4. **Reanudación de hilos muertos** (`root_main.c`): tras `exit_group`, el
   `TCB` de un hilo podía destruirse (wait4/teardown) mientras su fault seguía
   encolado; el dispatcher intentaba `TCBWriteRegisters` sobre un cap nulo
   (`decodeInvocation: Attempted to invoke a null cap #0`, `WriteRegisters
   err=2`) o, peor, sobre un TCB reciclado. Ahora se descarta el fault si el
   hilo ya no está vivo (el borrado del TCB ya canceló el reply pendiente).
5. **Timestamps de `stat` estables** (`syscall_core.c`): antes cada `stat`
   devolvía la hora actual como atime/mtime/ctime. El rescan de fontconfig
   (`FcInitBringUptoDate`, timer de ~31 s) creía que la config cambiaba siempre
   y `gfxFcPlatformFontList::CheckFontUpdates` reconstruía la lista de fuentes
   entera en un bucle infinito (un bloque shm de 1 MiB por vuelta). Ahora el
   tiempo se fija una vez por boot.
6. **Disparador de stall** (`root_main.c`): no volcar si algún hilo parkeado
   tiene deadline (un timer lo va a despertar). El boot 3 disparó el volcado a
   los 281 s en una espera de timer de ~12 s (39 parkeados, 9 deadlines) y el
   driver se detuvo en un falso stall.

## Diagnóstico (evidencia)

El ELF final de ff-shmcap (boot 12) moría a los ~135 s en
`!buffer.error()`. Con un volcado en el dispatcher al VMFault fatal del
SharedMap se vieron los dos mapeos de 0x7c000 de la misma shm:

```
[sm] range tmp/ffab/prefs.js va=104880000 len=7c000 d=28 ino=100064 ...
[sm] parse va=104880000 len=7c000 count=11   ... (clean)
[sm] range tmp/ffab/prefs.js va=1048fc000 len=7c000 d=28 ino=100065 ...
[sm] parse va=1048fc000 len=7c000 count=1293954863 ...
[sm] entry 0: past dump window nl=31343 cur=6
```

Mismo `dyn_id` (28), `ino` distinto (100064 vs 100065) y la ruta actual
`prefs.js`: el `dynnode` se había reutilizado dos veces mientras un fd seguía
abierto. El primer mapeo parsea limpio (11 entradas, el SharedMap real); el
segundo es basura del fichero que ocupó el slot.

Después, un censo en el crash de `SharedFontList` mostró
`pool_used=16142336 pool_size=16777216` con `sumcap` de nodos vivos de sólo
3436544: la arena se agotaba por buffers nunca reciclados, no por uso vivo.

## Mediciones

Ver `evidence/final-vm4/stable/RESULT.md`: tabla de los 12 boots, repetibilidad,
PNG y hashes.
