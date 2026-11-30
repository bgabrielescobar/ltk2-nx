// SPDX-License-Identifier: MIT
#pragma once
#include "file_replace.hpp"
#include <cstdint>
#include <string>
namespace fb {
struct LogArchive { std::string path; int error=0; };
// Copy exclusively before truncating the current log. On error, append instead.
LogArchive archive_runtime_log(const char* current,const char* folder,
    std::uint64_t stamp,const FileCommit& commit);
}
