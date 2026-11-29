"""Generate licenses/THIRD-PARTY-NOTICES.txt from Qt's SBOM + SPDX license texts.

Run from anywhere (Python 3.8+, internet for the SPDX texts):
    python tools/gen_third_party_notices.py [--qt C:\\Qt\\6.8.1]
Default Qt = the newest C:\\Qt\\6.*. Writes licenses/THIRD-PARTY-NOTICES.txt (CRLF, UTF-8).
Warns when a component listed in WANTED is missing from the SBOM, and when build/dist holds
files this notice does not cover (then extend WANTED / the texts below by hand).
"""
import argparse, json, pathlib, re, sys, tempfile, urllib.request

REPO = pathlib.Path(__file__).resolve().parent.parent
SPDX_TAG = "v3.25.0"

ap = argparse.ArgumentParser()
ap.add_argument("--qt", help="Qt version folder, e.g. C:\\Qt\\6.8.1")
ap.add_argument("--out", default=str(REPO / "licenses" / "THIRD-PARTY-NOTICES.txt"))
args = ap.parse_args()

if args.qt:
    qtdir = pathlib.Path(args.qt)
else:
    cands = [p for p in pathlib.Path(r"C:\Qt").glob("6.*") if re.fullmatch(r"6\.\d+\.\d+", p.name)]
    qtdir = max(cands, key=lambda p: tuple(int(x) for x in p.name.split(".")))
QTVER = qtdir.name
QTMM = ".".join(QTVER.split(".")[:2])
QT = qtdir / "mingw_64" / "sbom"
OUT = pathlib.Path(args.out)
SPDX = pathlib.Path(tempfile.gettempdir()) / f"xgallery-spdx-{SPDX_TAG}"
SPDX.mkdir(exist_ok=True)

def spdx_text(lid):
    f = SPDX / f"{lid}.txt"
    if not f.exists():
        url = f"https://raw.githubusercontent.com/spdx/license-list-data/{SPDX_TAG}/text/{lid}.txt"
        with urllib.request.urlopen(url, timeout=60) as r:
            f.write_bytes(r.read())
    return f.read_text(encoding="utf-8").strip()

def load(name):
    return json.loads((QT / f"{name}-{QTVER}.spdx.json").read_text(encoding="utf-8"))

base, svg = load("qtbase"), load("qtsvg")
pkgs = {p["name"]: p for p in base["packages"] + svg["packages"]}
extracted = {}
for doc in (base, svg):
    for e in doc.get("hasExtractedLicensingInfos", []):
        extracted[e["licenseId"]] = e["extractedText"].strip()

