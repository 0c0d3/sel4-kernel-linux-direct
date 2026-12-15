# ff-connect - RESULT: ¿por qué el flujo de URL no llega a TCP?

Track sobre **ff-stable**. Sandbox exclusivo
`/tmp/opencode/sel4-direct7/ff-connect` (sin espacios). Kernel seL4
**prístino** en los 12 boots (no se recompiló ni parcheó):

```
sel4-linux-integration/first-build/kernel-x86_64-pc99
sha256 cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a
```

Sin sudo/apt/descargas. Sin GIF. Entregables: `src/firefox-bringup/connect/`
(`ff-connect.patch` contra ff-stable, sha256
`22c1334792a2884d2adcd1e7909c83352cbb9ad647b76821a5bee2e969692ddc`, + README) y este directorio (logs seriales completos
comprimidos por boot, driver logs, ledger y hashes).

## Veredicto

**La hipótesis del encargo (connect no bloqueante → EINPROGRESS → poll sin
POLLOUT) queda descartada con evidencia. La causa raíz real del "no connect"
está un nivel más arriba: el flujo `--screenshot URL` necesita un proceso de
contenido para un windowless browser remoto y ese proceso no llega a tiempo /
no llega a existir. Se corrigió la primera capa real (el fork del browser
moría por agotamiento del CNode raíz); el PNG no se produjo.**

- **Hipótesis POLLOUT: descartada.** En esta pila `connect(2)` es síncrono
  (`net_connect_tcp()` hace ARP+SYN y espera SYN-ACK dentro del dispatcher):
  el guest nunca ve `EINPROGRESS` ni un socket en estado *connecting*. Y el
  canal HTTP de la URL **nunca se crea**: en los 12 boots no hay un solo
  `socket(AF_INET, SOCK_STREAM)` para la URL, ni `connect STREAM`, ni
  `getsockopt`, ni `TCP ESTABLISHED` (`grep` sobre los logs: 0).
- **Causa raíz real, capa 1 (corregida):** `HeadlessShell` crea un
  windowless browser remoto (`HiddenFrame`, `CHROME_REMOTE_WINDOW`) y espera
  su carga antes de `browser.loadURI(URL)`. La carga remota exige un proceso
  de contenido; el `fork()` del browser (10.7k-12.7k entradas de página)
  moría con `ENOMEM` porque la copia ansiosa gastaba ~1 cap por página: cada
  `LargePage` se expandía a 512 caps de 4 KiB y el CNode raíz (8192 slots,
  fijado por el kernel prístino) se llenaba (`alloc_object NO-SLOT ...
  free_n=0`).
- **Capa 2 (medida, no resuelta):** al cargar el segundo Firefox
  (forkserver) el pool de untypeds se agota o se agrieta y el root task muere
  con un cap fault (deref nulo en `vm_demand_page`). El proceso de contenido
  del hidden frame se crea recién a los ~220 s de tiempo de guest, después de
  que la carga falla a los ~140 s.

El terminal del hidden frame, medido con `browser.dom.window.dump.enabled`:

```
Failure taking screenshot: TypeError: can't access property "appendChild", doc.documentElement is null
```

## Comparación poll/connect antes vs. después

| Señal | Antes (ff-stable) | Después (ff-connect, instrumentado) |
|---|---|---|
| `poll` sobre socket TCP | nunca hubo socket TCP | nunca hubo socket TCP: 0 `socket type=1`, 0 `connect STREAM`, 0 `getsockopt` |
| `poll` sobre socket DGRAM (DNS) | no se veía el detalle | `[poll] tid=148 fd=29 slot=0 ev=4 rev=4 rd=0 wr=1 hu=0` y luego `ev=1 rev=1`: el DGRAM reporta escribible/legible correctamente |
| `poll` del hilo principal | `[poll] park tid=7 fds=2 pipe=8 tmo=-1` | igual: parquea en el self-pipe del event loop |
| `epoll` sobre socket | — | 0 líneas `[epoll] scan` de socket: los epoll del guest sólo tienen pipes |
| `plat_net_poll` para STREAM | — | 0 líneas: nunca se consultó un socket STREAM |
| Estado "connecting" | no existe en la pila | no existe en la pila: `plat_net_connect()` es bloqueante y devuelve 0/errno |

Conclusión medible: no hay ningún socket en estado *connecting* al que le
falte `POLLOUT`; el flujo muere antes de crear el socket de la URL. La
instrumentación `[poll] fd/ev/rev`, `[epoll] scan`, `connect`, `getsockopt`,
estado TCP y censo de untypeds queda en el parche para el siguiente frente.

## Tabla de ciclos (12 boots, presupuesto 12)

