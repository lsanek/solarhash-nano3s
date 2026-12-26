#!/usr/bin/env python3
# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Nezávislá kontrola balíčku firmwaru (podpis, součty) před nahráním do Nana.
"""Independent verification of a firmware release before it reaches a device.

The SDK build already checks its own output. This tool repeats the checks
from the file formats alone, with no code shared with the build, so a build
bug cannot hide behind itself.

  kdimg  (flash image, K230 burn tool, format version 2)
         - header magic and CRC32, partition table CRC32
         - SHA-256 of every partition payload
  aup    (OTA package, docs/CROSS-LAYER-RULES.md "miner-aup-ota")
         - RSA-1024 PKCS#1 v1.5 SHA-256 signature over the 1192-byte header,
           checked against OUR public key (the one the firmware embeds)
         - SHA-256 of every payload, payload inside the file, inside its partition

usage:
  sh_verify_release.py --kdimg FILE[.gz] --aup FILE --pubkey PEM [--json OUT]

Exit code 0 only when every check passes. --json writes the results for
MANIFEST.json.
"""
import argparse
import gzip
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import zlib

# ---- kdimg (K230 burn image) -------------------------------------------------
KDIMG_MAGIC = 0x27CB8F93
KDIMG_HDR_SIZE = 512
KDIMG_HDR_FMT = "<6I"  # magic, header crc, flag, version, part count, table crc
KDIMG_PART_SIZE = 256
KDIMG_PART_FMT = "<5I4xQII32s32s"  # magic, offset, size, erase, max, flag, content off/size, sha, name

# ---- aup (OTA package), as apps/miner/tools/gen_aup.py ----------------------
AUP_HDR_FMT = ">i8s16s16s20sii64s16s16s16s"
AUP_BIN_FMT = ">16siiiiii32s"
AUP_BINS_MAX = 14
AUP_SIG_SIZE = 128
AUP_COMMON = struct.calcsize(AUP_HDR_FMT) + AUP_BINS_MAX * struct.calcsize(AUP_BIN_FMT)


class Fail(Exception):
    pass


def _cstr(b):
    return b.split(b"\0", 1)[0].decode("ascii", "replace")


def _read(path):
    with open(path, "rb") as fh:
        data = fh.read()
    if path.endswith(".gz"):
        data = gzip.decompress(data)
    return data


def check_kdimg(path):
    data = _read(path)
    res = {"file": os.path.basename(path), "sha256": hashlib.sha256(data).hexdigest(),
           "size": len(data), "partitions": []}
    if len(data) < KDIMG_HDR_SIZE:
        raise Fail("kdimg: file shorter than its header")
    magic, crc, _flag, ver, n, tcrc = struct.unpack_from(KDIMG_HDR_FMT, data)
    if magic != KDIMG_MAGIC:
        raise Fail("kdimg: magic 0x%08X, expected 0x%08X" % (magic, KDIMG_MAGIC))
    hdr = bytearray(data[:KDIMG_HDR_SIZE])
    hdr[4:8] = b"\0\0\0\0"
    if zlib.crc32(hdr) & 0xFFFFFFFF != crc:
        raise Fail("kdimg: header CRC mismatch")
    table = data[KDIMG_HDR_SIZE:KDIMG_HDR_SIZE + KDIMG_PART_SIZE * n]
    if len(table) != KDIMG_PART_SIZE * n or zlib.crc32(table) & 0xFFFFFFFF != tcrc:
        raise Fail("kdimg: partition table CRC mismatch")
    res["version"], res["count"] = ver, n
    plen = struct.calcsize(KDIMG_PART_FMT)
    for i in range(n):
        ent = table[i * KDIMG_PART_SIZE:i * KDIMG_PART_SIZE + plen]
        _m, off, _sz, _er, mx, _fl, co, cs, sha, name = struct.unpack(KDIMG_PART_FMT, ent)
        name = _cstr(name)
        payload = data[co:co + cs]
        if len(payload) != cs:
            raise Fail("kdimg: partition %s runs past the end of the file" % name)
        if hashlib.sha256(payload).digest() != sha:
            raise Fail("kdimg: partition %s SHA-256 mismatch" % name)
        if mx and cs > mx:
            raise Fail("kdimg: partition %s (%d B) exceeds its maximum %d B" % (name, cs, mx))
        res["partitions"].append({"name": name, "offset": "0x%08X" % off, "size": cs,
                                  "sha256": sha.hex()})
    return res


