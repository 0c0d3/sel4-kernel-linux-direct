# ff-page — Firefox cargando una página real: RESULT

## Veredicto

**Parcial, honesto.** La red del guest quedó **completa y verificada** (DNS,
TCP y HTTP desde el guest de esta imagen) y Firefox arranca mucho más allá de
`--version`, pero **no llegó a pedir la URL ni a producir el PNG**. El último
terminal exacto es un salto a la PLT de `libstdc++` sin relocalizar
(`ip=0x9d890`), documentado abajo. **No se generó GIF** (queda para el hito 2,
fuera de este track).

Kernel seL4 **prístino** en todos los boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Base: sandbox `/tmp/opencode/sel4-direct7/ff-page`, sembrado de
`/tmp/opencode/sel4-direct7/ff-deadlock` (root-task base
`e813ae8e…0310`, que imprime `Mozilla Firefox 162.0` con exit 0).
Disco de Firefox: `/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img`
(`bb5d2789…a51e`, 387 682 304 B, read-only).

`ff-page.patch` aplicado a una copia limpia de ff-deadlock y compilado
reproduce **bit a bit** el root-task usado en la validación:
`b0447469c2a32873f46c70232f7a6eb0c2f56f664fd8aab7f0f4fa65be37c7e4`.

## Gates

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | hashes.txt |
| `ff-page.patch` aplica limpio y reproduce el ELF | ✅ | patchcheck `b0447469…` == sandbox |
| Regresión `firefox-bin --version` con la integración | ✅ | `page-boot-58-version-regression.log`: `Mozilla Firefox 162.0`, `status_ffbin=0` |
| Red virtio-net en el guest (link/ARP) | ✅ | `page-boot-1-net-num.log`: `[net] LINK ok`, ARP+SYN |
| DNS desde el guest | ✅ | `page-boot-3-dns2.log`: `DNS stage linuxfoundation.org -> 3.131.150.69 ok=1`, `nslookup-rc=0` |
| TCP+HTTP desde el guest | ✅ | `page-boot-1-net-num.log`: HTML `FF-PAGE-MARKER`, `wget-num-rc=0`; GET 200 en el server del host |
| `MAP_SHARED` coherente (2 handles, 2 mappings) | ✅ | `page-boot-54-shm2.log`: `m2 content=HEADER-MAGIC-OK`, `m1 sees: SECOND-VIEW` |
| TLS de NSS (handshake) | ❌ **NO alcanzado** | Firefox muere antes de abrir la conexión HTTP; 0 handshakes en los logs |
| PNG producido (firma/tamaño/hash) | ❌ **NO** | ningún PNG nuevo en el sandbox; `/tmp/lf.png` nunca existió |

## Bloqueo exacto actual

Con la integración de red y memoria de este track, Firefox arranca (hilos,
GTK, XPCOM, carga de toda la clausura) y muere en el primer uso de
`std::chrono::steady_clock::now()` de `libstdc++`:

```
[disp] VMFault pid=4 tid=4 ip=9d890 addr=9d890 ...
[disp] VMFault CLASSIFY pid=4 ip=9d890 addr=9d890 class=unmapped-data-or-fetch
[disp] MOZ_CRASH reason (pid=4): (vacío; el trap fue un salto a 0x9d890)
ff-rc=139
```

Diagnóstico (logs 46-49, 51):
- `0x9d890` es el stub `push $idx; jmp plt0` de la PLT de `libstdc++.so.6` (sin el bias de carga).
- El GOT (`0x30477430`) contiene **exactamente** los valores iniciales del
  archivo (`9d890 9d8a0 …`), volcado en el crash: `page-boot-51-ff-local-got.log`.
- `LD_BIND_NOW=1` no lo cambia (`page-boot-49-ff-local-bindnow.log`):
  no es el camino lazy.
- `[dynld] ERROR unresolved symbol 'clock_gettime' for reloc type=7 in
  firefox-bin` (`page-boot-47-ff-local-lddebug.log`) confirma que F4 no puede
  resolver símbolos de librerías que ld.so carga después; el fix de F4 que
  sesga el addend del JUMP_SLOT no resolvió este caso.
- Deshabilitar el mapeo eager de LargePages de archivo cambió el terminal
  (boot 52), lo que correlaciona el ciclo de vida de las LargePages de
  archivo con la pérdida de páginas modificadas; con eso deshabilitado y el
  shm compartido corregido, el terminal vuelve a `0x9d890` (boot 57).

## Causas raíz y fixes (tabla error → fix)

Todos los fixes están en `ff-page.patch` (dispatcher en `proj/src/`).

