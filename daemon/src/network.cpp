#include "network.hpp"
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <cstring>
#include <vector>
#include <sstream>
#include <fstream>  // for file writing
#include <arpa/inet.h>  // provided functions to manipulate ip addresses
#include <filesystem>   // to handle file sizes
#include <iomanip>

// struct to hold pased command
struct SyncCommand {
    std::string action;
    std::string filename;
    size_t filesize;
};

SyncCommand parseCommand(const std::string &header){
    SyncCommand cmd;
    std::vector<std::string> tokens;
    std::string token;
    std::istringstream tokenStream(header);

    while(std::getline(tokenStream, token, '|')){
        tokens.push_back(token);
    }
    
    if(tokens.size() == 3){
        cmd.action = tokens[0];
        cmd.filename = tokens[1];
        try {
            cmd.filesize = std::stoull(tokens[2]);  // convert string to unsigned long long
        } catch(...) {
            cmd.filesize = 0;   // fallback if not a valid number
        }
    }

    return cmd;
}

// filename comes from network, only allow a plain name inside sync folder (no "../", no "/")
bool isSafeFilename(const std::string& filename){
    if(filename.empty() || filename == "." || filename == "..") return false;
    if(filename.find('/') != std::string::npos) return false;
    if(filename.find('\0') != std::string::npos) return false;
    return true;
}

NetworkManager::NetworkManager() : server_fd(-1), is_running(false) {}

NetworkManager::~NetworkManager(){
    stopServer();
}

bool NetworkManager::startServer(int port){
    // create socket file descriptor (IPv4, TCP)
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if(server_fd == 0){
        std::cerr << "[Network] Error: socker creation failed!\n";
        return false;
    }

    // forcefully attach socket to the port (prevent "Address already in use" errors)
    int opt = 1;
    if(setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR | SO_REUSEPORT, &opt, sizeof(opt))){
        std::cerr << "[Network] Error: setsockopt failed!\n";
        return false;
    }

    struct sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;   // listen to all available interfaces
    address.sin_port = htons(port);         // convert port to network byte order

    // bind the socket to the network address and port
    if(bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0){
        std::cerr << "[Network] Error: Bind failed! Port might be in use.\n";
        return false;
    }

    // 4. Start listening for incoming connections (allow a backlog of 3 pending connections)
    if(listen(server_fd, 3) < 0){
        std::cerr << "[Network] Error: Listen failed!\n";
        return false;
    }

    is_running = true;
    std::cout << "[Network] Server listening on port " << port << std::endl;
    return true;
}


std::string bytesToKBMB(long long bytes){
    std::stringstream ss;
    ss << std::fixed << std::setprecision(2);   // 2 decimal points
    if(bytes >= 1024*1024){
        double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
        ss << mb << "MB";
    }else{
        double kb = static_cast<double>(bytes) / 1024.0;
        ss << kb << "KB";
    }
    return ss.str();
}


