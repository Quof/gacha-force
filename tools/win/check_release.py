"""Looks for anything of the game in a release folder. Fails if there is.

usage: check_release.py FOLDER
With GATCHA_CHECK_ISO (a plain .iso of the player's disc) it also compares every byte of the release with the
executable and with the start of every sector of the disc.
"""
import os
import sys

import numpy as np

folder = sys.argv[1]
files = [os.path.join(d, f) for d, _, names in os.walk(folder) for f in names]
bad = []
for f in files:
    name = os.path.basename(f).lower()
    if name.endswith((".iso", ".rvz", ".gcm", ".gcz", ".ciso", ".wia", ".dol", ".afs", ".adx", ".tpl", ".gfpack", ".raw", ".db")) or name.startswith("code-"):
        bad.append("not allowed: " + f)

iso = os.environ.get("GATCHA_CHECK_ISO")
if not iso:
    print("GATCHA_CHECK_ISO is not set: only the names of the files were checked")
else:
    disc = np.memmap(iso, dtype=np.uint8, mode="r")
    be32 = lambda at: int.from_bytes(bytes(disc[at:at + 4]), "big")
    dol = be32(0x420)
    head = np.frombuffer(bytes(disc[dol:dol + 0x100]), dtype=">u4").astype(np.int64)
    size = int(max(head[i] + head[36 + i] for i in range(18)))
    code = np.frombuffer(bytes(disc[dol:dol + size // 8 * 8]), dtype=np.uint64)
    sectors = np.asarray(disc[: len(disc) // 2048 * 2048]).reshape(-1, 2048)[:, :32].copy().view(np.uint64)
    known = np.concatenate([code, sectors.ravel()])
    # Values that any file has: a single repeated byte, or small numbers.
    known = np.unique(known)
    b = np.sort(known.view(np.uint8).reshape(-1, 8), axis=1)
    known = known[(np.diff(b.astype(np.int16), axis=1) != 0).sum(axis=1) >= 4]
    # Nor tables that count (1, 2, 3...), which most libraries have.
    counts = np.zeros(len(known), dtype=bool)
    for kind, wide in (("u1", np.int32), (">u2", np.int32), ("<u2", np.int32)):
        step = np.diff(known.view(np.uint8).reshape(-1, 8).copy().view(kind).astype(wide), axis=1)
        counts |= (step == step[:, :1]).sum(axis=1) >= step.shape[1] - (kind == "u1")
    known = known[~counts]
    print(f"comparing with {len(known)} pieces of the disc")
    # A table of bits first: most of the bytes of the release are discarded with it.
    bits = 26
    mix = lambda v: (v * np.uint64(0x9E3779B97F4A7C15)) >> np.uint64(64 - bits)
    table = np.zeros(1 << bits, dtype=bool)
    table[mix(known)] = True
    for f in files:
        data = np.fromfile(f, dtype=np.uint8)
        found = {}  # 32 bytes in a row that are in the disc
        for shift in range(8):
            part = data[shift:]
            v = part[: len(part) // 8 * 8].copy().view(np.uint64)
            at = np.nonzero(table[mix(v)])[0]
            at = at[known[np.minimum(np.searchsorted(known, v[at]), len(known) - 1)] == v[at]]
            if len(at) >= 4:
                for i in at[:-3][at[3:] - at[:-3] == 3]:
                    p = int(i) * 8 + shift
                    found[bytes(data[p:p + 32])] = p
        # A sentence of the SDK that aurora has too is a few; anything taken from the game, thousands.
        if found:
            text, p = next(iter(found.items()))
            print(f"  {f}: {len(found)} matches, one at {p:#x}: {text!r}")
        if len(found) > 100:
            bad.append(f"{len(found)} pieces of the disc in {f}")
print("\n".join(bad) if bad else f"nothing of the game in {len(files)} files")
sys.exit(1 if bad else 0)
