# Inventario del host (ff-desktop) -- 2026-12-13

Sin descargas ni instalación de paquetes; todo lo que sigue se midió en el host.

## Toolkits gráficos

| Ítem | Comando | Resultado |
|---|---|---|
| Headers GTK3 | `ls /usr/include/gtk-3.0` | **NO existen** (tampoco `gtk+-3.0.pc`; `pkg-config --list-all` no lo lista) |
| Runtime GTK3 | `ls /usr/lib/x86_64-linux-gnu/libgtk-3.so.0*` | `libgtk-3.so.0.2409.32` presente |
| PyGObject + GTK3 | `python3 -c 'import gi; gi.require_version("Gtk","3.0")'` | **OK** (GTK 3.24.41) |
| Binarios GTK3 instalados | `which` | `zenity` (3.44.2, GTK3) y `gnome-calculator` (41.1, GTK3); no hay `gtk3-demo`, `yad`, `gedit` |
| Headers wayland-client | `ls /usr/include/wayland-client*.h` | **NO** |
| Qt / SDL | `pkg-config --modversion Qt5Core Qt6Core sdl2` | **NO** |
| Headers X11 | `ls /usr/include/X11` | sí (pero no hay servidor X en el guest; `Xwayland` sólo binario) |
| Headers cairo/pango/glib/freetype/fontconfig/xkbcommon | `ls /usr/include/...` | **NO** |
| Libs estáticas de toolkit gráfico | `ls /usr/lib/x86_64-linux-gnu/*.a` | ninguna (sólo libc, libm, libcrypto, libssl, libcurl, libicu*, libzstd, liblzma, libbz2, libdialog, libsodium, libzmq, libpgm, libnorm, libdw, libelf, libbsd) |

## Recursos de datos para el toolkit

- Fuentes: `/usr/share/fonts/truetype/{dejavu,liberation,noto,ubuntu,...}`.
- fontconfig: `/etc/fonts` (config completa).
- XKB: `/usr/share/X11/xkb` (datos completos; el guest usa el subconjunto de 29 archivos medido con `strace`).
- Esquemas GSettings: `/usr/share/glib-2.0/schemas/gschemas.compiled`.
- glibc de host 2.39, gcc 13.3.0, QEMU 8.2.2.

## Vía elegida y por qué

- **Vía A (Python/PyGObject)**: posible en el host, pero en el guest exige además
  el intérprete Python y su clausura (libpython, stdlib, gi, typelibs) sobre el
  mismo techo de CNode: más objetos y más páginas que la Vía B.
- **Vía B (binario GTK3 ya instalado, copiar su clausura)**: elegida.
  `zenity` es la app GTK3 más chica del host: clausura `ldd` recursiva = 70
  archivos, 31 MiB; `gnome-calculator` = 91 archivos, 75 MiB.
- **Vía C (otro toolkit con headers)**: no hay ninguno gráfico; sólo
  `dialog`/ncurses (TUI) y X11 sin servidor X.

El límite de tamaño no es el disco (la clausura va en una imagen FF-FS de
36,9 MiB servida por virtio-blk) sino el **CNode raíz** del root task: cada
página del initrd y cada página mapeada cuesta un slot de los 8192 que fija el
kernel prístino.
