# guest-integration (W2) — stack F5 alcanzable desde el guest F2

Integración del stack de red/TLS de F5 (`src/network-tls/`) como servidor
**en espacio de usuario** alcanzable por syscalls de socket desde el guest
BusyBox que bootea F2 (`src/personality-dispatcher/`). Kernel seL4
**prístino** (first-build `kernel-x86_64-pc99`), sin tocar el kernel ni
`src/personality-dispatcher/` original: todo vive en una **copia** del
dispatcher en sandbox y se entrega como parche.

## Decisión de arquitectura (importante)

F5 entrega un **PD Microkit** (`pd/net_pd.c` + `net_pd.system`). F2 **no es
Microkit**: es un root-task bare-seL4 (ELF como initrd del kernel
first-build, bootinfo crudo, sin initialiser ni canales Microkit). No existe
un canal por el que ese root-task pueda hablar IPC con un PD Microkit en
este sistema. Por lo tanto el puente que cierra sobre esta base es:

```
guest BusyBox (F2) --syscalls socket--> dispatcher F2 (copia W2)
                                            |  plat_net_* (syscall_core.h)
                                            v
                                  puente en root_main.c (este parche)
                                            |  net_api + tcpip_min + dns_min
                                            |  virtio_net_legacy (BAR0 IO, polling)
                                            +-- QEMU slirp 10.0.2.0/24
guest --syscall privada 9999--> tls_client/OpenSSL en el root (TLS, bloqueado: ver RESULT)
```

Es decir: el stack F5 se **enlaza dentro del root-task** (sigue siendo
userspace, sigue siendo el kernel prístino) y el guest bloqueado en el
fault de su syscall es atendido por el dispatcher haciendo polling del NIC
por él — el mismo patrón de spin-poll de `net_pd.c`, adaptado a IOPort caps
(PCI config + BAR0 descubierta por escaneo PCI) y a DMA contiguo obtenido
por retype en ventana + `X86PageGetAddress` (ver parche, sección DMA).
La alternativa «dos PD Microkit con canal» exigiría portar F2 a Microkit:
fuera de alcance de esta tarea y incompatible con el kernel first-build
exigido.

## Contenido

| Archivo | Qué es |
|---|---|
| `001-dispatcher-socket-bridge.patch` | Diff completo contra los originales de `src/personality-dispatcher/` (`Makefile`, `src/root_main.c`, `src/syscall_core.c`, `src/syscall_core.h`, `src/gen_ramfs.py` en el layout de sandbox `disp/`). Incluye el puente `plat_net_*`, DMA, driver glue, casos de socket 41–55 + 9999, poll/select/epoll, y los helpers freestanding (`snprintf/sscanf/strtol/strtoul/atoi/strchr/strstr`). |
| `nettest.c` | Guest estático de prueba: DNS manual por UDP→socket, HTTP por TCP con `sendmsg/recvmsg/poll` (ronda 1) y `send/recv/epoll` (ronda 2), `shutdown(WR)`, `getpeername`. Verifica marcador `W2-NET-MARKER` y status 200. |
| `tlstest.c` | Guest de la syscall privada 9999 (TLS vía `tls_client`/OpenSSL en el root). |
| `drive_net.py` | Driver QEMU (serial pty + usernet + virtio-net-pci), usado para los boots de evidencia. |
| `https_server.py` | Copia del server HTTPS de F5 (`host/https_server.py`). |
| `run_qemu_net.sh` | Reproducción completa: copia dispatcher+F5 a sandbox sin espacios, aplica el parche, compila `nettest/tlstest`, genera cert local, buildea el root-task integrado y bootea contra `http.server`/`https.server` reales del host. |

Fuentes F5 usadas **sin cambios** salvo dos adaptaciones de sandbox
(documentadas en el script): copia plana a `src/f5/` (un include en
`tls_client.h`) y arena de stubs OpenSSL 16 MiB → 6 MiB (el BSS de 16 MiB
agotaba la cnode raíz de 8192 slots al bootear el kernel; ver RESULT, boot 5).
Copiadas desde `../src/net/{tcpip_min,dns_min,net_api}` + `../src/driver/`
+ `../src/tls/{tls_client,openssl_freestanding_stubs}` en tiempo de build
por `run_qemu_net.sh`; no se duplican en este directorio.

## Uso rápido

```bash
bash run_qemu_net.sh http    # nettest + wget numérico  (PASS)
bash run_qemu_net.sh tls     # + wget localhost + tlstest (TLS bloqueado, ver RESULT)
```

Requisitos: gcc host, python3, openssl CLI, `libssl.a/libcrypto.a` de host,
QEMU x86_64; rootfs B1 en `/tmp/opencode/sel4-direct/userspace/rootfs`
(ruta por defecto de F2) y kernel first-build prístino. Sin sudo ni paquetes.
Sandbox por defecto: `/tmp/opencode/sel4-direct5/network-int` (sin espacios).

Resultado y evidencia: `evidence/final-vm2/network/RESULT.md` (+ log serial
final `serial-final.log`). Limitaciones heredadas de F5 (1 conexión TCP sin
retransmisión, sin IRQ/polling, entropía TLS demo rdtsc **no apta para
claves reales**) y el bloqueo TLS exacto están escritos ahí sin disfrazar.
