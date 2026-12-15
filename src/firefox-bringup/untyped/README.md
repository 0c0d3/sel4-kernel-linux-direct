# ff-untyped.patch - robustez del pool de untypeds y presión de memoria

Base: **ff-connect** (`src/firefox-bringup/connect/ff-connect.patch` aplicado
sobre ff-stable). El parche toca **sólo `src/root_main.c`**; no toca el kernel
(seL4 prístino,
`cfefdf28aa1bb247baa2fe5be6d52c7d997185b92e89a1edebe3a83104fdf50a`).

```
cd proj && patch -p1 < ff-untyped.patch
make -j3 ROOTFS=<rootfs>
```

## 1. Cap fault del root task al cargar el segundo Firefox (robustez)

Terminal previo (ff-connect, boots 8/10):

```
Caught cap fault in send phase at address 0
while trying to handle:
vm fault on data at address 0x1000 with status 0x4
in thread ... "rootserver" at address 0x1000
```

El faulting thread era el hilo principal del root task, dentro del handler de
VMFault (la pila mostraba la dirección de retorno justo después de
`call vm_demand_page`). Causa raíz: **overflow de buffer en la pila de
`vm_map_file_page`**. Para cubrir un chunk de 2 MiB con un LargePage recorre
los filemaps contiguos acumulando piezas en arrays locales de tamaño fijo:

```c
enum { MAX_PIECE = 16 };
uint64_t pstart[MAX_PIECE], pend[MAX_PIECE], pfoff[MAX_PIECE]; uint32_t pid_[MAX_PIECE];
```

Cada `mmap` de biblioteca es una entrada de filemap propia (no se fusionan),
y una carga de Firefox en la zona 0x3de00000 tenía ~29 piezas contiguas en un
mismo chunk. Con `np >= 16` el bucle seguía escribiendo `pstart[np]`,
`pid_[np]`, `pfoff[np]`... La disposición compilada (ELF previo,
`098514c35f01`) lo confirma: `pfoff` vive en `0x170(%rsp,%rbx,8)` y con
`rbx=25` pisa exactamente la dirección de retorno guardada (`rsp+0x238`).
El valor pisado es un offset de fichero (0x1000/0x2000 en los dos boots), que
es a donde saltó el root task: de ahí `ip=0x1000` y el VM fault.

Fix: cota al comienzo del bucle (se deja de coleccionar y se cae al camino de
4 KiB) y `MAX_PIECE = 64` (la pila del root tiene 128 KiB de sobra).

Además:
- `vm_demand_page`: nunca desreferencia un `proc` nulo; tras
  `vm_map_page_at` (que puede evictar y reordenar el registro con
  swap-remove) se vuelve a buscar el `pageent` en vez de reusar el puntero
  viejo.
- El bucle de faults ignora un thread con `proc` nulo o ya liberado.

## 2. Modelo exacto del allocator de untypeds

`alloc_object` pasa de first-fit por orden de dirección a **best-fit** (menor
hueco resultante) y se lleva un modelo del `capFreeIndex` del kernel:

- `slot_owner[]`: por cada slot del CNode raíz, de qué untyped salió el objeto
  (32 KiB de BSS). `delete_cap()` descuenta el objeto.
- `uts[i].children`: cuando llega a 0, el kernel resetea el watermark del
  untyped; el modelo pone `offset = 0` y limpia `exhausted`, así que la región
  entera vuelve a ser usable.
- Los retypes directos (arena de swap, arena de registros, ventana DMA) se
  contabilizan igual (`ut_charge`).

Best-fit mantiene las peticiones pequeñas en untypeds pequeños (cuyos hijos
mueren juntos y permiten el reset) y deja los untypeds grandes contiguos para
LargePages. Antes, el primer untyped recibía todo (TCBs, PTs, páginas de 4 KiB)
y un solo hijo vivo clavaba el watermark para siempre.

