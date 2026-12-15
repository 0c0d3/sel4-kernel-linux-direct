# Plan por milestones

## M0 — Scaffold e inventario (esta carpeta)

- Directorio independiente creado.
- Inventario de fundamentos previos sin copiar código todavía:
  `../sel4-linux-integration`, `../lfs-on-sel4`, `../sel4-linux-compat`.
- Chequeo de entorno del host con `scripts/check-env.sh`.

## M1 — Baseline verificado (sin cambios)

- Clonar seL4 en `work/` en un commit exacto y documentado.
- Configurar el perfil verificado publicado para la plataforma elegida
  (sin variants extra) y registrar fingerprint: commit, flags
  (`gen_config.h`), toolchain y hashes de artefactos.
- Bootea sel4test en QEMU y guardar log en `evidence/`.

Criterio de salida: baseline reproducible y checker de configuración en verde.
Sin esto, ningún resultado de verificación posterior tiene significado.

## M2 — Primer experimento dentro del kernel

Un solo subsistema por vez. Primer candidato: consola/serial o stub
virtio-console ya existente en la plataforma, y luego virtio-net por polling.

Por cada experimento:

1. Parche mínimo en `patches/` contra el commit del baseline.
2. Build en `work/` sin reutilizar artefactos del baseline.
3. Boot en QEMU del mismo entorno.
4. Fingerprint + checker: qué flags/commit/toolchain difieren y qué reclamo
   de verificación sobrevive o cae.

Criterio de salida: tabla honesta `cambio | build | boot | verificación`.

## M3 — Userspace Linux directo sobre el kernel modificado

- Ejecutar primero un ELF estático mínimo (`write`/`exit_group`).
- Después busybox/musl estático x86_64 (`sh`, comandos básicos).
- Sin imagen de kernel Linux y sin VMM guest en esta ruta.

## M4 — Userspace tipo distro (x86_64)

- Rootfs x86_64 estático clase LFS/BusyBox primero en ramfs.
- Dynamic linking (PT_INTERP), `/proc`, señales, `clone`/`futex` según tests.
- Red y block reales recién cuando M2/M3 estén probados.

## M5 — Informe de verificación

- Diff de TCB entre baseline verificado y kernel modificado.
- Lista de propiedades que se mantienen, se pierden o quedan no probadas.
- Decisión explícita: seguir como experimento de investigación o volver la
  funcionalidad a espacio de usuario conservando el kernel verificado.
