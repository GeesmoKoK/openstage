# Third-party software

| Component | Licence | Use |
|---|---|---|
| [Qt 6](https://www.qt.io) | LGPL-3.0 | Program framework, shipped as separate shared libraries that you may replace. Source: https://download.qt.io |
| [Qt PDF](https://doc.qt.io/qt-6/qtpdf-index.html) with PDFium | LGPL-3.0; PDFium: BSD-3-Clause and Apache-2.0 | Pages of PDF files on the stage |
| [VST 3 SDK](https://github.com/steinbergmedia/vst3sdk) 3.8.1 | MIT (`third_party/vst3sdk/LICENSE.txt`) | Hosting of plug-ins |
| [RtAudio](https://github.com/thestk/rtaudio) 6.0.1 | MIT (`third_party/RtAudio/LICENSE`) | Audio devices. Included without the files of the ASIO SDK |
| [RtMidi](https://github.com/thestk/rtmidi) | MIT (`third_party/RtMidi/LICENSE`) | MIDI devices |
| [JSON for Modern C++](https://github.com/nlohmann/json) 3.11.3 | MIT (`third_party/json/LICENSE.MIT`) | Sessions |
| [dr_libs](https://github.com/mackron/dr_libs), [stb_vorbis](https://github.com/nothings/stb) | Public domain or MIT-0 / MIT | Reading WAV, FLAC, MP3 and Ogg Vorbis (`engine/media/third_party`) |
| [zlib](https://zlib.net) | zlib | Compressed session files |
| [OpenSSL](https://www.openssl.org), libxcb, libxkbcommon | Apache-2.0, MIT | Libraries that Qt needs (Linux packages) |

VST is a registered trademark of Steinberg Media Technologies GmbH.

## Concert format

`src/format` is our own code. The `.concert` format is not published; it was learned from files and from the notes of
concert-tools, https://github.com/breakall/concert-tools, Copyright (c) 2026 breakall (MIT licence).

MIT licence text: Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
associated documentation files (the "Software"), to deal in the Software without restriction, including without
limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software,
and to permit persons to whom the Software is furnished to do so, subject to the following conditions: The above
copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

