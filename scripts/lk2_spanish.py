"""Builds the Spanish overlay for Lost Kingdoms II (GR2E52) from a translation JSON.

  python scripts/lk2_spanish.py <translation.json> <disc dir> <out dir>

Writes <out>/files/game/... (rune.pdm, sNN.pds, menu/rune_font.bcm, menu/Sp.TEX) for the port's
disc overlay (sdmc:/switch/lostkingdoms2/patch). Lines wider than the widest English line of the
same file are reported, since the game neither wraps nor clips text.
"""
import json, sys, pathlib
sys.path.insert(0, str(pathlib.Path(__file__).parent))
import lk2_font_es as font, lk2_text as table, lk2_stage_text as stage

def to_sjis(text):
    for ch, sub in font.CHARMAP.items(): text = text.replace(ch, sub)
    return text.encode('cp932')

def width(bcm, line): return sum(font.advance(bcm, ch) for ch in line)

def load_tsv_dir(folder):
    """rune_b<N>.tsv: index<TAB>text; sNN.tsv: index<TAB>name<TAB>text (empty name keeps it).
    A literal \\n in the text is a line break."""
    tr = {}
    for f in sorted(pathlib.Path(folder).glob('*.tsv')):
        for line in f.read_text(encoding='utf-8').split('\n'):
            if not line.strip() or line.startswith('#'): continue
            parts = line.split('\t')
            unescape = lambda s: s.replace('\\n', '\n')
            if f.stem.startswith('rune_b'):
                tr.setdefault('rune.pdm', {})['%s:%s' % (f.stem[6:].split('_')[0], parts[0])] = unescape(parts[1])
            else:
                entries = tr.setdefault(f.stem + '.pds', {})
                entries[int(parts[0])] = {'name_es': parts[1] or None, 'text_es': unescape(parts[2]) if len(parts) > 2 and parts[2] else None}
    for name, entries in tr.items():
        if name.endswith('.pds'):
            n = max(entries) + 1
            tr[name] = [entries.get(i, {}) for i in range(n)]
    return tr

def main(tr_path, disc, out):
    p = pathlib.Path(tr_path)
    tr = load_tsv_dir(p) if p.is_dir() else json.loads(p.read_text(encoding='utf-8'))
    disc, out = pathlib.Path(disc), pathlib.Path(out)
    game = out / 'files/game'; (game / 'menu').mkdir(parents=True, exist_ok=True)
    font.patch(disc / 'files/game/menu/rune_font.bcm', disc / 'files/game/menu/Sp.TEX', game / 'menu/rune_font.bcm', game / 'menu/Sp.TEX')
    bcm = (disc / 'files/game/menu/rune_font.bcm').read_bytes()
    warnings = 0
    for name, entries in tr.items():
        src = disc / 'files/game' / name
        if name.endswith('.pdm'):
            d = src.read_bytes(); _, blocks = table.parse_blocks(d, table.text_section(d))
            for key, text in entries.items():
                b, i = map(int, key.split(':'))
                english = blocks[b]['strings'][i].decode('cp932')
                limit = max(max(width(bcm, l) for l in english.split('\n')), 520)
                for l in text.split('\n'):
                    if width(bcm, l) > limit: warnings += 1; print('WIDE %s %s %d>%d %r' % (name, key, width(bcm, l), limit, l))
            table.rebuild(src, entries, game / name, font.CHARMAP)
        else:
            recs = stage.records(src.read_bytes())
            limit = max(width(bcm, l) for _, _, t in recs for l in t.split('\n'))
            for i, e in enumerate(entries):
                for l in (e.get('text_es') or '').split('\n'):
                    if width(bcm, l.replace('#Y', '').replace('##', '')) > limit:
                        warnings += 1; print('WIDE %s %d %d>%d %r' % (name, i, width(bcm, l), limit, l))
                old_pages = len(recs[i][2].split('\n')); new_pages = len((e.get('text_es') or recs[i][2]).split('\n'))
                if (old_pages + 3) // 4 != (new_pages + 3) // 4: print('PAGES %s %d en=%d es=%d lines' % (name, i, old_pages, new_pages))
            stage.rebuild(src, entries, game / name, to_sjis)
    print('built', sorted(str(p.relative_to(out)) for p in game.rglob('*') if p.is_file()), 'warnings', warnings)

if __name__ == '__main__':
    main(*sys.argv[1:4])