`alloc_object_evict` ahora también evicta ante `-101` (pool agotado), no sólo
ante `-100` (CNode lleno): una página file-backed limpia se devuelve al
filemap y una anónima a la arena de swap, liberando el frame y su cap. Con
cientos de MiB de páginas evictables, el agotamiento deja de ser fatal.

## 3. Menos memoria en `fork` (medición y reducción)

`fork_copy_eager` copiaba todo el espacio de direcciones del padre. Ahora:

- **Páginas cero -> hole**: se lee el contenido del padre y si es todo cero el
  hijo sólo recibe una entrada hole (se re-faulta como página cero nueva). Un
  stack/BSS sin tocar no cuesta un frame. Es semántica de fork exacta: si el
  padre o el hijo escriben después, cada uno tiene su página privada.
- **Páginas y spans file-backed limpios -> se omiten**: se compara el
  contenido del padre con lo que el hijo releería de sus filemaps. Si es
  idéntico, el hijo no recibe frame ni cap: el fault lo materializa desde el
  filemap. El disco del guest es read-only (`-drive readonly=on`), así que el
  contenido del fichero es inmutable y la comparación es una prueba, no una
  heurística. Cualquier duda (sin cobertura de filemap, fallo de ventana o
  pread) => se copia como antes.
- Estadísticas por fork: spans, páginas en spans, 4 KiB, holes, swap, ceros,
  compartidos, bytes y ciclos de la comprobación.

## 4. Stack inicial sin mapeo eager

`load_elf_image` mapeaba 256 KiB de stack por exec (64 frames + 64 caps). El
stack ya crece bajo demanda en `vm_demand_page` y la pila inicial se escribe
vía `gmem_write` (que también demenda), así que sólo se materializa lo usado.

## 5. Ventana de request del disco (más sectores por petición)

La ventana del request de virtio-blk era **una** página de 4 KiB, así que cada
lectura se limitaba a 7 sectores (3584 B): una comparación de 2 MiB o una
carga grande gastaba ~600 round trips de virtio. Ahora se reservan 16 páginas
en `FF_REQ_VA` (0x8000) y se usa el **run físicamente contiguo más largo** que
entrega el allocator como buffer del request (`ff_req_max_sec`, hasta 127
sectores con 16 páginas). Si el run es de una sola página se mantiene el
comportamiento viejo (7 sectores). La ventana de status se movió a
`FF_DMA_VA+0x18000`, fuera del rango completo del request.

Bug encontrado en el camino (boot 7): con la status en `+0xF000` y un run de
request de 8 páginas que empieza en `+0x9000`, la página 6 del buffer DMA
quedaba solapada por el mapeo de status: el `Page_Map` posterior reemplazaba
esa página del request y el device DMA-eaba a una PA que el software ya no leía.
Síntomas: `index parsed: 118/134` y `FSMAP MISMATCH off=0`. Con la status en
`+0x18000`: `index parsed: 134/134`, `FSMAP sampled=184 bad=0 PASS`.

## 6. Instrumentación

- `[u] <tag> used<=..MiB free>=..MiB ex=../.. live_objs=..` y desglose por
  tamaño de untyped en boot, fork (pre/post) y exec.
- `[fork] copy ...` por fork.
- Censo de caps existente (`[pstat*]`) sigue disponible en fallos.

Los valores `used`/`free` son cotas: el modelo nunca sobreestima la memoria
libre (si duda, la considera ocupada).

## Verificación

```
# aplicar sobre una copia limpia de la base ff-connect
patch -p1 --dry-run < ff-untyped.patch     # -> checking file src/root_main.c
# reconstruir
make -j3 ROOTFS=<rootfs>                    # -> out/root-task.elf
sha256sum out/root-task.elf                 # -> 4dae739a60c7...
```

El ELF reconstruido desde el parche es byte-idéntico al booteado
(`4dae739a60c7da35309bae0109b381a2a8c4252a7b535c2d95a055aee3cdafd3`).

