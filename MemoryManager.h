#ifndef MEMORYMANAGER_H
#define MEMORYMANAGER_H

#include <vector>
#include <deque>
#include <map>
#include <string>
#include <chrono>
#include <cstdint>
#include "Config.h"
#include "Process.h"

struct MemStats {
    uint32_t totalBytes = 0, usedBytes = 0, freeBytes = 0;
    uint32_t numFrames = 0, usedFrames = 0, frameSize = 0;
    uint64_t pagesIn = 0, pagesOut = 0;
};

// Demand-paging memory manager with FIFO page replacement.
//  * Physical memory = numFrames * frameSize bytes, all free at startup.
//  * Nothing is loaded when a process is created; a page is brought in on its first reference (page fault).
//  * Evicted pages go to the backing store, which is mirrored to "csopesy-backing-store.txt".
// NOT internally synchronized: callers (SystemEmulator) serialize access with one lock.
class MemoryManager {
public:
    explicit MemoryManager(const Config& cfg);
    ~MemoryManager();

    void registerProcess(Process& p);       // builds the (empty) page table
    void releaseProcess(Process& p);        // frees frames + backing-store slots of a finished process

    // Make every page in pages[0..n) resident (page-faulting as needed). Returns the number of page-ins.
    int ensureResident(Process& p, const uint32_t* pages, int n);

    // Byte/word access. The page(s) MUST already be resident (see ensureResident).
    uint16_t read16 (const Process& p, uint32_t vaddr) const;
    void     write16(const Process& p, uint32_t vaddr, uint16_t v);

    MemStats stats() const;
    size_t   swappedPages() const { return backingStore.size(); }
    uint32_t frameBytes() const { return frameSize; }
    uint32_t totalBytes() const { return numFrames * frameSize; }
    uint32_t residentBytes(const Process& p) const { return (uint32_t)p.residentPages() * frameSize; }

    void flushBackingStore(bool force = false);

private:
    struct FrameInfo { Process* owner = nullptr; uint32_t page = 0; };
    struct Swapped   { std::string procName; std::vector<uint8_t> data; };

    uint32_t frameSize, numFrames;
    std::vector<uint8_t>   physicalMemory;
    std::vector<FrameInfo> frameTable;
    std::deque<int>        freeFrames;
    std::map<std::pair<int, uint32_t>, Swapped> backingStore;   // (pid,page) -> page image
    uint64_t clock = 0, pagesIn = 0, pagesOut = 0;
    bool     storeDirty = true;
    std::chrono::steady_clock::time_point lastFlush;

    uint8_t* bytePtr(const Process& p, uint32_t vaddr) const;
    bool pageIn(Process& p, uint32_t page, const uint32_t* pinned, int nPinned);
    int  selectVictim(const Process& requester, const uint32_t* pinned, int nPinned) const;
    void evict(int frame);
};

#endif
