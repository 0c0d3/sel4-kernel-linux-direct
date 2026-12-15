# ff-plt — RESULT: binding dinámico PLT/GOT roto por pérdida de páginas swapeadas

## Veredicto

**Causa raíz identificada, corregida y validada.** `vm_demand_page()` re-leía
del archivo las páginas privadas de archivo que estaban en swap en vez de
restaurarlas del swap arena. La página del GOT de libstdc++ (ya sesgada por
`ld.so` y parcheada por el resolver perezoso) fue swappeada bajo presión de
CNode; al re-tocarla se releyó del ELF, el slot volvió al stub de PLT sin bias
(`0x9d890`) y el `jmp *GOT` saltó a una dirección no mapeada (SIGSEGV).

Con el fix, el mismo boot de Firefox llega a swapear y restaurar esa página
correctamente y **avanza más allá de `steady_clock`** hasta un terminal nuevo
y distinto (`MOZ_RELEASE_ASSERT(result.isOk())` en libxul).

El fix (`ff-plt.patch`, contra ff-page) restaura las entradas `PG_SWAP` con
`vm_map_page_at()` antes de cualquier camino filemap.

## Cómo se llegó (resumen del diagnóstico)

1. Se armó un **reproducer rápido** en el guest: `chronotest` (C++ mínimo que
   llama `std::chrono::steady_clock::now()`), aprovechando que la
   `libstdc++.so.6`, `libc.so.6` y `ld-linux` del guest son **byte a byte
   idénticas** a las del host (sha256 en hashes.txt). El caso simple no
   falla: el mecanismo PLT/GOT funciona.
2. Se instrumentó el dispatcher con una sonda `[plt]` que localiza el
   JUMP_SLOT de `clock_gettime` de libstdc++ (offset de archivo `0x276430`,
   GOT = base+`0x277430`) vía la tabla de filemaps y registra cada transición
   de estado/valor junto a `mprotect` (RELRO), demote, eviction y swap que
   tocan esa página.
3. Con Firefox se reprodujo el terminal `ip=0x9d890` y la sonda mostró la
   secuencia exacta (abajo): ld.so hizo su trabajo y la página se perdió
   después.

## Evidencia decisiva (boot 3, sin fix; log: plt-boot-3-ff-got-full.log)

```
[plt] demote-file va=30477000 same=1 r=4096 src0=9d030 file0=9d030   (limpia: se descarta, se re-lee después)
[plt] mprot va=30477430 state=4294967295 ...                        (aún sin mapear)
[plt] refault-file va=30477000 id=63 foff=276000
[plt] refault-file MAPPED va=30477000 cap=5058
[plt] mprot va=30477430 state=7001 span=1 kind=7 mapped=1 cap=5058
[plt] mprot va=30477430 val=3029d890 (was 0)        <- ld.so sesgó +l_addr (base=0x30200000)
[plt] mprot va=30477430 val=30af1750 (was 3029d890) <- resolver perezoso: clock_gettime de libc
[plt] evict-cand va=30477000 age=96 fm=1
[plt] evict-compare va=30477000 same=0              <- sucia: evict_file_page NO la tira
...
[plt] swap-out-cand va=30477000 kind=7
[plt] swap-OUT va=30477000 si=547                   <- swap_out_page la preserva en el arena
[plt] refault-file va=30477000 id=63 foff=276000   <- ¡vm_demand_page la re-lee del archivo!
[plt] refault-file MAPPED va=30477000 cap=5051
[dbg-got] va=30477430:9d890 9d8a0 9d8b0 9d8c0 9d8d0 9d8e0 9d8f0 9d900 (file: 9d890 9d8a0 ...)
[disp] VMFault pid=4 tid=4 ip=9d890 addr=9d890 ...
[disp] stk[0]=302df987 lib/x86_64-linux-gnu/libstdc++.so.6+0xdf987
[disp] pid=4 killed by VMFault addr=9d890 class=unmapped-data-or-fetch
ff-rc=139
```

`0xdf987` es el retorno del `call clock_gettime@plt` dentro de
`std::chrono::_V2::steady_clock::now()` (libstdc++ `0xdf960`), confirmando el
camino.

## Validación del fix (boot 5; log: plt-boot-5-ff-swapfix.log)

Misma configuración, con el fix:

```
[plt] swap-out-cand va=30477000 kind=7
[plt] swap-OUT va=30477000 si=552
[plt] mprot va=30477430 state=6001 span=1 kind=6 mapped=1 cap=5663 npages=17624 free_n=0
                        ^ kind=6 (PG_ZERO) = restaurada por el swap-in de vm_map_page_at,
                          cap nuevo 5663; NO hay "refault-file" de esa página
...
[disp] MOZ_CRASH reason (pid=4): MOZ_RELEASE_ASSERT(result.isOk())
[disp] VMFault CLASSIFY pid=4 ip=51270e7a addr=0 ...
[disp] pid=4 killed by VMFault addr=0 class=unmapped-data-or-fetch
ff-rc=139
```

El terminal `ip=9d890` **desapareció**: la página se restauró desde swap
(kind `PG_ZERO`, cap nuevo) y Firefox siguió hasta un assert distinto.

