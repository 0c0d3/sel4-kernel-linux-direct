# RESULT — F5 red + TLS en espacio de usuario

**Veredicto: DNS ✅ / TCP ✅ / HTTP ✅ / TLS ✅ — en host y en guest QEMU.**
El guest es un PD Microkit (`net_pd`) sobre seL4 prístino (kernel del SDK
precompilado, sin parches): driver virtio-net legacy **en userspace**
(polling, sin IRQ), stack `tcpip_min`+`dns_min` reutilizado de
`lfs-on-sel4/src/net/`, y cliente TLS OpenSSL real enlazado estático con
stubs freestanding. No se tocó kernel, F2, F4 ni F6. Escrituras solo en
este destino y en el sandbox `/tmp/opencode/sel4-direct4/network/`
(logs `iter-*.log` y `final-*.log` ahí; copias de los finales en
`evidence/` de este directorio).

## Estado por capa

| Capa | Host (harness C + peer.py) | Guest QEMU (PD Microkit + slirp) |
|---|---|---|
| ARP/IPv4 | ✅ peer responde ARP 10.0.2.3/10.0.2.2 | ✅ slirp responde; reply visto en rxbuf0 con dump crudo (iter-6m/n) |
| DNS (UDP A) | ✅ `localhost → 127.0.0.1` vía resolver real del host (127.0.0.53) | ✅ `localhost → 127.0.0.1` vía slirp 10.0.2.3 (log `F5PD DNS ... ok=1`) |
| TCP (SYN/ACK/datos/FIN) | ✅ contra peer que puentea a `http.server` real | ✅ contra `http.server` real en 10.0.2.2:<efímero> |
| HTTP plano | ✅ status 200, título `F5-MARKER-TITLE` impreso por el cliente C | ✅ `F5PD HTTP title=F5-MARKER-TITLE`, body impreso por COM1 |
| TLS 1.2+ (OpenSSL) | ✅ handshake verificado (anchor autofirmado + hostname `localhost`), `GET https://` 200 `F5-TLS-MARKER` | ✅ handshake verificado en guest, `F5PD TLS title=F5-TLS-MARKER-TITLE` |
| TLS verificación negativa | ✅ con CA incorrecta: `certificate verify failed`, rechazado | (mismo código de verificación; host lo prueba) |

Servidores reales en todos los casos: `python3 -m http.server` y el
HTTPS de `host/https_server.py` (mismo http.server envuelto en `ssl`),
con puerto efímero elegido por corrida; el peer Ethernet de host
(`host/peer.py`) solo termina el TCP del lado server y puentea bytes al
server real — no genera las respuestas.

## Ciclos prueba→error→corrección (logs en sandbox)

### Ciclo 1 — Host, HTTP plano (`iter-1.log`, `iter-2.log`)
- v1: `tls_stub.h` no encontrado (include path) → `-I src/net -I src/tls`.
- v2: DNS real OK y `http.server` real recibió el GET 200, pero el guest
  colgaba: el peer no avanzaba `snd_nxt` tras SYN-ACK → cliente descartaba
  datos por seq. Fix en `peer.py` (SYN consume 1 seq). **PASS**:
  `RESULT OK dns=127.0.0.1 http=200` con título real.

### Ciclo 2 — Host, TLS (`iter-3.log`, `iter-4.log`, `iter-4-wrongca.log`)
- `SSL_CTX_load_verify_mem` no es API pública en OpenSSL 3.0.13
  (linker undefined). Fix: parsear el PEM en memoria con
  `PEM_read_bio_X509` + `X509_STORE_add_cert` (también válido embebido).
- **PASS** verify: handshake + GET https 200. Con CA equivocada:
  `certificate verify failed` → rechazado (la verificación es real).

### Ciclo 3 — Build del PD (`iter-5.log`, `iter-6.log`, `iter-6b.log`)
- Fortify de glibc (`__snprintf_chk`, `__isoc99_sscanf`) y `<ctype.h>`
  (`__ctype_b_loc`) inexistentes freestanding → `-D_FORTIFY_SOURCE=0`,
  helpers ctype propios en `http_get.c`, alias `__isoc23/__isoc99_sscanf`
  en `pd/minilibc.c`.
- Microkit tool: `region_paddr` sin `phys_addr` no soportado en x86_64 →
  `memory_region dma phys_addr=0x20000000` (RAM libre en QEMU 1G).

### Ciclo 4 — Boot QEMU, HTTP plano (`iter-6c.log` … `iter-6o.log`)
- VMFault de stack al entrar a `init`: default Microkit = 8 KiB, la frame
  usa >16 KiB → `stack_size="0x100000"` en el `.system`.
- Sonda PCI reutilizando la imagen del probe de consola: virtio-net en
  `00:03.0 1AF4:1000 BAR0=0xC001` → ioport cap 0xC000 verificado en runtime.
