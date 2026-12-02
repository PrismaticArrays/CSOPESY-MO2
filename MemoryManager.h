#ifndef MEMORYMANAGER_H
#define MEMORYMANAGER_H

#include <vector>
#include <deque>
#include <map>
#include <mutex>
#include <memory>
#include <cstdint>
#include "Config.h"
#include "Process.h"

struct MemAccessResult {
    bool violation = false;
    int  pageIns   = 0;     // faults serviced during this access
    int  pageOuts  = 0;     // dirty pages written back
};

struct MemStats {
    uint32_t totalBytes, usedBytes, freeBytes;
    uint64_t pagesIn, pagesOut;
};

class MemoryManager {
public:
    explicit MemoryManager(const Config& cfg);

    uint32_t pickProcessMemSize();                       // random power of 2 in range
    void registerProcess(const std::shared_ptr<Process>& p);
    void releaseProcess(const std::shared_ptr<Process>& p);

    MemAccessResult read (Process& p, uint32_t addr, uint16_t& out);
    MemAccessResult write(Process& p, uint32_t addr, uint16_t value);

    MemStats stats() const;

private:
    struct FrameInfo { Process* owner = nullptr; uint32_t page = 0; };

    Config cfg;
    uint32_t frameSize, numFrames;

    mutable std::mutex memMutex;
    std::vector<uint8_t> physicalMemory;                 // numFrames * frameSize bytes
    std::vector<FrameInfo> frameTable;
    std::deque<int> freeFrames;
    std::map<std::pair<int,uint32_t>, std::vector<uint8_t>> backingStore; // (pid,page)->bytes
    uint64_t clock = 0, pagesIn = 0, pagesOut = 0;

    uint8_t* locate(Process& p, uint32_t vaddr, bool isWrite, MemAccessResult& res);
    void pageIn(Process& p, uint32_t page, MemAccessResult& res);
    int  selectVictim();
    void evict(int frame, MemAccessResult& res);
};

#endif