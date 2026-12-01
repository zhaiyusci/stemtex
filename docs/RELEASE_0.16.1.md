# StemTeX 0.16.1 hotfix

## Rendering and profiles

- The snippet editor uses Qt's built-in editing widget with TeX syntax
  highlighting and line numbers.
- Editing a snippet invalidates the previous preview for saving, copying, and
  opening. Image exports use atomic replacement to protect existing files.
- XeTeX rejects snippets that produce multiple pages or leave an open
  conditional, then recovers for the next request. Live preview reuses an
  incremental XDV snapshot and removes per-request scratch files.
- SVG conversion reports when it cannot preserve an embedded graphic. Choose
  PDF to keep the graphic. The GUI previews PDF with the Windows PDF API and
  can open the file in the system reader. Either preview can be exported as PNG.
- Profile Creator checks that files were written before publishing a profile
  and restores draft font and package selections when they become available.

## Windows installation

- The GUI and SDK require the
  [Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vc14/vc_redist.x64.exe)
  version 14.51.36247.0 or later. Install it before running StemTeX Setup.
  Changing components on upgrade removes launchers for deselected applications.
- The bundled engines support installation and user paths containing Unicode
  on Windows versions that support UTF-8 active code pages.
- The XeTeX renderer SDK allows one active renderer per host process.
  Third-party hosts should use runtime and TeX tree paths representable in the
  host's active code page.
