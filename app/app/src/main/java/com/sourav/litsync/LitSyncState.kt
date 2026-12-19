package com.sourav.litsync

import kotlinx.coroutines.flow.MutableStateFlow
import java.util.Collections

// a global singleton object that both ui and background service can see
object LitSyncState {
    // incoming files are written as ".<name>.litsync-tmp" first, watcher must skip them
    const val TMP_SUFFIX = ".litsync-tmp"

    // temp files made by editors, browsers and android while they are still working on a file.
    // the real file shows up with its final name when they are done, so these never need syncing.
    // keep this list same as isJunkFile() in daemon sync_manager.hpp
    fun isJunkFile(name: String): Boolean {
        if (name == "4913") return true                                          // vim write test file
        if (name.endsWith("~")) return true                                      // backup files
        if (name.endsWith(".swp") || name.endsWith(".swo") || name.endsWith(".swx")) return true  // vim swap
        if (name.startsWith(".goutputstream-")) return true                      // gnome apps
        if (name.startsWith(".~lock.")) return true                              // libreoffice lock
        if (name.endsWith(".crdownload") || name.endsWith(".part")) return true  // chrome / firefox downloads
        if (name.startsWith(".pending-") || name.startsWith(".trashed-")) return true  // android media store
        return false
    }

    val folderPath = MutableStateFlow("Initializing...")
    val serverAddress = MutableStateFlow("Searching for Linux Server...")

    // list to keep track of files currently being downloaded so watcher ignore them
    val filesBeingReceived: MutableSet<String> = Collections.synchronizedSet(mutableSetOf())

    // number of uploads running right now (a single true/false flag breaks when files sync in parallel)
    val activeTransfers = java.util.concurrent.atomic.AtomicInteger(0)
}