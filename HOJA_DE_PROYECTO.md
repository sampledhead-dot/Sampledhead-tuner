# TunerHead (antes SampledHead Tuner) — HOJA DE PROYECTO

## Descripción
App web (PWA, un solo `index.html`) de afinador + detector de nota, acordes y escala, de la serie Sampled Head. **Desde 26.12.63 se llama TunerHead** y es la misma app que el plugin TunerHead (MPC Sample con Melodee y con el firmware de Akai) y el VST3/AU: mismo motor (`vst/Source/tunerhead.h`, copia de `melodee-plugins/TunerHead/dsp/tunerhead.h`; en la web, su traducción a JavaScript `THE`). Pestañas: Afinador (guitarra, bajo, ukelele, banjo, cromático) y Acordes (directo y análisis de archivo, escalas 60+ con favoritas). ES/EN, guía de usuario integrada.

## Arquitectura
- `index.html` (todo incrustado), `manifest.webmanifest`, `sw.js` (caché `sampledhead-tuner-v1.01`, stale-while-revalidate).
- Fuentes de desarrollo: app0 (informe de errores), theory, dsp, app1–app4, style.css; `build.py` los une.
- DSP: YIN por FFT (afinador); picos espectrales → cromagrama con compensación de afinación → plantillas de acordes + peso de bajo + histéresis (directo) / Viterbi (archivo).
- Línea de bajo: paso bajo 6.º orden 400 Hz → diezmado ≈11 kHz → YIN (ventana 0,15 s, salto 0,04 s) → cuantización a semitonos con histéresis → corrección de octava por presencia de fundamental (Goertzel) → notas.
- Repo: `sampledhead-dot/Sampledhead-tuner` (web en raíz; VST3/AU en `vst/`, solo afinador, no afectado). Las apps Windows/Mac/Android de `SH-apps` cargan el contenido del último commit.

## Historial
- **26.12.63** (16-12-2026): **TunerHead.** Petición del usuario: «adaptar el Sampled Head Tuner para que sea un plugin… afinador o detector de notas y acordes para la entrada externa pero también para lo que suena al presionar un pad, con la posibilidad de aislar el bajo o solo detectar la nota del bajo… para poner la nota y la escala en BassHead»; «ponle TunerHead y cámbiale el nombre al Sampled Head Tuner, para que sean la misma aplicación en diferentes plataformas».
  - Nombre TunerHead en la web (título, cabecera, pie, manifiesto, guía, informe `tunerhead-informe-…`, copia `tunerhead_backup.json`), escritorio y Android (`desktop/apps.json`: name/productName; mismo id `tuner` y appId), portal (dl `TunerHead` con `dlOld` para los instaladores de antes), sh-core y VST (PRODUCT_NAME «TunerHead», mismos códigos Smhd/Shtu). El repositorio y la URL no cambian. Las claves de localStorage siguen siendo `sampledhead.tuner` (para no perder los ajustes).
  - **Pestaña Escala** (ámbar): el motor de TunerHead en JavaScript (`THE`, traducción línea a línea del C++; comparado con el C++ sobre la misma canción: mismas lecturas). En directo (toma continua con un ScriptProcessor sobre la fuente del micro) o **Archivo** (se analiza entero con memoria larga). Escucha Todo / Solo bajo / Sin bajo; memoria 8 s / 30 s / toda. Raíz y escala con las 9 escalas de BassHead, seguridad, segundos, octava para BassHead, aviso si no suena ninguna tercera, las 12 notas (las de la escala en color). Nota, bajo y acorde en directo.
  - **Enviar a BassHead**: `localStorage['sh.tunerhead.escala']` = `{v:1, root, scale, octave, name, at}` (las apps de sampledhead-dot.github.io comparten origen) + BroadcastChannel `sh-tunerhead`. BassHead web 1.1 tiene «Tomar escala de TunerHead». **Archivo para la MPC (.txt)**: el mismo texto que el plugin (`tunerhead 1`, `raiz`, `escala`, `octava`, `nombre`) para copiarlo a Melodee/SampledHead/.
  - Pruebas: Playwright 1280 y 360 px, micro falso de Chromium, archivo sintético en Sol menor pentatónica → «G Menor pentatónica, octava 1», envío a BassHead comprobado en BassHead web. Sin errores.
