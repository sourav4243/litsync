#include "watcher.hpp"
#include <iostream>
#include <sys/inotify.h>
#include <unistd.h>

#define MAX_EVENTS 1024
#define EVENT_SIZE (sizeof(struct inotify_event))
#define EVENT_BUF_LEN (MAX_EVENTS * (EVENT_SIZE * 16))

void Watcher::start(const std::string& path_to_watch, SyncManager& syncManager, NetworkManager& networkManager, int target_port){
    int fd = inotify_init();
    if(fd < 0){
        std::cerr << "[Watcher] Fatal: failed to initialize inotify.\n";
        return;
    }

    int wd = inotify_add_watch(fd, path_to_watch.c_str(), IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE);
    if(wd == -1){
        std::cerr << "[Watcher] Fatal: could not watch directory: " << path_to_watch << std::endl;
        return;
    }

    std::cout << "[Watcher] Watcher started on directory: " << path_to_watch << std::endl;
    char buffer[EVENT_BUF_LEN];

    while(true){
        // This read() call blocks. It waits patiently with 0% CPU usage until the kernel tells it a file changed.
        int length = read(fd, buffer, EVENT_BUF_LEN);
        if(length < 0){
            std::cerr << "[Watcher] Error reading inotify events.\n";
            break;
        }

        int i=0;
        while(i < length){
            struct inotify_event* event = (struct inotify_event*) &buffer[i];

            if(event->len){
                std::string filename = event->name;

                // tmp files of incoming transfers and editor/browser temp files are never synced
                if(isTempFile(filename) || isJunkFile(filename)){
                    i += EVENT_SIZE + event->len;
                    continue;
                }

                // Check the SyncManager to see if the netwrok thread is currently downloading this file.
                if(syncManager.isIgnored(filename)){
                    // tmp file renamed to real name (IN_MOVED_TO) or file deleted, the network operation is finished!
                    if((event->mask & IN_CLOSE_WRITE) || (event->mask & IN_MOVED_TO) || (event->mask & IN_DELETE)){
                        std::cout << "[Watcher] Network finished operation, unlocking: " << filename << std::endl;
                        syncManager.unignoreFile(filename);
                    }
                    i += EVENT_SIZE + event->len;
                    continue;
                }

                // If file not ignored, means locally created/modified/moved in
                if(event->mask & IN_CLOSE_WRITE || event->mask & IN_MOVED_TO){
                    std::cout << "[Watcher] Local file saved, pushing to network: " << filename << std::endl;
                    std::string full_path = path_to_watch + "/" + filename;

                    // fresh dynamic android ip
                    std::string target_ip = syncManager.getClientIp();
                    if(!target_ip.empty()){                        
                        // now send this file
                        networkManager.sendFile(full_path, target_ip, target_port);
                    } else {
                        std::cout << "[Watcher] No Android client connected. Skipping push.\n";
                    }
                } else if(event->mask & IN_CREATE){
                    std::cout<<"[Watcher] File Created (waiting for close to send) +++ : "<<event->name<<std::endl;
                } else if(event->mask & IN_DELETE || event->mask & IN_MOVED_FROM){
                    std::cout<<"[Watcher] File Deleted, notifying network --- : "<< filename <<std::endl;

                    // fresh dynamic android ip
                    std::string target_ip = syncManager.getClientIp();
                    if(!target_ip.empty()){
                        networkManager.sendDelete(filename, target_ip, target_port);
                    } else {
                        std::cout << "[Watcher] No Android client connected. Skipping delete.\n";
                    }
                } else if(event->mask & IN_MODIFY){
                    std::cout<<"[Watcher] File Modified *** : "<<event->name<<std::endl;
                }
            }
            i += EVENT_SIZE + event->len;
        }
    }

    inotify_rm_watch(fd, wd);
    close(fd);
}