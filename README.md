# TunerHead (antes SampledHead Tuner)
Afinador y detector de nota, acorde y escala de Sampled Head. La misma app en todas las plataformas:
- **Web** (este repositorio, en la raíz): pestañas Afinador, Acordes y **Escala** (la de BassHead, con «Enviar a BassHead»).
- **Escritorio y Android**: las apps de SH-apps cargan esta web.
- **VST3 / AU / Standalone**: código en [`vst/`](vst/). Descargas en **Releases** (`vst-vX.Y.Z`). Ver `vst/LEEME.txt` y `vst/HOJA_DE_PROYECTO.md`.
- **MPC Sample** (Melodee y firmware de Akai): en el portal de SH-apps (`melodee/TunerHead-*.zip`).

El motor de nota, bajo, acorde y escala es común: `vst/Source/tunerhead.h` (C++, copia del de los plugins de la MPC) y su
traducción a JavaScript dentro de `index.html`. El nombre del repositorio no cambia (la web y las apps lo usan).
Ver HOJA_DE_PROYECTO.md.
