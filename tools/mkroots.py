#!/usr/bin/env python3
"""Turns a list of root certificates (PEM) into the file a program reads them from, and a header with
its SHA-256, which it checks before it trusts a byte of it (user/posix/tls.c).

roots.bin, all numbers little-endian: "LEANROOT", the count, 0; an index, sorted, of the count's
entries (the SHA-256 of a root's subject name as DER, where its record starts, its length);
the records (length of the name; 1 RSA or 2 elliptic curve; the curve's TLS number; lengths of
the key's two parts; the name; the RSA modulus and exponent, or the curve point).

Usage: mkroots.py CERTS.PEM ROOTS.BIN ROOTS.H
"""
import base64
import hashlib
import re
import struct
import sys

CURVES = {bytes.fromhex("2a8648ce3d030107"): 23, bytes.fromhex("2b81040022"): 24, bytes.fromhex("2b81040023"): 25}
RSA, EC = bytes.fromhex("2a864886f70d010101"), bytes.fromhex("2a8648ce3d0201")
NAME_MAX, KEY_MAX = 256, 512          # what user/posix/tls.c has room for


def der(b, at):
    """The element at `at`: its tag, where its content starts, where it ends."""
    n = b[at + 1]
    if n < 0x80:
        return b[at], at + 2, at + 2 + n
    k = n & 0x7F
    size = int.from_bytes(b[at + 2:at + 2 + k], "big")
    return b[at], at + 2 + k, at + 2 + k + size


def root(cert):
    _, at, _ = der(cert, 0)
    _, at, _ = der(cert, at)                              # TBSCertificate
    fields = []
    while len(fields) < 7:
        tag, start, end = der(cert, at)
        if tag != 0xA0:                                   # the version, [0]
            fields.append((at, start, end))
        at = end
        if len(fields) == 6:
            break
    subject, spki = fields[4], fields[5]                  # serial, algorithm, issuer, validity, subject, key
    name = cert[subject[0]:subject[2]]
    _, a, alg_end = der(cert, spki[1])
    _, o, oend = der(cert, a)
    kind = cert[o:oend]
    _, bits, bend = der(cert, alg_end)
    key = cert[bits + 1:bend]
    if kind == RSA:
        _, k, _ = der(key, 0)
        _, n0, n1 = der(key, k)
        _, e0, e1 = der(key, n1)
        return name, 1, 0, key[n0:n1].lstrip(b"\0"), key[e0:e1].lstrip(b"\0")
    assert kind == EC, "a root with a key that is neither RSA nor on a curve"
    _, c0, c1 = der(cert, oend)
    return name, 2, CURVES[cert[c0:c1]], key, b""


def main():
    pem = open(sys.argv[1]).read()
    records = []
    for m in re.finditer(r"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem, re.S):
        name, kind, curve, a, b = root(base64.b64decode(m.group(1)))
        assert len(name) <= NAME_MAX and len(a) <= KEY_MAX and len(b) <= 8, "a root too large for user/posix/tls.c"
        records.append((hashlib.sha256(name).digest(), struct.pack("<HBBHH", len(name), kind, curve, len(a), len(b)) + name + a + b))
    records.sort()
    assert records, "no certificates"
    at = 16 + 40 * len(records)
    index, body = b"", b""
    for h, r in records:
        index += h + struct.pack("<II", at + len(body), len(r))
        body += r
    out = b"LEANROOT" + struct.pack("<II", len(records), 0) + index + body
    with open(sys.argv[2], "wb") as f:
        f.write(out)
    digest = hashlib.sha256(out).digest()
    with open(sys.argv[3], "w") as f:
        f.write(f"/* Made by tools/mkroots.py: {len(records)} roots, {len(out)} bytes. */\n"
                f"#define ROOTS_BYTES {len(out)}\n"
                f"#define ROOTS_SHA256 {{{', '.join(str(x) for x in digest)}}}\n")
    print(f"{sys.argv[2]}: {len(records)} root certificates, {len(out)} bytes")


main()