void NetworkManager::listenForConnections(SyncManager& syncManager, const std::string& sync_folder){
    struct sockaddr_in address;
    int addrLen = sizeof(address);

    bool waiting_printed = false;   // flag to avoid span "Waiting..." every 3 seconds

    while(is_running){
        if(!waiting_printed){
            std::cout<<"\n[Network] Waiting for connection from Android app...\n";
            waiting_printed = true;
        }
        
        // accept an incoming connection (This blocks until a client connects)
        // NOTE: accept is blocking call, code will pause and wait until android app initiates a connection
        int new_socket = accept(server_fd, (struct sockaddr*)&address, (socklen_t*)&addrLen);
        if(new_socket < 0){
            std::cerr<<"[Network] Error: Accept failed!\n";
            return;
        }

        // if phone goes silent (wifi drop without proper disconnect), give up read after 10 sec instead of blocking forever
        struct timeval timeout;
        timeout.tv_sec = 10;
        timeout.tv_usec = 0;
        setsockopt(new_socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

        // extract android's ip address
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &address.sin_addr, client_ip, INET_ADDRSTRLEN);
        
        char buffer[4096] = {0};
        int valread = read(new_socket, buffer, sizeof(buffer));
        
        if(valread > 0){
            std::string receivedData(buffer, valread);

            // look for newline char that splits header from payload
            size_t newlinePos = receivedData.find('\n');
            
            if(newlinePos != std::string::npos){
                std::string header = receivedData.substr(0, newlinePos);
                SyncCommand cmd = parseCommand(header);

                if(cmd.action == "PING"){
                    // save the freshest ip addr of android from hearbeat
                    syncManager.setClientIp(client_ip);
                    close(new_socket);
                    continue;
                }
                
                std::cout<<"[Network] Client connection accepted!\n";
                std::cout << "[Protocol] Action: " << cmd.action << std::endl;
                std::cout << "[Protocol] File: " << cmd.filename << std::endl;
                std::cout << "[Protocol] Size: " << cmd.filesize << " bytes" << std::endl;

                waiting_printed = false;    // reset flag

                if(!isSafeFilename(cmd.filename)){
                    std::cerr << "[Network] Rejected unsafe filename: " << cmd.filename << std::endl;
                }

                else if(cmd.action == "UPLOAD"){
                    // std::cout << "Muting inotify for: " << cmd.filename << std::endl;
                    syncManager.ignoreFile(cmd.filename);     // lock and add file to ignore list

                    // path where the file will be saved
                    std::string filepath = sync_folder + "/" + cmd.filename;
                    std::string tmp_path = sync_folder + "/." + cmd.filename + TMP_SUFFIX;  // hidden tmp file, watcher skips it
                    
                    std::ofstream outfile(tmp_path, std::ios::binary);

                    if(outfile.is_open()){
                        size_t total_received = 0;

                        // calculate if any file data came attached to the first header packet
                        size_t payload_start = newlinePos + 1;
                        size_t initial_data_length = valread - payload_start;

                        if(initial_data_length > 0){
                            outfile.write(buffer + payload_start, initial_data_length);
                            total_received += initial_data_length;
                        }

                        std::cout << "[Watcher] Receiving " << cmd.filename << std::endl;
                        // loop and download the rest of the file chunks
                        while(total_received < cmd.filesize){
                            int bytes_read = read(new_socket, buffer, sizeof(buffer));
                            if(bytes_read <= 0) break;  // 0 = client disconnected early, -1 = network error or timeout

                            outfile.write(buffer, bytes_read);
                            total_received += bytes_read;

                            // Progress Bar
                            int bar_width = 50;
                            double progress = static_cast<double>(total_received) / cmd.filesize;
                            int pos = bar_width * progress;
                            
                            std::cout << "\r[";
                            for(int i=0; i<bar_width; i++){
                                if(i < pos) std::cout << "=";
                                else if(i == pos) std::cout << ">";
                                else std::cout << " ";
                            }
                            std::cout << "] " << int(progress *  100.0) << "% (" << bytesToKBMB(total_received) << " / " << bytesToKBMB(cmd.filesize) << ")" << std::flush;
                        }

                        std::cout << std::endl; // lock in the finished progress bar
                        outfile.close();

                        // only rename to real name if got complete data
                        if(total_received >= cmd.filesize){
                            std::filesystem::rename(tmp_path, filepath);
                            std::cout << "[Watcher] Successfully saved: " << cmd.filename << std::endl;
                        } else {
                            // partial transfer: delete the .tmp and give log on terminal
                            std::filesystem::remove(tmp_path);
                            syncManager.unignoreFile(cmd.filename);    // real file never touched, no event will unlock it
                            std::cerr << "[Network] Incomplete transfer, discarded: " << cmd.filename << std::endl;
                        }

                    } else {
                        syncManager.unignoreFile(cmd.filename);
                        std::cerr << "[Network] Error: Could not open tmp file for writing: " << tmp_path << std::endl;
                    }
                }

                else if (cmd.action == "DELETE"){
                    std::cout << "[Network] Muting inotify for remote deletion of: " << cmd.filename << std::endl;
                    syncManager.ignoreFile(cmd.filename);   // lock file to prevent a loop

                    std::string filepath = sync_folder + "/" + cmd.filename;

                    // std::filesystem::remove deleted file from hard drive
                    if(std::filesystem::remove(filepath)){
                        std::cout << "[Network] Successfully deleted " << cmd.filename << " from disk!\n";
                    } else {
                        syncManager.unignoreFile(cmd.filename);    // nothing deleted, no event will unlock it
                        std::cout << "[Network] File not found or already deleted: " << filepath << std::endl;
                    }

                    // we do not unignore it here. let OS do it to prevent race condition.
                }
            }
        }
    
        // will add the logic to actually read/write data with the Android app later.
        // For now, just close the client socket after accepting it to test connection.
        std::cout << "[Network] Client disconnected.\n";
        close(new_socket);
    }
}


