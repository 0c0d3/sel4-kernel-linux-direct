# RESULT — W2: red F5 integrada al guest F2 sobre seL4

**Veredicto: link/ARP ✅ / DNS ✅ / TCP ✅ / HTTP ✅ (nettest propio + busybox `wget`) /
TLS ❌ bloqueado en el guest con causa exacta (log abajo).**
El guest es la shell BusyBox de F2 sobre el kernel seL4 prístino first-build
(`sel4-linux-integration/first-build/kernel-x86_64-pc99`, sin parches). El
stack F5 (driver virtio-net legacy polling + `tcpip_min`/`dns_min`/`net_api`)
corre **en espacio de usuario dentro del root-task dispatcher** (copia en
sandbox, nunca el original de F2) y atiende las syscalls de socket del guest
mientras éste está bloqueado en su fault — ver decisión de arquitectura en
`src/network-tls/guest-integration/README.md` (F2 es bare-seL4, no Microkit:
no hay canal Microkit posible hacia `net_pd`; el puente enlaza el mismo
código F5 en el dispatcher). Escrituras sólo en el sandbox
`/tmp/opencode/sel4-direct5/network-int/` (logs `iter-*.log` por boot) y en
los destinos `src/network-tls/guest-integration/` + este directorio.

## Estado por etapa (guest F2 → slirp → servidor real en host)

| Etapa | Resultado | Evidencia (log serial final, boot 9) |
|---|---|---|
| Link / virtio-net | ✅ | `[net] LINK vnl_init=0 features=0x79bf8064 qnum_rx=256 qnum_tx=256 mac=52:54:00:12:34:56`, PCI `3:0 1af4:1000 BAR0=0xc001` con cap IOPort en la base descubierta (sin asumir 0xC000) |
| ARP/IPv4 | ✅ | Cada `connect` resuelve ARP al gateway: `TCP ESTABLISHED ... arp=1 gw_mac_known=1 rx_frames=2` |
| DNS | ✅ | UDP guest→`10.0.2.3:53` emulado en el puente con `dns_resolve_a` de F5: `[net] DNS stage localhost -> 127.0.0.1 ok=1` + `NETTEST dns localhost -> 127.0.0.1 OK`. Ojo: `wget http://localhost/` se resolvió vía `/etc/hosts` del rootfs (127.0.0.1) y también pasó; la etapa DNS por red la prueba `nettest` con query real |
| TCP | ✅ | 4 conexiones secuenciales en el boot final (2× nettest + 2× wget), `local_port=49152..49155`, SYN/ACK/datos/FIN contra `python3 -m http.server` real |
| HTTP plano | ✅ | `NETTEST PASS` (ronda 1 `sendmsg/recvmsg/poll`, ronda 2 `send/recv/epoll`, ambas 200 + marcador `W2-NET-MARKER`, 327 B); busybox `wget` numérico y por `localhost` con `rc=0` y marcador impreso por la shell del guest. Host: 4× `GET / 200` en `iter-9-httpserver.log` |
| TLS | ❌ **bloqueado** | Handshake nunca arranca en el guest: el puente ejecuta `wrfsbase` (patrón F5 PD) para el canario `%fs` de OpenSSL y el rootserver muere con `#UD`. Causa y cita exacta abajo |

## Líneas clave del log final (`serial-final.log`, boot 9)

```text
[net] DMA reserved pages=48 slots=[5760,5808) untyped_cap=5726 paddr0=0x200000 vaddr=0x10000000000
[net] LINK vnl_init=0 features=0x79bf8064 qnum_rx=256 qnum_tx=256 mac=52:54:00:12:34:56 dma_needed=0x26000
[net] DNS stage localhost -> 127.0.0.1 ok=1 rcode=0 err=-
NETTEST dns localhost -> 127.0.0.1 OK
[net] TCP ESTABLISHED slot=0 local_port=49152 rx_frames=2 tx_frames=0 arp=1 gw_mac_known=1
NETTEST r1 done poll=1 epoll=0 bytes=327 status200=1 marker=1
NETTEST r2 done poll=0 epoll=1 bytes=327 status200=1 marker=1
NETTEST PASS
wget-num-rc=0            (busybox wget http://10.0.2.2:<port>/, marcador impreso)
wget-lh-rc=0             (busybox wget http://localhost:<port>/)
TLSTEST start ip=10.0.2.2 port=41425
[net] TLS wrfsbase attempt (cpuid.7 ebx9=0; F5 pattern, no gate)
Caught cap fault in send phase at address 0
while trying to handle:
user exception 0x6 code 0
in thread ... "rootserver" at address 0x4056da
```

## Bloqueo TLS exacto (no maquillado)

