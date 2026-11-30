"""Experimental relocatable native-C preparation for an embedded REL (no execution)."""
from pathlib import Path
import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"scripts"))
from common import ROOT,PRIVATE,checked_dol,checked_tool,digest,write_json

def elf(data):
    if data[:6]!=b'\x7fELF\x01\x02':raise ValueError('Expected big-endian ELF32')
    offset=struct.unpack_from('>I',data,0x20)[0]
    size,count,names_index=struct.unpack_from('>HHH',data,0x2e)
    sections=[struct.unpack_from('>10I',data,offset+n*size) for n in range(count)]
    names=data[sections[names_index][4]:sections[names_index][4]+sections[names_index][5]]
    records=[dict(index=n,name=names[s[0]:].split(b'\0')[0].decode(),kind=s[1],flags=s[2],address=s[3],
        data=data[s[4]:s[4]+s[5]],size=s[5],link=s[6],info=s[7],entry=s[9]) for n,s in enumerate(sections)]
    table=next(s for s in records if s['kind']==2);strings=records[table['link']]['data']
    symbols=[]
    for offset in range(0,table['size'],16):
        name,address,length,info,other,section=struct.unpack_from('>IIIBBH',table['data'],offset)
        symbols.append(dict(name=strings[name:].split(b'\0')[0].decode(),address=address,size=length,kind=info&15,section=section))
    return records,symbols

