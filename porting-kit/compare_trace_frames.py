"""Compare identical GX trace replays: merged draws against original primitive runs."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib


def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()


def nonuniform(path):
    # The pinned replayer writes 8-bit RGBA PNG with row filter 0. Keep this
    # diagnostic standard-library-only and reject unexpected encodings.
    data=path.read_bytes();packed=bytearray();width=height=0
    if data[:8]!=b'\x89PNG\r\n\x1a\n':raise ValueError('Not PNG')
    at=8
    while at+12<=len(data):
        size=struct.unpack_from('>I',data,at)[0];kind=data[at+4:at+8];chunk=data[at+8:at+8+size]
        if len(chunk)!=size:raise ValueError('Truncated PNG')
        if kind==b'IHDR':
            width,height,depth,color,compression,filtering,interlace=struct.unpack('>IIBBBBB',chunk)
            if (depth,color,compression,filtering,interlace)!=(8,6,0,0,0) or not 0<width<=1920 or not 0<height<=1080:raise ValueError('Unexpected PNG encoding/extent')
        if kind==b'IDAT':packed.extend(chunk)
        at+=size+12
    raw=zlib.decompress(packed);stride=width*4+1
    if len(raw)!=stride*height:raise ValueError('PNG extent mismatch')
    first=raw[1:5];visible=False
    for y in range(height):
        if raw[y*stride]!=0:raise ValueError('Unexpected PNG row filter')
        row=raw[y*stride+1:(y+1)*stride]
        visible=visible or row!=first*width
    return visible


def main():
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('directory',type=Path)
    root=parser.parse_args().directory;results=[]
    for trace in sorted(root.glob('*.trace')):
        modes={}
        for mode in ('merged','split'):
            folder=root/'replay'/trace.stem/mode;log=folder/'result.log';text=log.read_text()
            match=re.search(r'REPLAY_WORK mode=(\w+) draws=(\d+) submissions=(\d+) dropped=0 unready=0',text)
            frames=re.findall(r'^frame (\d+) ([0-9a-f]{16})$',text,re.M)
            count=re.search(r'replay: (\d+) frames, 0 rejected calls',text)
            if not match or match[1]!=mode or not frames or not count or int(count[1])!=len(frames):
                raise ValueError('Replay did not complete cleanly: '+str(log))
            pngs=sorted(folder.glob('frame-*.png'))
            if len(pngs)!=len(frames):raise ValueError('Frame files missing')
            modes[mode]=dict(log_sha256=sha(log),draws=int(match[2]),submissions=int(match[3]),
                frames=frames,png_sha256={p.name:sha(p) for p in pngs},nonuniform_frames=sum(nonuniform(p) for p in pngs))
            if not modes[mode]['nonuniform_frames']:raise ValueError('All replay frames are uniform; cannot validate rendering: '+str(folder))
        identical=modes['merged']['frames']==modes['split']['frames'] and modes['merged']['png_sha256']==modes['split']['png_sha256']
        results.append(dict(trace=trace.name,trace_sha256=sha(trace),identical=identical,modes=modes))
    if not results:raise ValueError('No trace evidence')
    exercised=any(r['modes']['split']['draws']>r['modes']['merged']['draws'] for r in results)
    report=dict(scope='Same recorded guest GX commands/state/memory, GLES llvmpipe host only. Split mode renders every original primitive run in order; no Switch FPS claim.',
        merge_exercised=exercised,all_identical=all(r['identical'] for r in results),traces=results)
    output=root/'replay-comparison.json';output.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(dict(report=str(output),all_identical=report['all_identical'],traces=len(results),frames=sum(len(r['modes']['merged']['frames']) for r in results)),indent=2))
    if not report['all_identical']:raise SystemExit('GX replay pixels differ; inspect before enabling merge')
    if not exercised:raise SystemExit('No merged primitive run exercised; more trace coverage required')


if __name__=='__main__':main()
