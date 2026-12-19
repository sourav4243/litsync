package com.sourav.litsync

import kotlinx.coroutines.flow.MutableStateFlow
import java.util.Collections

// a global singleton object that both ui and background service can see
object LitSyncState {
    // incoming files are written as ".<name>.litsync-tmp" first, watcher must skip them
    const val TMP_SUFFIX = ".litsync-tmp"

    val folderPath = MutableStateFlow("Initializing...")
    val serverAddress = MutableStateFlow("Searching for Linux Server...")

    // list to keep track of files currently being downloaded so watcher ignore them
    val filesBeingReceived: MutableSet<String> = Collections.synchronizedSet(mutableSetOf())

    // number of uploads running right now (a single true/false flag breaks when files sync in parallel)
    val activeTransfers = java.util.concurrent.atomic.AtomicInteger(0)
}