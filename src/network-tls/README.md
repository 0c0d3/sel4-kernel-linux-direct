# network-tls (F5) — red + TLS en espacio de usuario sobre seL4

Stack de red **en userspace** (nunca in-kernel): driver virtio-net PCI
legacy por polling + ARP/IPv4/UDP-DNS/TCP mínimo reutilizados de
`lfs-on-sel4/src/net/` (`tcpip_min`, `dns_min`, `http_get`, con parches
freestanding menores documentados en RESULT.md), capa stream
`net_api` (futura interfaz F2, ver `INTERFACE.md`) y cliente TLS real
OpenSSL (`src/tls/tls_client.c`), enlazable en host y —con stubs
freestanding— dentro del PD Microkit guest.

## Layout

```text
src/net/     tcpip_min.{c,h} dns_min.{c,h} http_get.{c,h}   (reutilizados)
             net_api.{c,h}    socket-like stream sobre tcpip_min
             lwip_shim.*      referencia legacy (no usado en build)
src/driver/  virtio_net_legacy.{c,h}  virtio-net legacy polling (nuevo)
src/tls/     tls_client.{c,h}         cliente TLS OpenSSL (mem-BIO pump)
             openssl_freestanding_stubs.c  stubs libc/OS solo guest TLS
             tls_stub.{c,h}           reporte histórico (no usado en HTTPS)
pd/          net_pd.c + net_pd.system PD Microkit; minilibc.c freestanding
host/        harness host (peer.py, guest_host.c, guest_tls_host.c,
             https_server.py, scripts run_*.sh) y gen_ca_c.py
evidence/    logs finales de las corridas (host y QEMU)
INTERFACE.md contrato con la personality/F2   RESULT.md ciclo a ciclo
Makefile     targets host / host-tls / pd / qemu / qemu-tls / syntax
```

## Uso rápido

```bash
make host                      # DNS+HTTP reales en host (peer + http.server)
make host-tls                  # TLS real en host (https.server, verificado)
make qemu                      # boot PD en QEMU usernet vs http.server real
make qemu-tls                  # idem + TLS verificado en guest
make syntax                    # chequeo de sintaxis (requiere SDK para el PD)
```

Notas: el checkout tiene espacios en la ruta → los builds del PD se
copian a un sandbox sin espacios (`/tmp/opencode/sel4-direct4/network/`);
el SDK Microkit 2.4.0 se toma de
`/tmp/opencode/sel4-direct2/driver-userspace/microkit-sdk-2.4.0`
(variable `MICROKIT_SDK`). Para TLS guest generar antes el certificado:
`openssl req -x509 -newkey rsa:2048 -nodes -keyout key.pem -out cert.pem
-subj /CN=localhost -addext subjectAltName=DNS:localhost,IP:127.0.0.1`
y pasar `F5_CA_PEM=cert.pem` (los scripts `run_qemu_tls.sh` ya lo hacen
en el sandbox). Detalle completo y limitaciones en `RESULT.md`.
