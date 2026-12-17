package com.sourav.litsync

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.isActive
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileOutputStream
import java.net.ServerSocket
import java.net.Socket

class ServerManager(private val folderPath: String) {
    suspend fun startListening(port: Int = 8081){
        withContext(Dispatchers.IO){
            try{
                ServerSocket(port).use{ serverSocket ->
                    println("[ServerManager] Android Server listening for pushes on port $port...")

                    while(isActive){
                        val client = serverSocket.accept()  // pauses here until linux connects
                        handleClient(client)
                    }
                }
            }catch(e:Exception){
                println("[ServerManager] Server crashed: ${e.message}")
            }
        }
    }

    // filename comes from network, only allow a plain name inside sync folder (no "../", no "/")
    private fun isSafeFileName(fileName: String): Boolean {
        if(fileName.isEmpty() || fileName == "." || fileName == "..") return false
        if(fileName.contains('/') || fileName.contains('\u0000')) return false
        return true
    }

    private fun handleClient(socket: Socket){
        try {
            socket.use{
                val inputStream = it.getInputStream()

                // read protocol header exactly up to the newline char '\n'
                val headerBuilder = StringBuilder()
                var b: Int
                while(true){
                    b = inputStream.read()
                    if(b == -1 || b == '\n'.code) break
                    headerBuilder.append(b.toChar())
                }

                val header = headerBuilder.toString()
                val parts = header.split("|")

                if(parts.size >= 3){
                    val action = parts[0]
                    val fileName = parts[1]
                    val size = parts[2].toLongOrNull() ?: 0L

                    if(!isSafeFileName(fileName)){
                        println("[ServerManager] Rejected unsafe filename: $fileName")
                        return
                    }

                    val targetFile = File(folderPath, fileName)

                    when(action){
                        "UPLOAD" -> {
                            println("[ServerManager] Receiving file from linux: $fileName ($size bytes)")

                            // tell watcher to ignore this file
                            LitSyncState.filesBeingReceived.add(fileName)

                            // hidden tmp file, watcher skips it
                            val tmpFile = File(folderPath, ".$fileName${LitSyncState.TMP_SUFFIX}")

                            var totalRead = 0L
                            var transferComplete = false

                            try {
                                // stream raw file bytes directly to android hard drive
                                FileOutputStream(tmpFile).use{ fos ->
                                    val buffer = ByteArray(4096)
                                    var bytesRead: Int

                                    while(totalRead < size){
                                        // only read exactly what we need so we don't block forever
                                        val toRead = minOf(buffer.size.toLong(), size - totalRead).toInt()
                                        bytesRead = inputStream.read(buffer, 0, toRead)
                                        if(bytesRead == -1) break

                                        fos.write(buffer, 0, bytesRead)
                                        totalRead += bytesRead
                                    }

                                    transferComplete = totalRead >= size
                                }
                            } catch (e: Exception) {
                                // connection reset mid-transfer, treat as incomplete
                                println("[ServerManager] Transfer error: ${e.message}")
                                transferComplete = false
                            }

                            // atomic: tmp -> real name. watcher unlocks the file when it sees the rename
                            if(transferComplete && tmpFile.renameTo(targetFile)){
                                println("[ServerManager] Successfully saved linux push: $fileName")
                            } else {
                                // partial transfer: discard and unlock, real file never touched so no event will come
                                tmpFile.delete()
                                LitSyncState.filesBeingReceived.remove(fileName)
                                println("[ServerManager] Incomplete transfer, discarded: $fileName")
                            }
                        }

                        "DELETE" -> {
                            if(targetFile.exists()){
                                // tell watcher to ignore this file, watcher unlocks it when it sees the delete
                                LitSyncState.filesBeingReceived.add(fileName)

                                if(targetFile.delete()){
                                    println("[ServerManager] Deleted file via linux command: $fileName")
                                } else {
                                    LitSyncState.filesBeingReceived.remove(fileName)
                                }
                            }
                        }
                    }
                }
            }
        } catch (e: Exception){
            println("[ServerManager] Client handling failed: ${e.message}")
        }
    }
}