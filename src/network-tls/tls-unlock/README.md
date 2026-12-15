# tls-unlock — TLS del guest sin `wrfsbase` (sobre la integración W2)

Destraba el cliente TLS de W2 (`../guest-integration/`) en el kernel seL4
**prístino first-build** (`CONFIG_FSGSBASE_MSR=1`,
`CONFIG_FSGSBASE_INST` deshabilitado): el código W2 ejecutaba `wrfsbase`
para instalar un TCB falso para el canario `%fs:0x28` de OpenSSL y moría
con `#UD` (excepción 0x6) en el rootserver. Acá se elimina la dependencia
de `%fs` **en la fuente**: ni `wrfsbase`, ni TCB falso, ni tocar el kernel.
El handshake sigue siendo **real** (OpenSSL `verify_peer=true` contra la
CA embebida, hostname `localhost`, servidor HTTPS real en el host).
Detalle, ciclos y limitaciones: `evidence/final-vm3/tls/RESULT.md`.

## Qué cambia (parche 002, sobre el 001 de W2)

| Archivo | Cambio |
|---|---|
| `002-tls-unlock-no-wrfsbase.patch` → `src/root_main.c` | Borra `f5_tls_block`, el gate CPUID y el `wrfsbase`. `f5_setup_fake_tls()` queda como stub que sólo loguea `TLS no-wrfsbase: OpenSSL built -fno-stack-protector, fs_base unused`. |
| íd. → `Makefile` | `-fno-stack-protector` explícito también en las reglas de objetos F5/TLS (ya estaba en los `CFLAGS` base del dispatcher) y `TLS_LIBS` pasa de las `.a` de host de Ubuntu a `$(OPENSSL_DIR)/lib64/lib{ssl,crypto}.a` reconstruidos sin canario, con headers de ese mismo build (`-I$(OPENSSL_DIR)/include`). |
| `run_qemu_tlsunlock.sh` | Reproducción completa (abajo). Compila `nettest`/`tlstest` del guest además con `-fno-stack-protector`. |
| `drive_tlsfix.py` | Driver QEMU con esperas por marcadores; CPU `qemu64,+pdpe1gb,+syscall,+lm` — **sin** `+fsgsbase` a propósito. |

Por qué no `arch_prctl(ARCH_SET_FS)`: eso es una syscall *del guest* que el
dispatcher F2 atiende con su sombra `fs_base` + `TCBWriteRegisters` para el
hilo guest (así instala el TLS de `ld.so`). El handshake OpenSSL corre en
el **rootserver**, que no tiene setup TLS de libc; darle un FS_BASE válido
exigiría un hilo worker + protocolo de IPC, mucho más que eliminar la
única dependencia de `%fs` (el canario). El rebuild es la vía mínima y
honesta; su costo (sin stack-protector en esos objetos) queda declarado.

## Comandos de build exactos

OpenSSL 3.0.13 estático sin canario (fuente pineada por SHA-256
`88525753f79d3bec27d2fa7c66aa0b92b3aa9498dafd93d7cfa4b3780cdae313`,
coincidente con el `.sha256` publicado por openssl.org):

```bash
SAND=/tmp/opencode/sel4-direct6/tlsfix
curl -L -o "$SAND/openssl-3.0.13.tar.gz" \
  https://www.openssl.org/source/openssl-3.0.13.tar.gz
echo "88525753f79d3bec27d2fa7c66aa0b92b3aa9498dafd93d7cfa4b3780cdae313  $SAND/openssl-3.0.13.tar.gz" | sha256sum -c -
tar -xzf "$SAND/openssl-3.0.13.tar.gz" -C "$SAND"
cd "$SAND/openssl-3.0.13"
__CNF_CFLAGS=-fno-stack-protector ./Configure linux-x86_64 no-shared no-tests \
  --prefix="$SAND/openssl-install"
make -j"$(nproc)" && make install_sw
# verificación: %fs:0x28 = 0 y ningún símbolo __stack_chk en las .a resultantes
objdump -d "$SAND/openssl-install/lib64/libcrypto.a" "$SAND/openssl-install/lib64/libssl.a" | grep -c '%fs:0x28'
```

Root-task integrado (lo hace el script; el `make` exacto es):

```bash
make -C "$SAND/disp" ROOTFS="$SAND/rootfs" F5_CA_PEM="$SAND/tls_cert.pem" \
  OPENSSL_DIR="$SAND/openssl-install"
```

## Reproducción completa (un comando)

```bash
bash src/network-tls/tls-unlock/run_qemu_tlsunlock.sh   # [SANDBOX] [TAG]
# bootea QEMU (kernel prístino + usernet), nettest HTTP y luego tlstest:
# esperado: TLSTEST PASS, status=200, título W2-TLS-MARKER, 0 excepciones
```

Sin sudo ni paquetes instalados (sólo descarga el tarball pineado si el
build reconstruido no está ya en el sandbox, y lo reutiliza verificando
que tenga 0 `%fs:0x28`). No se modifican `../guest-integration/` original
ni el kernel: todo se aplica sobre una copia del dispatcher F2 en el
sandbox sin espacios.
