// SPDX-License-Identifier: MIT
#include "fs_compat.h"
#include "file_replace.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <unistd.h>
#include <vector>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <fcntl.h>
#endif

static ssize_t pread_uncached_locked(int fd, void* destination, size_t size, off_t offset) {
    off_t saved=lseek(fd,0,SEEK_CUR);
    if(saved<0)return -1;
    if(lseek(fd,offset,SEEK_SET)<0)return -1;
    ssize_t result=read(fd,destination,size);
    int error=errno;
    if(lseek(fd,saved,SEEK_SET)<0)return -1;
    errno=error;
    return result;
}

static std::mutex& io_mutex() {
    static std::mutex positioning;
    return positioning;
}

ssize_t fb_switch_pread(int fd, void* destination, size_t size, off_t offset) {
    static_assert(sizeof(off_t)>=8,"Disc offsets require64bit off_t");
    std::lock_guard<std::mutex> lock(io_mutex());
    if(offset<0 || size>static_cast<size_t>(std::numeric_limits<ssize_t>::max())) { errno=EINVAL;return -1; }
    return pread_uncached_locked(fd, destination, size, offset);
}

namespace {
struct DiscBlockCache {
    static constexpr size_t kBlockShift = 16; // 64 KiB blocks
    static constexpr size_t kBlockSize = size_t(1) << kBlockShift;
    static constexpr size_t kSlots = 64;      // 4 MiB total
    struct Slot {
        int fd = -1;
        uint64_t block = 0;
        uint64_t stamp = 0;
        size_t valid = 0;
    };
    Slot slots[kSlots];
    std::vector<uint8_t> storage;
    uint64_t clock = 0;
    int disabled = -1;
    unsigned long long hits = 0;
    unsigned long long misses = 0;
    unsigned long long read_bytes = 0;
    void ensure_init() {
        if (disabled < 0) {
            const char* env = std::getenv("FB_NO_DISC_CACHE");
            disabled = (env && env[0] == '1') ? 1 : 0;
        }
        if (!disabled && storage.empty()) storage.resize(kSlots * kBlockSize);
    }
};
DiscBlockCache& disc_cache() {
    static DiscBlockCache c;
    return c;
}
} // namespace

ssize_t fb_switch_disc_pread(int fd, void* destination, size_t size, off_t offset) {
    static_assert(sizeof(off_t)>=8,"Disc offsets require64bit off_t");
    std::lock_guard<std::mutex> lock(io_mutex());
    if(offset<0 || size>static_cast<size_t>(std::numeric_limits<ssize_t>::max())) { errno=EINVAL;return -1; }
    if(size==0) return 0;
    auto& c = disc_cache();
    c.ensure_init();
    if (c.disabled || size > DiscBlockCache::kBlockSize * 4) {
        ssize_t n = pread_uncached_locked(fd, destination, size, offset);
        if (n > 0) { ++c.misses; c.read_bytes += static_cast<unsigned long long>(n); }
        return n;
    }
    uint8_t* dst = static_cast<uint8_t*>(destination);
    size_t done = 0;
    uint64_t pos = static_cast<uint64_t>(offset);
    while (done < size) {
        const uint64_t blk = pos >> DiscBlockCache::kBlockShift;
        const size_t off_in_blk = static_cast<size_t>(pos & (DiscBlockCache::kBlockSize - 1));
        int found = -1;
        int victim = 0;
        uint64_t oldest = UINT64_MAX;
        for (int i = 0; i < static_cast<int>(DiscBlockCache::kSlots); ++i) {
            if (c.slots[i].fd == fd && c.slots[i].block == blk) { found = i; break; }
            if (c.slots[i].stamp < oldest) { oldest = c.slots[i].stamp; victim = i; }
        }
        if (found >= 0) {
            ++c.hits;
        } else {
            ++c.misses;
            uint8_t* slot_buf = c.storage.data() + static_cast<size_t>(victim) * DiscBlockCache::kBlockSize;
            const off_t blk_off = static_cast<off_t>(blk << DiscBlockCache::kBlockShift);
            size_t filled = 0;
            while (filled < DiscBlockCache::kBlockSize) {
                ssize_t n = pread_uncached_locked(fd, slot_buf + filled, DiscBlockCache::kBlockSize - filled, blk_off + static_cast<off_t>(filled));
                if (n < 0) return done > 0 ? static_cast<ssize_t>(done) : -1;
                if (n == 0) break;
                filled += static_cast<size_t>(n);
                c.read_bytes += static_cast<unsigned long long>(n);
            }
            c.slots[victim].fd = fd;
            c.slots[victim].block = blk;
            c.slots[victim].valid = filled;
            found = victim;
        }
        c.slots[found].stamp = ++c.clock;
        if (off_in_blk >= c.slots[found].valid) break; // EOF
        const size_t avail = c.slots[found].valid - off_in_blk;
        const size_t chunk = std::min(size - done, avail);
        std::memcpy(dst + done, c.storage.data() + static_cast<size_t>(found) * DiscBlockCache::kBlockSize + off_in_blk, chunk);
        done += chunk;
        pos += chunk;
        if (c.slots[found].valid < DiscBlockCache::kBlockSize) break; // short block = EOF
    }
    return static_cast<ssize_t>(done);
}

void fb_disc_cache_stats(unsigned long long* out) {
    std::lock_guard<std::mutex> lock(io_mutex());
    const auto& c = disc_cache();
    out[0] = c.hits;
    out[1] = c.misses;
    out[2] = c.read_bytes;
}

std::int64_t fb_switch_utc_offset(std::time_t now) {
#ifdef __SWITCH__
    Result rc=timeInitialize();
    if(R_FAILED(rc))throw std::runtime_error("Cannot initialize Switch time service");
    TimeCalendarTime calendar{};
    TimeCalendarAdditionalInfo extra{};
    rc=timeToCalendarTimeWithMyRule(static_cast<u64>(now),&calendar,&extra);
    timeExit();
    if(R_FAILED(rc))throw std::runtime_error("Cannot resolve Switch timezone offset");
    return extra.offset;
#else
    std::tm local{};
    if(!localtime_r(&now,&local))throw std::runtime_error("Cannot resolve host timezone");
    return local.tm_gmtoff;
#endif
}

int fb_switch_commit_folder(const char* folder) {
#ifdef __SWITCH__
    FsFileSystem* device=nullptr;
    char translated[FS_MAX_PATH];
    if(fsdevTranslatePath(folder,&device,translated)<0 || !device)return errno?errno:EIO;
    Result rc=fsFsCommit(device);
    if(R_FAILED(rc)) { std::fprintf(stderr,"Filesystem commit failed: %08x (%s)\n",rc,folder);return EIO; }
    return 0;
#else
    int fd=open(folder,O_RDONLY|O_DIRECTORY);
    if(fd<0)return errno;
    int result=fsync(fd),error=errno;
    if(close(fd)<0 && !result){result=-1;error=errno;}
    return result?error:0;
#endif
}

int fb_switch_replace_file(const char* temporary,const char* target){
    const auto result=fb::replace_synced_file(temporary,target,fb_switch_commit_folder);
    std::fprintf(stderr,"SAVE_FILE installed=%d durable=%d error=%d target=%s retained=%s\n",
        result.installed,result.durable,result.error,target,result.retained_backup.c_str());
    return result.installed&&result.durable?0:result.error?result.error:EIO;
}
int fb_switch_recover_file(const char* target){return fb::recover_file_replacement(target,fb_switch_commit_folder);}
int fb_switch_recover_folder(const char* folder){return fb::recover_folder_replacements(folder,fb_switch_commit_folder);}
