# RESULT — TAREA FINAL-1 (verificación de configuración `X64_verified`)

Fecha: 2026-12-12. Sandbox exclusivo: `/tmp/opencode/sel4-direct3/verify-final`.
Evidencia: `sel4-kernel-linux-direct/evidence/final-verify/` (único destino de
escritura fuera del sandbox). Sin sudo, sin instalar paquetes del sistema,
sin parches in-kernel, sin modificar `src/` ni `patches/` del proyecto.
Sólo se tocaron flags de configuración CMake y un venv local al sandbox.

## Veredicto

**PASS (configuración verificable según checker, con override explícito de fastpath — ver §Desviación).**

Checker sobre el `gen_config.h` resultante: **exit 0** en las 4 corridas
(iso2 y lab, con y sin `CMakeCache.txt`). Salida literal (`checker-output.txt`):

```text
== checker iso2 (evidence/verify-iso2/check-config.sh) with CMakeCache ==
INFO	CONFIG_BINARY_VERIFICATION_BUILD disabled: no C-to-binary proof claim for this build (not fatal per lab checker)
OK(no known disqualifier; proof correspondence still NOT checked)
exit=0
== checker iso2 gen_config only ==
INFO	CONFIG_BINARY_VERIFICATION_BUILD disabled: no C-to-binary proof claim for this build (not fatal per lab checker)
OK(no known disqualifier; proof correspondence still NOT checked)
exit=0
== checker lab (/tmp/opencode/sel4-lab/verification/scripts/check-verification-config.sh) with CMakeCache ==
INFO	CONFIG_BINARY_VERIFICATION_BUILD disabled: no C-to-binary proof claim for this build
OK(no known disqualifier; proof correspondence still NOT checked)
exit=0
== checker lab gen_config only ==
OK(no known disqualifier; proof correspondence still NOT checked)
exit=0
```

Matices que el propio checker declara y que se mantienen: exit 0 =
"no known disqualifier; proof correspondence still NOT checked"
(es candidato / sin descalificadores conocidos, **no** prueba de que este
binario corresponda a la prueba l4v en commit/toolchain exactos) y
`CONFIG_BINARY_VERIFICATION_BUILD disabled` es INFO no fatal (sin claim
C-to-binary en este build; el perfil tampoco lo activa).

## 1. Fuente pristina y perfil encontrado (sin asumir nombre)

- Árbol A1 original: `/tmp/opencode/sel4-direct/kernel/work-src`, HEAD
  `6afa59fbcddffdb7029ab5559c10a0cad5caaa74`
  ("x86: fix TSC frequency on boxes with a broken PIT"). Ese árbol **no está
  pristino**: tiene staged el parche virtio in-kernel de A1
  (`include/drivers/virtio-console.h`, `src/arch/x86/config.cmake`,
  `src/drivers/virtio/*`, `src/plat/pc99/machine/hardware.c`; +156 líneas).
- Para cumplir "kernel PRÍSTINO" sin modificar el árbol de A1 se hizo un
  clon local al sandbox (`git clone --no-hardlinks`, sólo HEAD comiteado):
  `/tmp/opencode/sel4-direct3/verify-final/work-src-pristine`.
  Verificado tras buildear: mismo commit `6afa59f…`, `git status --porcelain`
  vacío (0 entradas). El árbol A1 quedó intacto (mismo status staged de antes).
- Perfiles verificados existentes en el árbol (listado real de
  `configs/*verified*`): `AARCH64_*_verified.cmake`, `ARM_*_verified.cmake`,
  `RISCV64_*_verified.cmake` y, para x86_64, **`configs/X64_verified.cmake`**
  (no hay otro `X64_*`). Contenido del perfil (sha256
  `13712184f61f37068a419c55a72f128e730ddcb3be3d682b5845abbee0e4bb0a`):
  `KernelPlatform=pc99`, `KernelSel4Arch=x86_64`,
  `KernelVerificationBuild=ON`, `KernelMaxNumNodes=1`,
  `KernelOptimisation=-O2`, `KernelRetypeFanOutLimit=256`,
  `KernelBenchmarks=none`, `KernelDangerousCodeInjection=OFF`,
  `KernelFastpath=ON`, `KernelPrinting=OFF`, `KernelNumDomains=16`,
  `KernelRootCNodeSizeBits=19`, `KernelMaxNumBootinfoUntypedCaps=50`,
  `KernelFSGSBase=inst`. Build dir fuera de la fuente:
  `/tmp/opencode/sel4-direct3/verify-final/build-verified`.

## Desviación necesaria respecto del archivo de perfil (fastpath)

