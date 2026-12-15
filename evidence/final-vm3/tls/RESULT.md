# RESULT — TLS-UNLOCK: handshake real del guest sin `wrfsbase`

**Veredicto: TLS ✅ en el guest.** El guest F2 ejecuta `/bin/tlstest`, el
dispatcher (copia W2 + parche 002 de esta tarea, kernel seL4 **prístino
first-build sin recompilar**) completa un handshake OpenSSL real con
verificación de cadena+hostname contra un servidor HTTPS real en el host
y descarga la página con status 200 y su título, **0 excepciones** en el
log. La instrucción `wrfsbase` desapareció del binario y ya no queda
ningún acceso al canario `%fs:0x28`.

Sandbox exclusivo de trabajo: `/tmp/opencode/sel4-direct6/tlsfix`
(`disp/`, `openssl-install/`, `logs/boot1|boot2|final*`). Entregables de
código: `src/network-tls/tls-unlock/` (`002-tls-unlock-no-wrfsbase.patch`,
`run_qemu_tlsunlock.sh`, `drive_tlsfix.py`, `README.md`). No se tocó la
entrega original de W2 ni el kernel.

## Líneas del log final (`serial-final.log`, boot de reproducción)

```text
[disp] tls-syscall9999 pid=4 ip=0xa000202 port=46841 sni=localhost path=/ cap=8192
[net] TLS no-wrfsbase: OpenSSL built -fno-stack-protector, fs_base unused
[net] TLS tcp connect -> 10.0.2.2:46841 sni=localhost path=/ (verify=on)
[net] TLS TCP ESTABLISHED local_port=49154, calling tls_http_get (OpenSSL handshake)
[net] TLS result status=200 blen=132 err=-
[disp] tls-syscall9999 OK status=200 blen=132 copied=132
TLSTEST syscall9999=200 errno=0
TLSTEST body[:200]=<html><head><title>W2-TLS-MARKER</title></head><body><h1>W2 TLS-MARKER https ok</h1><p>W2-TLS-MARKER tls-plain-ok</p></body></html>
TLSTEST status=200 marker=1
TLSTEST PASS
```

Y en el host (`final-httpsserver.log`, servidor `https_server.py` real
con el cert autofirmado local, SAN `localhost/127.0.0.1/10.0.2.2`):

```text
READY 46841
127.0.0.1 - - [12/Dec/2026 13:19:24] "GET / HTTP/1.0" 200 -
```

Antes, en ese mismo boot, la red plana ya había pasado (`NETTEST PASS`,
DNS+TCP+HTTP 200 contra `python3 -m http.server` real), así que el 200
TLS no es un artefacto de una red caída: es la misma pila F5/W2 con el
transporte envuelto en el handshake verificado. Conteo de control sobre
`serial-final.log`: `user exception` = **0**, `TLSTEST PASS` = 1
(ver `objdump-audit.txt` en este directorio).

## Ciclos error → fix (3 boots QEMU en esta tarea)

### Ciclo 0 — diagnóstico estático (sin boot nuevo)

El bloqueo heredado de W2 (su boot 9, `evidence/final-vm2/network/`):
`[net] TLS wrfsbase attempt ...` seguido de `user exception 0x6` …
`in thread ... "rootserver" at address 0x4056da` — `#UD` en el único
`wrfsbase` del ELF (el propio setup de W2). Auditoría `objdump`/`nm` del
`root-task.elf` de W2 y de las `.a` de host:

| Objeto | `%fs:0x28` | `__stack_chk*` | `*fsbase` |
|---|---|---|---|
| `libssl.a`+`libcrypto.a` de host (Ubuntu) | 3288 | 510 líneas `nm` | 0 |
| `root-task.elf` W2 enlazado | 2967 | — | 1 (`wrfsbase`, propio) |

Conclusión: nuestros objetos ya se compilaban con `-fno-stack-protector`
(`CFLAGS` base del dispatcher F2), pero el canario vive en los objetos
precompilados de Ubuntu dentro de `libssl.a`/`libcrypto.a`. Quitar el
`wrfsbase` solo iba a cambiar el sitio del crash, no a eliminarlo.

### Ciclo 1 — boot1: fuera `wrfsbase`, libs de host → VMFault en `0x28`

Sólo se aplicó la primera mitad del parche 002 (borrar el fake-TCB con
`wrfsbase` en `root_main.c`), manteniendo las libs de host. Resultado en
`serial-boot1-hostlibs.log`: `NETTEST PASS`, TCP TLS establecido y de
inmediato:

```text
[net] TLS no-wrfsbase: OpenSSL built -fno-stack-protector, fs_base unused
[net] TLS TCP ESTABLISHED local_port=49154, calling tls_http_get (OpenSSL handshake)
Caught cap fault in send phase at address 0
while trying to handle:
vm fault on data at address 0x28 with status 0x4
in thread ... "rootserver" at address 0x4ebff8
```

El sitio exacto (`addr2line`/`objdump` sobre ese ELF) es
`OPENSSL_init_crypto+0x…` en `0x4ebff8: mov %fs:0x28,%rax` — la primera
lectura de canario al entrar al handshake, con `fs_base=0` ⇒ VA `0x28`
no mapeada. Esto convierte la hipótesis en hecho: **sin canario en las
libs, no hace falta ni `wrfsbase` ni TCB falso**.

### Fix — OpenSSL reconstruido sin stack-protector (+ validación en host)

