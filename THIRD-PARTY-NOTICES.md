# Third-party notices

The MIT license in `LICENSE` covers the FML Visualizer and FML source in this package. It does not replace the licenses of the libraries below. Keep these files and notices with any copy you share.

| Component | Where its license is |
| --- | --- |
| SDL 3 | `third_party/SDL3-3.4.14/LICENSE.txt` (zlib) |
| Dear ImGui | `third_party/imgui/LICENSE.txt` (MIT) |
| nlohmann/json | SPDX notice in `third_party/json.hpp` (MIT) |
| miniz | `third_party/miniz/LICENSE` (MIT) |
| miniaudio | License text at the end of `third_party/miniaudio.h` (public domain or MIT-0) |
| pugixml | SPDX notice in `third_party/pugixml.hpp` (MIT) |
| stb_image, stb_image_write and stb_vorbis | License text in each file (public domain or MIT) |
| Apocalypse CRT | Section below (MIT) |

FFmpeg is not included. To export video, extract audio from a video or build preview proxies, the Visualizer looks for `tools\ffmpeg.exe` next to the program and then for `ffmpeg.exe` on your PATH. Media files you open are not part of this package or its license.

# Referencias y código adaptado

## Apocalypse CRT

TubeTVShader.hpp adapta los principios y las expresiones de onda horizontal
de sincronía y curvatura radial del shader para ZGameEditor de Maddest Labs.
El muestreo premultiplicado, reloj de timeline, unidades de documento,
controles y tratamiento de bordes de FML son adaptaciones propias.
No se incluyen el instalador, texturas, reflejos ni el bloom de ese repositorio.

Fuente: https://github.com/maddestlabs/apocalypse-crt
Archivo: flstudio/MaddestLabs Apocalypse CRT (consultado el 21-09-2026).

MIT License

Copyright (c) 2025 Maddest Labs

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