# (SBOM package, where it ends up in the distribution)
WANTED = [
    ("BundledPcre2", "Qt6Core.dll"),
    ("BundledPcre2_Attribution_pcre2-sljit", "Qt6Core.dll"),
    ("BundledZLIB", "Qt6Core.dll"),
    ("Core_Attribution_unicode-character-database", "Qt6Core.dll"),
    ("Core_Attribution_unicode-cldr", "Qt6Core.dll"),
    ("Core_Attribution_siphash", "Qt6Core.dll"),
    ("Core_Attribution_blake2", "Qt6Core.dll"),
    ("Core_Attribution_md4", "Qt6Core.dll"),
    ("Core_Attribution_md5", "Qt6Core.dll"),
    ("Core_Attribution_sha1", "Qt6Core.dll"),
    ("Core_Attribution_sha3_endian", "Qt6Core.dll"),
    ("Core_Attribution_sha3_keccak", "Qt6Core.dll"),
    ("Core_Attribution_rfc6234", "Qt6Core.dll"),
    ("Core_Attribution_tinycbor", "Qt6Core.dll"),
    ("Core_Attribution_doubleconversion", "Qt6Core.dll"),
    ("Core_Attribution_easing", "Qt6Core.dll"),
    ("BundledLibpng", "Qt6Gui.dll"),
    ("BundledFreetype", "Qt6Gui.dll"),
    ("BundledFreetype_Attribution_freetype-zlib", "Qt6Gui.dll"),
    ("BundledFreetype_Attribution_freetype-bdf", "Qt6Gui.dll"),
    ("BundledFreetype_Attribution_freetype-pcf", "Qt6Gui.dll"),
    ("BundledHarfbuzz", "Qt6Gui.dll"),
    ("Gui_Attribution_rhi-miniengine-d3d12-mipmap", "Qt6Gui.dll"),
    ("Gui_Attribution_opengl-headers", "Qt6Gui.dll"),
    ("Gui_Attribution_opengl-es2-headers", "Qt6Gui.dll"),
    ("Gui_Attribution_grayraster", "Qt6Gui.dll"),
    ("Gui_Attribution_smooth-scaling-algorithm", "Qt6Gui.dll"),
    ("Gui_Attribution_xserverhelper", "Qt6Gui.dll"),
    ("Gui_Attribution_aglfn", "Qt6Gui.dll"),
    ("Gui_Attribution_VulkanMemoryAllocator", "Qt6Gui.dll"),
    ("Gui_Attribution_icc-sRGB-color-profile", "Qt6Gui.dll"),
    ("Gui_Attribution_D3D12MemoryAllocator", "Qt6Gui.dll"),
    ("Gui_Attribution_md4c", "Qt6Gui.dll"),
    ("Gui_Attribution_vulkan-xml-spec", "Qt6Gui.dll"),
    ("BundledLibjpeg", "imageformats/qjpeg.dll"),
    ("Network_Attribution_libpsl", "Qt6Network.dll"),
    ("Network_Attribution_psl-data", "Qt6Network.dll"),
    ("QSQLiteDriverPlugin_Attribution_sqlite", "sqldrivers/qsqlite.dll"),
    ("QWindowsIntegrationPlugin_Attribution_wintab", "platforms/qwindows.dll"),
    ("Svg_Attribution_xsvg", "Qt6Svg.dll"),
]

def wrap_lines(text, indent):
    return "\n".join(indent + l if l else "" for l in text.splitlines())

used_ids = []
entries = []
for name, where in WANTED:
    p = pkgs.get(name)
    if p is None:
        print(f"WARNING: {name} is not in the SBOM of Qt {QTVER} (renamed or dropped?)", file=sys.stderr)
        continue
    m = re.search(r"Name: (.+)", p.get("comment", ""))
    title = m.group(1).strip() if m else name
    ver = p.get("versionInfo", "unknown")
    lic = p["licenseConcluded"]
    for lid in re.findall(r"[A-Za-z0-9.\-]+", lic):
        if lid not in ("AND", "OR", "WITH") and lid not in used_ids:
            used_ids.append(lid)
    cr = p.get("copyrightText", "NOASSERTION")
    url = p.get("downloadLocation", "")
    e = [f"{title}", f"  Version:   {ver}", f"  Used in:   {where}", f"  License:   {lic}"]
    if url and url != "NOASSERTION":
        e.append(f"  Origin:    {url}")
    if cr and cr != "NOASSERTION":
        e.append("  Copyright:")
        e.append(wrap_lines(cr, "    "))
    entries.append("\n".join(e))

ft = pkgs.get("BundledFreetype", {}).get("copyrightText", "")
FT_YEAR = max((int(y) for y in re.findall(r"\b(?:19|20)\d\d\b", ft)), default=2024)
GCCVER = next((p.get("versionInfo", "") for p in base["packages"] if p["SPDXID"] == "SPDXRef-compiler"), "")

# FTL is chosen for FreeType: GPL-2.0 text is not needed.
used_ids = [i for i in used_ids if i != "GPL-2.0-only"]
texts = []
for lid in sorted(used_ids, key=str.lower):
    if lid in extracted:
        body = extracted[lid]
    else:
        body = spdx_text(lid)
    texts.append(f"----- {lid} -----\n\n{body}")