`tls_client` de F5 + OpenSSL estático enlazan y el código llega al handshake,
pero OpenSSL (objetos host con stack-protector) lee su canario de `%fs:0x28`
y el root-task arranca con `fs_base=0`. El patrón F5-PD instala un TCB falso
con `wrfsbase`. En **este** kernel eso es imposible:

- first-build: `config/kernel-gen_config.h` → `CONFIG_FSGSBASE_MSR 1`,
  `CONFIG_FSGSBASE_INST` **disabled** (el kernel no habilita CR4.FSGSBASE;
  `wrfsbase` → `#UD`, excepción 0x6, y el hilo `rootserver` no tiene handler
  para sus propios faults → muere el dispatcher en ese syscall).
- QEMU TCG ni siquiera reporta `CPUID.7.0:EBX[9]` para Nehalem ni qemu64 en
  esta sesión (boots 6–8: gate CPUID propio devolvió «no FSGSBASE» limpio,
  errno 95 al guest, sin romper la shell; boot 9 quitó el gate siguiendo el
  patrón F5 y se capturó el `#UD` de arriba).

El TLS de F5 **sí funcionó** en su PD Microkit (kernel del SDK con
FSGSBASE-INST y `+fsgsbase`); el bloqueo es de la combinación
*kernel first-build + root-task bare-seL4*, no del cliente TLS. Vías futuras
sin tocar el kernel prístino: ejecutar el handshake en un hilo worker con
`FS_BASE` cargado por `TCBWriteRegisters` (vía MSR, la que este kernel sí
soporta), o TLS del lado guest (OpenSSL en el binario del guest, cuyo
segmento TLS el dispatcher ya carga vía `arch_prctl`). Queda como trabajo
futuro explícito.

**Entropía (heredada de F5, aplica a la ruta TLS aunque hoy no complete):**
los stubs freestanding derivan aleatoriedad de `rdtsc`+xorshift y el tiempo
es fijo al build. **No apta para proteger claves reales**; producción
requeriría PD de entropía/virtio-rng. La verificación de cadena+hostname sí
es real (`verify_peer=true` contra la CA embebida, cert autofirmado local
con SAN `localhost,127.0.0.1,10.0.2.2`).

## Syscalls de red en el dispatcher (copia W2)

Implementadas en `syscall_core.c` + puente `plat_net_*` en `root_main.c`
(fd nuevo `FD_SOCK`; `read/write` sobre el socket equivalen a recv/send):

| nr | Syscall | Estado |
|---|---|---|
| 41 | `socket(AF_INET, SOCK_STREAM\|SOCK_DGRAM)` | ✅ (`EAFNOSUPPORT`/`EPROTONOSUPPORT` mapeados; `SOCK_NONBLOCK/CLOEXEC` desde el tipo; 2º TCP activo → `EMFILE`) |
| 42 | `connect` | ✅ TCP bloqueante (ARP+SYN, errores mapeados por string de `net_api`); UDP fija destino |
| 44 / 45 | `sendto` / `recvfrom` | ✅ stream y DNS-emu UDP (`MSG_PEEK` → `EOPNOTSUPP`) |
| 46 / 47 | `sendmsg` / `recvmsg` | ✅ iov gathering/scattering (sin ancillary/control) |
| 48 | `shutdown(RD/WR/RDWR)` | ✅ WR envía FIN vía `tcpip_tcp_close` |
| 49 | `bind` | ✅ registra puerto (sin enforcement) |
| 51 / 52 | `getsockname` / `getpeername` | ✅ |
| 54 / 55 | `setsockopt` / `getsockopt` | ⚠️ setsockopt acepta-e-ignora (ret 0); get devuelve `SO_TYPE/SO_ERROR/SO_REUSEADDR/SO_BROADCAST/SO_SNDBUF/SO_RCVBUF/SO_KEEPALIVE/SO_PROTOCOL/SO_DOMAIN`, resto `ENOPROTOOPT` |
| 9999 | *(privada W2)* `tls_http_get(ip,port,sni,path,out,cap)` | ⚠️ enlaza y despacha; bloqueada en `wrfsbase` (arriba) |
| 7 / 271 | `poll` / `ppoll` | ✅ rama `FD_SOCK` (POLLIN/POLLOUT/POLLHUP) con re-pump acotado |
| 23 / 270 | `select` / `pselect6` | ✅ rama read-set para sockets |
| 213/291, 232/233/281 | `epoll_create*` / `epoll_ctl` / `epoll_wait`(+pwait) | ✅ readiness real para `FD_SOCK` en wait (create/ctl ya existían en F2) |
| 43 / 50 / 53 | `accept` / `listen` / `socketpair` | ❌ `EOPNOTSUPP` (stack cliente, sin listening) |
| — | UDP a destino no-DNS | ❌ `EOPNOTSUPP` (emulación DNS acotada a `10.0.2.3:53`; qtype≠A → respuesta NODATA an=0) |
| — | IPv6, `MSG_PEEK`, control messages, TCP simultáneas | ❌ fuera del alcance F5 (ver limitaciones) |

