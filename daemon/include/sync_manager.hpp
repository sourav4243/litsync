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

inline bool startsWith(const std::string& s, const std::string& prefix){
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

inline bool endsWith(const std::string& s, const std::string& suffix){
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// temp files made by editors, browsers and android while they are still working on a file.
// the real file shows up with its final name when they are done, so these never need syncing.
// keep this list same as LitSyncState.isJunkFile() in android app
inline bool isJunkFile(const std::string& filename){
    if(filename == "4913") return true;                                     // vim write test file
    if(endsWith(filename, "~")) return true;                                // backup files (gedit, emacs, vim)
    if(endsWith(filename, ".swp") || endsWith(filename, ".swo") || endsWith(filename, ".swx")) return true; // vim swap
    if(startsWith(filename, ".goutputstream-")) return true;                // gnome apps (gedit, nautilus)
    if(startsWith(filename, ".~lock.")) return true;                        // libreoffice lock
    if(endsWith(filename, ".crdownload") || endsWith(filename, ".part")) return true;  // chrome / firefox downloads
    if(startsWith(filename, ".pending-") || startsWith(filename, ".trashed-")) return true; // android media store
    return false;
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