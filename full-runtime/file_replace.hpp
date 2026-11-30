#pragma once
#include <functional>
#include <string>
namespace fb {
using FileCommit=std::function<int(const char*)>;
struct FileReplaceResult{bool installed=false,durable=false;int error=0;std::string retained_backup;};
// The caller must flush/close the temporary file first. On a no-replace FS,
// retain the previous file until the new target has been committed.
FileReplaceResult replace_synced_file(const std::string& temporary,const std::string& target,const FileCommit& commit);
int recover_file_replacement(const std::string& target,const FileCommit& commit);
int recover_folder_replacements(const std::string& folder,const FileCommit& commit);
int copy_file_synced(const std::string& source,const std::string& target);
}
