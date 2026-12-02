#ifndef ROUNDROBINSCHEDULER_H
#define ROUNDROBINSCHEDULER_H

#include "Scheduler.h"
#include "MemoryManager.h"
#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>

class RoundRobinScheduler : public Scheduler {
private:
    Config config;
    std::shared_ptr<MemoryManager> mem;
    std::vector<std::thread> workerThreads;
    std::thread schedulerThread;

    std::queue<std::shared_ptr<Process>> readyQueue;
    std::vector<std::shared_ptr<Process>> coreAssignments;
    std::vector<bool> coreBusy;

    mutable std::mutex queueMutex;
    std::condition_variable cvScheduler;
    std::vector<std::condition_variable> cvWorkers;

    std::atomic<bool> running{false};

    void workerLoop(int coreId);
    void schedulerLoop();

public:
    RoundRobinScheduler(const Config& cfg, std::shared_ptr<MemoryManager> memory);
    ~RoundRobinScheduler() override;

    void start() override;
    void stop() override;
    void addProcess(std::shared_ptr<Process> proc) override;
    int getUsedCoresCount() const override;
};

#endif
