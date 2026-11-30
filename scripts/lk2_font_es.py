"""Adds Spanish letters to Lost Kingdoms II's text font (GR2E52).

The font is menu/rune_font.bcm (Unicode ranges -> glyph records: 4 floats u0 v0 u1 v1 on a
256x256 page, then u16 bearing, width, advance, page) and its pages; page 0 (ASCII and the
first hiragana) is the first 256x256 IA4 GTX1 texture of menu/Sp.TEX. Text is Shift-JIS. The US
script never uses hiragana, so ten hiragana glyphs on page 0 are redrawn as Spanish letters
(base Latin glyph + accent), and their records take the base glyph's metrics. Pixels keep the
font's two codes: 0xff stroke, 0xf0 outline (high nibble alpha, low intensity).
"""
import struct, pathlib

# Spanish letter -> (hiragana used as its code, base ASCII glyph, mark)
LETTERS = {
    'á': ('ぁ', 'a', 'acute'), 'é': ('あ', 'e', 'acute'), 'í': ('ぃ', 'i', 'acute'),
    'ó': ('い', 'o', 'acute'), 'ú': ('ぅ', 'u', 'acute'), 'ñ': ('う', 'n', 'tilde'),
    '¿': ('ぇ', '?', 'turn'), '¡': ('え', '!', 'turn'), 'Ñ': ('ぉ', 'N', 'tilde'),
    'ü': ('お', 'u', 'dieresis'),
}
# Capitals without a glyph fall back to the plain letter.
FALLBACK = {'Á': 'A', 'É': 'E', 'Í': 'I', 'Ó': 'O', 'Ú': 'U', 'Ü': 'U'}
CHARMAP = {k: v[0] for k, v in LETTERS.items()} | FALLBACK

GLYPHS, RECORD = 0x14bc, 24

def ranges(bcm):
    out, o = [], 0x22
    while o + 6 <= GLYPHS:
        a, b, g = struct.unpack_from('>3H', bcm, o)
        if a == 0 and b == 0: break
        out.append((a, b, g)); o += 6
    return out

def glyph_index(bcm, ch):
    cp = ord(ch)
    for a, b, g in ranges(bcm):
        if a <= cp <= b: return g + cp - a
    raise KeyError(ch)

def record(bcm, g): return list(struct.unpack_from('>4f4H', bcm, GLYPHS + g * RECORD))

def page0(tex):
    i = tex.find(b'GTX1')
    while i >= 0:
        if tex[i + 6] == 2 and struct.unpack_from('>HH', tex, i + 8) == (256, 256): return i - 4 + 0x20
        i = tex.find(b'GTX1', i + 4)
    raise ValueError('font page not found')

def untile(px):
    g = [[0] * 256 for _ in range(256)]; k = 0
    for ty in range(0, 256, 4):
        for tx in range(0, 256, 8):
            for y in range(4):
                for x in range(8): g[ty + y][tx + x] = px[k]; k += 1
    return g

def tile(g):
    out = bytearray()
    for ty in range(0, 256, 4):
        for tx in range(0, 256, 8):
            for y in range(4):
                for x in range(8): out.append(g[ty + y][tx + x])
    return bytes(out)

def box(r): return [round(v * 256) for v in r[:4]]

def stroke(g, pts, x0, y0):
    """Paints stroke pixels with a one-pixel outline around them."""
    for x, y in pts:
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                if g[y0 + y + dy][x0 + x + dx] == 0: g[y0 + y + dy][x0 + x + dx] = 0xf0
    for x, y in pts: g[y0 + y][x0 + x] = 0xff

def ink_rows(g, u0, v0, u1, v1):
    rows = [y for y in range(v0, v1) if any(g[y][x]  & 15 >= 8 for x in range(u0, u1))]
    cols = [x for x in range(u0, u1) if any(g[y][x]  & 15 >= 8 for y in range(v0, v1))]
    return rows[0], rows[-1], cols[0], cols[-1]

def patch(bcm_path, tex_path, out_bcm, out_tex):
    bcm = bytearray(pathlib.Path(bcm_path).read_bytes())
    tex = bytearray(pathlib.Path(tex_path).read_bytes())
    at = page0(tex)
    g = untile(tex[at:at + 65536])
    for letter, (code, base, mark) in LETTERS.items():
        bi, ti = glyph_index(bcm, base), glyph_index(bcm, code)
        br, tr = record(bcm, bi), record(bcm, ti)
        assert br[7] == 0 and tr[7] == 0, 'both glyphs must be on page 0'
        bu0, bv0, bu1, bv1 = box(br); tu0, tv0, tu1, tv1 = box(tr)
        w, h = bu1 - bu0, min(bv1 - bv0, tv1 - tv0)   # boxes are 28 px; float rounding gives 28-29
        assert w <= tu1 - tu0 + 2, (letter, w, tu1 - tu0)
        for y in range(tv0, tv1):
            for x in range(tu0, tu1): g[y][x] = 0
        src = [[g[bv0 + y][bu0 + x] for x in range(w)] for y in range(h)]
        if mark == 'turn': src = [row[::-1] for row in src[::-1]]   # ¿ and ¡: ? and ! turned
        for y in range(h):
            for x in range(w): g[tv0 + y][tu0 + x] = src[y][x]
        if base == 'i':
            # í: drop the dot (the ink above the first empty row) so the accent replaces it.
            strong = lambda y: any(g[y][x] & 15 >= 13 for x in range(tu0, tu0 + w))
            dot = next(y for y in range(tv0, tv1) if strong(y))
            gap = next(y for y in range(dot, tv1) if not strong(y))
            stem = next(y for y in range(gap, tv1) if strong(y))
            for y in range(tv0, stem - 2):
                for x in range(tu0, tu0 + w): g[y][x] = 0
        top, bottom, left, right = ink_rows(g, tu0, tv0, tu0 + w, tv1)
        cx = (left + right) // 2 - tu0
        ty = top - tv0
        if mark == 'acute': stroke(g, [(cx + 1, ty - 5), (cx + 2, ty - 5), (cx, ty - 4), (cx + 1, ty - 4), (cx - 1, ty - 3), (cx, ty - 3)], tu0, tv0)
        if mark == 'dieresis': stroke(g, [(cx - 2, ty - 4), (cx - 2, ty - 3), (cx + 2, ty - 4), (cx + 2, ty - 3)], tu0, tv0)
        if mark == 'tilde':
            y = ty - 4
            stroke(g, [(cx - 3, y + 1), (cx - 2, y), (cx - 1, y), (cx, y + 1), (cx + 1, y + 1), (cx + 2, y), (cx + 3, y - 0)], tu0, tv0)
        # The redrawn glyph uses the base glyph's box width and metrics.
        tr[2] = (tu0 + w) / 256.0
        tr[4:7] = br[4:7]
        struct.pack_into('>4f4H', bcm, GLYPHS + ti * RECORD, *tr)
    tex[at:at + 65536] = tile(g)
    pathlib.Path(out_bcm).write_bytes(bytes(bcm))
    pathlib.Path(out_tex).write_bytes(bytes(tex))
    return g

def advance(bcm, ch):
    if ch in CHARMAP: ch = CHARMAP[ch]
    try: return record(bcm, glyph_index(bcm, ch))[6]
    except KeyError: return 12
