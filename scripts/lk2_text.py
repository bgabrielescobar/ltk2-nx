"""Lost Kingdoms II (GR2E52) text tables: extract to JSON and rebuild with translations.

Layout found in rune.pdm (and checked by an exact round trip before any change):
  file    : u32 total_size, u32 section_count, u32 section_offset[count] (absolute), padded to 0x40
  section : u32 size, u32 block_count, u32 block_offset[count] (relative to the section)
  block   : u16 string_count, u16 flags, u32 string_offset[count] (relative to the block, 0 = none),
            NUL-terminated Shift-JIS strings, padded with zeros to 0x20
The text section is the last one of rune.pdm, so it can grow without moving anything else.
"""
import json, struct, sys, pathlib

ALIGN = 0x20

def u32(d, o): return struct.unpack_from('>I', d, o)[0]

def parse_blocks(d, sec):
    size, count = u32(d, sec), u32(d, sec + 4)
    offs = [u32(d, sec + 8 + 4 * i) for i in range(count)]
    blocks = []
    for b, off in enumerate(offs):
        start = sec + off
        end = sec + (offs[b + 1] if b + 1 < count else size)
        n, flags = struct.unpack_from('>HH', d, start)
        strings = []
        for i in range(n):
            so = u32(d, start + 4 + 4 * i)
            if so == 0: strings.append(None); continue
            e = d.index(b'\0', start + so)
            strings.append(d[start + so:e])
        blocks.append({'flags': flags, 'strings': strings, 'raw_len': end - start})
    return size, blocks

def build_block(block):
    n = len(block['strings'])
    head = bytearray(struct.pack('>HH', n, block['flags']))
    body = bytearray()
    base = 4 + 4 * n
    offsets = []
    for s in block['strings']:
        if s is None: offsets.append(0); continue
        offsets.append(base + len(body)); body += s + b'\0'
    for o in offsets: head += struct.pack('>I', o)
    out = head + body
    out += b'\0' * (-len(out) % ALIGN)
    return bytes(out)

def build_section(blocks, header_len):
    parts = [build_block(b) for b in blocks]
    header = bytearray(struct.pack('>II', 0, len(blocks)))
    offsets, pos = [], header_len
    for p in parts: offsets.append(pos); pos += len(p)
    for o in offsets: header += struct.pack('>I', o)
    header += b'\0' * (header_len - len(header))
    sec = bytearray(header) + b''.join(parts)
    struct.pack_into('>I', sec, 0, len(sec))
    return bytes(sec)

def text_section(d):
    count = u32(d, 4)
    return u32(d, 8 + 4 * (count - 1))   # the last section holds the text

def decode(s): return s.decode('cp932')
def encode(s): return s.encode('cp932')

def extract(path, out_json):
    d = pathlib.Path(path).read_bytes()
    sec = text_section(d)
    _, blocks = parse_blocks(d, sec)
    data = [[None if s is None else decode(s) for s in b['strings']] for b in blocks]
    pathlib.Path(out_json).write_text(json.dumps(data, ensure_ascii=False, indent=1), encoding='utf-8')
    return len(blocks), sum(len([s for s in b if s is not None]) for b in data)

def rebuild(path, translations, out_path, charmap):
    """translations: {"block:index": "texto"}; charmap maps Spanish letters to Shift-JIS strings."""
    d = pathlib.Path(path).read_bytes()
    sec = text_section(d)
    size, blocks = parse_blocks(d, sec)
    header_len = u32(d, sec + 8)   # first block offset = header length
    for key, text in translations.items():
        b, i = map(int, key.split(':'))
        for ch, sub in charmap.items(): text = text.replace(ch, sub)
        blocks[b]['strings'][i] = encode(text)
    new_sec = build_section(blocks, header_len)
    out = bytearray(d[:sec]) + new_sec
    struct.pack_into('>I', out, 0, len(out))
    pathlib.Path(out_path).write_bytes(out)
    return len(out)

if __name__ == '__main__':
    cmd = sys.argv[1]
    if cmd == 'roundtrip':
        d = pathlib.Path(sys.argv[2]).read_bytes()
        sec = text_section(d)
        size, blocks = parse_blocks(d, sec)
        rebuilt = build_section(blocks, u32(d, sec + 8))
        same = rebuilt == d[sec:sec + size] and sec + size == len(d)
        print('blocks', len(blocks), 'identical', same, 'orig', size, 'rebuilt', len(rebuilt))
    elif cmd == 'extract':
        print(extract(sys.argv[2], sys.argv[3]))
