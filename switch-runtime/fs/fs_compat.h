// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <sys/types.h>
// Actual positioned I/O using serialized seek/read/restore; not a successful stub.
ssize_t fb_switch_pread(int fd, void* destination, size_t size, off_t offset);
// Cached positioned I/O for read-only disc images (4 MiB LRU block cache; FB_NO_DISC_CACHE=1 disables).
ssize_t fb_switch_disc_pread(int fd, void* destination, size_t size, off_t offset);
void fb_disc_cache_stats(unsigned long long* out);
// Actual timezone service lookup; throws on failure rather than guessing UTC.
std::int64_t fb_switch_utc_offset(std::time_t now);
// Commit owning device filesystem after rename; return errno-style failure.
int fb_switch_commit_folder(const char* folder);
int fb_switch_replace_file(const char* temporary,const char* target);
int fb_switch_recover_file(const char* target);
int fb_switch_recover_folder(const char* folder);
