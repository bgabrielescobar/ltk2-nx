"""Adapt pinned public Dolphin AX sources. Never reads game data."""
from pathlib import Path
import hashlib
import json
import re
import subprocess
ROOT=Path(__file__).resolve().parents[2]
OUT=Path(__file__).resolve().parent
SRC=ROOT/'research/dolphin-ax'
PIN='44a1e006d172b426c489581ee1c362b82438438d'
if subprocess.check_output(['git','-C',str(SRC),'rev-parse','HEAD'],text=True).strip()!=PIN:
    raise SystemExit('Dolphin revision changed')

def remove_function(text,signature):
    at=text.index(signature); first=text.index('{',at); depth=1; end=first+1
    while depth:
        if text[end]=='{': depth+=1
        elif text[end]=='}': depth-=1
        end+=1
    return text[:at]+text[end:]

files={
 'AX.h':'Source/Core/Core/HW/DSPHLE/UCodes/AX.h',
 'AXVoice.h':'Source/Core/Core/HW/DSPHLE/UCodes/AXVoice.h',
 'AXStructs.h':'Source/Core/Core/HW/DSPHLE/UCodes/AXStructs.h',
 'DolphinAX.cpp':'Source/Core/Core/HW/DSPHLE/UCodes/AX.cpp',
 'DSPAccelerator.h':'Source/Core/Core/DSP/DSPAccelerator.h',
 'DSPAccelerator.cpp':'Source/Core/Core/DSP/DSPAccelerator.cpp',
}
records=[]
for name,path in files.items():
    raw=(SRC/path).read_bytes(); text=raw.decode().replace('\r\n','\n')
    # Preserve original notices and copy source identity to manifest.
    text=re.sub(r'^#include "[^"]+"\n','',text,flags=re.M)
    text='// Adapted host boundary; see README.md and source.lock.json.\n'+text
    text='#include "shim.hpp"\n'+text
    if name in ('AXVoice.h','DolphinAX.cpp'): text='#include "AX.h"\n#include "AXStructs.h"\n'+text
    if name=='AXVoice.h': text='#include "DSPAccelerator.h"\n'+text
    if name=='DSPAccelerator.cpp': text='#include "DSPAccelerator.h"\n'+text
    text=re.sub(r'^\s*(?:virtual )?void DoState\(PointerWrap& p\)(?: override)?;\n','\n',text,flags=re.M)
    text=text.replace('  void DoAXState(PointerWrap& p);','')
    if name=='DSPAccelerator.cpp': text=remove_function(text,'void Accelerator::DoState(')
    if name=='DolphinAX.cpp':
        text=text.replace('#include "AX.h"\n#include "AXStructs.h"\n', '#include "AX.h"\n#include "AXStructs.h"\n#define AX_GC\n#include "AXVoice.h"\n',1)
        text=remove_function(text,'void AXUCode::DoAXState(')
        text=remove_function(text,'void AXUCode::DoState(')
        # No Dolphin paths/config/state framework; verified free coefficients by default.
        text=remove_function(text,'bool AXUCode::LoadResamplingCoefficients(')
        text+='''\nnamespace DSP::HLE {
bool AXUCode::LoadResamplingCoefficients(bool require_same_checksum, u32 desired_checksum) {
  m_coeffs_checksum=std::nullopt;
  const char* path=std::getenv("GCRT_DSP_COEF");
  if(!path) {
    if(require_same_checksum && desired_checksum!=0xfde375f5) return false;
    std::copy(std::begin(fb_free_dsp_coefficients), std::end(fb_free_dsp_coefficients), m_coeffs.begin());
    m_coeffs_checksum=0xfde375f5; return true;
  }
  FILE* f=std::fopen(path,"rb"); if(!f) ax_fail("cannot open GCRT_DSP_COEF");
  std::array<u8,4096> bytes{};
  if(std::fread(bytes.data(),1,bytes.size(),f)!=bytes.size() || std::fgetc(f)!=EOF) ax_fail("DSP coefficient file must be exactly4096bytes");
  std::fclose(f);
  u32 a=1,b=0;
  for(u8 byte:bytes) { a=(a+byte)%65521; b=(b+a)%65521; }
  const u32 checksum=(b<<16)|a;
  if(require_same_checksum && desired_checksum!=checksum) return false;
  for(size_t i=0;i<m_coeffs.size();++i) m_coeffs[i]=s16((u16(bytes[2*i])<<8)|bytes[2*i+1]);
  m_coeffs_checksum=checksum; return true;
}
}\n'''
        # Fail unsupported op8 before any fake completion; all other warning/error macros abort.
        text=text.replace('      DolphinAnalytics::Instance().ReportGameQuirk(GameQuirk::UsesUnimplementedAXCommand);','      ax_fail("AX command08 not implemented");')
        # Bound command parser and continuation chains, including each argument fetch.
        text=text.replace('  bool end = false;','  bool end = false; unsigned budget=0;\n  auto next=[&]() -> u16 { if(curr_idx>=m_cmdlist_size) ax_fail("truncated AX command list"); return m_cmdlist[curr_idx++]; };')
        text=text.replace('    u16 cmd = m_cmdlist[curr_idx++];','    if(++budget>4096) ax_fail("AX command chain budget exceeded");\n    u16 cmd = next();')
        text=text.replace('m_cmdlist[curr_idx++]','next()')
        # Restore the lambda's actual array read after replacement.
        text=text.replace('return next(); };','return m_cmdlist[curr_idx++]; };')
        text=text.replace('  u16 addr_hi, addr_lo;','  u16 addr_hi, addr_lo;')
        text=text.replace('  auto& memory = m_dsphle->GetSystem().GetMemory();\n  memory.CopyFromEmuSwapped(m_cmdlist, addr, size * sizeof(u16));','  auto& memory = m_dsphle->GetSystem().GetMemory();\n  m_cmdlist_size=size;\n  memory.CopyFromEmuSwapped(m_cmdlist, addr, size * sizeof(u16));')
        text=text.replace('  while (pb_addr)\n','  unsigned pb_budget=0;\n  while (pb_addr)\n')
        text=text.replace('    AXBuffers buffers =','    if(++pb_budget>1024) ax_fail("cyclic/oversize AX PB list");\n    AXBuffers buffers =')
    if name=='AXVoice.h':
        text=text.replace('  int read_samples_count = 0;','  if(srctype==SRCTYPE_POLYPHASE && !coeffs) ax_fail("AX polyphase coefficients unavailable");\n  int read_samples_count = 0;')
        text=text.replace('  if (coeffs)\n    coeffs += pb.coef_select * 0x200;', '  if(pb.coef_select>=4) ax_fail("invalid AX coefficient bank");\n  if(pb.src_type>2) ax_fail("invalid AX resampler");\n  if (coeffs)\n    coeffs += pb.coef_select * 0x200;')
        text=text.replace('  // TODO: Handle DPL2 on AUXB.', '  if(pb.mixer_control & 0x4000) ax_fail("AX Dolby Pro2 mixing unimplemented");\n  // TODO: Handle DPL2 on AUXB.')
    (OUT/name).write_bytes(text.encode('utf-8'))
    records.append({'file':name,'source':path,'original_sha256':hashlib.sha256(raw).hexdigest(),'adapted_sha256':hashlib.sha256(text.encode()).hexdigest()})
(OUT/'source.lock.json').write_text(json.dumps({'repository':'https://github.com/dolphin-emu/dolphin','commit':PIN,'license':'GPL-2.0-or-later','files':records},indent=2)+'\n')
(OUT/'LICENSE-GPL-2.0-or-later.txt').write_bytes((SRC/'LICENSES/GPL-2.0-or-later.txt').read_bytes())
