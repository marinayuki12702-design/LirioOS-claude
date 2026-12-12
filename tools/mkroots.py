#!/usr/bin/env python3
"""Genera kernel/rootstore.h con las raíces de confianza (Mozilla, vía certifi) que LirioOS sabe verificar:
RSA de 2048 a 4096 bits y ECDSA P-256/P-384. Uso: python3 tools/mkroots.py [--extra ca.pem ...]"""
import sys, re, os
from cryptography import x509
from cryptography.hazmat.primitives.asymmetric import rsa, ec
from cryptography.hazmat.primitives import serialization

def pems(path):
    txt = open(path).read()
    return [x509.load_pem_x509_certificate(m.encode()) for m in re.findall(r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", txt, re.S)]

extra = []
outpath = os.path.join(os.path.dirname(__file__), "..", "kernel", "rootstore.h")
only_extra = False
args = sys.argv[1:]
while args:
    a = args.pop(0)
    if a == "--extra": extra.append(args.pop(0))
    elif a == "--out": outpath = args.pop(0)
    elif a == "--only-extra": only_extra = True
if only_extra: certs = []
else:
    import certifi
    certs = pems(certifi.where())
for e in extra: certs += pems(e)
blob = bytearray(); ents = []; seen = set(); skipped = 0
for c in certs:
    pub = c.public_key()
    subj = c.subject.public_bytes()
    if isinstance(pub, rsa.RSAPublicKey):
        n = pub.public_numbers()
        if not (2048 <= pub.key_size <= 4096) or n.e >= 1 << 32: skipped += 1; continue
        key = n.n.to_bytes((n.n.bit_length() + 7) // 8, "big"); typ = 1; e = n.e
    elif isinstance(pub, ec.EllipticCurvePublicKey) and pub.curve.name in ("secp256r1", "secp384r1"):
        key = pub.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
        typ = 2 if pub.curve.name == "secp256r1" else 3; e = 0
    else: skipped += 1; continue
    k = (subj, key)
    if k in seen: continue
    seen.add(k)
    so = len(blob); blob += subj; ko = len(blob); blob += key
    ents.append((so, len(subj), typ, ko, len(key), e))
out = ["/* Generado por tools/mkroots.py: raíces de confianza (%d certificados; %d omitidos por usar claves que LirioOS no admite). */" % (len(ents), skipped),
       "#ifndef LIRIO_ROOTSTORE_H", "#define LIRIO_ROOTSTORE_H", "",
       "struct root_ent { u32 subj_off; u16 subj_len; u8 type; u16 key_len; u32 key_off; u32 e; };",
       "#define ROOT_COUNT %d" % len(ents), "static const u8 root_data[%d] = {" % len(blob)]
for i in range(0, len(blob), 24): out.append("    " + ",".join(str(b) for b in blob[i:i+24]) + ",")
out.append("};")
out.append("static const struct root_ent roots[ROOT_COUNT] = {")
for so, sl, t, ko, kl, e in ents: out.append("    { %d, %d, %d, %d, %d, %d }," % (so, sl, t, kl, ko, e))
out.append("};"); out.append(""); out.append("#endif")
open(outpath, "w").write("\n".join(out) + "\n")
print(len(ents), "raices,", len(blob), "bytes,", skipped, "omitidas")