| # | ELF sha256 (12) | Cambio / hipótesis | Medición y terminal |
|---|---|---|---|
| 1 | `c7f67c141b26` | instrumentar poll/socket/connect | ABORTADO: comando de ~1.3 kB truncado por el editor de línea de busybox ash → PS2 (reproducido en host con el busybox del guest) |
| 2 | `c7f67c141b26` | comando en 2 líneas | Firefox sale rc=0; fork del browser `ABORTED` `NO-SLOT free_n=0`; sin dump |
| 3 | `c7f67c141b26` | + `browser.dom.window.dump.enabled` | `TypeError ... doc.documentElement is null`; fork `ABORTED` |
| 4 | `9669786334da` | fork perezoso (todas las copias) | FORK BOMB de /init: `PT_Map err=8` + copia perezosa no-snapshot; abortado a 92 s |
| 5 | `9669786334da` | híbrido eager/lazy | Shell OK; hijo perezoso de Firefox corrupto (`MOZ_CRASH`); mismo TypeError |
| 6 | `9a9ec0dd76bb` | span copiado como 1 LargePage | FORK BOMB de /init (`PT_Map err=8` en 0x4bc000) |
| 7 | `bbb127b1feb6` | + dos pasadas con merge de 4 KiB | FORK BOMB de /init (faltaba registrar el span) |
| 8 | `32c85698e3bc` | + `ce->span = pe->span` | **fork+exec del forkserver OK**; OOM de untypeds al cargar el 2º Firefox; cap fault del root |
| 9 | `9560c151a78b` | + swap 128 MiB; forkserver off | Sale rc=0; mismo TypeError; después fork del proceso de contenido sin OOM |
| 10 | `098514c35f01` | + censo; forkserver ON, fission off, processCount=1 | Forkserver fork+exec OK; cap fault (deref nulo en `vm_demand_page`) al cargar el 2º Firefox; timeout |
| 11 | `098514c35f01` | forkserver OFF, prelaunch ON, extensión in-parent | Mismo TypeError; fork del contenido a los ~220 s (tarde); rc=0 |
| 12 | `098514c35f01` | regresión dedicada del ELF final | **PASS** `hello_rc_is_42`, `FSMAP sampled=184 bad=0 PASS`, `Mozilla Firefox 162.0` |

## Tabla error → fix

| Error observado | Causa raíz | Fix |
|---|---|---|
| Comando en PS2, no se ejecuta | el editor de línea de busybox ash trunca líneas de ~1.2 kB | enviar el comando en 3 líneas (<900 B cada una) |
| `fork ABORTED`, `alloc_object NO-SLOT free_n=0` | copia ansiosa: cada `LargePage` del padre se expandía a 512 caps de 4 KiB | copiar cada span a **un** cap `LargePage` del hijo con dos ventanas de 2 MiB |
| `PT_Map err=8` (DeleteFirst) en 0x4bc000 | una entrada de 4 KiB bajo un `LargePage` ya mapeado | dos pasadas (spans primero), fusionar el 4 KiB dentro del span (`LARGE_WINDOW2_VA`) |
| `add_page`/`find_page` no ve el span del hijo | `add_page` crea la entrada con `span=1` | `ce->span = pe->span` antes de `page_map_guest_span` |
| hijo perezoso corre el camino del padre / `MOZ_CRASH` | la copia perezosa no es un snapshot (el padre vivo sigue escribiendo) | descartado: se volvió a la copia ansiosa |
| `Untyped Retype: Insufficient memory` | arena de swap de 512 MiB reservada entera al boot | arena de swap 128 MiB |
| cap fault del root: deref nulo en `vm_demand_page` | sin identificar (bajo presión de memoria durante la carga del 2º Firefox) | **ABIERTO** |

## Gates

| Gate | Resultado | Evidencia |
|---|---|---|
| Kernel prístino `cfefdf28…` | ✅ | `sha256sum` antes y después; no se tocó |
| `ff-connect.patch` aplica limpio a ff-stable | ✅ | `patch -p1 --dry-run` sobre copia limpia |
| El parche reconstruye el ELF entregado | ✅ | build clean-room = `098514c35f01…` (idéntico) |
| Hipótesis POLLOUT evaluada | ✅ descartada | 0 sockets TCP de la URL; connect síncrono |
| Causa raíz del no-connect identificada | ✅ (cadena) | hidden frame remoto sin proceso de contenido |
| Causa raíz corregida | ⚠️ parcial | fork del browser corregido (boot 8/10); capa de memoria abierta |
| Regresión: hello_dyn 42 | ✅ | boot 12 |
| Regresión: FSMAP PASS | ✅ | boot 12 |
| Regresión: --version 162.0 | ✅ | boot 12 |
| PNG producido por Firefox | ❌ | ningún boot; `/tmp/lf.png` nunca existió |
| URL local pedida por TCP | ❌ | `10.0.2.2:18081` nunca aparece en un connect |

## Límites conocidos / por qué no se llegó al PNG

- El CNode raíz de 8192 slots lo fija el kernel prístino. El fork del browser
  ahora entra (1 cap/2 MiB por span), pero un segundo Firefox completo sigue
  siendo carísimo en caps y memoria.
- 3 GB de RAM y la fragmentación del allocator de untypeds de seL4
  (watermark sin reset si un untyped tiene hijos vivos) fueron el techo de la
  capa siguiente.
- El hidden frame necesita un proceso de contenido **antes** de que el load se
  resuelva; en el guest ese proceso aparece a los ~220 s y la carga falla a
  los ~140 s.
- `getsockopt(SO_ERROR)` devuelve siempre 0 en esta pila (no se ejerció en
  ningún boot: no hubo socket TCP de la URL); queda documentado para el
  siguiente frente.
- Las corridas de referencia en host (mismo binario y clausura que el guest)
  se usaron sólo como diagnóstico para elegir módulos `MOZ_LOG` y comparar el
  flujo esperado; **no** son evidencia seL4.

## Evidencia

| Archivo | Contenido |
|---|---|
| `logs/connect-boot-{1..11}.log.gz` | log serial completo por boot |
| `logs/regress-boot-12.log.gz` | regresión final |
| `logs/*.log.time`, `logs/*.driver.log` | duración y comandos exactos |
| `boot-ledger.txt` | ELF sha256 y terminal por boot |
| `hashes.txt` | sha256 de kernel, parche base, parche entregado, ELF y logs |
| `run_connect.sh`, `run_regress.sh`, `run_fast.py`, `run_gecko.py`, `timeline.py` | drivers usados |
| `../../src/firefox-bringup/connect/ff-connect.patch` | parche contra ff-stable |
| `../../src/firefox-bringup/connect/README.md` | mecanismos y verificación |
