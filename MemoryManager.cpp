#include "MemoryManager.h"
#include <algorithm>
#include <cstdlib>

MemoryManager::MemoryManager(const Config& c) : cfg(c) {
    frameSize = cfg.mem_per_frame;
    numFrames = cfg.max_overall_mem / frameSize;          // 16384/256 = 64
    physicalMemory.assign(numFrames * frameSize, 0);
    frameTable.resize(numFrames);
    for (uint32_t i = 0; i < numFrames; ++i) freeFrames.push_back((int)i);
}

uint32_t MemoryManager::pickProcessMemSize() {
    std::vector<uint32_t> options;
    for (uint32_t s = 1; s <= cfg.max_mem_per_proc; s <<= 1)
        if (s >= cfg.min_mem_per_proc && s % frameSize == 0) options.push_back(s);
    if (options.empty()) return cfg.min_mem_per_proc;
    return options[rand() % options.size()];
}

void MemoryManager::registerProcess(const std::shared_ptr<Process>& p) {
    std::lock_guard<std::mutex> lk(memMutex);
    p->pageTable.assign(p->memSize / frameSize, PageTableEntry());
    // DEMAND paging: nothing is loaded here.
}

void MemoryManager::releaseProcess(const std::shared_ptr<Process>& p) {
    std::lock_guard<std::mutex> lk(memMutex);
    for (auto& pte : p->pageTable) {
        if (pte.valid) {
            frameTable[pte.frame].owner = nullptr;
            freeFrames.push_back(pte.frame);
            pte = PageTableEntry();
        }
    }
    auto it = backingStore.lower_bound(std::make_pair(p->id, 0u));
    while (it != backingStore.end() && it->first.first == p->id)
        it = backingStore.erase(it);
}

// ---- translation (section 4 of the pseudocode) ----
uint8_t* MemoryManager::locate(Process& p, uint32_t vaddr, bool isWrite, MemAccessResult& res) {
    uint32_t page = vaddr / frameSize, off = vaddr % frameSize;
    if (vaddr >= p.memSize) { res.violation = true; return nullptr; }

    PageTableEntry& pte = p.pageTable[page];
    if (!pte.valid) pageIn(p, page, res);                 // PAGE FAULT

    ++clock;
    pte.referenced = true;
    pte.lastUsed   = clock;
    if (isWrite) pte.dirty = true;
    return &physicalMemory[pte.frame * frameSize + off];
}

// ---- fault handler (section 5) ----
void MemoryManager::pageIn(Process& p, uint32_t page, MemAccessResult& res) {
    int frame;
    if (!freeFrames.empty()) { frame = freeFrames.front(); freeFrames.pop_front(); }
    else                     { frame = selectVictim();      evict(frame, res); }

    uint8_t* dst = &physicalMemory[frame * frameSize];
    auto it = backingStore.find(std::make_pair(p.id, page));
    if (it == backingStore.end()) std::fill(dst, dst + frameSize, 0);   // first touch: zero page
    else std::copy(it->second.begin(), it->second.end(), dst);

    PageTableEntry& pte = p.pageTable[page];
    pte.frame = frame; pte.valid = true; pte.dirty = false;
    pte.referenced = true; pte.loadTime = ++clock; pte.lastUsed = clock;

    frameTable[frame].owner = &p;
    frameTable[frame].page  = page;

    ++pagesIn; ++p.pageFaults; ++res.pageIns;
}

// ---- replacement (section 6) ----
int MemoryManager::selectVictim() {
    bool lru = (cfg.replacementPolicy == "lru");
    int best = -1; uint64_t bestKey = UINT64_MAX;
    for (uint32_t f = 0; f < numFrames; ++f) {
        if (!frameTable[f].owner) continue;
        const PageTableEntry& e = frameTable[f].owner->pageTable[frameTable[f].page];
        uint64_t key = lru ? e.lastUsed : e.loadTime;     // FIFO vs LRU
        if (key < bestKey) { bestKey = key; best = (int)f; }
    }
    return best;
}

void MemoryManager::evict(int frame, MemAccessResult& res) {
    FrameInfo& fi = frameTable[frame];
    PageTableEntry& v = fi.owner->pageTable[fi.page];
    if (v.dirty) {
        uint8_t* src = &physicalMemory[frame * frameSize];
        backingStore[std::make_pair(fi.owner->id, fi.page)].assign(src, src + frameSize);
        ++pagesOut; ++res.pageOuts;
    }
    v.valid = false; v.frame = -1; v.dirty = false; v.referenced = false;
    fi.owner = nullptr;
}

// ---- public access: 2 bytes, byte-by-byte so a value can straddle a page boundary ----
MemAccessResult MemoryManager::read(Process& p, uint32_t addr, uint16_t& out) {
    std::lock_guard<std::mutex> lk(memMutex);
    MemAccessResult res;
    uint8_t* lo = locate(p, addr,     false, res); if (res.violation) return res;
    uint8_t  b0 = *lo;
    uint8_t* hi = locate(p, addr + 1, false, res); if (res.violation) return res;
    out = (uint16_t)(b0 | (*hi << 8));
    return res;
}

MemAccessResult MemoryManager::write(Process& p, uint32_t addr, uint16_t v) {
    std::lock_guard<std::mutex> lk(memMutex);
    MemAccessResult res;
    uint8_t* lo = locate(p, addr,     true, res); if (res.violation) return res;
    *lo = (uint8_t)(v & 0xFF);
    uint8_t* hi = locate(p, addr + 1, true, res); if (res.violation) return res;
    *hi = (uint8_t)(v >> 8);
    return res;
}

MemStats MemoryManager::stats() const {
    std::lock_guard<std::mutex> lk(memMutex);
    MemStats s;
    s.totalBytes = numFrames * frameSize;
    s.freeBytes  = (uint32_t)freeFrames.size() * frameSize;
    s.usedBytes  = s.totalBytes - s.freeBytes;
    s.pagesIn = pagesIn; s.pagesOut = pagesOut;
    return s;
}