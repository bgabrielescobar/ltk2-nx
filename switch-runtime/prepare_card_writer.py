"""Adapt the original EXI writer without detached threads; keep upstream intact."""
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def once(text,old,new):
    if text.count(old)!=1:raise ValueError('EXI writer patch changed: '+old[:70])
    return text.replace(old,new)

def adapt(exi):
    exi=once(exi,'#include "gcrt/devices.hpp"','#include "gcrt/devices.hpp"\n#include "card_writer.hpp"')
    start=exi.index('    std::mutex flushing;')
    end=exi.index('    std::uint32_t id = 0;',start)
    exi=exi[:start]+'''    fb::CardWriter writer{
        [this](const std::vector<std::uint8_t>& snapshot){return store(snapshot,false);},
        [](const char* message){log("CARD_WRITER %s\\n",message);}};
'''+exi[end:]
    exi=once(exi,'    void store(const std::vector<std::uint8_t>& snapshot, bool final) {',
        '    bool store(const std::vector<std::uint8_t>& snapshot, bool final) {')
    exi=once(exi,'            log("memory card: stored in %.1f ms\\n", (now_ns() - start) / 1e6);',
        '            log("memory card: stored in %.1f ms\\n", (now_ns() - start) / 1e6);\n'
        '        return result == starlet::card::ready;')
    start=exi.index('    // Guest thread: hands the current image to the writer.')
    end=exi.index('    void changed(std::uint64_t busy_ns)',start)
    exi=exi[:start]+'''    // Keep SD work asynchronous without unsupported thread detachment.
    void flush() {
        flush_pending = false;
        if(!writer.submit(image)) {
            flush_pending = true;
            log("CARD_WRITER submit failed; image retained for final retry\\n");
        }
    }
    void finish() {
        if(!writer.finish())flush_pending=true;
        if(flush_pending.exchange(false))store(image,true);
    }
'''+exi[end:]
    exi=once(exi,'        if (slot == 0 && !saves.empty() && exi.cards[slot].load(saves, region, slot, console)) {',
        '        if (!saves.empty() && exi.cards[slot].load(saves, region, slot, console)) {')
    if '.detach(' in exi:raise ValueError('Detached EXI writer remains')
    return exi

def prepare():
    source=ROOT/'research/gc-recomp/runtime/src/exi.cpp'
    text=adapt(source.read_text())
    text=once(text,'#include "gcrt/devices.hpp"','#include "gcrt/devices.hpp"\n#include "fs_compat.h"')
    text=once(text,'local.tm_gmtoff','fb_switch_utc_offset(now)')
    target=ROOT/'private/switch-runtime/exi_switch.cpp'
    data=text.encode()
    if not target.exists() or target.read_bytes()!=data:target.write_bytes(data)
    print('Prepared EXI card writer with owned/joined thread; upstream unchanged')

if __name__=='__main__':prepare()
