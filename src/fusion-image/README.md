# fusion-image — F2 + W1 (loader dinámico) + W2 (red) + W3 (gráficos), una imagen

Copia fusionada del dispatcher F2 (`src/personality-dispatcher/`, **sin
modificar el original**) con las tres integraciones aplicadas en orden
**W1 → W2 → W3** sobre el kernel seL4 **prístino** first-build
(`kernel-x86_64-pc99`, sha256 `cfefdf28…`). Todo es userspace/root-task;
cero cambios al kernel. Sandbox de trabajo:
`/tmp/opencode/sel4-direct6/fusion/` (logs por ciclo en `cycles/`).

## Qué contiene

| Archivo | Qué es |
|---|---|
| `fusion.patch` | Diff único contra F2 original (layout de build `Makefile` raíz + `src/`). Incluye los archivos nuevos (`dynamic_loader.*`, `dynld_adapter.*`, `src/f5/*`) para ser autocontenido. Verificado: `patch -p1` sobre F2 limpio → árbol idéntico a este y `root-task.elf` byte-idéntico al booteado (sha `96148d41…`). |
| `Makefile` (+ `src/`, `gen_ca_c.py`) | Árbol completo y compilable (lo mismo que produce el parche). |
| `guest/` | Fuentes guest: `hello_dyn/uname_dyn/hello_nopie` (W1), `nettest.c` (W2), `gfx_app_sel4.c` + `text_ui` (W3). Copias de las entregas W1/W2/W3. |
| `build_rootfs.sh` | Rootfs = B1 con `/init` shell **original** (no el `init_sel4` de W3) + guests W1/W2/W3 + glibc host. |
| `drive_fusion.py` | Harness de UN boot: QEMU serial pty + monitor unix + slirp + virtio-gpu; secuencia por markers: shell → hello → hello_dyn → nettest → wget localhost → gfx-app (screendump gpu0 + sendkey) → ESC/shell. |
| `run.sh` | Build + boot reproducibles (resultado: `ALL_PASS`). |

## Uso

```bash
bash src/fusion-image/run.sh        # WORK=/tmp/opencode/sel4-direct6/fusion por defecto
# o a mano:
bash src/fusion-image/build_rootfs.sh /tmp/mi-rootfs
make -C src/fusion-image ROOTFS=/tmp/mi-rootfs W2_WITH_TLS=0   # OJO: make con espacios en la ruta del repo falla; copiar a un sandbox sin espacios (run.sh ya lo hace)
```

## Resolución de conflictos (detalle en `evidence/final-vm3/fusion/RESULT.md`)

R1 `Makefile` W1×W2 merged · R2 includes · R3 `gen_ramfs.py` (skip-if-missing
de W1 + entradas W2/W3 + hosts/resolv) · R4 `FD_SOCK`→`FD_FB` · R5 bloque de
boot W3 antes de la reserva DMA W2 · R6 rutas del diff W3 remapeadas ·
R7 **TLS apagado por defecto en esta imagen** (`W2_WITH_TLS=0`: caro en
slots de cnode al sumar loader+red+gfx). El bloqueo histórico de
`wrfsbase` quedó resuelto en `src/network-tls/tls-unlock/`; esa variante
TLS no está incluida acá · R8 alias
`__isoc99_sscanf` para builds sin TLS · **R9 cap IOPort PCI compartido**
(W3 emite `[cf8,cff]`; la re-emisión de W2 fallaba `err=9` — corrección del
ciclo 1→2) · R10 `/init` shell conservado, gfx en foreground · R11 sin
solape de VA (red idx2 / gfx idx1 / arena dynld en vspace guest) ·
R12 adaptaciones F5 de W2 retenidas dentro del parche.

## Resultado (boot único, evidencia final)

Shell BusyBox OK · `hello` OK · `hello_dyn` banner + exit 42 OK ·
`NETTEST PASS` (DNS+TCP+HTTP) y `wget http://localhost` rc=0 con marcador OK ·
`[vgpu] SUCCESS` + `GFXAPP_READY` + screendump gpu0 1024×768 no-negro
(diff 19,5 % tras teclas) + ESC y vuelta a la shell OK. TLS: no incluido
en esta imagen por presupuesto de cnode; el TLS real (sin `wrfsbase`,
HTTPS 200) se verificó en `src/network-tls/tls-unlock/`. Veredicto,
tabla por subsistema y limitaciones:
`../../../evidence/final-vm3/fusion/RESULT.md`.