| # | Error observado | Causa raíz | Fix |
|---|---|---|---|
| 1 | `nslookup` imprime `Address: 10.0.2.3:53` | A y AAAA en paralelo sobre 1 slot de respuesta DNS | cola de 4 respuestas por socket |
| 2 | GTK "running setuid" con uid=0 | `getresuid/getresgid` escribían 3 palabras en el primer puntero | 3 punteros separados (Linux ABI) |
| 3 | `pthread_getattr_np` falla (MOZ_CRASH `!res`) | `sched_getaffinity` con argumentos desordenados | ABI crudo `(pid, len, mask)` |
| 4 | `MOZ_RELEASE_ASSERT(!res)` en `pthread_getattr_np` | `/proc/self/maps` no existía; además `__libc_stack_end` debe ser `< to` | maps sintético con stack real; top alineado para arriba |
| 5 | `libnspr4.so: unsupported version 0 of Verneed record` | `mmap` no-fijo (bump cursor) se solapaba con mappings existentes y las páginas viejas tapaban al nuevo filemap | buscar hueco libre real antes de asignar |
| 6 | `VMFault addr=0x40` en `free()` | demote de LargePage perdía páginas al agotarse el CNode (`break` silencioso) | demote perezoso (solo páginas sucias/no-cero), `alloc_object_evict`, nunca `break` sin documentar |
| 7 | páginas anónimas 4K agotaban el CNode | 1 cap por página | LargePages anónimas de 2 MiB (1 cap/512) |
| 8 | páginas de archivo 4K agotaban el CNode | 1 cap por página; chunks fragmentados por segmentos ELF | LargePage 2 MiB con pedazos de varios filemaps; relleno cero de huecos PROT_NONE |
| 9 | `MAX_PAGES` alcanzado (`npages=16384`) | registro de 16k entradas | `MAX_PAGES 65536` + arena por proceso en LargePages (fuera del BSS) |
| 10 | BSS de 18 MiB comía ~4500 slots del CNode | cada frame del root image cuesta 1 cap | registro de páginas en arena (BSS 18,1 MB → 2,8 MB) |
| 11 | ping-pong de eviction (livelock) | `page_age` desincronizado al hacer swap-remove | sincronizar `page_age`; filtro de faults recientes |
| 12 | `mmap` de 2 GiB de SpiderMonkey → `-12` | región de mmap del guest limitada a 1 GiB | `MMAP_REGION_HIGH` = 16 GiB (reservas anónimas son lazy) |
| 13 | `shm_open` → `EEXIST` en nombre nuevo | el chequeo `O_CREAT|O_EXCL` corría también tras crear | flag `created` |
| 14 | `MOZ_RELEASE_ASSERT(mHandle.IsValid() && mMapping.IsValid())` | `/dev/shm` no existía; luego el mmap MAP_SHARED no tenía slot | `/dev/shm` en ramfs; page cache compartida + `slot_alloc_evict` |
| 15 | `MOZ_RELEASE_ASSERT(GetHeader().mMagic == kSharedStringMapMagic)` | `MAP_SHARED` copiaba páginas privadas | page cache compartida por (file, página) con caps mints |

## Tabla de ciclos (boots)

Presupuesto orientativo del track: 12 boots de iteración de Firefox. Se usaron
**59 boots** (0-58). Motivo: el techo de CNode obligó a rediseñar el manejo de
memoria del dispatcher (LargePages, arena, swap, page cache) y cada ciclo
cambió de hipótesis/terminal; muchos boots fueron de infraestructura (red,
shm, reproducers cortos) y no de Firefox. La tabla completa ciclo a ciclo está
en `notes.md` (copiado en esta evidencia) y cada log está en `logs/`:

- 0: reproducir `--version` (0).
- 1-3: puente de red F5; HTTP local OK; DNS OK tras cola de respuestas.
- 4-15: primer Firefox → GTK/setuid, creds, `pthread_getattr_np`.
- 16-28: maps sintético, filemap overlap, demote, capacidad de CNode.
- 29-33: instrumentación (gdb, MOZ_LOG), región mmap 16 GiB.
- 34-40: swap en RAM, MAX_PAGES, LRU, arena por proceso, `/dev/shm`.
- 41-43: reproducers de shm (EEXIST, mmap compartido).
- 44-51: Firefox largo (hasta 22 min), PLT/GOT de libstdc++.
- 52-57: LargePages de archivo off, page cache compartida, slot evict.
- 58: regresión `--version` con la integración completa: PASS.

## Entorno

- Host: QEMU 8.2.2, gcc 13.3.0, glibc 2.39 (Ubuntu), sin sudo/apt/descargas.
- Sandbox: `/tmp/opencode/sel4-direct7/ff-page` (sin espacios).
- QEMU por ciclo: `-m 3G`, `-smp 1`, kernel prístino, virtio-blk
  (`disable-modern=on`) + virtio-net usernet.

## Limitaciones / pendientes

- El techo estructural sigue siendo el CNode raíz de 13 bits: una vez resueltos
  los dos terminales restantes (PLT de libstdc++ y lo que siga), el working set
  de un browser completo puede seguir sin entrar.
- `MAP_SHARED` es coherente entre mappings del mismo guest; `fork` de una
  página compartida copia (no comparte).
- F5: sin retransmisión TCP, sin IRQ, una conexión TCP a la vez.
- El mapeo eager de LargePages de archivo quedó deshabilitado
  (`if (0 && ...)`) por su correlación con la pérdida de páginas modificadas;
  es un workaround documentado, no una solución demostrada del mecanismo.
- TLS de NSS no se pudo probar: Firefox no llegó a la request. El cert DB
  (CA local) y el server HTTPS del host quedaron preparados
  (`profile-tls/`, `https_srv.py`) para cuando el arranque llegue a la red.
- Entropía de `getrandom`: la del dispatcher; no se evaluó para claves reales.