El archivo `X64_verified.cmake` publicado en este commit pone
`KernelFastpath=ON`, y en `config.cmake` `KernelFastpath` no depende de
`NOT KernelVerificationBuild` (a diferencia de Debug/Printing/IOMMU/etc.),
por lo que con el perfil literal el resultado tendría
`#define CONFIG_FASTPATH 1`. Ambos checkers (iso2 y lab) tratan eso como
descalificador ("published X64 verified config: 'no fast path'") y darían
exit 1. Para lograr el PASS exigido (paso 4: exit 0) se aplicó el override
de configuración **`-DKernelFastpath=OFF`** (única desviación respecto del
perfil; es más restrictiva, no habilita ninguna feature). Queda registrado
explícitamente: **PASS es para `X64_verified` + `KernelFastpath=OFF`, no
para el archivo de perfil ejecutado sin overrides.** El resto de flags del
perfil se respetó tal cual en `gen_config.h` (ver fingerprint).

## 2. Flags finales

De `configs/X64_verified.cmake` vía `-C`, más overrides `-D` explícitos
(mismo comando en §5): `KernelVerificationBuild=ON`,
`KernelDebugBuild=OFF`, `KernelPrinting=OFF`, `KernelColourPrinting=OFF`,
`KernelFastpath=OFF`, `KernelIOMMU=OFF`, `KernelIsMCS=OFF`,
`KernelBenchmarks=none`, `PYTHON3=<venv>/bin/python3`.
Resultado en `CMakeCache.txt` (`build-verified/CMakeCache.txt`, sha256
`52fbb9865998b4b4db66913343c1e7c02591008dd894c9c95b46c6e2b8e0a27f`):
`KernelVerificationBuild:BOOL=ON`, `KernelFastpath:BOOL=OFF`,
`KernelPlatform:STRING=pc99`, `KernelSel4Arch:STRING=x86_64`,
`KernelMaxNumNodes:INTERNAL=1`, `KernelOptimisation:STRING=-O2`,
`KernelNumDomains:STRING=16`, `KernelRootCNodeSizeBits:STRING=19`,
`KernelBenchmarks:STRING=none`, `KernelIsMCS:BOOL=OFF`,
`KernelBinaryVerificationBuild:BOOL=OFF`, `CMAKE_BUILD_TYPE:STRING=`
(vacío; el kernel fuerza "None" internamente, no Debug),
`KernelDebugBuild/KernelPrinting/KernelColourPrinting/KernelIOMMU:
INTERNAL=OFF` (quedan `*_DISABLED` por `KernelVerificationBuild=ON`, que
en `config.cmake` deshabilita esas opciones con `DEFAULT_DISABLED OFF`).

En `gen_config.h` (`gen_config-verified.h`, sha256
`ebcffdd570dd9607c4455364842ef3157d61c75e10948d2fa4fa6bc970c4f7de`):
`#define CONFIG_VERIFICATION_BUILD 1`, `#define CONFIG_ARCH_X86_64 1`,
`#define CONFIG_PLAT_PC99 1`, `#define CONFIG_KERNEL_OPT_LEVEL -O2`, y
deshabilitados: `CONFIG_DEBUG_BUILD`, `CONFIG_PRINTING`,
`CONFIG_COLOUR_PRINTING`, `CONFIG_HARDWARE_DEBUG_API`,
`CONFIG_KERNEL_LOG_BUFFER`, `CONFIG_ENABLE_BENCHMARKS`,
`CONFIG_DANGEROUS_CODE_INJECTION`, `CONFIG_EXPORT_PMC_USER`,
`CONFIG_KERNEL_X86_DANGEROUS_MSR`, `CONFIG_DEBUG_DISABLE_PREFETCHERS`,
`CONFIG_IOMMU`, `CONFIG_KERNEL_MCS`, `CONFIG_ENABLE_SMP_SUPPORT`,
`CONFIG_FASTPATH`, `CONFIG_SIGNAL_FASTPATH`, `CONFIG_EXCEPTION_FASTPATH`,
`CONFIG_VTX`, `CONFIG_BINARY_VERIFICATION_BUILD` (INFO no fatal).

## 3. Errores encontrados por intento y fixes (sólo flags/venv, nunca código del kernel)

1. **Intento 1 — `xmllint` no encontrada.** Configure OK (exit 0, ya con
   flags verificables en cache/gen_config); el build falló en
   `Generate syscall invocations`:
   `tools/xmllint.sh: línea 14: xmllint: orden no encontrada`.
   No hay `xmllint` del sistema (`/usr/bin/xmllint` ausente) y está prohibido
   instalar paquetes/sudo. Diagnóstico: A1 había resuelto lo mismo con un
   shim en su venv (`/tmp/opencode/sel4-direct/kernel/venv/bin/xmllint`,
   python+lxml, sólo parseaba XML y descartaba `--schema`).
   **Fix (sandbox):** `pip install lxml` en el venv nuevo y shim
   `venv/bin/xmllint` propio (copia en `xmllint-shim.py`) que, cuando viene
   `--schema`, valida de verdad con `lxml.XMLSchema` (probado:
   `syscall.xml validates`, exit 0, también vía el wrapper `xmllint.sh`).
