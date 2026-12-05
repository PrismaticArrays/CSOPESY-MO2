#ifndef SCHEDULER_H
#define SCHEDULER_H

#include <memory>
#include <vector>
#include <deque>
#include <cstdint>
#include "Config.h"
#include "Process.h"
#include "MemoryManager.h"

// One class implements both FCFS and Round Robin (they differ only in the preemption rule), driven by a
// discrete CPU-tick clock. Every tick, every core either runs one cycle of its process or counts as idle.
// NOT thread-safe by itself; SystemEmulator calls it with its lock held.
class Scheduler {
public:
    Scheduler(const Config& cfg, MemoryManager& mm);

    void addProcess(const std::shared_ptr<Process>& p);
    void tick(uint64_t now);

    int      usedCores() const;
    size_t   readyCount() const { return ready.size(); }
    size_t   sleepingCount() const { return sleeping.size(); }
    uint64_t idleTicks()   const { return idle; }
    uint64_t activeTicks() const { return active; }

    const std::vector<std::shared_ptr<Process>>& coreSlots() const { return cores; }

private:
    enum class Result { OK, SLEEP, BLOCKED, VIOLATION };

    const Config&  cfg;
    MemoryManager& mm;
    std::vector<std::shared_ptr<Process>> cores;
    std::deque<std::shared_ptr<Process>>  ready;
    std::vector<std::shared_ptr<Process>> sleeping;
    uint64_t idle = 0, active = 0;

    Result execute(Process& p, int coreId, uint64_t now);
    void   dispatch(int coreId);
    void   finish(const std::shared_ptr<Process>& p, ProcessState st);
};

#endif