Terminal nuevo (documentado para el siguiente frente): `ip=0x51270e7a` en
libxul.so (bias `0x4c800000` → vaddr `0x4a70e7a`), código inlineado de
`MOZ_RELEASE_ASSERT(result.isOk())`: guarda el puntero del mensaje en el global
`0xb61cdb0` y hace un write nulo intencional. No se identificó el call-site
(sin símbolos ni cadena de frames válida); es un frente Mozilla, no PLT/GOT.

## Contraste host (NO-seL4; misma libstdc++.so.6 por sha256)

gdb en la entrada de `steady_clock::now()` (host-contrast-gdb.txt):

```
base=7ffff7c00000
GOT[0..2]: 275d80 7ffff7fbb170 7ffff7fda210 7ffff7c9d030
clock_gettime@got.plt = 7ffff7c9d890   (= base + 0x9d890)
tras la primera llamada = 7ffff78ec750 (clock_gettime de libc)
```

Mismo comportamiento esperado: bias al cargar + parche del resolver. En el
guest el slot llegó a esos dos estados y luego se perdió por el swap.

## Tabla error → fix

| # | Error observado | Causa raíz | Fix |
|---|---|---|---|
| 1 | `ip=9d890 addr=9d890` al primer `steady_clock::now()`; GOT == valores del ELF | Una página `PG_FILE` privada y sucia (GOT resuelto) swapeada se re-leía del archivo: `vm_demand_page` → `vm_map_file_page` → `add_page` libera el slot de swap y sobreescribe con bytes del archivo | `vm_demand_page`: si la entrada es `PG_SWAP`, restaurar con `vm_map_page_at()` (swap-in real) antes del filemap; si falla, log y fallback |

Hipótesis descartadas con evidencia:

| Hipótesis | Predicción falsable | Resultado |
|---|---|---|
| a. RELRO mprotect a PROT_READ y mprotect no-op impide escribir el GOT | El slot quedaría sin bias | **Descartada**: el `mprot` de RELRO ocurre *después* del bias (`val=3029d890`) y del resolver (`val=30af1750`); mprotect es no-op pero las páginas son RWX |
| b. Doble mapeo del GOT (copia F4/U vs copia de ld.so) | Parchear una copia no afecta a la otra | **Descartada**: hay un único filemap de libstdc++ y la misma página (`cap=5058`) en todos los eventos hasta el swap |
| c. Resolución de símbolos falla y salta a 0 | GOT = 0 | **Descartada**: GOT = `0x9d890` (stub del archivo) y el resolver ya había resuelto el slot antes |
| d. Lazy resolver usa mal stack/TLS | Crash en PLT0/resolver | **Descartada**: el resolver funcionó (`30af1750`); el crash es en el `push` stub antes de PLT0 |
| e. ld.so no relocaliza libstdc++ | GOT sin bias | **Descartada**: `val=3029d890` en el mprot de RELRO |

No hizo falta instrumentar `link_map`/`r_debug`: la sonda sobre la página del
GOT ya probó que ld.so ve a libstdc++ como objeto cargado y lo relocaliza
(bias + resolver), y el swap-OUT/refault-file identificó la pérdida con
precisión. `link_map` solo habría confirmado lo ya probado.

## Tabla de boots de este track

| # | log | qué | terminal / observación | fix |
|---|---|---|---|---|
| 0 | plt-boot-0-chrono | chronotest + LD_BIND_NOW + LD_DEBUG | funciona; LD_DEBUG no llega al guest | baseline |
| 1 | plt-boot-1-chrono-probe | sonda `[plt]` | bias `3009d890` y resolver `3036c750` correctos | instrumentación |
| 2 | (corto) | Firefox con sonda, ventana de 40 s | GOT sesgado y resuelto temprano | - |
| 3 | plt-boot-3-ff-got-full | Firefox completo con sonda | swap-OUT del GOT → refault del archivo → `ip=9d890` | hipótesis swap |
| 4 | plt-boot-4-pressure-fix | test de presión con fix | agota RAM del dispatcher antes de ejercer swap del GOT (artefacto del test) | - |
| 5 | plt-boot-5-ff-swapfix | Firefox completo con fix | swap-OUT → swap-in correcto → avanza a `MOZ_RELEASE_ASSERT(result.isOk())` en libxul | **swap restore (validado)** |

6 boots de 12 usados; quedan 6. No se repitió ninguna variante equivalente.

## Entorno

- Kernel seL4 prístino `cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`
  (no recompilado ni parcheado; verificado con sha256).
- Host: QEMU 8.2.2, gcc 13.3.0, glibc 2.39 (Ubuntu 24.04).
- Sandbox: `/tmp/opencode/sel4-direct7/ff-plt` (sin espacios), un QEMU por vez.
- Sin sudo/apt/descargas/reboot; sin GIF.

## Artefactos

- `src/firefox-bringup/plt/ff-plt.patch` — fix mínimo contra ff-page
  (aplica limpio verificado; compila).
- `src/firefox-bringup/plt/README.md`.
- `evidence/final-vm4/plt/` — este RESULT, hashes, contraste host y logs
  completos de los boots 1, 3 y 5.

## Limitaciones

- El swap arena es de RAM (512 MiB): el fix preserva contenido, no agranda
  la capacidad.
- El mapeo eager de LargePages de archivo sigue deshabilitado (workaround de
  ff-page, no parte de este patch).
- La instrumentación `[plt]`/`[mprot]` se usó solo para el diagnóstico; el
  patch entregado es el fix mínimo. El log de validación viene del build
  instrumentado (misma lógica de fix; la sonda solo lee y loguea).
