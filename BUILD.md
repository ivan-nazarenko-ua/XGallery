# Building the XGallery installer

**English** | [Українська](BUILD.uk.md) | [Français](BUILD.fr.md)

1. Make a Release build with Qt Creator.
2. Create the folder `.\build\dist` (or delete everything in it if it already exists).
3. Copy `XGallery.exe` from the folder Qt Creator put it in to `.\build\dist`.
4. Open a terminal and go to `.\build\dist`.
5. Run:
   ```
   windeployqt --release --no-opengl-sw --no-system-d3d-compiler .\XGallery.exe
   ```
   The program needs neither Mesa's software OpenGL nor the D3D shader compiler, and their licenses are not in
   `licenses\THIRD-PARTY-NOTICES.txt`.
6. If Qt, MinGW or the set of files in `.\build\dist` changed, regenerate `licenses\THIRD-PARTY-NOTICES.txt`
   (from the project's root folder; needs Python 3.8+ and an internet connection):
   ```
   python tools\gen_third_party_notices.py
   ```
   It also warns about files in `.\build\dist` the notices don't cover.
7. Open the script `xgallery.iss` in the project's root folder in [Inno Setup](https://jrsoftware.org/isinfo.php)
   and compile it (the script was made and tested with Inno Setup 7.1.1). The installer appears as
   `.\build\xgallery-setup.exe`.
