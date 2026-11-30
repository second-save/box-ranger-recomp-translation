#!/usr/bin/env python3
"""box_kscan.py - list the Korean (Johab) strings of every Box Ranger program
with their references: far pointers stored in data (off,seg words) and code
immediates (mov ax/reg, off ... mov dx/reg, seg).  -> work/kr_strings.json"""
import json, re, struct, sys

MODS = ['menu', 'prolog', 'sel', 'epilog', 'stg1', 'stg2', 'stg3', 'stg4', 'stg5']


def hangul(b1, b2):
    try:
        ch = bytes([b1, b2]).decode('johab')
    except UnicodeDecodeError:
        return False
    return '가' <= ch <= '힣' or 'ㄱ' <= ch <= 'ㅣ'


def load(mod):
    d = open(f'work/{mod.upper()}_UNP2.EXE', 'rb').read()
    h = struct.unpack_from('<H', d, 8)[0] * 16
    nrel, relofs = struct.unpack_from('<H', d, 6)[0], struct.unpack_from('<H', d, 0x18)[0]
    relocs = set()
    for i in range(nrel):
        o, s = struct.unpack_from('<HH', d, relofs + 4 * i)
        relocs.add(s * 16 + o)
    return d[h:], relocs


def strings(img):
    """NUL-terminated runs that contain at least one Hangul syllable."""
    out = []
    for m in re.finditer(rb'[\x20-\xff]{2,}(?=[\x00-\x1f])', img):
        b = m.group()
        i, ok, bad = 0, 0, 0
        while i < len(b):
            if b[i] >= 0x84 and i + 1 < len(b) and hangul(b[i], b[i + 1]):
                ok += 1; i += 2
            elif 0x20 <= b[i] < 0x7F:
                i += 1
            else:
                bad += 1; i += 1
        if ok and not bad:
            out.append((m.start(), b))
    return out


def refs_by_target(img, relocs):
    """lin -> references, from every relocated segment word: a far pointer
    (off word right before it) or a `mov r16, seg` with a `mov r16, off`
    up to 12 bytes before it."""
    t = {}
    for p in relocs:
        if p + 2 > len(img):
            continue
        seg = struct.unpack_from('<H', img, p)[0]
        if p >= 2:
            off = struct.unpack_from('<H', img, p - 2)[0]
            t.setdefault(seg * 16 + off, []).append({'kind': 'farptr', 'at': p - 2, 'seg': seg, 'off': off})
        if p >= 1 and 0xB8 <= img[p - 1] <= 0xBF:
            for back in range(3, 15):
                q = p - 1 - back
                if q >= 0 and 0xB8 <= img[q] <= 0xBF and img[q] != img[p - 1]:
                    off = struct.unpack_from('<H', img, q + 1)[0]
                    t.setdefault(seg * 16 + off, []).append({'kind': 'imm', 'at': q + 1, 'seg_at': p, 'seg': seg, 'off': off})
    return t


def main():
    res = []
    for mod in MODS:
        img, relocs = load(mod)
        t = refs_by_target(img, relocs)
        for lin, b in strings(img):
            res.append({'module': mod, 'lin': lin, 'korean': b.decode('johab'), 'len': len(b), 'refs': t.get(lin, [])})
    json.dump(res, open('work/kr_strings.json', 'w'), ensure_ascii=False, indent=1)
    for mod in MODS:
        r = [x for x in res if x['module'] == mod]
        print(f'{mod:7s} {len(r):4d} strings  {sum(x["len"] for x in r):6d} bytes  unreferenced {sum(1 for x in r if not x["refs"])}'
              f'  farptr {sum(1 for x in r for y in x["refs"] if y["kind"] == "farptr")}  imm {sum(1 for x in r for y in x["refs"] if y["kind"] == "imm")}')


if __name__ == '__main__':
    sys.exit(main())
