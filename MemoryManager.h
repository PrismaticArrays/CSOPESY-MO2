#ifndef MEMORYMANAGER_H
#define MEMORYMANAGER_H

#include <vector>
#include <deque>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <cstdint>
#include "config.h"
#include "Process.h"

// Accumulates the outcome of ONE instruction (it may touch several pages).
struct MemAccessResult {
    bool     violation = false;
    uint32_t badAddr = 0;
    int      pageIns = 0;      // page faults serviced
    int      pageOuts = 0;     // dirty pages written back to the backing store
};

struct MemStats {
    uint32_t totalBytes = 0, usedBytes = 0, freeBytes = 0;
    uint64_t pagesIn = 0, pagesOut = 0;
};

class MemoryManager {
public:
    explicit MemoryManager(const Config& cfg);

    uint32_t pickProcessMemSize();                              // random power of 2 in [min, max]
    void registerProcess(const std::shared_ptr<Process>& p);    // builds the page table, loads NOTHING
    void releaseProcess(const std::shared_ptr<Process>& p);     // frees frames + backing-store pages

    // Both return false on an access violation (acc.violation is set).
    bool read (Process& p, uint32_t addr, uint16_t& out, MemAccessResult& acc);
    bool write(Process& p, uint32_t addr, uint16_t value, MemAccessResult& acc);

    MemStats stats() const;
    uint32_t residentBytes(const Process& p) const;

private:
    struct FrameInfo { Process* owner = nullptr; uint32_t page = 0; };
    struct StoredPage { std::string procName; std::vector<uint8_t> data; };

    Config cfg;
    uint32_t frameSize, numFrames;

    mutable std::mutex memMutex;
    std::vector<uint8_t> physicalMemory;                        // numFrames * frameSize bytes
    std::vector<FrameInfo> frameTable;
    std::deque<int> freeFrames;
    std::map<std::pair<int, uint32_t>, StoredPage> backingStore; // (pid, page) -> contents
    uint64_t clock = 0, pagesIn = 0, pagesOut = 0;

    uint8_t* locate(Process& p, uint32_t vaddr, bool isWrite, MemAccessResult& acc);
    void pageIn(Process& p, uint32_t page, MemAccessResult& acc);
    int  selectVictim();                                        // FIFO
    void evict(int frame, MemAccessResult& acc);
    void flushBackingStore();                                   // rewrites csopesy-backing-store.txt
};

#endif // MEMORYMANAGER_H
