# Component licenses

StemTeX records the license of each redistributed component and retains its
copyright and license notices. Changes to third-party code follow the terms
that apply to that component. The installer can deploy the release's
notices in its `licenses` directory.

## Modified LuaHBTeX

The modified LuaHBTeX engine distributed by StemTeX is provided under the
GNU General Public License, version 2 or any later version. This includes
the StemTeX changes to LuaTeX and the checkpoint implementation built into
the engine. Retain the original notices for HarfBuzz and the other included
libraries, including the notices in source files patched by StemTeX.

- The 0.16.1 engine uses TeX Live source revision
  `a1f0eea56a708007b32b8fecda2a79a6efe94084`.
  [Upstream source](https://github.com/TeX-Live/texlive-source/tree/a1f0eea56a708007b32b8fecda2a79a6efe94084)
- The source and build inputs include the three LuaTeX patches, the
  checkpoint source and wrapper list, the UTF-8 manifest, the engine build
  script, and the checkpoint range generator.
  [Patches](../patches) · [Build script](../scripts/build-luahbtex-mingw.ps1)
- Keep the engine archive matched to the distributed `luahbtex.exe` and
  regenerate the checkpoint sidecar when rebuilding it. The engine and the
  bundled TeX package and font trees have separate corresponding-source
  archives. [GPLv2, sections 2 and 3](https://www.gnu.org/licenses/old-licenses/gpl-2.0.en.html)

## Other components

| Component | Licensing for the Windows build |
| --- | --- |
| XeTeX and Kpathsea | XeTeX core uses its X11-style license. Kpathsea and the Windows changes in its sources follow LGPL-2.1-or-later. The tracked generated C files are the input to the Windows engine build. The matching original WEB and change-file revisions still need to be identified. [XeTeX](../texlive-xetex/src/web2c/xetexdir/COPYING) · [Kpathsea](../texlive-xetex/src/texk/kpathsea/COPYING.LESSERv2) |
| dvipdfmx | The converter and its modifications retain the upstream GPL-2.0-or-later terms. The Windows build uses dvipdfmx's built-in paper-size table. [dvipdfmx](../texlive-xetex/src/dvipdfm-x/COPYING) |
| dvisvgm | The modified SVG converter follows GPL-3.0-or-later. Include the xxHash BSD-2-Clause copyright and license notice with the binary, along with the notices for the other included libraries and embedded URW font data. [dvisvgm](../texlive-xetex/src/dvisvgm/COPYING) · [xxHash notice](../texlive-xetex/src/dvisvgm/libs/xxHash/xxhash.h) · [URW font license](https://github.com/ArtifexSoftware/mupdf/blob/1.28.5/resources/fonts/urw/OFL.txt) |
| PPLib | The release records the GPL-2.0-or-later classification used by Debian's `texlive-bin` for the matching parser source, with the author and provenance from the original Debian notice. [Debian copyright source](https://deb.debian.org/debian/pool/main/t/texlive-bin/texlive-bin_2026.20260303.78225+ds-5.debian.tar.xz) |
| Qt libraries and plugins | The LGPLv3 distribution option for the linked Qt modules requires their own notices, matching library sources, and a means to replace the libraries. Provide source access under the distributor's control. Preserve the separate Qt PDF/PDFium and translation notices. [Qt open-source licensing FAQ](https://www.qt.io/faq/qt-open-source-licensing) |
| TeX packages and fonts | Retain the terms of each package. For example, Latin Modern and Latin Modern Math use the GUST Font License, AMS Type 1 fonts use SIL OFL 1.1, and preview's corresponding source includes `preview.dtx`. [TeX Live copying conditions](https://sources.debian.org/src/texlive-base/2026.20260911-1/LICENSE.TL) |

To run the installed GUI with a modified, ABI-compatible Windows x64 Qt
build, close both StemTeX GUI programs and replace the matching Qt DLLs and
plugins under the installation's `gui` directory before restarting them.

The renderer loads both converter DLLs in the application process. Verify that
the distribution terms for the combined application and SDK are compatible with
the converters' licenses.
[GNU license compatibility](https://www.gnu.org/licenses/license-compatibility.html)