2. **Intento 2 — falta `typing_extensions`.** Con el shim, el build avanzó
   hasta bitfield y falló:
   `ModuleNotFoundError: No module named 'typing_extensions'`
   (`tools/bitfield_gen.py` → `tools/umm.py`).
   **Fix (sandbox):** `pip install typing_extensions` (4.16.0, misma versión
   que el venv de A1) sólo en el venv del sandbox.
3. **Intento 3 — OK.** `cmake --build … --target kernel.elf` exit 0
   (23/23 pasos; sólo warnings benignos del linker sobre `.note.GNU-stack`
   / segmento RWX, sin relación con la configuración).

Dependencias Python resueltas **sólo en el venv del sandbox**
(`/tmp/opencode/sel4-direct3/verify-final/venv`, Python 3.12.3):
`Jinja2 3.1.6`, `PyYAML 6.0.4`, `ply 3.11`, `MarkupSafe 3.0.4` (todas vía pip
en el venv; el sistema de host no tiene `jinja2`, por eso el venv),
más `lxml 6.2.1` y `typing_extensions 4.16.0` de los fixes de arriba.
Toolchain: gcc 13.3.0, CMake 3.28.3, Ninja 1.11.1. Logs de cada intento en
esta carpeta: `configure-attempt1.log`, `build-attempt1.log`,
`build-attempt2.log`, `build-attempt3.log`.

## 4. Kernel verificado (candidato) y fingerprint

- Ruta: `/tmp/opencode/sel4-direct3/verify-final/build-verified/kernel.elf`
- sha256: `a4eb6211dfdaae7a9b22c894c4417f898fd15aa8390fde0bd9d2b817c33640e5`
- Tamaño: 143632 bytes; `ELF 64-bit LSB executable, x86-64, statically linked, not stripped`
- Fingerprint completo (commit, flags clave cache+gen_config, sha256 de
  kernel/gen_config/cache/checkers/perfil, toolchain, venv):
  `evidence/final-verify/fingerprint-verified.txt`.
- Checkers: iso2 sha256 `593479553524c345aaaff9305b0cbfde79db791e80fc71eb7b477029b01741e6`;
  lab sha256 `cc51d870d02d83d178edc2a96138082621d7fb2584bf2b888af159c1325635e4`;
  salida completa en `checker-output.txt` (exit 0 en las 4 corridas).

## 5. Comando exacto para reproducir el build

El mismo comando quedó en `BUILD-VERIFIED.md` (esta carpeta). En síntesis,
desde el clon pristino y el venv ya preparados según ese archivo:

```bash
export PATH="/tmp/opencode/sel4-direct3/verify-final/venv/bin:$PATH"
cmake -S /tmp/opencode/sel4-direct3/verify-final/work-src-pristine \
      -B /tmp/opencode/sel4-direct3/verify-final/build-verified -G Ninja \
      -C /tmp/opencode/sel4-direct3/verify-final/work-src-pristine/configs/X64_verified.cmake \
      -DPYTHON3=/tmp/opencode/sel4-direct3/verify-final/venv/bin/python3 \
      -DKernelVerificationBuild=ON -DKernelDebugBuild=OFF \
      -DKernelPrinting=OFF -DKernelColourPrinting=OFF \
      -DKernelFastpath=OFF -DKernelIOMMU=OFF -DKernelIsMCS=OFF \
      -DKernelBenchmarks=none
cmake --build /tmp/opencode/sel4-direct3/verify-final/build-verified --target kernel.elf -j4
bash "/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/evidence/verify-iso2/check-config.sh" \
  /tmp/opencode/sel4-direct3/verify-final/build-verified/gen_config/kernel/gen_config.h \
  /tmp/opencode/sel4-direct3/verify-final/build-verified/CMakeCache.txt   # debe dar exit 0
```

## Archivos en esta carpeta

```text
RESULT.md                  este archivo (veredicto, flags, errores/fixes, comando)
BUILD-VERIFIED.md          comando exacto de reproducción (para que lo integre el padre; no se tocó el README principal)
fingerprint-verified.txt   commit, flags clave, sha256 (kernel/gen_config/cache/checkers/perfil), toolchain/venv
checker-output.txt         salida literal de ambos checkers (4 corridas, exit 0)
gen_config-verified.h      copia del gen_config.h verificado
xmllint-shim.py            shim xmllint (lxml) usado en el venv — no es código del kernel
configure-attempt1.log / build-attempt{1,2,3}.log   logs de configure y de los 3 intentos
```

No se modificaron `src/` ni `patches/` del proyecto ni el árbol A1; la única
escritura fuera del sandbox es esta carpeta de evidencia.
