# fusion-image-tls — F2 + W1 loader + W2 red + TLS real + W3 gráficos, UNA imagen

Árbol fusionado del dispatcher F2 con las tres integraciones (W1 → W2 → W3,
igual que `../fusion-image/`) **más TLS real habilitado** (`W2_WITH_TLS=1`)
sobre el kernel seL4 **prístino** first-build
(`kernel-x86_64-pc99`, sha256 `cfefdf28…04fdf50a`). Todo userspace/root-task;
cero cambios de kernel. Se conserva el 002 de `../network-tls/tls-unlock/`
(sin `wrfsbase`, libssl/libcrypto reconstruidas sin stack-protector) y se
resuelve el presupuesto del cnode raíz (8192 slots fijos del kernel).

Resultado: **un único boot** con shell BusyBox → `hello` estático →
`hello_dyn` (exit 42) → DNS+HTTP (`NETTEST PASS`, wget) → **TLS 200**
(`TLSTEST PASS`, `W2-TLS-MARKER`) → gfx virtio-gpu (`GFXAPP_READY`,
screendump, teclas, ESC) → shell. Evidencia:
`../../evidence/final-vm4/fusion-tls/RESULT.md`.

## Qué contiene

| Archivo | Qué es |
|---|---|
| `fusion-tls.patch` | Diff contra `../fusion-image/` (árbol completo de esta entrega). |
| `Makefile`, `src/`, `gen_ca_c.py` | Árbol compilable: root_main/syscall_core/gen_ramfs/linker.ld + F4 loader + `src/f5/*` (red, TLS, stubs OpenSSL). |
| `guest/` | Fuentes guest: hello*/uname* (W1), `nettest.c` (W2), `tlstest.c` (TLS), `gfx_app_sel4.c`+`text_ui` (W3, con dibujo directo al fb). |
| `build_rootfs.sh` | Rootfs = B1 (`/init` shell original) + glibc + guests W1/W2/W3 + `tlstest`. |
| `build_openssl.sh` | Reconstruye OpenSSL 3.0.13 pineado (sha256 `88525753…`) con `-O2 -fno-stack-protector -ffunction-sections -fdata-sections`. |
| `drive_fusion.py` | Harness de UN boot: serial pty + monitor + slirp + virtio-gpu + servidores HTTP/HTTPS reales; secuencia por marcadores. |
| `run.sh` | Build + boot reproducibles (imprime `ALL_PASS` y las líneas clave). |
| `test-certs/` | CA/cert y clave autofirmados de prueba (SAN `localhost`, válidos a 2036). Demo, no producción. |

## Uso

```bash
# necesita OpenSSL estático ya reconstruido (o constrúyalo una vez):
bash src/fusion-image-tls/build_openssl.sh /tmp/opencode/fusion-tls-work/openssl
# build + boot único:
WORK=/tmp/opencode/fusion-tls-work bash src/fusion-image-tls/run.sh
```

## Presupuesto de cnode (por qué TLS entra acá)

El cnode raíz tiene 8192 slots fijos por `CONFIG_ROOT_CNODE_SIZE_BITS=13`
del kernel prístino (no se puede agrandar sin recompilar el kernel: prohibido).
Cada página de la imagen del root-task y cada cap de runtime consume un slot.
Reducciones aplicadas (medidas, ver RESULT):

- arena OpenSSL 6 MiB → 3 MiB (pico medido en host: 1,34 MiB);
- OpenSSL reconstruido `-O2` + secciones por función y link `--gc-sections`
  (+ `.eh_frame` descartado);
- `MAX_PROC 12→6`, `MAX_PAGES 8192→4096` (BSS de `procs` 2,4 MB → 0,8 MB);
- ramfs: `uname` como symlink a busybox y una sola copia de `ld-linux`;
- backing de virtio-gpu (768 frames) diferido al primer uso de `/dev/fb0`;
- `gfx-app` dibuja directo en el fb mapeado (sin shadow de 3 MiB).

Pico final del boot de evidencia: **7654/8192** slots (538 libres).

## Limitaciones (heredadas, no maquilladas)

- Entropía TLS demo (`rdtsc`+xorshift): handshake y verificación reales, pero
  **no apta para claves reales**. Tiempo fijo al build (`F5_FIXED_TIME`).
- TCP F5: una conexión a la vez, sin retransmisión, polling sin IRQ.
- Gráficos: framebuffer directo 1024×768, sin compositor; teclado PS2 polling.
- Dinámico (W1): arena ET_DYN fija y `protect` no-op (heredado).
- OpenSSL sin stack protector en estos objetos (costo del 002, declarado).
