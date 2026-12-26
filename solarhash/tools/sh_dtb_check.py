#!/usr/bin/env python3
# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S – status of device tree nodes in a built .dtb
# (0.7.1, ADR-0016: GPIO 26 must be "okay" so that sh-wifi can switch the Wi-Fi dongle).
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Kontrola sestaveného device tree (např. že GPIO 26 je zapnutý).
#
#   sh_dtb_check.py <file.dtb> <node>=<status> [...]   e.g. gpio26=okay gpio25=okay
# <node> is the node name before "@". A node without "status" is "okay" (devicetree spec).
# Exit 0 when every node is found with the wanted status, 1 otherwise, 2 bad file.
# No dtc needed: the flattened device tree format is read here (spec v0.4, chapter 5).
import struct
import sys

FDT_MAGIC, BEGIN, END, PROP, NOP, FEND = 0xD00DFEED, 1, 2, 3, 4, 9


def node_status(blob):
    """{node name before '@': status} for every node of the tree"""
    if len(blob) < 40:
        raise ValueError("too short for a dtb")
    magic, total, off_struct, off_strings, _, version = struct.unpack(">6I", blob[:24])
    if magic != FDT_MAGIC or total > len(blob) or version < 16:
        raise ValueError("not a flattened device tree")
    size_strings = struct.unpack(">I", blob[32:36])[0]
    strings = blob[off_strings:off_strings + size_strings]
    out, stack, p = {}, [], off_struct
    while p + 4 <= total:
        tok = struct.unpack(">I", blob[p:p + 4])[0]
        p += 4
        if tok == BEGIN:
            e = blob.index(b"\0", p)
            name = blob[p:e].decode("ascii", "replace")
            p = (e + 1 + 3) & ~3
            stack.append(name.split("@")[0])
            out.setdefault(stack[-1], "okay")
        elif tok == END:
            if not stack:
                raise ValueError("unbalanced nodes")
            stack.pop()
        elif tok == PROP:
            ln, nameoff = struct.unpack(">II", blob[p:p + 8])
            p += 8
            val = blob[p:p + ln]
            p = (p + ln + 3) & ~3
            pname = strings[nameoff:strings.index(b"\0", nameoff)].decode("ascii", "replace")
            if pname == "status" and stack:
                out[stack[-1]] = val.rstrip(b"\0").decode("ascii", "replace")
        elif tok == NOP:
            continue
        elif tok == FEND:
            return out
        else:
            raise ValueError("bad token %d at %d" % (tok, p - 4))
    raise ValueError("no end token")


def main(argv):
    if len(argv) < 3 or any("=" not in a for a in argv[2:]):
        print(__doc__ or "usage: sh_dtb_check.py <file.dtb> <node>=<status> ...", file=sys.stderr)
        return 2
    try:
        with open(argv[1], "rb") as f:
            st = node_status(f.read())
    except (OSError, ValueError, IndexError, struct.error) as e:
        print("FAIL: %s: %s" % (argv[1], e))
        return 2
    rc = 0
    for want in argv[2:]:
        node, status = want.split("=", 1)
        have = st.get(node)
        ok = have == status
        print("%s: %s = %s%s" % ("ok" if ok else "FAIL", node, have or "(no such node)",
                                 "" if ok else " (want %s)" % status))
        rc |= not ok
    return 1 if rc else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
