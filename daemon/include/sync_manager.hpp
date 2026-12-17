#pragma once
#include <string>
#include <unordered_set>
#include <mutex>

// incoming files are written as ".<name>.litsync-tmp" first, watcher must skip them
const std::string TMP_SUFFIX = ".litsync-tmp";

inline bool isTempFile(const std::string& filename){
    return filename.size() > TMP_SUFFIX.size() &&
           filename.compare(filename.size() - TMP_SUFFIX.size(), TMP_SUFFIX.size(), TMP_SUFFIX) == 0;
}

class SyncManager {
private:
    std::unordered_set<std::string> ignored_files;
    std::mutex mtx;
    
    std::string active_client_ip;

public:
    void ignoreFile(const std::string& filename);
    void unignoreFile(const std::string& filename);
    bool isIgnored(const std::string& filename);

    void setClientIp(const std::string& ip);
    std::string getClientIp();
};