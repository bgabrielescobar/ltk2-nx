#pragma once
#include <functional>
#include <string>
#include <vector>
namespace fb {
struct SaveCandidate {std::string path,label;};
struct SaveImportResult {bool installed=false,durable=false;std::string message,backup;};
std::vector<SaveCandidate> list_save_imports(const std::string& directory);
SaveImportResult import_save(const std::string& source,const std::string& card_directory,
    const std::string& backup_directory,const std::function<int(const char*)>& commit);
}
