#include "MemoryManager.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <climits>

MemoryManager::MemoryManager(const Config& c) : cfg(c) {
    frameSize = cfg.mem_per_frame;
    numFrames = cfg.max_overall_mem / frameSize;
    physicalMemory.assign(static_cast<size_t>(numFrames) * frameSize, 0);
    frameTable.resize(numFrames);
    for (uint32_t i = 0; i < numFrames; ++i) freeFrames.push_back(static_cast<int>(i));
    flushBackingStore();    // create the (empty) file right away so it can be opened any time
}

uint32_t MemoryManager::pickProcessMemSize() {
    std::vector<uint32_t> options;
    for (uint32_t s = 64; s <= 65536; s <<= 1)
        if (s >= cfg.min_mem_per_proc && s <= cfg.max_mem_per_proc) options.push_back(s);
    if (options.empty()) return cfg.min_mem_per_proc;
    return options[rand() % options.size()];
}

void MemoryManager::registerProcess(const std::shared_ptr<Process>& p) {
    std::lock_guard<std::mutex> lk(memMutex);
    // ceil(memSize / frameSize) pages. DEMAND paging: no frame is allocated here.
    p->pageTable.assign((p->memSize + frameSize - 1) / frameSize, PageTableEntry());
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
    bool changed = false;
    auto it = backingStore.lower_bound(std::make_pair(p->id, 0u));
    while (it != backingStore.end() && it->first.first == p->id) {
        it = backingStore.erase(it);
        changed = true;
    }
    if (changed) flushBackingStore();
}

// ---- address translation: returns a pointer to the byte, paging it in if needed ----
uint8_t* MemoryManager::locate(Process& p, uint32_t vaddr, bool isWrite, MemAccessResult& acc) {
    uint32_t page = vaddr / frameSize, off = vaddr % frameSize;
    PageTableEntry& pte = p.pageTable[page];
    if (!pte.valid) pageIn(p, page, acc);               // PAGE FAULT
    if (isWrite) pte.dirty = true;
    return &physicalMemory[static_cast<size_t>(pte.frame) * frameSize + off];
}

// ---- page fault handler ----
void MemoryManager::pageIn(Process& p, uint32_t page, MemAccessResult& acc) {
    int frame;
    if (!freeFrames.empty()) {
        frame = freeFrames.front();
        freeFrames.pop_front();
    } else {
        frame = selectVictim();
        evict(frame, acc);
    }

    uint8_t* dst = &physicalMemory[static_cast<size_t>(frame) * frameSize];
    auto it = backingStore.find(std::make_pair(p.id, page));
    if (it == backingStore.end()) std::fill(dst, dst + frameSize, 0);   // never written: zero page
    else std::copy(it->second.data.begin(), it->second.data.end(), dst);

    PageTableEntry& pte = p.pageTable[page];
    pte.frame = frame;
    pte.valid = true;
    pte.dirty = false;
    pte.loadTime = ++clock;

    frameTable[frame].owner = &p;
    frameTable[frame].page = page;

    ++pagesIn;
    ++p.pageFaults;
    ++acc.pageIns;
}

// ---- FIFO replacement: the frame whose page was loaded longest ago ----
int MemoryManager::selectVictim() {
    int best = -1;
    uint64_t oldest = ULLONG_MAX;
    for (uint32_t f = 0; f < numFrames; ++f) {
        if (!frameTable[f].owner) continue;
        uint64_t t = frameTable[f].owner->pageTable[frameTable[f].page].loadTime;
        if (t < oldest) { oldest = t; best = static_cast<int>(f); }
    }
    return best;
}

void MemoryManager::evict(int frame, MemAccessResult& acc) {
    FrameInfo& fi = frameTable[frame];
    PageTableEntry& v = fi.owner->pageTable[fi.page];
    if (v.dirty) {                                      // only modified pages are written back
        uint8_t* src = &physicalMemory[static_cast<size_t>(frame) * frameSize];
        StoredPage& sp = backingStore[std::make_pair(fi.owner->id, fi.page)];
        sp.procName = fi.owner->name;
        sp.data.assign(src, src + frameSize);
        ++pagesOut;
        ++acc.pageOuts;
        flushBackingStore();
    }
    v.valid = false;
    v.frame = -1;
    v.dirty = false;
    fi.owner = nullptr;
}

// ---- public access: a uint16 is 2 bytes; each byte is handled immediately so that a
// ---- value straddling a page boundary stays correct even if the 2nd fault evicts the 1st page.
bool MemoryManager::read(Process& p, uint32_t addr, uint16_t& out, MemAccessResult& acc) {
    std::lock_guard<std::mutex> lk(memMutex);
    if (static_cast<uint64_t>(addr) + 2 > p.memSize) {
        acc.violation = true;
        acc.badAddr = addr;
        return false;
    }
    uint8_t b0 = *locate(p, addr, false, acc);
    uint8_t b1 = *locate(p, addr + 1, false, acc);
    out = static_cast<uint16_t>(b0 | (b1 << 8));
    return true;
}

bool MemoryManager::write(Process& p, uint32_t addr, uint16_t v, MemAccessResult& acc) {
    std::lock_guard<std::mutex> lk(memMutex);
    if (static_cast<uint64_t>(addr) + 2 > p.memSize) {
        acc.violation = true;
        acc.badAddr = addr;
        return false;
    }
    *locate(p, addr, true, acc) = static_cast<uint8_t>(v & 0xFF);
    *locate(p, addr + 1, true, acc) = static_cast<uint8_t>(v >> 8);
    return true;
}

MemStats MemoryManager::stats() const {
    std::lock_guard<std::mutex> lk(memMutex);
    MemStats s;
    s.totalBytes = numFrames * frameSize;
    s.freeBytes = static_cast<uint32_t>(freeFrames.size()) * frameSize;
    s.usedBytes = s.totalBytes - s.freeBytes;
    s.pagesIn = pagesIn;
    s.pagesOut = pagesOut;
    return s;
}

uint32_t MemoryManager::residentBytes(const Process& p) const {
    std::lock_guard<std::mutex> lk(memMutex);
    uint32_t n = 0;
    for (const auto& pte : p.pageTable) if (pte.valid) ++n;
    return n * frameSize;
}

// Called with memMutex held (or from the constructor).
void MemoryManager::flushBackingStore() {
    std::ofstream f("csopesy-backing-store.txt", std::ios::trunc);
    f << "# CSOPESY backing store | page size = " << frameSize << " bytes\n";
    f << "# one line per paged-out page; non-zero uint16 words shown as offset=value\n";
    for (const auto& kv : backingStore) {
        f << "pid=" << kv.first.first << " name=" << kv.second.procName
          << " page=" << kv.first.second << " :";
        const std::vector<uint8_t>& d = kv.second.data;
        for (size_t i = 0; i + 1 < d.size(); i += 2) {
            uint16_t w = static_cast<uint16_t>(d[i] | (d[i + 1] << 8));
            if (w) f << " 0x" << std::hex << i << std::dec << "=" << w;
        }
        f << "\n";
    }
}
