"""Generate bounded POSIX adapters for Starlet card/disc; never changes upstream."""
from pathlib import Path
import hashlib
import json
ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/'research/gc-recomp/third_party/starlet/src'
OUT=ROOT/'private/switch-runtime/fs'
OUT.mkdir(parents=True,exist_ok=True)
def once(text,old,new):
    if text.count(old)!=1:raise ValueError('Patch site changed: '+old)
    return text.replace(old,new)
manifest=[]
for name,relative in [('card','card/card.cpp'),('format','card/format.cpp'),('image','disc/image.cpp')]:
    path=SOURCE/relative
    original=path.read_bytes()
    text=original.decode().replace('\r\n','\n')
    text='#include "fs_compat.h"\n'+text
    text=text.replace(' | O_CLOEXEC','')
    if name=='image':
        text=text.replace('::pread(', '::fb_switch_disc_pread(').replace(' = pread(', ' = fb_switch_disc_pread(')
    else:
        text=text.replace('::pread(', '::fb_switch_pread(').replace(' = pread(', ' = fb_switch_pread(')
    text=text.replace('local.tm_gmtoff','fb_switch_utc_offset(now)')
    if name=='card':
        text=once(text,'    if (!error && std::rename(temporary.c_str(), path.c_str()) != 0) error = errno;',
            '    if (!error) error = fb_switch_replace_file(temporary.c_str(), path.c_str());')
        text=once(text,'''    const int dir = open(folder.c_str(), O_RDONLY | O_DIRECTORY);
    if (dir >= 0) {
        fsync(dir);
        close(dir);
    }
    return 0;''','''    // Replacement already commits and retains the old file on failure.
    return 0;''')
        text=once(text,'    if (access(path_.c_str(), R_OK | W_OK | X_OK) != 0) {',
            '    if (const int error = fb_switch_recover_folder(path_.c_str())) {\n'
            '        report("no card: cannot recover interrupted save in " + path_ + ": " + error_text(error));\n'
            '        return;\n'
            '    }\n'
            '    if (access(path_.c_str(), R_OK | W_OK | X_OK) != 0) {')
    if any(token in text for token in ('O_CLOEXEC','O_DIRECTORY','tm_gmtoff','::pread(')):
        raise ValueError('Unadapted POSIX requirement remains in '+name)
    target=OUT/(name+'_switch.cpp')
    if not target.exists() or target.read_bytes()!=text.encode():target.write_bytes(text.encode())
    manifest.append({'source':str(path.relative_to(ROOT)), 'source_sha256':hashlib.sha256(original).hexdigest(),
        'adapted':str(target.relative_to(ROOT)), 'adapted_sha256':hashlib.sha256(target.read_bytes()).hexdigest()})
(OUT/'sources.json').write_text(json.dumps(manifest,indent=2)+'\n')
print('Prepared card, format and disc-image adapters; upstream unchanged')
