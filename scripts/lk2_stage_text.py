"""Lost Kingdoms II stage dialogue (sNN.pds, last section): fixed records.

  section : u16 record_count, u16 ?, 12 bytes, then record i at 0x10 + i * 0x440
  record  : name (0x20 bytes, NUL-terminated, space-padded) + text up to the next record's
            8 header bytes (NUL-terminated, space-padded). A page of the dialogue box is 4 lines.
Records are rewritten in place, so nothing else in the file moves.
"""
import json, struct, sys, pathlib

STRIDE, NAME, TAIL = 0x440, 0x20, 8

def text_section(d):
    n = struct.unpack_from('>I', d, 4)[0]
    offs = [o for o in struct.unpack_from('>%dI' % n, d, 8) if o]
    return max(offs)

def records(d):
    s = text_section(d)
    count = struct.unpack_from('>H', d, s)[0]
    out = []
    for i in range(count):
        base = s + 0x10 + i * STRIDE
        name = d[base:base + NAME].split(b'\0')[0]
        text = d[base + NAME:base + STRIDE - TAIL].split(b'\0')[0]
        out.append((base, name.decode('cp932'), text.decode('cp932')))
    return out

def extract(path, out_json):
    recs = records(pathlib.Path(path).read_bytes())
    data = [{'name': n, 'text': t} for _, n, t in recs]
    pathlib.Path(out_json).write_text(json.dumps(data, ensure_ascii=False, indent=1), encoding='utf-8')
    return len(data)

def put(buf, start, length, raw):
    if len(raw) + 1 > length: raise ValueError('text too long: %d > %d' % (len(raw) + 1, length))
    buf[start:start + length] = raw + b'\0' + b' ' * (length - len(raw) - 1)

def free_length(d, start, length):
    """Bytes writable from start: the text, its NUL and the space padding after it.
    Records keep trailing data after the padding (e.g. a 24-byte ffff.. footer holding
    the record index); overwriting it hangs the game when the dialogue opens."""
    z = d.index(b'\0', start, start + length)
    end = z + 1
    while end < start + length and d[end] == 0x20: end += 1
    return end - start

def rebuild(path, translated, out_path, encode):
    d = bytearray(pathlib.Path(path).read_bytes())
    for (base, _, _), entry in zip(records(bytes(d)), translated):
        if entry.get('name_es') is not None:
            put(d, base, free_length(d, base, NAME), encode(entry['name_es']))
        if entry.get('text_es') is not None:
            put(d, base + NAME, free_length(d, base + NAME, STRIDE - NAME - TAIL), encode(entry['text_es']))
    pathlib.Path(out_path).write_bytes(bytes(d))

if __name__ == '__main__':
    print(extract(sys.argv[1], sys.argv[2]))
