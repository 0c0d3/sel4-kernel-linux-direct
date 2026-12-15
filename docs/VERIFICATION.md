# Plan de verificación

Regla base: la prueba de seL4 aplica a un artefacto exacto
(commit × arquitectura × plataforma × flags × toolchain). Por eso este
proyecto separa siempre dos columnas: **baseline** y **modificado**.

## Baseline (M1)

1. Fijar commit de seL4 y registrar `git rev-parse HEAD`.
2. Usar el perfil verificado publicado para la plataforma, sin variants.
3. Registrar:
   - `gen_config.h` completo,
   - versión de compilador/linker,
   - SHA256 de kernel e imagen de test,
   - log de QEMU.
4. Guardar en `evidence/baseline-fingerprint.txt`.

## Experimento (M2 en adelante)

Por cada parche dentro del kernel:

1. Registrar el diff exacto contra el commit baseline.
2. Rebuild desde cero en un directorio limpio.
3. Correr el checker de configuración de flags y comparar fingerprints.
4. Clasificar el resultado:
   - reclamo verificado intacto,
   - reclamo degradado a "testeado, no verificado",
   - build/boot roto.
5. Nunca presentar tests en QEMU como si fueran la prueba formal.

## Hipótesis a medir (no asumir)

- Un toggle de configuración ya puede invalidar el reclamo publicado.
- Código nuevo dentro del kernel sin especificación/refinamiento no puede
  heredarse como verificado.
- El costo real de re-verificar se estima por subsistema, no en bloque.

## Evidencia mínima por experimento

```text
evidence/<experimento>/
  fingerprint.txt
  build.log
  qemu-boot.log
  verification-check.txt
  RESULT.md
```
