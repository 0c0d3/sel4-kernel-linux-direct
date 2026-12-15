# ff-plt — binding dinámico PLT/GOT sobre seL4 (fix del dispatcher)

`ff-plt.patch` (contra la base **ff-page**) corrige una pérdida de contenido
en el dispatcher que rompía el binding perezoso de las librerías cargadas por
`ld.so`: una página de archivo privada y modificada (por ejemplo una entrada
GOT ya resuelta) que había sido *swappeada* se re-leía del archivo en el
siguiente fault, descartando la copia privada.

## Síntoma (heredado de ff-page)

Firefox arranca (hilos, GTK, XPCOM, clausura completa) y muere en el primer
`std::chrono::steady_clock::now()` de libstdc++:

```
[disp] VMFault pid=4 tid=4 ip=9d890 addr=9d890 ...
[disp] stk[0]=302df987 libstdc++.so.6+0xdf987
```

`0x9d890` es el stub `push $idx; jmp plt0` de la PLT de libstdc++ **sin el
bias de carga**; el GOT (`base+0x277430`, JUMP_SLOT de `clock_gettime`)
contenía otra vez los valores iniciales del archivo ELF.

## Causa raíz (con evidencia)

1. `ld.so` hace su trabajo: al proteger RELRO, el slot ya está sesgado
   (`0x3029d890` = `0x9d890 + l_addr`) y en la primera llamada el resolver lo
   parchea con la dirección real de libc (`0x30af1750`). Volcado con la sonda
   `[plt]` del dispatcher (ver `evidence/final-vm4/plt/`).
2. Más tarde, bajo presión de CNode, la página del GOT (4 KiB de archivo,
   `PG_FILE`) se elige como víctima de swap:
   `[plt] swap-OUT va=30477000 si=547`.
3. Al volver a tocarla, `vm_demand_page()` encontraba la entrada `PG_SWAP`
   dentro de un filemap y tomaba el camino `vm_map_file_page()` →
   `add_page()`, que **libera el slot de swap y sobreescribe la entrada con
   bytes frescos del archivo** en vez de restaurar la copia swappeada.
4. El slot GOT vuelve a `0x9d890` (sin bias) → el `jmp *GOT` salta a una
   dirección no mapeada → SIGSEGV.

La misma pérdida afecta a cualquier página privada de archivo modificada
(GOT, `.data`, RELRO de objetos cargados por `ld.so`), no solo a libstdc++.

## Fix

En `vm_demand_page()` (root_main.c): si la entrada existente es `PG_SWAP`,
restaurarla con `vm_map_page_at()` (que ya implementa el swap-in correcto
para páginas anónimas) **antes** de intentar el filemap. Si la restauración
fallara, se registra y se cae al camino anterior para no matar el proceso.

```c
if (ex && ex->kind == PG_SWAP) {
    int sr = vm_map_page_at(p, va);
    if (sr == 0) return 0;
    plat_log("[disp] swap restore FAILED va=%lx err=%d; falling back to filemap (content may be lost)\n", va, sr);
}
```

## Build / run

Igual que la base ff-page (kernel seL4 prístino, root-task propio):

```sh
SAND=/tmp/opencode/sel4-direct7/ff-plt
cd "$SAND/proj"
make ROOTFS="$SAND/rootfs" -j3
```

## Límites

- El swap arena es de RAM (512 MiB); este fix preserva el contenido, no
  agranda la capacidad.
- El mapeo eager de LargePages de archivo sigue deshabilitado (workaround de
  ff-page); no es parte de este patch.
