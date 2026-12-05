#include "MemoryManager.h"
#include <algorithm>
#include <fstream>
#include <cstdio>

static const char* kBackingStoreFile = "csopesy-backing-store.txt";

MemoryManager::MemoryManager(const Config& cfg) {
    frameSize = cfg.memPerFrame;
    numFrames = cfg.maxOverallMem / frameSize;
    physicalMemory.assign((size_t)numFrames * frameSize, 0);
    frameTable.resize(numFrames);
    for (uint32_t i = 0; i < numFrames; ++i) freeFrames.push_back((int)i);
    lastFlush = std::chrono::steady_clock::now();
    flushBackingStore(true);                 // file exists (empty store) right after "initialize"
}

MemoryManager::~MemoryManager() { flushBackingStore(true); }

void MemoryManager::registerProcess(Process& p) {
    // The symbol table occupies the first 64 virtual bytes even when the configured
    // process allocation is smaller (e.g. the assessment's 8-byte allocation).
    // Keep enough virtual pages for that fixed metadata area; data-address checks
    // still use p.memSize, so this does not make out-of-range data accesses valid.
    const uint32_t virtualBytes = std::max(p.memSize, Process::kSymbolTableBytes);
    const uint32_t pages = virtualBytes / frameSize + (virtualBytes % frameSize != 0);
    p.pageTable.assign(pages, PageTableEntry());                   // demand paging: nothing loaded yet
}

void MemoryManager::releaseProcess(Process& p) {
    for (auto& pte : p.pageTable) {
        if (pte.valid) {
            frameTable[pte.frame].owner = nullptr;
            freeFrames.push_back(pte.frame);
            pte = PageTableEntry();
        }
    }
    auto it = backingStore.lower_bound(std::make_pair(p.id, 0u));
    bool erased = false;
    while (it != backingStore.end() && it->first.first == p.id) { it = backingStore.erase(it); erased = true; }
    if (erased) storeDirty = true;
}

int MemoryManager::selectVictim(const Process& requester, const uint32_t* pinned, int nPinned) const {
    int best = -1; uint64_t bestKey = UINT64_MAX;
    for (uint32_t f = 0; f < numFrames; ++f) {
        const FrameInfo& fi = frameTable[f];
        if (!fi.owner) continue;
        bool isPinned = false;
        if (fi.owner == &requester)
            for (int i = 0; i < nPinned; ++i) if (pinned[i] == fi.page) isPinned = true;
        if (isPinned) continue;                                   // never steal a page the current instruction needs
        uint64_t key = fi.owner->pageTable[fi.page].loadTime;     // FIFO
        if (key < bestKey) { bestKey = key; best = (int)f; }
    }
    return best;
}

void MemoryManager::evict(int frame) {
    FrameInfo& fi = frameTable[frame];
    PageTableEntry& v = fi.owner->pageTable[fi.page];
    const uint8_t* src = &physicalMemory[(size_t)frame * frameSize];

    Swapped s;
    s.procName = fi.owner->name;
    s.data.assign(src, src + frameSize);                           // page-out to backing store
    backingStore[std::make_pair(fi.owner->id, fi.page)] = std::move(s);
    storeDirty = true;

    v.valid = false; v.frame = -1;
    fi.owner = nullptr;
    ++pagesOut;
}

bool MemoryManager::pageIn(Process& p, uint32_t page, const uint32_t* pinned, int nPinned) {
    int frame;
    if (!freeFrames.empty()) { frame = freeFrames.front(); freeFrames.pop_front(); }
    else {
        frame = selectVictim(p, pinned, nPinned);
        if (frame < 0) return false;
        evict(frame);
    }

    uint8_t* dst = &physicalMemory[(size_t)frame * frameSize];
    auto it = backingStore.find(std::make_pair(p.id, page));
    if (it == backingStore.end()) std::fill(dst, dst + frameSize, 0);          // first touch: zero page
    else {
        std::copy(it->second.data.begin(), it->second.data.end(), dst);        // page-in from backing store
        backingStore.erase(it);
        storeDirty = true;
    }

    PageTableEntry& pte = p.pageTable[page];
    pte.frame = frame; pte.valid = true; pte.loadTime = ++clock;
    frameTable[frame].owner = &p;
    frameTable[frame].page  = page;
    ++pagesIn; ++p.pageFaults;
    return true;
}

int MemoryManager::ensureResident(Process& p, const uint32_t* pages, int n) {
    if (n < 0 || (uint32_t)n > numFrames) return -1;
    for (int i = 0; i < n; ++i)
        if (pages[i] >= p.pageTable.size()) return -1;

    int faults = 0;
    for (int i = 0; i < n; ++i) {
        if (!p.pageTable[pages[i]].valid) {
            if (!pageIn(p, pages[i], pages, n)) return -1;
            ++faults;
        }
    }
    return faults;
}

uint8_t* MemoryManager::bytePtr(const Process& p, uint32_t vaddr) const {
    const PageTableEntry& e = p.pageTable[vaddr / frameSize];
    return const_cast<uint8_t*>(&physicalMemory[(size_t)e.frame * frameSize + vaddr % frameSize]);
}

uint16_t MemoryManager::read16(const Process& p, uint32_t vaddr) const {
    return (uint16_t)(*bytePtr(p, vaddr) | (*bytePtr(p, vaddr + 1) << 8));
}

void MemoryManager::write16(const Process& p, uint32_t vaddr, uint16_t v) {
    *bytePtr(p, vaddr)     = (uint8_t)(v & 0xFF);
    *bytePtr(p, vaddr + 1) = (uint8_t)(v >> 8);
}

MemStats MemoryManager::stats() const {
    MemStats s;
    s.frameSize = frameSize; s.numFrames = numFrames;
    s.usedFrames = numFrames - (uint32_t)freeFrames.size();
    s.totalBytes = numFrames * frameSize;
    s.freeBytes  = (uint32_t)freeFrames.size() * frameSize;
    s.usedBytes  = s.totalBytes - s.freeBytes;
    s.pagesIn = pagesIn; s.pagesOut = pagesOut;
    return s;
}

// The backing store is a plain text file that can be opened at any time. It lists the pages that are
// currently swapped out. Writes are throttled (<= 1 per 100 ms) unless 'force' is set.
void MemoryManager::flushBackingStore(bool force) {
    if (!storeDirty) return;
    auto now = std::chrono::steady_clock::now();
    if (!force && now - lastFlush < std::chrono::milliseconds(100)) return;

    std::ofstream f(kBackingStoreFile, std::ios::trunc);
    if (!f.is_open()) return;
    f << "# CSOPESY backing store - pages currently swapped out of physical memory\n";
    f << "# page size: " << frameSize << " bytes | swapped pages: " << backingStore.size() << "\n";
    f << "# format: pid process page : bytes (hex, little-endian memory order)\n";
    static const char* hex = "0123456789ABCDEF";
    for (const auto& kv : backingStore) {
        const Swapped& s = kv.second;
        f << kv.first.first << " " << s.procName << " " << kv.first.second << " : ";
        bool zero = std::all_of(s.data.begin(), s.data.end(), [](uint8_t b) { return b == 0; });
        if (zero) f << "(zero-filled)";
        else for (uint8_t b : s.data) f << hex[b >> 4] << hex[b & 15];
        f << "\n";
    }
    storeDirty = false;
    lastFlush = now;
}