```bash
curl -L -o openssl-3.0.13.tar.gz https://www.openssl.org/source/openssl-3.0.13.tar.gz
# sha256 88525753…dae313 (verificado contra el .sha256 publicado por openssl.org)
tar -xzf openssl-3.0.13.tar.gz
cd openssl-3.0.13
__CNF_CFLAGS=-fno-stack-protector ./Configure linux-x86_64 no-shared no-tests \
  --prefix=/tmp/opencode/sel4-direct6/tlsfix/openssl-install
make -j"$(nproc)" && make install_sw
```

Verificación previa al boot: en las `.a` reconstruidas,
`%fs:0x28` = **0**, símbolos `__stack_chk` = **0**, instrucciones
`*fsbase` = 0; y el binario `openssl s_client -verify_return_error` de
ese mismo build negoció TLSv1.3 con el servidor local y
`Verify return code: 0 (ok)`. En el host `Makefile`, `TLS_LIBS` pasa a
esas `.a` (`lib64/`) y las reglas F5/TLS llevan `-fno-stack-protector`
explícito más `-I$(OPENSSL_DIR)/include`.

### Ciclo 2 — boot2: libs reconstruidas → `TLSTEST PASS`

Con el parche 002 completo, QEMU con CPU **sin** `+fsgsbase`
(`-cpu qemu64,+pdpe1gb,+syscall,+lm`, más exigente que la línea de W2) y
el kernel prístino tal cual (sha256
`cfefdf28…04fdf50a`; `CONFIG_FSGSBASE_MSR 1`, `CONFIG_FSGSBASE_INST`
deshabilitado): `NETTEST PASS`, luego `[net] TLS result status=200`,
`TLSTEST PASS` con el título `W2-TLS-MARKER` en el body, `GET / 200` en
el servidor HTTPS y **0** `user exception`. Auditoría del ELF de este
boot: `%fs:0x28` = 0, `*fsbase` = 0, `call __stack_chk_fail` = 0 (el
símbolo existe sólo como definición stub sin llamadores).

### Ciclo 3 — boot final: reproducción desde cero con el script entregable

`bash src/network-tls/tls-unlock/run_qemu_tlsunlock.sh` recopia el
dispatcher F2 original, aplica 001 (W2) y 002 (esta tarea), verifica por
`objdump` que el ELF no tenga `%fs:0x28` ni `*fsbase` **antes** de
bootear y corre el mismo escenario. Log completo:
`serial-final.log` (líneas clave arriba). PASS idéntico.

No hubo otros sitios `#UD` residuales (ni `rdfsbase` ni `rdgsbase`/
`wrgsbase` en el ELF: conteo 0; los 7 textos `%fs:` que ve `objdump` son
decodificaciones desalineadas de tablas constantes AES/Camellia/Whirlpool
embebidas en `.text` —los mismos 7 falsos positivos ya estaban con las
libs de host—, nunca ejecutadas como instrucciones).

## Limitaciones honestas (siguen declaradas, no maquilladas)

- **Entropía demo NO apta para claves reales** (heredada de F5, sin
  cambios): los stubs freestanding de OpenSSL derivan la aleatoriedad de
  `rdtsc` mezclado con xorshift y el tiempo es fijo al build
  (`F5_FIXED_TIME`). El handshake de prueba completa y verifica, pero
  **no debe proteger claves reales**; producción requiere una fuente de
  entropía real (PD de entropía / virtio-rng). La verificación sí es
  real: `verify_peer=true`, cadena contra la CA autofirmada embebida y
  hostname `localhost` (SAN del cert).
- **Costo del fix**: al reconstruir sin stack-protector, el root-task y
  OpenSSL pierden la mitigación de canario en esos objetos. Es el
  compromiso mínimo para correr con `fs_base=0` sin `FSGSBASE_INST`; la
  vía que lo conserva (hilo worker con `FS_BASE` cargado por
  `TCBWriteRegisters` vía MSR, que este kernel sí soporta) queda como
  trabajo futuro explícito, no implementada acá.
- Heredadas de F5/W2: una sola conexión TCP activa sin retransmisión,
  `malloc` arena de 6 MiB con `free` no-op, polling sin IRQ, páginas
  chicas contra servidores locales/slirp.
- El script descarga el tarball pineado de OpenSSL 3.0.13 si no está el
  build en el sandbox (verifica el SHA-256; reutiliza el build existente
  si ya está y pasa la auditoría de 0 `%fs:0x28`). Sin sudo ni paquetes.

## Entregables y reproducción

```
src/network-tls/tls-unlock/
  README.md                          qué cambia y por qué (+ comandos exactos)
  002-tls-unlock-no-wrfsbase.patch   diff sobre la copia W2 (001): root_main.c + Makefile
  run_qemu_tlsunlock.sh              reproducción completa (build OpenSSL + F2/W2 + QEMU)
  drive_tlsfix.py                    driver QEMU por marcadores (CPU sin +fsgsbase)
evidence/final-vm3/tls/
  RESULT.md (este archivo)
  serial-final.log                   boot final completo (ciclo 3, TLSTEST PASS)
  serial-boot1-hostlibs.log          ciclo 1: VMFault 0x28 sin el rebuild (diagnóstico)
  final-httpserver.log  final-httpsserver.log   servidores reales del host
  objdump-audit.txt                  conteos %fs/*fsbase/__stack_chk host vs reconstruido
```

```bash
bash src/network-tls/tls-unlock/run_qemu_tlsunlock.sh
# esperado: [tlsunlock] root-task.elf: %fs:0x28=0 *fsbase_insns=0 ...
#           TLSTEST PASS  +  "GET / HTTP/1.0" 200  →  TLSUNLOCK PASS
```
