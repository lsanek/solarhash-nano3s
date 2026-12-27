#!/usr/bin/env python3
# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S – the one ZIP for the web.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Složí z hotového vydání jeden ZIP pro zákazníky: instalace na dvojklik, návrat, aktualizace, návod, zdroje.
#
#   sh_web_zip.py <repo> <release dir> <tools dir> <out dir> [--trial] [--src sources.zip] [--licenses DIR]
# exit 0 written, 1 refused. Refuses a personal build (the Wi-Fi of the developer in it), files that do not
# match the manifest of the release, another commit than HEAD of the repo and an unknown Windows program.
# <tools dir> has k230/ (k230_flash 0.0.17 by Canaan) and zadig/ (Zadig 2.9 by Akeo Consulting).
# An older ZIP in <out dir> goes to <out dir>/../zaloha/na-web/, so there is just one to upload.
import argparse
import glob
import gzip
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
WEB = os.path.join(HERE, "web")
# what a customer runs is checked against these, not against what lies on the disk today
TOOLS = {
    "k230/bin/k230_flash_cli.exe": "631bb6b3f7206684048755c4cb0c15bae6e8df3edaa888bafde299a5d3723630",
    "k230/bin/libc++.dll": "a0f7544c848fd671657423163220de50c2cd3ade55344a30846679759a795d0e",
    "k230/bin/libkburn.dll": "c61b0d725c4a15f25eed181e5c03c2764ee971199475a3960070271217866f2c",
    "k230/bin/libunwind.dll": "609c7eec28fb7e53c49b6d9affd5c0332c2997824a1eb8ba064dbaf2013140c4",
    "k230/bin/libusb-1.0.dll": "3247b4b5996c2ea7f09778378904d09bf4890b6fd21edeb8eb52ae5cf7d4367a",
    "zadig/zadig.exe": "4ecaa95df3da3621486a043aef8b3050b8bafe7c901402871e816229ef82039b",
}
TRIAL = ('<div class="s"><b>Zkušební balíček, zatím nevydávat.</b> Instalace na čistém Nanu, záloha ani návrat ještě '
         'nejsou vyzkoušené.</div>\n')
TRIAL_EN = ('<div class="s"><b>Trial package, do not release yet.</b> Installation on a clean Nano, the backup and the return '
            'have not been tested yet.</div>\n')


class Refused(Exception):
    pass


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read(path):
    with open(path, "rb") as f:
        return f.read()


def windows(path, bom=False):
    """The text as Windows programs want it: CRLF, and for PowerShell 5.1 a BOM (Czech letters)."""
    text = read(path).decode("utf-8").replace("\r\n", "\n").replace("\n", "\r\n")
    return (b"\xef\xbb\xbf" if bom else b"") + text.encode("utf-8")


def release(folder):
    m = json.loads(read(os.path.join(folder, "MANIFEST.json")))
    if m.get("kind") != "RC" or m.get("contains_developer_wifi") is not False:
        raise Refused("vydání není čisté (kind %s, Wi-Fi vývojáře %s)" % (m.get("kind"), m.get("contains_developer_wifi")))
    out = {}
    for k in ("kdimg", "aup"):
        a = m["artifacts"][k]
        data = read(os.path.join(folder, a["file"]))
        out[k] = gzip.decompress(data) if a["file"].endswith(".gz") else data
        if sha(out[k]) != a["sha256"]:  # the manifest has the sum of the unpacked image
            raise Refused("%s nesedí s manifestem vydání" % a["file"])
    if out["kdimg"][:4] != b"\x93\x8f\xcb\x27":
        raise Refused("obraz není kdimg")
    return m, out


def sources(a, tmp):
    if a.src:
        return read(a.src)
    path = os.path.join(tmp, "src.zip")
    p = subprocess.run([sys.executable, "-I", os.path.join(HERE, "sh_public_src.py"), a.repo, path])
    if p.returncode:
        raise Refused("zdrojové kódy nejdou připravit")
    return read(path)


