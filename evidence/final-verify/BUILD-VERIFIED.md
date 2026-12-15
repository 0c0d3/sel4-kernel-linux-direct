# BUILD-VERIFIED — comando exacto (TAREA FINAL-1, PASS)

Base verificable permanente propuesta para el proyecto (sólo se deja el
comando en esta carpeta de evidencia; su integración en el README principal
queda para el padre). Detalle y matices en `RESULT.md`; hashes en
`fingerprint-verified.txt`.

Resultado de este comando: `build-verified/kernel.elf` sha256
`a4eb6211dfdaae7a9b22c894c4417f898fd15aa8390fde0bd9d2b817c33640e5`,
checker de configuración exit 0 (sin descalificadores conocidos; la
correspondencia con la prueba l4v **no** la chequea el script).

Desviación clave: `configs/X64_verified.cmake` de este commit trae
`KernelFastpath=ON`; el comando de abajo lo pisa con
`-DKernelFastpath=OFF` porque ambos checkers lo descalifican
("'no fast path'"). Sin ese override el checker daría exit 1.

## Prerrequisitos (una vez, todo dentro del sandbox; sin sudo ni paquetes del sistema)

```bash
SB=/tmp/opencode/sel4-direct3/verify-final
EV="/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/evidence/final-verify"
mkdir -p "$SB"
# Fuente PRISTINA en el commit 6afa59f…: clon local (sólo HEAD comiteado) del
# árbol de A1, para excluir su parche virtio staged sin modificarlo.
git clone --no-hardlinks /tmp/opencode/sel4-direct/kernel/work-src "$SB/work-src-pristine"
git -C "$SB/work-src-pristine" rev-parse HEAD   # debe ser 6afa59fbcddffdb7029ab5559c10a0cad5caaa74
git -C "$SB/work-src-pristine" status --porcelain   # vacío = pristino

python3 -m venv "$SB/venv"
"$SB/venv/bin/python" -m pip install jinja2 pyyaml ply lxml typing_extensions
# xmllint del sistema no existe (/usr/bin/xmllint ausente): shim python/lxml
# en el venv (valida con XMLSchema si viene --schema). Copia versionada en
# la evidencia como xmllint-shim.py; su shebang apunta a $SB/venv/bin/python3,
# ajustar esa primera línea si el sandbox se mueve de ruta.
cp "$EV/xmllint-shim.py" "$SB/venv/bin/xmllint"
chmod +x "$SB/venv/bin/xmllint"
```

Versiones instaladas en el venv (Python 3.12.3): Jinja2 3.1.6, PyYAML 6.0.4,
ply 3.11, lxml 6.2.1, typing_extensions 4.16.0, MarkupSafe 3.0.4.

## Build verificado (comando exacto ejecutado)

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
```

Notas: `-C configs/X64_verified.cmake` aporta plataforma `pc99`, arch
`x86_64`, verificación ON, `-O2`, `MaxNumNodes=1`, `NumDomains=16`,
`RootCNodeSizeBits=19`, `MaxNumBootinfoUntypedCaps=50`, `FSGSBase=inst`,
`Benchmarks=none`, `DangerousCodeInjection=OFF`, `Printing=OFF`; los `-D`
posteriores pisan/aseguran los flags del gate. `KernelVerificationBuild=ON`
además deshabilita por sí mismo Debug/Printing/IOMMU/benchmarks/VTX en
`config.cmake`. El orden `-C` antes de los `-D` es el ejecutado (cache
resultante: `KernelFastpath:BOOL=OFF`, `KernelVerificationBuild:BOOL=ON`).

## Verificación del resultado (debe dar exit 0)

```bash
bash "/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/evidence/verify-iso2/check-config.sh" \
  /tmp/opencode/sel4-direct3/verify-final/build-verified/gen_config/kernel/gen_config.h \
  /tmp/opencode/sel4-direct3/verify-final/build-verified/CMakeCache.txt
# Esperado:
# INFO	CONFIG_BINARY_VERIFICATION_BUILD disabled: no C-to-binary proof claim for this build (not fatal per lab checker)
# OK(no known disqualifier; proof correspondence still NOT checked)
# exit=0
sha256sum /tmp/opencode/sel4-direct3/verify-final/build-verified/kernel.elf
# a4eb6211dfdaae7a9b22c894c4417f898fd15aa8390fde0bd9d2b817c33640e5  (con el toolchain de esta corrida: gcc 13.3.0 / CMake 3.28.3 / Ninja 1.11.1)
```