## Ciclos prueba→error→corrección (boots QEMU: 9, uno sobre la guía ~8)

1. **Boot 1**: shell+nettest OK, pero DMA bloqueado (`PDPT_Map err=8`
   DeleteFirst: VA de DMA en PML4 idx0 ocupado — yo cargué un cero de más en
   la constante) y retorno de errores positivo en el puente (fd fantasma 19,
   `errno=9`). Fixes: VA `(2ULL<<39)`, errno negativos consistentes.
2. **Boot 2**: DNS+TCP+HTTP ronda 1 ✅; la 2ª conexión colgaba — `tcpip_min`
   deriva ISS=puerto determinista y el stack fresco reutilizaba
   puerto+ISS de la ronda 1 (slirp lo trata como retransmisión TIME_WAIT).
   Fix: preservar `next_ephemeral` entre reinits en el puente.
3. **Boot 3**: `NETTEST PASS` ambas rondas. (El `epoll_wait=-1` era bug de mi
   nettest — literal 3 en vez del fd de epoll — corregido en fuente.)
4. **Boot 4**: + `wget` numérico ✅ (`rc=0`, 3er GET 200 en host).
5. **Boot 5**: murió en el boot del kernel antes del guest: el BSS del arena
   OpenSSL de 16 MiB llevaba la imagen a 32 MiB y agotó la cnode raíz de
   8192 slots (`can't add another cap...` en `boot_sys.c:725`). Fix: arena
   6 MiB en la copia de stubs + pila raíz 128 KiB→1 MiB.
6. **Boot 6**: nettest + wget numérico + wget `localhost` ✅; TLS rechazado
   limpio por mi gate CPUID (errno 95, shell intacta).
7. **Boot 7**: `level=13` en el modelo Nehalem no expuso FSGSBASE; TLS igual.
8. **Boot 8**: modelo `qemu64,+fsgsbase` (el de F5): HTTP/wget re-PASS, CPUID
   sigue sin el bit en TCG → mismo rechazo limpio.
9. **Boot 9 (final, este log)**: sin gate (patrón F5 puro): HTTP/wget
   re-PASS y captura del `#UD` exacto en `wrfsbase`, bloqueando TLS.

## Limitaciones honestas (heredadas de F5 salvo indicado)

- **Una sola conexión TCP activa** (segunda `socket()` → `EMFILE`), sin
  retransmisión TCP, sin fragmentación, buffers RX 8 KiB: páginas chicas
  contra servidores locales/slirp. Sin IRQ (polling continuo del dispatcher;
  `poll` infinito/timeout son aproximaciones acotadas por rondas, documentadas
  en el parche). Sin listening/accept: sólo cliente.
- DMA contiguo reservado al boot por retype en ventana desde un untyped
  RAM intacto, verificado página a página con `X86PageGetAddress` antes de
  mapear; si el entorno no lo permite, la red se deshabilita con log
  `BLOCKED` y la shell sigue booteando (degradación elegante, probada en boot 1).
- TLS: ver bloqueo y entropía demo arriba. El código TLS queda enlazado
  (`W2_WITH_TLS=1` por defecto en el Makefile de la copia; `W2_WITH_TLS=0`
  lo excluye) pero **no** debe presentarse como TLS funcional en el guest.
- `setsockopt` es no-op aceptado; timeouts de socket no se modelan (los
  timeouts internos son rondas de polling de `net_api`, 3000 como en el PD).

## Entregables y reproducción

```
src/network-tls/guest-integration/
  README.md                        arquitectura + cómo reproducir
  001-dispatcher-socket-bridge.patch   diff completo (verificado: aplica limpio
                                       sobre los originales y compila; build
                                       de verificación en sandbox/verify/)
  nettest.c  tlstest.c             guests de prueba (estáticos, int 0xC8 vía gen_ramfs)
  drive_net.py  https_server.py    driver QEMU + server HTTPS
  run_qemu_net.sh                  setup+build+boot http|tls en sandbox sin espacios
evidence/final-vm2/network/
  RESULT.md (este archivo)  serial-final.log (boot 9 completo)
  iter-9-httpserver.log  iter-9-httpsserver.log   (servers reales del host)
```

```bash
bash src/network-tls/guest-integration/run_qemu_net.sh http   # PASS esperado
bash src/network-tls/guest-integration/run_qemu_net.sh tls    # TLS: bloqueo #UD esperado
```

Sandbox con todos los logs por ciclo: `/tmp/opencode/sel4-direct5/network-int/logs/`.
Sin sudo, sin paquetes, sin tocar kernel, F2 original, F4 ni F6.