def build(a, tmp):
    m, art = release(a.release)
    if not a.trial:
        head = subprocess.run(["git", "-C", a.repo, "rev-parse", "HEAD"], check=True, stdout=subprocess.PIPE, text=True).stdout.strip()
        if m["git"]["commit"] != head:
            raise Refused("vydání je z commitu %s, v repu je %s" % (m["git"]["commit"][:9], head[:9]))
    name = "SolarHash-Nano3S-" + m["solarhash_version"]
    pages = {}
    for dst, src, warn in (("NAVOD.html", "NAVOD.html", TRIAL), ("MANUAL-EN.html", "MANUAL.html", TRIAL_EN)):
        page = read(os.path.join(WEB, src)).decode("utf-8")
        page = page.replace("{{VERZE}}", m["solarhash_version"]).replace("{{UPOZORNENI}}", warn if a.trial else "")
        if "{{" in page:
            raise Refused("v návodu zůstala nevyplněná značka")
        pages[dst] = page.encode("utf-8")
    f = {
        "1-INSTALACE.bat": windows(os.path.join(WEB, "1-INSTALACE.bat")),
        "2-NAVRAT-K-PUVODNIMU.bat": windows(os.path.join(WEB, "2-NAVRAT-K-PUVODNIMU.bat")),
        "1-INSTALL-EN.bat": windows(os.path.join(WEB, "1-INSTALL-EN.bat")),
        "2-RESTORE-EN.bat": windows(os.path.join(WEB, "2-RESTORE-EN.bat")),
        **pages,
        "firmware/%s.kdimg" % name: art["kdimg"],
        "firmware/SHA256.txt": ("%s  %s.kdimg\r\n" % (sha(art["kdimg"]), name)).encode(),
        "aktualizace/%s.aup" % name: art["aup"],
        "nastroje/nano.ps1": windows(os.path.join(WEB, "nano.ps1"), bom=True),
        "nastroje/krok2.html": read(os.path.join(WEB, "krok2.html")),
        "nastroje/step2.html": read(os.path.join(WEB, "step2.html")),
        "nastroje/zadig/zadig.ini": windows(os.path.join(WEB, "zadig.ini")),
        "zdrojove-kody.zip": sources(a, tmp),
        "licence/PRECTETE.txt": windows(os.path.join(WEB, "LICENCE.txt"), bom=True),
        "licence/README-EN.txt": windows(os.path.join(WEB, "LICENCE-EN.txt"), bom=True),
        "licence/GPL-SOURCES-EN.md": windows(os.path.join(HERE, "public", "GPL-SOURCES-EN.md"), bom=True),
        "licence/GPL-3.0.txt": windows(os.path.join(WEB, "GPL-3.0.txt")),
        "licence/ZDROJE-GPL.md": windows(os.path.join(HERE, "public", "ZDROJE-GPL.md"), bom=True),
        "licence/SolarHash-Elastic-2.0.txt": windows(os.path.join(HERE, "..", "LICENSE")),
        "licence/Ladeni-cipu.txt": windows(os.path.join(HERE, "..", "LICENSE-LADENI.txt"), bom=True),
        "licence/k230_flash-BSD.txt": windows(os.path.join(a.tools, "k230", "LICENSE")),
    }
    lic = a.licenses or a.repo
    for dst, src in (("Canaan-SDK-MIT.txt", "LICENSE"), ("Canaan-SDK-NOTICE.txt", "NOTICE"),
                     ("GPL-2.0.txt", "third-party-license/GPL-2.0-only.txt"),
                     ("LGPL-2.1.txt", "third-party-license/LGPL-2.1-or-later.txt")):
        f["licence/" + dst] = windows(os.path.join(lic, src))
    for n, want in TOOLS.items():
        data = read(os.path.join(a.tools, *n.split("/")))
        if sha(data) != want:
            raise Refused("nastroje/%s není ten ověřený soubor" % n)
        f["nastroje/" + n] = data
    return name, f


def tidy(out, keep):
    """Older ZIPs of ours leave the folder; nothing is deleted."""
    old = os.path.join(out, "..", "zaloha", "na-web")
    for p in glob.glob(os.path.join(out, "SolarHash-Nano3S-*.zip")):
        if os.path.basename(p) != keep:
            os.makedirs(old, exist_ok=True)
            os.replace(p, os.path.join(old, os.path.basename(p)))


def main():
    ap = argparse.ArgumentParser()
    for x in ("repo", "release", "tools", "out"):
        ap.add_argument(x)
    ap.add_argument("--trial", action="store_true")
    ap.add_argument("--src")
    ap.add_argument("--licenses")
    a = ap.parse_args()
    try:
        with tempfile.TemporaryDirectory() as tmp:
            name, files = build(a, tmp)
    except (Refused, OSError, KeyError, ValueError) as e:
        print("  FAIL: %s" % e)
        return 1
    os.makedirs(a.out, exist_ok=True)
    file = name + ("-ZKUSEBNI" if a.trial else "") + ".zip"
    path = os.path.join(a.out, file)
    with zipfile.ZipFile(path + ".tmp", "w") as z:
        for n in sorted(files):
            i = zipfile.ZipInfo(name + "/" + n, time.localtime()[:6])
            i.compress_type = zipfile.ZIP_STORED if n.endswith((".zip", ".aup")) else zipfile.ZIP_DEFLATED
            z.writestr(i, files[n])
    with zipfile.ZipFile(path + ".tmp") as z:  # what was written is what was meant
        if z.testzip() or {i.filename for i in z.infolist()} != {name + "/" + n for n in files}:
            print("  FAIL: ZIP se zapsal špatně")
            return 1
    os.replace(path + ".tmp", path)
    tidy(a.out, file)
    print("sh_web_zip: %s, %.0f MB, SHA-256 %s" % (file, os.path.getsize(path) / 1e6, sha(read(path))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