void NetworkManager::stopServer(){
    if(server_fd != -1){
        close(server_fd);
        server_fd = -1;
        is_running = false;
        std::cout << "[Network] Server stopped.\n";
    }
}

bool NetworkManager::sendFile(const std::string& filepath, const std::string& target_ip, int target_port){
    // file name and size
    std::filesystem::path p(filepath);
    std::string filename = p.filename().string();

    std::ifstream file(filepath, std::ios::binary | std::ios::ate); // open at the end to get size
    if(!file.is_open()){
        std::cerr << "[Network-Client] Error: Cannot open file to send: " << filepath << std::endl;
        return false;
    }

    size_t filesize = file.tellg();
    file.seekg(0, std::ios::beg);   // rewind back to the beginning

    // create a client socket
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if(sock < 0){
        std::cerr << "[Network-Client] Error: Socket creation failed" << std::endl;
        return false;
    }

    struct sockaddr_in serv_addr;
    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(target_port);

    // convert IPv4 address from text to binary format
    if(inet_pton(AF_INET, target_ip.c_str(), &serv_addr.sin_addr) <= 0){
        std::cerr << "[Network-Client] Error: Invalid address / Address not supported\n";
        close(sock);
        return false;
    }

    // connect to the target (android app)
    if(connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0){
        std::cerr << "[Network-Client] Error: Connection to target failed\n";
        close(sock);
        return false;
    }

    std::cout << "[Network-Client] Connected to " << target_ip << ":" << target_port << std::endl;

    // send the LitSync Protocol Header
    std::string header = "UPLOAD|" + filename + "|" + std::to_string(filesize) + "\n";
    send(sock, header.c_str(), header.length(), 0);

    // send the file data in chunks
    char buffer[4096];
    while(file.read(buffer, sizeof(buffer))){
        send(sock, buffer, file.gcount(), 0);
    }
    // send any remaining bytes that didn't fill the last buffer completely
    if(file.gcount() > 0){
        send(sock, buffer, file.gcount(), 0);
    }

    std::cout << "[Network-Client] Successfully sent " << filename << " to network\n";

    file.close();
    close(sock);
    return true;
}

bool NetworkManager::sendDelete(const std::string& filename, const std::string& target_ip, int target_port){
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if(sock < 0){
        std::cerr << "[Network-Client] Error: Socket creation failed\n";
        return false;
    }

    struct sockaddr_in serv_addr;
    serv_addr.sin_family =  AF_INET;
    serv_addr.sin_port = htons(target_port);

    if(inet_pton(AF_INET, target_ip.c_str(), &serv_addr.sin_addr) <= 0){
        std::cerr << "[Network-Client] Error: Invalid address / Address not supported\n";
        close(sock);
        return false;
    }

    if(connect(sock, (struct sockaddr*)&serv_addr, sizeof(serv_addr)) < 0){
        std::cerr << "[Network-Client]: Error: Connection to target failed\n";
        close(sock);
        return false;
    }

    // send DELETE command through LitSync protocol
    std::string header = "DELETE|" + filename + "|0\n";
    send(sock, header.c_str(), header.length(), 0);

    std::cout << "[Network-Client] Successfully sent DELETE command for " << filename << std::endl;

    close(sock);
    return true;
}