head = f"""XGallery — third-party notices
==============================

The XGallery binary distribution (the installer and the program folder) contains
the third-party software listed below. XGallery itself is licensed under the MIT
License (MIT.txt). The license texts referred to here are in this folder or in
the appendix at the end of this file.


1. Qt {QTVER}
------------

Qt is (C) The Qt Company Ltd. and other contributors, used under the GNU Lesser
General Public License version 3 (lgpl-3.0.txt, which incorporates the GNU
General Public License version 3: gpl-3.0.txt).

Qt files in the distribution: Qt6Core.dll, Qt6Gui.dll, Qt6Widgets.dll,
Qt6Network.dll, Qt6Sql.dll, Qt6Concurrent.dll, Qt6Svg.dll, the plugin folders
(generic, iconengines, imageformats, networkinformation, platforms, sqldrivers,
styles, tls) and translations/qt_*.qm.

The Qt libraries are unmodified builds of the official Qt {QTVER} release, linked
dynamically. You may replace them with your own modified versions of Qt
{QTVER} (binary compatible), as the LGPL allows; reverse engineering for
debugging such modifications is permitted.

Corresponding source code of Qt {QTVER}:
  https://download.qt.io/archive/qt/{QTMM}/{QTVER}/single/qt-everywhere-src-{QTVER}.zip
  https://code.qt.io/cgit/qt/ (git tag v{QTVER})


2. Components bundled inside Qt {QTVER}
-------------------------------------

Taken from Qt's software bill of materials (SBOM) for the modules above.
FreeType (and its rasterizer in Qt GUI) is used under the FreeType License (FTL),
one of its two license options: Portions of this software are copyright
(C) {FT_YEAR} The FreeType Project (https://freetype.org). All rights reserved.
This software is based in part on the work of the Independent JPEG Group.

""" + "\n\n".join(entries) + """


3. xxHash 0.8.3
---------------

Hash of a collection's tags, compiled into XGallery.exe.
Copyright (c) 2012-2023 Yann Collet. BSD 2-Clause License: xxHash-BSD-2-Clause.txt.
Source: https://github.com/Cyan4973/xxHash


4. MinGW-w64 / GCC runtime
--------------------------

libgcc_s_seh-1.dll and libstdc++-6.dll (GCC """ + GCCVER + """): GNU General Public License
version 3 (gpl-3.0.txt) with the GCC Runtime Library Exception version 3.1
(GCC-exception-3.1.txt). Copyright (C) Free Software Foundation, Inc.
Source: https://gcc.gnu.org/

libwinpthread-1.dll (MinGW-w64 winpthreads): MIT License and BSD 3-Clause License
(winpthreads-COPYING.txt). Copyright (c) 2011 mingw-w64 project,
(C) 2010 Lockless Inc.
Source: https://www.mingw-w64.org/


Appendix: license texts used by the components in section 2
=============================================================

The BSD/MIT style texts below are the standard SPDX templates; the copyright
holders of each component are listed in its entry above.

""" + "\n\n\n".join(texts) + "\n"

OUT.write_text(head, encoding="utf-8", newline="\r\n")
print("ids:", ", ".join(sorted(used_ids, key=str.lower)))
print("entries:", len(entries))

# Files of build/dist this notice covers (Qt, its plugins and translations, MinGW runtime, the program).
dist = REPO / "build" / "dist"
COVERED = re.compile(r"(XGallery\.exe|Qt6(Core|Gui|Widgets|Network|Sql|Concurrent|Svg)\.dll|"
                     r"lib(gcc_s_seh-1|stdc\+\+-6|winpthread-1)\.dll|"
                     r"(generic|iconengines|imageformats|networkinformation|platforms|sqldrivers|styles|tls)/q[\w]+\.dll|"
                     r"translations/qt_[\w]+\.qm)", re.I)
if dist.is_dir():
    extra = [str(p.relative_to(dist)).replace("\\", "/") for p in dist.rglob("*") if p.is_file()]
    extra = [x for x in extra if not COVERED.fullmatch(x)]
    for x in extra:
        print(f"WARNING: build/dist/{x} is not covered by the notice", file=sys.stderr)
else:
    print("note: build/dist not found, deployed files not checked", file=sys.stderr)