- DNS colgaba: layout de colas dimensionado a 32 pero el device anuncia
  `QUEUE_NUM=256` → layout según qnum real (buffers en vuelo: subset 32).
- Seguía sin RX y la desc TX aparecía mutada post-notify. Dumps crudos:
  el reply ARP **sí** llegaba a rxbuf0 y el used-idx aparecía en
  `queue_base+8192` → QEMU legacy alinea el used-ring a página tras
  avail, no empaquetado. Fix en `virtio_net_legacy.c`
  (`used_offset = align4096(avail_end)`). **PASS**:
  `F5PD DNS localhost -> 127.0.0.1 ok=1`, `F5PD HTTP status=200`,
  `F5PD HTTP title=F5-MARKER-TITLE` por COM1 (timeout 45 s, rc=124 esperado).

### Ciclo 5 — TLS en guest, enlace (`tls-link-test/link_static.log`, `link2.log`)
- Host sí tiene utilizable: OpenSSL 3.0.13 headers + `libssl.a`/`libcrypto.a`
  (mbedtls solo `.so` sin headers; wolfSSL ausente). Pero enlazarlos
  `-Bstatic -nostdlib` deja **113 símbolos únicos indefinidos** (921 refs):
  pthread_*, dlopen, mmap, sockets, ucontext, fortify chks…
- `src/tls/openssl_freestanding_stubs.c`: arena malloc (free no-op),
  pthread monohilo no-op/single-slot, dlopen→NULL, sockets/archivos→error
  limpio, tiempo fijo parametrizable. El provider `default` sí está
  embebido en `libcrypto.a` (`ossl_default_provider_init`). **Link OK**
  (ELF 6,2 MB en sandbox).

### Ciclo 6 — TLS en guest, boot (`iter-7*.log`)
- Faltaba `-DF5_WITH_TLS=1` en CFLAGS → bloque TLS no compilaba.
- VMFault en el primer uso de OpenSSL: `mov %fs:0x28` (canario
  stack-protector) con `fs_base=0`. Solo hay 3 offsets FS en todo el ELF
  (0x28, 0x6e, 0x74) → TCB falso de una página en el PD + `wrfsbase`
  (CPU QEMU `+fsgsbase`). **PASS**:
  `F5PD TLS status=200`, `F5PD TLS title=F5-TLS-MARKER-TITLE`, server
  https real con `GET / 200` en su log.

## Limitaciones honestas (no disfrazadas)

- **Entropía TLS del guest insegura (demo)**: `syscall(SYS_getrandom)` del
  stub mezcla `rdtsc` con xorshift. Sirve para completar el handshake de
  prueba; **no** protege claves reales. Producción: PD de entropía o
  virtio-rng. Documentado también en el header del stub.
- `malloc` freestanding: arena bump de 16 MiB, `free` no-op (el PD es de
  un solo paso). Tiempo del guest: fijo al momento del build
  (`F5_FIXED_TIME`) para chequeos X.509.
- TCP sin retransmisión, una conexión, buffers de 8 KiB: páginas HTTP
  chicas contra servidores locales/slirp. Sin IRQ (polling continuo).
- BAR0 fija en 0xC000 (verificada contra config space en runtime; si el
  comando QEMU cambia, el PD aborta con mensaje claro) y DMA física fija
  en 0x20000000 (asume RAM ≥1G de la máquina pc).
- `tls_stub.{c,h}` queda solo como reporte histórico de estado; la ruta
  HTTPS real no lo usa. `lwip_shim` se copió como referencia, no se usa
  en el build.
- Cierre TLS: si el peer cierra sin `close_notify` (http.server HTTP/1.0),
  `tls_client_read` trata EOF de transporte como EOF tras recibir el body
  completo; el handshake y la verificación no se ven afectados.

## Reproducción

```bash
SAND=/tmp/opencode/sel4-direct4/network
bash src/network-tls/host/run_host_test.sh            # DNS+HTTP host
bash src/network-tls/host/run_tls_test.sh verify      # TLS host
bash src/network-tls/host/run_tls_test.sh wrongca     # debe rechazar
bash src/network-tls/host/run_qemu_http.sh            # guest HTTP (requiere
                                                      # SDK Microkit 2.4.0 en
                                                      # /tmp/opencode/sel4-direct2/...)
bash src/network-tls/host/run_qemu_tls.sh             # guest TLS
```

Requisitos: gcc host + `x86_64-linux-gnu-gcc`, python3, openssl CLI,
QEMU x86_64, SDK Microkit 2.4.0 (solo lectura desde el sandbox de la
tarea hermana; sin sudo ni paquetes). Kernel seL4 prístino: se bootea
`sel4_32.elf`/`initialiser.elf` del SDK sin parches. Sin guest Linux:
solo seL4 + PD `net_pd`.
