# Imágenes del browser instrumentadas (diagnóstico, sin recompilar Firefox)

No se recompiló ni modificó Firefox: la instrumentación se hizo sobre los
`omni.ja` ya presentes en la imagen FF-FS, repackados como zip estándar
(Firefox los lee igual) y servidos desde una copia de la imagen construida con
el mismo `build_firefox_img.py` del proyecto.

Pasos (herramientas en `tools/`):

1. Extraer la clausura Firefox de la imagen FF-FS (`ffs_extract.py` sobre
   `firefox.img`, formato documentado en `ff_fs.h`).
2. Leer un `omni.ja` "optimizado" (directorio central al frente, headers
   locales presentes) y reescribirlo como zip estándar (`tools_omni.py`).
3. Editar los JS con marcas `dump("MILESTONE ...")` (los `dump()` de chrome
   salen por stderr cuando `browser.dom.window.dump.enabled=true`).
4. Reconstruir la imagen con `ffbuild.py` (copia de `build_firefox_img.py`
   con `--guest-root` para conservar las rutas absolutas del guest).

Variantes (sha256 en `milestone-jars.sha256`):

| Variante | Qué agrega | Boots |
|---|---|---|
| `browser-mil.ja` + `root-mil.ja` | 7 `cat_item` de `browser-before-ui-startup`, `idle_cb_enter/done`, `pw_idle_enter`, `SessionStore.promiseAllWindowsRestored` forzado a resolver | 4, 5, 6, 7, 8, 11 |
| `browser-mil3.ja` | + marcas antes de cada `loadSubScript`/`importESModule` de `global-scripts.js`/`browser-main.js` y entrada de `browser.js` | 6 |
| `browser-mil5.ja` | + marcas dentro de `browser.xhtml` (cada 25 elementos de una línea, más `<head>`, `<body>` y el primer script) | 7 |
| `browser-mil6.ja` | + marcas alrededor de `Services.ww.openWindow` y listeners `MozBeforeInitialXULLayout`/`DOMContentLoaded`/`load` | 8, 9, 10, 11 |
| `browser-mil7.ja` | + watchdog tras `openWindow` (roto en JSM: `setTimeout` no existe; el error JS queda en el log y es inocuo) | 10, 11 |
| `browser-mil9.ja` | watchdog reescrito con `nsITimer` (no llegó a bootearse: se usó la imagen original en el boot 12) | - |

Cada `omni.ja` se genera de forma determinista desde el original con los
scripts del sandbox; el hash de cada variante está en
`milestone-jars.sha256`.
