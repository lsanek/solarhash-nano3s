#!/usr/bin/env python3
# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S – stamps of the web files.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Zapíše do sh-cockpit.html začátky SHA-256 a velikosti souborů, podle kterých prohlížeč pozná změnu (ADR-0083).
"""Run after every change of sh-model.js, sh-power.js, sh-cockpit.js or a font."""
import hashlib
import pathlib
import re

WEB = pathlib.Path(__file__).resolve().parent.parent / "web"
page = WEB / "sh-cockpit.html"
text = page.read_text(encoding="utf-8")


def stamp(m):
    data = (WEB / m.group(1)).read_bytes()
    size = str(len(data)) if m.group(3).isdigit() else m.group(3)
    return '["%s", "%s", %s' % (m.group(1), hashlib.sha256(data).hexdigest()[:8], size)


new, n = re.subn(r'\["([\w.-]+\.(?:js|woff2))", "([0-9a-f]{8})", ("[^"]*"|\d+)', stamp, text)
if n != 7:
    raise SystemExit("sh_web_stamp: %d files in sh-cockpit.html, expected 7" % n)
if new != text:
    page.write_bytes(new.encode("utf-8"))
print("sh_web_stamp: %d files" % n)
