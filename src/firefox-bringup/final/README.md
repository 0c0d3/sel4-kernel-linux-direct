# ff-final — integración final Firefox (W1 + mmap + dynlib + threads + bpf)

Un solo parche de integración, `ff-final.patch`, **contra W1 prístino**
(`src/dynamic-loader/seL4-integration`), que combina las cuatro capas
entregadas por separado:

| Capa | Entrega base | Qué aporta |
|---|---|---|
| ff-mmap | `src/firefox-bringup/mmap/` | precarga mínima en `LD_SO` (main + intérprete) |
| ff-dynlib | `src/firefox-bringup/dynlib/` | file layer FF-FS, mmap file-backed genérico, límites ampliados |
| ff-threads | `src/firefox-bringup/threads/` | hilos reales `CLONE_THREAD` (TCB seL4 por hilo), futex park/wake, TLS/FS por hilo |
| ff-bpf | `src/firefox-bringup/bpf/` | seccomp-BPF real interpretado por el dispatcher |

Kernel seL4 **prístino** (no se recompila ni parchea):
`sel4-linux-integration/first-build/kernel-x86_64-pc99`,
sha256 `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`.

## Uso

```sh
# build + rootfs + boot completo (requiere el disco FF-FS de Firefox)
WORK=/tmp/opencode/sel4-direct7/ff-final \
FF_IMG=/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img \
  src/firefox-bringup/final/run_qemu_final.sh
```

Overrides: `WORK`, `KERNEL`, `BASE_SRC`, `B1_ROOTFS`, `FF_IMG`, `TIMEOUT`,
`SKIP_BUILD=1`, `SKIP_ROOTFS=1`. El script:
1. copia W1 y aplica `ff-final.patch` (`patch -p1`);
2. prepara el rootfs (B1 + guests dinámicos + tests de threads/seccomp),
   deja `libm/libstdc++/libgcc_s/libpthread/libdl` **fuera** del ramfs
   (ld.so las sirve del disco por FF-FS);
3. compila con `make -j3 ROOTFS=... KERNEL=...`;
4. bootea QEMU con `-drive ... virtio-blk` y corre: `hello_dyn`,
   `pthread_test`, `seccomp_test`, `t1`, `t2`, `fsmap`, `firefox-bin --version`.

Verificación de reproducibilidad del parche (corrida en este entregable):

```sh
cp -a src/dynamic-loader/seL4-integration /tmp/w1
cd /tmp/w1 && patch -p1 < .../final/ff-final.patch        # aplica limpio
make -j3 ROOTFS=<rootfs final> KERNEL=<kernel prístino>
sha256sum out/root-task.elf
# c1803ed69b1ad58c0867fa8b3809d5790b1910af51f89fd222ae856f4c4bc783  (== booteado)
```

El propio `run_qemu_final.sh` con `SKIP_BOOT=1` (en un `WORK` limpio)
reconstruye exactamente el mismo ELF: log en
`evidence/final-vm4/final/logs/repro-script.log`.

## Resolución de conflictos de la fusión

Base de trabajo: árbol `W1+ff-mmap+ff-dynlib` del sandbox `ff-dynlib`
(`root-task.elf` `c007192b…`, el booteado de esa entrega). Sobre él se
fusionaron `ff-threads` (3 vías contra W1) y `ff-bpf` (3 vías contra
W1+threads) con `git merge-file`.

| Archivo | Conflicto | Decisión |
|---|---|---|
| `src/gen_ramfs.py` | entradas `FILES` de tests de threads y de seccomp contiguas | se conservaron **ambos** bloques |
| `src/root_main.c` `gmem_access` | dynlib: ventana con spans (LargePage) + GUARD; threads: demand-map de huecos | se combinó: demand-map si no hay entrada, luego la lógica de spans de dynlib |
| `src/root_main.c` `gmem_write` | threads duplicaba el bucle; dynlib ya delega en `gmem_access` | se conservó la llamada única de dynlib (ahora cubre demand y spans) |
| `src/root_main.c` VMFault | dynlib: demanda file-backed previa; threads: log con `tid` y `ft->tcb_cap` | ambos: pre-check de filemap + log/TBC por hilo |
| `src/syscall_core.c` mmap anónimo | dynlib: lazy total; threads: lazy sólo si `!fixed` | lazy total de dynlib (`vm_demand_page` cubre la región mmap) |
| `src/syscall_core.h` | — | fusión limpia |
| `prepare_rootfs.sh` | threads y bpf agregan compilaciones | unión (tests de threads + test de seccomp) |

## Ajustes propios de la integración (documentados en el RESULT)

- Presión de CNode: `MAX_PAGES 16384→4096`, `MAX_FILEMAPS 2048→1024`,
  `MAX_PTCACHE 1024→512`, `MAX_PROC 12→8` (todos siguen por encima del uso
  medido; el techo real es el CNode del root task, fijo por el kernel).
- **LargePage eager** al registrar un filemap: los chunks de 2 MiB cubiertos
  por el rango se mapean enteros (1 cap/2 MiB) antes de que un fault de 4 KiB
  instale una PT y bloquee la promoción para siempre.
- **Evicción de páginas file-backed limpias** bajo presión de CNode: se
  desmapea una página sólo si su contenido coincide con el archivo en disco
  (nunca se descarta suciedad), con edad LRU por página y bit “sucia”
  pegajoso; el fault siguiente la relee con `ff_fs_pread`.

## Límites / terminal actual de Firefox

En el boot final `firefox-bin --version` **no imprime** todavía
`Mozilla Firefox 162.0`: queda colgado en un futex entre hilos (el hilo
principal se estaciona esperando un lock cuyo dueño es otro hilo que no
vuelve a entrar al dispatcher). Es consistente con los límites ya
declarados por ff-threads (futex con timeout/requeue/PI/robustos
aproximados). Detalle exacto, gates y tabla de ciclos en
`evidence/final-vm4/final/RESULT.md`.