def _verify_sig(header, sig, pubkey):
    """RSA PKCS#1 v1.5 SHA-256; python-cryptography when present, else openssl."""
    try:
        from cryptography.exceptions import InvalidSignature
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import padding
        with open(pubkey, "rb") as fh:
            key = serialization.load_pem_public_key(fh.read())
        try:
            key.verify(sig, header, padding.PKCS1v15(), hashes.SHA256())
            return "python-cryptography"
        except InvalidSignature:
            raise Fail("aup: signature does NOT verify against %s" % pubkey)
    except ImportError:
        pass
    with tempfile.TemporaryDirectory() as td:
        h, s = os.path.join(td, "h"), os.path.join(td, "s")
        open(h, "wb").write(header)
        open(s, "wb").write(sig)
        r = subprocess.run(["openssl", "dgst", "-sha256", "-verify", pubkey, "-signature", s, h],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode != 0:
            raise Fail("aup: signature does NOT verify against %s (openssl: %s)"
                       % (pubkey, r.stdout.decode(errors="replace").strip()))
    return "openssl"


def check_aup(path, pubkey):
    data = _read(path)
    res = {"file": os.path.basename(path), "sha256": hashlib.sha256(data).hexdigest(),
           "size": len(data), "payloads": []}
    if len(data) < AUP_COMMON + AUP_SIG_SIZE:
        raise Fail("aup: file shorter than its header")
    header = data[:AUP_COMMON]
    sig = data[AUP_COMMON:AUP_COMMON + AUP_SIG_SIZE]
    res["signature_checked_with"] = _verify_sig(header, sig, pubkey)
    (_fmt, man, prod, _mc, tm, nbins, total, ver, hw, sw, utype) = struct.unpack_from(AUP_HDR_FMT, header)
    res.update({"manufacturer": _cstr(man), "product": _cstr(prod), "time": _cstr(tm),
                "version": _cstr(ver), "hw": _cstr(hw), "sw": _cstr(sw),
                "upgrade_type": _cstr(utype)})
    if res["upgrade_type"] != "OTA":
        raise Fail("aup: upgrade_type %r, expected OTA" % res["upgrade_type"])
    if not 0 < nbins <= AUP_BINS_MAX:
        raise Fail("aup: %d payloads, expected 1..%d" % (nbins, AUP_BINS_MAX))
    off0 = struct.calcsize(AUP_HDR_FMT)
    blen = struct.calcsize(AUP_BIN_FMT)
    for i in range(nbins):
        name, ofst, size, po, ps, po2, ps2, sha = struct.unpack_from(AUP_BIN_FMT, header, off0 + i * blen)
        name = _cstr(name)
        payload = data[ofst:ofst + size]
        if len(payload) != size:
            raise Fail("aup: payload %s runs past the end of the file" % name)
        if hashlib.sha256(payload).digest() != sha:
            raise Fail("aup: payload %s SHA-256 mismatch" % name)
        if size > ps or size > ps2:
            raise Fail("aup: payload %s (%d B) larger than its partition" % (name, size))
        res["payloads"].append({"name": name, "size": size, "partition": "0x%08X/0x%08X" % (po, po2),
                                "sha256": sha.hex()})
    if total != data_end(res, header, nbins):
        raise Fail("aup: header total %d does not match the payload table" % total)
    return res


def data_end(res, header, nbins):
    off0 = struct.calcsize(AUP_HDR_FMT)
    blen = struct.calcsize(AUP_BIN_FMT)
    end = 0
    for i in range(nbins):
        _n, ofst, size = struct.unpack_from(">16sii", header, off0 + i * blen)
        end = max(end, ofst + size)
    return end


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--kdimg")
    ap.add_argument("--aup")
    ap.add_argument("--pubkey", help="PEM public key the firmware embeds (required with --aup)")
    ap.add_argument("--json", help="write the results here")
    a = ap.parse_args()
    if not a.kdimg and not a.aup:
        ap.error("nothing to check: give --kdimg and/or --aup")
    if a.aup and not a.pubkey:
        ap.error("--aup needs --pubkey")
    out, ok = {}, True
    for kind, fn in (("kdimg", lambda: check_kdimg(a.kdimg)),
                     ("aup", lambda: check_aup(a.aup, a.pubkey))):
        if not getattr(a, kind):
            continue
        try:
            out[kind] = fn()
            r = out[kind]
            n = len(r.get("partitions", r.get("payloads", [])))
            print("OK   %-5s %s  (%d B, %d parts, sha256 %s)" % (kind, r["file"], r["size"], n, r["sha256"][:16]))
            for p in r.get("partitions", []) + r.get("payloads", []):
                print("       %-14s %10d B  %s" % (p["name"], p["size"], p["sha256"][:16]))
            if kind == "aup":
                print("       version %s, signature verified (%s)" % (r["version"], r["signature_checked_with"]))
        except (Fail, OSError, struct.error, EOFError, zlib.error) as e:
            ok = False
            out[kind] = {"error": str(e)}
            print("FAIL %-5s %s" % (kind, e))
    out["result"] = "PASS" if ok else "FAIL"
    if a.json:
        with open(a.json, "w") as fh:
            json.dump(out, fh, indent=2)
    print("RESULT:", out["result"])
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