- **26.12.0** (01-12-2026): **versión común de Sampled Head.** Todas las apps (web, escritorio, plataforma, Android y portal) llevan el mismo número AA.MM.N y avanza en todas con cada entrega (`SH-apps/scripts/version.py --next`). Los plugins VST y MPC siguen con su número.
- **VST 1.1.1** (01-12-2026): en Mac pedía macOS 15 (el mínimo 10.13 iba después de `project()`) y no abría en macOS 12. Arreglado; CI lo comprueba.
- **1.05** (28-11-2026): icono nuevo con el estilo del logo de Sampled Head (círculo naranja con sombra, aparato en crema con huecos naranjas y pegatina negra inclinada con el nombre), como FuzzHead, GlitchHead y TapeHead. Archivos `icon-192.png`, `icon-512.png`, `icon-maskable-512.png`, `apple-touch-icon.png` y `favicon-32.png` (los iconos ya no van incrustados en base64 en el HTML ni en el manifiesto). Fuente: `gen.py` del chat (SVG → PNG con Chrome).
- **1.04** (24-11-2026): botón ☰ en la cabecera con el **menú común «☰ Menú»** de todas las apps (sh-core 1.5.0, `SH.ui.menu`): mismas secciones desplegables y en el mismo orden — Proyecto · Importar · Exportar · Otras apps · Copia de tus datos · Ajustes · Ayuda (guía e informe .txt) —; recuerda la sección abierta; los botones de siempre siguen haciendo lo mismo (el menú los pulsa); «⇄ Apps» va dentro (Otras apps, con el número de recibidos en el botón ☰).
- **Web v1.03** (19-11-2026): conexión con todas las apps de Sampled Head (sh-core): botón «⇄ Apps» con «Recibido» y «Enviar a…»; en Windows/Mac usa la carpeta Documentos/SampledHead. Lo recibido se analiza en Acordes (archivo).
- **Web v1.02** (19-11-2026) — zona segura: la cabecera (y, donde las hay, las ventanas a pantalla completa y la barra inferior) deja libre la franja de la hora, la batería y la cámara del móvil con `env(safe-area-inset-*)`. Comprobado en Chrome simulando un móvil con 48 px arriba y 24 px abajo: ningún botón tapado. En ordenador no cambia nada. La barra de pestañas pegajosa baja lo mismo.
- 1.00: afinador, detector de acordes, escalas, ES/EN, guía.
- 1.01: línea de bajo (piano-roll, lista, notas más usadas, escuchar, exportación); selector de afinación (p. ej. Open D) en los diagramas de acordes; informe de errores .txt automático + botón «Descargar informe (.txt)»; pie con versión; ajustes de maquetación en escritorio.

## Reglas permanentes
- **Móvil y zoom (regla de todas las apps de Sampled Head, desde 26.12.7)**: toda zona que se pueda ampliar (rejillas, piano roll, formas de onda, secuenciadores…) se amplía pellizcando con dos dedos y se desplaza con dos dedos; un dedo sigue editando. En el móvil (desde 360 px de ancho): una vista cada vez con pestañas grandes abajo, botones de ~44 px, textos de 12 px o más, etiquetas estrechas, lo poco usado tras «⋯ Más» y nada cortado. Probar con tamaños de móvil y gestos de dos dedos. Detalle en la hoja de SH-apps («Móvil y zoom — REGLA»).
- Versión en el pie; entrega `tunerhead-vN.zip` con carpeta, standalone y esta hoja.
- El motor de nota/acorde/escala es común: cambiarlo en `melodee-plugins/TunerHead/dsp/tunerhead.h`, copiarlo a `vst/Source/tunerhead.h` y trasladar el cambio a `THE` (index.html); comprobar que C++ y JS dan lo mismo.
- Informe de error automático y manual (sin contenido de archivos).
- Probar en navegador headless y decir qué no se probó.

## Límites conocidos
- El bajo es monofónico (una nota cada vez); duda en cambios de acorde; octavas es lo más delicado. En bajos sintéticos acierta 80–90 % según el caso; con música real no medido.
- Líneas de bajo caminantes pueden confundir el nombre del acorde (motor previo, sin cambios).
- No probado en dispositivo real, instrumentos reales ni en las compilaciones Windows/Mac/Android.
