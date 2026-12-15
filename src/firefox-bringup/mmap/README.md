# ff-mmap — precarga mínima en LD_SO (primer desbloqueo de Firefox)

Parche mínimo sobre el loader dinámico de W1 (`src/dynamic-loader/seL4-integration/`):
en modo **LD_SO** se precargan **solo `main` + intérprete**; la clausura `DT_NEEDED`
la resuelve `ld.so` en runtime, como en Linux. Antes se precargaba también toda la
clausura, y `ld.so` volvía a mapear cada dependencia: doble copia de cada librería
en el registro de páginas y caps de frames del proceso.

## Archivos

| Archivo | Qué es |
|---|---|
| `ff-mmap.patch` | Fix (1 hunk, `dynamic_loader.c`). Aplica limpio sobre W1: `patch -p1 < ff-mmap.patch` desde la raíz del proyecto W1. |
| `test-rootfs-gen_ramfs.patch` | Solo para reproducir el intento: suma `firefox-bin`, stub, `dependentlibs.list` y la clausura de `ldd firefox-bin` al ramfs del test (no es parte del fix). |

## Reproducir

```sh
SB=/tmp/opencode/sel4-direct7/ff-mmap
# rootfs de prueba = B1 + guests F4 + archivos de Firefox (los del probe)
cp -a '/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/src/dynamic-loader/seL4-integration' "$SB/dispatcher"
cd "$SB/dispatcher" && patch -p1 < .../ff-mmap.patch
cd "$SB/dispatcher" && rm -f build/ramfs_data.h && make -j3 ROOTFS="$SB/rootfs"
cd "$SB" && INITRD="$SB/dispatcher/out/root-task.elf" python3 drive_firefox.py "$SB/logs/variant2.log"
```

Kernel: seL4 prístino first-build `cfefdf28…` (sin parches).

## Resultado (evidence/final-vm4/mmap/RESULT.md)

- Antes: `firefox-bin` moría en el `mmap` runtime de `libm.so.6` → `exit 127`.
- Después: `ld.so` completa la carga y `firefox-bin` entra a `main`; el nuevo
  terminal es `MOZ_CRASH(Failed to create process uptime thread.)` (threads,
  capa siguiente). `hello_dyn` sigue saliendo 42 en el mismo boot.
