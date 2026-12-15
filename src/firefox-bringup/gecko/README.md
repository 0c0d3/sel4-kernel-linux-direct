# ff-gecko.patch - arranque de Gecko/GLib sobre el dispatcher seL4

Base: **ff-clock** (o sea, el árbol con `ff-clock.patch` aplicado sobre
ff-lastmile). El parche toca sólo `src/root_main.c`, `src/syscall_core.c` y
`src/syscall_core.h`; no toca el kernel.

```
cd proj && patch -p1 < ff-gecko.patch
make -j3 ROOTFS=<rootfs>
```

ELF reproducido: `08d7b9e5145f29ebadca26868fd5fcd519e78604c81805aa4a84032809669204`
(build clean-room desde una copia limpia de `ff-clock/proj`; idéntico al
booteado en el boot 9).

## Qué corrige

1. **Sonda de readiness de epoll** (`epoll_scan`): los llamadores desde
   `core_park_service` pasaban `evptr=0, maxev=0`; el bucle
   `count < maxev` no se ejecutaba nunca y un hilo parkeado en `epoll_wait`
   no podía despertar por readiness (sólo por timeout). Ahora, si no hay
   buffer de salida, se escanea el conjunto completo.
   Evidencia: `T tid=106 pk=7 ... dl=4295006172165998` junto a
   `epoll=0 n=1 fd18=1` y `pipe=3 count=11`.

2. **Layout de `struct epoll_event`**: Linux lo define *packed* en x86_64:
   12 bytes, `events` en +0 y `data` en +4. El código escribía 16 bytes por
   evento con `data` en +8, así que el guest leía `data=0` y no sabía qué fd
   tenía el evento: el hilo de eventos giraba en `epoll_wait` sobre el mismo
   fd listo sin despachar nada, y la condvar del arranque de Gecko nunca se
   señalizaba.
   Evidencia: boot 4 (con (1)) el hilo epoll gira `h0 nr=232 ret=1` sin leer
   fd 18; boot 7 (con (2)) el deadlock desaparece.

## Diagnóstico incluido

- Anillo cronológico de eventos futex (park, wake con tids despertados,
  clear_child_tid, unpark por timeout) volcado una sola vez al detectar stall.
- Volcado de stall único y completo: por hilo, estado de parking, registros,
  cadena `rbp`, stack scan resuelto contra filemaps, palabras del stack,
  objetos futex ±256 B, tabla de filemaps, tabla de fds/pipes/eventfd/epoll y
  censo de caps del CNode raíz.
- Disparador: idle con todos los hilos parkeados (sin deadlines) o firma de
  parqueo sin cambios durante 3000 mensajes con ≥5 hilos de `pid>2`.
- Los "watchdogs" de ff-clock que despertaban forzosamente a los futex
  (`futex_timeout_unpark`, `lm_watchdog_unpark`) quedan desactivados para
  observar el stall prístino en vez de enmascararlo.

## Límites conocidos

- No se produjo el PNG: el nuevo terminal es el agotamiento de los 8192 slots
  del CNode raíz (configuración del kernel prístino) al mapear memoria
  compartida. Las vistas `MAP_SHARED` minteadas por mapeo no son evictables.
- `posix_spawn`/vfork con `CLONE_VM` sigue sin soporte real (spawn de
  `gfxtest` = ENOSYS).
- Señales sin entrega real. Descartada como causa de este deadlock: una
  corrida de referencia del mismo binario en el host con todas las señales
  suprimidas (gdb `handle all nopass`) también produce el PNG.
- `libxul.so` está stripped: las cadenas internas quedan como offsets.

## Verificación

- `patch -p1 --dry-run` y build real sobre copia limpia de `ff-clock/proj`:
  ELF idéntico bit a bit.
- Kernel prístino `cfefdf28…` en todos los boots (no se recompiló ni parcheó).
- Detalle de ciclos, hilos parkeados y terminal exacto en
  `evidence/final-vm4/gecko/RESULT.md`.