def prepare(module_id,force=False):
    dtk=checked_tool('dtk.exe','dtk.lock.json')
    translator=ROOT/'tools/bin/gcrecomp.exe'
    tool_lock=json.loads((ROOT/'tools/gcrecomp.lock.json').read_text())
    if digest(translator)!=tool_lock['initial_binary_sha256']:raise ValueError('Review the rebuilt translator before generating REL code')
    catalog=json.loads((PRIVATE/'reports/embedded-rels.json').read_text())['modules']
    record=next(r for r in catalog if r['id']==module_id)
    source=PRIVATE/'disc/files'/record['archive'];raw=source.read_bytes()[record['offset']:record['offset']+record['bytes']]
    if hashlib.sha256(raw).hexdigest()!=record['sha256']:raise ValueError('REL archive bytes changed')
    out=PRIVATE/'rel'/str(module_id);out.mkdir(parents=True,exist_ok=True)
    native=PRIVATE/'rel/native';native.mkdir(exist_ok=True)
    emitted=native/f'module_{module_id}.c';metadata=out/'native-metadata.json'
    inputs=dict(generator=digest(Path(__file__)),raw=record['sha256'],dol=digest(checked_dol()),
        translator=digest(translator),dtk=digest(dtk))
    if not force and metadata.exists() and emitted.exists():
        previous=json.loads(metadata.read_text())
        if previous.get('inputs')==inputs and previous.get('native_sha256')==digest(emitted):
            print(f'REL {module_id}: cached native C verified');return True
    (out/'module.rel').write_bytes(raw)
    subprocess.run([str(dtk),'rel','merge',str(checked_dol()),str(out/'module.rel'),'-o',str(out/'merged.elf')],check=True,capture_output=True)
    sections,symbols=elf((out/'merged.elf').read_bytes())
    linked=[s for s in sections if s['flags']&2 and s['name'].endswith(':'+str(module_id))]
    raw_sections=[s for s in record['sections'] if s['size']]
    if len(linked)!=len(raw_sections):raise ValueError('Section mapping changed')
    mapping={}
    for s,original in zip(linked,raw_sections):
        if s['size']!=original['size']:raise ValueError('REL section size mismatch')
        mapping[s['index']]=original['index']
    texts=[s for s in linked if s['flags']&4]
    if len(texts)!=1:raise ValueError('Multiple executable sections need explicit handling')
    text=texts[0];start=text['address'];end=start+text['size'];code_section=mapping[text['index']]
    functions=[s for s in symbols if s['kind']==2 and s['section']==text['index'] and s['size']]
    header=bytearray(0x100);payload=bytearray();text_index=0;data_index=7
    for s in linked:
        if s['kind']==8:continue
        index=text_index if s['flags']&4 else data_index
        if s['flags']&4:text_index+=1
        else:data_index+=1
        if index>=18:raise ValueError('Too many DOL sections')
        padding=(-len(payload))%32;payload.extend(bytes(padding));offset=0x100+len(payload);payload.extend(s['data'])
        struct.pack_into('>I',header,index*4,offset);struct.pack_into('>I',header,0x48+index*4,s['address']);struct.pack_into('>I',header,0x90+index*4,s['size'])
    struct.pack_into('>I',header,0xe0,start+record['prolog_offset']);(out/'module.dol').write_bytes(header+payload)
    (out/'symbols.txt').write_text(''.join(f"rel_{module_id}_{s['address']:08X} = .text:0x{s['address']:08X}; // type:function size:0x{s['size']:X}\n" for s in functions))
    translated=out/'translated';translated.mkdir(exist_ok=True)
    process=subprocess.run([str(translator),'--dol',str(out/'module.dol'),'--symbols',str(out/'symbols.txt'),
        '--out',str(translated),'--files','1','--exact','--check-returns'],check=True,text=True,capture_output=True)
    (out/'translation.txt').write_text(process.stdout+process.stderr)
    invalid=re.search(r'\binvalid (\d+)',process.stdout)
    if not invalid or int(invalid[1]):raise ValueError('Invalid REL instructions')
    code=(translated/'recomp_000.c').read_text()
    relocation_records=[];mask=bytearray([255]*text['size'])
    for section in sections:
        if section['kind']!=4 or section['info']!=text['index']:continue
        for offset in range(0,section['size'],12):
            where,info,addend=struct.unpack_from('>IIi',section['data'],offset);kind=info&255;symbol=symbols[info>>8]
            target=symbol['address']+addend;target_section=mapping.get(symbol['section'],-1)
            value=target-sections[symbol['section']]['address'] if target_section>=0 else target
            relocation_records.append(dict(offset=where-start,kind=kind,target_section=target_section,target=value))
            if kind in (4,5,6):
                mask[where-start:where-start+2]=b'\0\0'
                pc=where&~3;word=struct.unpack_from('>I',text['data'],pc-start)[0];op=word>>26
                if op==15:expected=(word&65535)<<16;mode=1
                elif op in (14,32,33,34,35,36,37,38,39,40,41,42,43,44,45,48,49,50,51,52,53,54,55):
                    expected=word&65535;expected=expected-65536 if expected&32768 else expected;mode=0
                elif op in (24,26,28):expected=word&65535;mode=2
                else:raise ValueError(f'Unhandled relocated opcode {op} at {pc:08x}')
                marker=re.search(rf'/\* {pc:08X} [0-9A-F]{{8}} .*?\*/',code)
                if not marker:raise ValueError('Missing relocated instruction')
                following=re.search(r'/\* [0-9A-F]{8} [0-9A-F]{8} ',code[marker.end():])
                stop=marker.end()+following.start() if following else len(code)
                block=code[marker.end():stop]
                pattern=r'(?<![A-Za-z_0-9])(-?(?:0x[0-9A-Fa-f]+|\d+))(?:u|ull)?'
                candidates=[m for m in re.finditer(pattern,block) if int(m[1],0)==expected]
                if len(candidates)!=1:raise ValueError(f'Ambiguous immediate at {pc:08x}: {block[:180]}')
                m=candidates[0];block=block[:m.start()]+f'FB_REL_IMM16({module_id}u,0X{pc:08X}u,{mode}u)'+block[m.end():]
                code=code[:marker.end()]+block+code[stop:]
            elif kind==10:
                at=where-start;bits=struct.unpack_from('>I',mask,at)[0]&0xfc000003;struct.pack_into('>I',mask,at,bits)
            else:raise ValueError(f'Relocation {kind} requires an implementation')
    code=code.replace('switch (ctr)',f'switch (FB_REL_CANON({module_id}u,ctr))')
    def pc_literal(match):
        value=int(match[1],16)
        if start<=value<=end and code[max(0,match.start()-5):match.start()]!='case ':
            return f'FB_REL_PC({module_id}u,0x{value:08X}u)'
        return match[0]
    code=re.sub(r'0x([0-9A-Fa-f]{8})u',pc_literal,code).replace('0X','0x')
    code=re.sub(r'\bf_([0-9A-F]{8})\b',lambda m:f'rel{module_id}_f_{m[1]}' if start<=int(m[1],16)<end else m[0],code)
    prototypes='\n'.join(f"void rel{module_id}_f_{s['address']:08X}(gc_ctx*);" for s in functions)
    code=code.replace('#include "recomp_funcs.h"','#include "rel_runtime.h"\n'+prototypes)
    encoded=code.replace('\r\n','\n').encode()
    if not emitted.exists() or emitted.read_bytes().replace(b'\r\n',b'\n')!=encoded:emitted.write_bytes(encoded)
    original=record['sections'][code_section];expected=raw[original['offset']:original['offset']+original['size']]
    result=dict(id=module_id,raw_sha256=record['sha256'],canonical_text=start,text_section=code_section,
        sections=record['sections'],code_bytes=text['size'],expected=expected.hex(),mask=mask.hex(),relocations=relocation_records,
        functions=[dict(pc=s['address'],offset=s['address']-start,size=s['size'],native=f"rel{module_id}_f_{s['address']:08X}") for s in functions],
        translation=process.stdout.strip(),inputs=inputs,native_sha256=digest(emitted))
    write_json(out/'native-metadata.json',result)
    print(f"REL {module_id}: {len(functions)} functions, {len(relocation_records)} relocations; native C prepared, not linked or validated yet")
    print(process.stdout.strip())
    return False

