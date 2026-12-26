#!/usr/bin/env python3
"""Builds the language packs (lang/en.gfpack and lang/ja.gfpack) from both discs.

Each pack has what is particular to one version: its executable, disc headers, and the files of the two
archives that differ (texts, screens, voices, opening). With both packs the game runs in either language
from either disc, which only supplies the files the two have in common.

The packs contain the game's own data: for the player's use, never for the repository or a release.

Usage: langpack.py <USA disc, extracted> <Japanese disc, extracted> <output folder>
(extracted with `nodtool extract`: sys/ and files/)
"""
import os
import struct
import sys

ARCHIVES = (("afs_data.afs", "afs_data.afs"), ("poq_adx_usa.afs", "poq_adx.afs"))
NAMES_POINTER = 0x7FFF8


class Afs:
    def __init__(self, path):
        self.f = open(path, "rb")
        magic, n = struct.unpack("<4sI", self.f.read(8))
        if magic[:3] != b"AFS":
            sys.exit(path + ": not an AFS archive")
        self.toc = [struct.unpack("<II", self.f.read(8)) for _ in range(n)]

    def read(self, offset, size):
        self.f.seek(offset)
        return self.f.read(size)

    def entry(self, i):
        return self.read(*self.toc[i])


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    roots, out = sys.argv[1:3], sys.argv[3]
    os.makedirs(out, exist_ok=True)
    afs = [[Afs(os.path.join(r, "files", names[k])) for names in ARCHIVES] for k, r in enumerate(roots)]
    different = []
    for a in range(2):
        us, jp = afs[0][a], afs[1][a]
        if len(us.toc) != len(jp.toc):
            sys.exit("the archives do not have the same number of files")
        different.append([i for i in range(len(us.toc)) if us.toc[i][1] != jp.toc[i][1] or us.entry(i) != jp.entry(i)])
    for k, (root, lang, code) in enumerate(zip(roots, ("en", "ja"), (b"GG4E08", b"GG4J08"))):
        sysfile = lambda n: open(os.path.join(root, "sys", n), "rb").read()
        boot = sysfile("boot.bin")
        if boot[:6] != code:
            sys.exit("%s is %r, expected %r" % (root, boot[:6], code))
        chunks = [(b"boot", boot), (b"bi2", sysfile("bi2.bin")), (b"dol", sysfile("main.dol")), (b"fst", sysfile("fst.bin"))]
        for a in range(2):
            x = afs[k][a]
            chunks.append((b"toc%d" % a, b"".join(struct.pack("<II", *e) for e in x.toc)))
            chunks.append((b"names%d" % a, x.read(*struct.unpack("<II", x.read(NAMES_POINTER, 8)))))
        count = len(chunks) + 2
        pos = 16 + 32 * count
        table, body = [], []
        for name, data in chunks:
            table.append((name, pos, len(data)))
            body.append(data)
            pos += len(data)
        # index: archive file number, size and position in the pack of each file that differs
        size = [16 * len(d) for d in different]
        index_pos = [pos, pos + size[0]]
        pos = (pos + sum(size) + 2047) & ~2047
        index, files = [b"", b""], []
        for a in range(2):
            rows = []
            for i in different[a]:
                rows.append(struct.pack("<IIQ", i, afs[k][a].toc[i][1], pos))
                files.append((a, i, pos))
                pos = (pos + afs[k][a].toc[i][1] + 31) & ~31
            index[a] = b"".join(rows)
            table.append((b"files%d" % a, index_pos[a], len(index[a])))
        path = os.path.join(out, lang + ".gfpack")
        with open(path + ".tmp", "wb") as f:
            f.write(struct.pack("<8sII", b"GFPACK01", count, 0))
            for name, p, n in table:
                f.write(struct.pack("<16sQQ", name, p, n))
            f.write(b"".join(body) + index[0] + index[1])
            for a, i, p in files:
                f.write(b"\0" * (p - f.tell()))
                f.write(afs[k][a].entry(i))
        os.replace(path + ".tmp", path)
        print("%s: %d + %d files, %.1f MB" % (path, len(different[0]), len(different[1]), os.path.getsize(path) / 1e6))


main()
