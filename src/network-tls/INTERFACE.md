# INTERFAZ F5 <-> personality (F2): sockets de usuario sobre `net_pd`

## Estado de F2 al momento de esta entrega

En este árbol **no existe todavía un dispatcher de syscalls de socket**
(`src/personality-dispatcher/` contiene scripts de build/entorno; la
personality de `src/ubuntu-userland/` no implementa `socket/connect/...`).
Por lo tanto este documento fija la interfaz exacta que F2 debe exponer
para consumir este stack sin cambiar su código. El stack ya está
estructurado como **servidor userspace** (`pd/net_pd.c`, PD Microkit
`net_pd`): F2 actúa como cliente IPC y `net_pd` como servidor pasivo que
bloquea en cada llamada (patrón passive-server de Microkit).

```
guest/personality (F2) --seL4 endpoint/channel--> net_pd (este entregable)
                                                      |  net_api.c (stream)
                                                      |  tcpip_min/dns_min (wire)
                                                      |  virtio_net_legacy (BAR0 IO, polling)
                                                      +-- QEMU slirp 10.0.2.0/24
```

Integración pendiente (fuera de F5, no bloquea el merge del stack):
agregar al `.system` un `<channel>` entre el PD de la personality y
`net_pd`, y rutear las syscalls de abajo a llamadas IPC con pequeños
buffers compartidos (memory_region) para los payloads de send/recv.

## Syscalls/semántica requerida

Convención general: **bloqueantes** (el servidor `net_pd` es monohilo y
se procesa una llamada por vez), IPv4 solamente, y **una sola conexión
TCP activa** (limitación de `tcpip_min` de un socket; un segundo
`socket()` antes de `close()` devuelve `EMFILE`). Errores: se devuelve el
errno Linux indicado; nunca se inventan códigos.

| Syscall Linux | Mapeo exacto a este código | Semántica / errores |
|---|---|---|
| `socket(AF_INET, SOCK_STREAM, 0)` | reserva el único slot de `net_api` (`net_conn_t`) | Devuelve fd ≥ 3. `EAFNOSUPPORT` si domain≠AF_INET, `EPROTONOSUPPORT` si type≠SOCK_STREAM (UDP solo se usa internamente para DNS), `EMFILE` si ya hay conexión activa. |
| `connect(fd, {10.0.2.2\|ip_dst, port})` | `net_connect_tcp()` en `src/net/net_api.c`: ARP al next-hop (dst si está en la subred, si no gateway 10.0.2.2) + SYN/SYN-ACK/ACK bombeando frames | Bloqueante hasta ESTABLISHED. `EHOSTUNREACH` si ARP timeout, `ECONNREFUSED` si RST, `ETIMEDOUT` si SYN timeout. |
| `send`/`sendmsg(fd, buf, len, flags)` | `net_send_all()`: chunks ≤1000 B, un segmento TCP por chunk, espera ACK antes del siguiente (no hay retransmisión en `tcpip_min`: el link usernet/local es confiable en la práctica) | Devuelve `len` o -1/`EPIPE` si RST, `ETIMEDOUT` si no hay ACK. `flags`: solo se acepta 0 y `MSG_NOSIGNAL` (ignorado); otro flag → `EOPNOTSUPP`. |
| `recv`/`recvmsg(fd, buf, len, flags)` | `net_recv()`: bombea frames, responde ACKs vía `tcpip_handle_frame`, copia datos del buffer RX (8 KiB) | `>0` bytes, `0` = EOF ordenado (FIN del peer drenado), -1 con `ECONNRESET` (RST) o `EAGAIN` al agotar rondas de polling sin datos. `MSG_PEEK` → `EOPNOTSUPP`. Lecturas cortas permitidas (el llamador reintenta, igual que en sockets reales). |
| `poll`/`epoll_ctl(EPOLL_CTL_ADD)` | `net_poll_readable()`: hay datos en RX **o** FIN recibido. `EPOLLOUT` reportado cuando la conexión está ESTABLISHED y no hay TX sin ACKear (`snd_una == snd_nxt`) | Solo nivel (level-triggered): `EPOLLET` se trata como level. Timeout de poll = rondas de polling del driver (sin IRQ por ahora; ver §Driver). |
| `shutdown(fd, SHUT_WR)` | `tcpip_tcp_close()`: FIN|ACK | `SHUT_RD`: se marcan los datos RX como consumidos. `SHUT_RDWR`: ambos. |
| `close(fd)` | `net_close()` + libera el slot único | Idempotente; segundo close → `EBADF`. |
| resolución de nombres (`getaddrinfo` en la personality) | `dns_resolve_a()` en `src/net/dns_min.c`: query A UDP a `cfg.dns` (10.0.2.3 en usernet), sin caché, sin AAAA | `EAI_NONAME`/`EAI_AGAIN` según rcode/timeout de DNS. La personality debe cachear si quiere TTL. |
| TLS (extensión, no syscall Linux estándar) | `tls_client_handshake()` + `tls_client_read/write` en `src/tls/tls_client.c` sobre la conexión ya abierta con `connect()` | Propuesta: `socketoption SOL_TLS` o syscall propia `tls_handshake(fd, sni, ca_pem_ref)`. Verificación de cadena + hostname **obligatoria** salvo flag explícito insecure (logueado). En el PD el ancla CA va embebida (`f5_tls_ca_pem`); en integración, la personality la pasa por memoria compartida. |

## Debajo de la API (no expuesto a F2)

- **Driver**: `src/driver/virtio_net_legacy.{c,h}` — virtio-net PCI legacy
  (transicional 1AF4:1000) por BAR0 I/O con polling (sin IRQ). Requiere en
  el `.system`: ioport CF8 (PCI), ioport COM1 (log), ioport en la base de
  BAR0 (hoy 0xC000, verificado en runtime contra config space; si QEMU la
  asigna en otro lado el PD aborta en vez de tocar puertos ajenos), y una
  `memory_region` DMA con `phys_addr` explícita (hoy 0x20000000) cuyo
  `region_paddr` se inyecta a QUEUE_PFN/descriptores.
- **Buffers**: RX/TX de 2 KiB por descriptor, 32 en vuelo, colas del
  tamaño que anuncia el device (256). Página HTTP acotada por buffers de
  la persona llamante + 8 KiB de `tcpip_min` (pensado para respuestas
  chicas; descarta por ACK fuera de ventana si se excede).

## Lo que F2 NO debe asumir

- No hay retransmisión TCP, ni fragmentación, ni TCP listening, ni multi-conexión, ni IPv6, ni UDP de usuario (solo DNS interno).
- Sin IRQ: el polling consume CPU mientras espera (el llamador debe ceder el
  servidor IPC; con passive-server el timeout de scheduler lo maneja F2).
- La entropía TLS del guest es **demo-insegura** (ver RESULT.md §TLS guest):
  en producción debe venir de un PD de entropía/virtio-rng vía IPC.
