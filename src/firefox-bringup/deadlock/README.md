# ff-deadlock — fin del deadlock de futex entre hilos

`ff-deadlock.patch` se aplica **sobre la base ff-final**
(`src/firefox-bringup/final/ff-final.patch` aplicado a W1,
`src/dynamic-loader/seL4-integration`) y elimina el deadlock de futex entre
hilos que dejaba a `firefox-bin --version` colgado. Con este parche:

```
DEADLOCK_STRESS_OK 10 400
Mozilla Firefox 162.0
status_ffbin=0
```

Kernel seL4 **prístino** (no se recompila ni parchea):
`sel4-linux-integration/first-build/kernel-x86_64-pc99`,
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.

## Qué corrige

1. **Parking de futex antes del reply.** Antes se respondía el fault y *después*
   se suspendía el TCB; en esa ventana el hilo despertado podía re-adquirir el
   mutex y quedar suspendido con el lock tomado (deadlock de todos los
   waiters). Ahora se suspende primero (el hilo sigue bloqueado en el reply) y,
   si el word cambió, se reanuda sin parkear. Timeout defensivo a las 300
   iteraciones ociosas.
2. **Pipes con semántica Linux.** `readers/writers` 1/1 por extremo,
   `O_NONBLOCK` propagado desde `pipe2`/`socketpair`, y lectura bloqueante de
   verdad: el hilo se parkea y la escritura/cierre lo despierta; al despertar el
   dispatcher completa la lectura (datos o EOF) para no entregar un EINTR
   espurio.
3. **Ventana de LargePages reservada al boot.** `large_win_map` pedía un slot
   del CNode en el momento de usar la ventana; bajo presión devolvía `-100` sin
   log y las lecturas del dispatcher a memoria guest mapeada con LargePage
   fallaban como EFAULT (p. ej. `readlink("/proc/self/exe")`, que hacía salir a
   XRE_main con 1 sin imprimir la versión). El slot y las tablas de la ventana
   se reservan una vez al arranque.

## Uso

```sh
# 1) base ff-final en un directorio de trabajo (sin espacios)
WORK=/tmp/opencode/sel4-direct7/ff-deadlock
cp -a /tmp/opencode/sel4-direct7/ff-final/proj "$WORK/proj"
cd "$WORK/proj"
patch -p1 < .../src/firefox-bringup/deadlock/ff-deadlock.patch

# 2) rootfs (incluye el test deadlock_stress) y build
sh prepare_rootfs.sh /tmp/opencode/sel4-direct/userspace/rootfs "$WORK/rootfs"
make -j3 ROOTFS="$WORK/rootfs" \
  KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"

# 3) boot completo por la shell serial (driver de ff-final)
INITRD="$WORK/proj/out/root-task.elf" TIMEOUT=180 python3 drive_final.py "$WORK/logs/final.log" \
  /tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img \
  'hello_dyn; echo status_hello=$?@@status_hello=' \
  'pthread_test; echo status_pt=$?@@status_pt=' \
  'seccomp_test; echo status_sc=$?@@status_sc=' \
  't1; echo status_t1=$?@@status_t1=' \
  't2; echo status_t2=$?@@status_t2=' \
  'fsmap; echo status_fsmap=$?@@status_fsmap=' \
  'deadlock_stress; echo status_ds=$?@@status_ds=' \
  '/usr/lib/firefox/firefox-bin --version; echo status_ffbin=$?@@status_ffbin='
```

El test `deadlock_stress` (en `guest/deadlock_stress.c`, embebido por
`gen_ramfs.py`) hace: create/join secuencial ×4 (patrón de arranque de
Firefox), cadena de mutex A→B con 4 hilos y yield intermedio, y
productor/consumidor con condvar.

## Reproducibilidad

Aplicado a la base ff-final y compilado con el mismo rootfs, el parche
reproduce el ELF booteado bit a bit:

```
e813ae8ed02b64a8e24c38903342ab4d86d077fa5b93b8f54b2ba81d4d6f0310  out/root-task.elf
```

## Instrumentación

El parche incluye el detector de deadlock y los dumps usados para el
diagnóstico (documentados en `evidence/final-vm4/deadlock/RESULT.md`): dump por
hilo con contexto seL4 guardado y `never-ran`, dumps periódicos/ociosos,
timeout-unpark, y logs de futex/pipe/threads. Son verbosos a propósito; se
pueden quitar sin tocar los fixes. Nota: no se debe leer el TCB del hilo cuyo
reply está pendiente (en este kernel corrompe su contexto guardado).