def write_catalog():
    records=[json.loads(p.read_text()) for p in sorted((PRIVATE/'rel').glob('*/native-metadata.json'))]
    lines=['#pragma once','#include "rel_runtime.h"']
    def array(kind,name,values):lines.append(f'static const {kind} {name}[]={{'+','.join(values)+'};')
    for r in records:
        n=r['id'];prefix=f'rel_{n}'
        if not 0<n<1024 or len(r['sections'])>32:raise ValueError('Invalid catalog bounds')
        raw=bytes.fromhex(r['expected']);mask=bytes.fromhex(r['mask'])
        if len(raw)!=r['code_bytes'] or len(mask)!=len(raw) or len(raw)>0x8000:raise ValueError('Invalid code image')
        for f in r['functions']:
            if f['native']!=f"rel{n}_f_{f['pc']:08X}" or f['offset']>=len(raw):raise ValueError('Invalid native function name or offset')
            lines.append(f'extern "C" void {f["native"]}(gc_ctx*);')
        array('uint8_t',prefix+'_expected',[str(v) for v in raw]);array('uint8_t',prefix+'_mask',[str(v) for v in mask])
        array('fb_rel_section',prefix+'_sections',['{'+f"{s['offset']}u,{s['size']}u,{int(s['executable'])}u"+'}' for s in r['sections']])
        array('fb_rel_function',prefix+'_functions',['{'+f"{f['offset']}u,{f['native']}"+'}' for f in r['functions']])
        array('fb_rel_relocation',prefix+'_relocations',['{'+f"{v['offset']}u,{v['kind']}u,{v['target_section']},0x{v['target']&0xffffffff:08X}u"+'}' for v in r['relocations']])
    main_symbols=(PRIVATE/'analysis/symbols.txt').read_text()
    for source,name in [('__save_gpr','fb_rel_save_gpr_base'),('__restore_gpr','fb_rel_restore_gpr_base'),
                        ('__save_fpr','fb_rel_save_fpr_base'),('__restore_fpr','fb_rel_restore_fpr_base')]:
        match=re.search(r'^'+source+r' = \S+:0x([0-9A-Fa-f]+);',main_symbols,re.M)
        if not match:raise ValueError('Missing reviewed compiler helper')
        lines.append(f'static constexpr uint32_t {name}=0x{int(match[1],16):08X}u;')
    lines.append('static const fb_rel_module fb_rel_modules[]={')
    for r in records:
        n=r['id'];p=f'rel_{n}'
        lines.append('{'+f"{n}u,0x{r['canonical_text']:08X}u,{r['text_section']}u,{len(r['sections'])}u,{r['code_bytes']}u,{p}_sections,{p}_functions,{len(r['functions'])}u,{p}_expected,{p}_mask,{p}_relocations,{len(r['relocations'])}u"+'},')
    lines.append('};');lines.append(f'static constexpr unsigned fb_rel_module_count={len(records)};')
    target=PRIVATE/'rel/native/fb_rel_catalog.h';encoded=('\n'.join(lines)+'\n').encode()
    if not target.exists() or target.read_bytes().replace(b'\r\n',b'\n')!=encoded:target.write_bytes(encoded)
    print('Native REL catalog prepared:',len(records),'modules')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('module',type=int,nargs='?',default=99);parser.add_argument('--catalog-only',action='store_true')
    parser.add_argument('--all',action='store_true',help='Prepare each identified module in its own output directory')
    parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--force',action='store_true',help='Regenerate even when all cached input/output hashes match')
    args=parser.parse_args()
    if args.all:
        if args.catalog_only or not 1<=args.jobs<=8:parser.error('Use --all with 1–8 jobs, without --catalog-only')
        modules=json.loads((PRIVATE/'reports/embedded-rels.json').read_text())['modules']
        ids=[m['id'] for m in modules]
        if len(ids)!=len(set(ids)):raise ValueError('Duplicate module IDs need explicit revision selection')
        failures=[];passed=[];cached=0
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            pending={pool.submit(prepare,n,args.force):n for n in ids}
            for future in as_completed(pending):
                module=pending[future]
                try:
                    if future.result():cached+=1
                    passed.append(module)
                except Exception as error:
                    detail=str(error)
                    if isinstance(error,subprocess.CalledProcessError):detail+='\n'+str(error.stderr)
                    failures.append(dict(id=module,error=detail));print(f'REL {module} FAILED: {detail}',file=sys.stderr)
        write_json(PRIVATE/'reports/rel-native-preparation.json',dict(prepared=sorted(passed),cached=cached,failures=failures,
            scope='Translation only; compilation and game execution are separate checks'))
        if failures:raise SystemExit(f'{len(failures)} modules require investigation; catalog not updated')
    elif not args.catalog_only:prepare(args.module,args.force)
    write_catalog()
