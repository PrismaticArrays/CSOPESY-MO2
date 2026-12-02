#include "FCFSScheduler.h"
#include "Executor.h"
#include <chrono>
#include <iostream>
#include <sstream>
#include <iomanip>

FCFSScheduler::FCFSScheduler(const Config& cfg, std::shared_ptr<MemoryManager> memory)
    : config(cfg), mem(memory) {
    cvWorkers = std::vector<std::condition_variable>(config.numCpu);
    coreAssignments = std::vector<std::shared_ptr<Process>>(config.numCpu, nullptr);
    coreBusy = std::vector<bool>(config.numCpu, false);
}

FCFSScheduler::~FCFSScheduler() {
    stop();
}

void FCFSScheduler::workerLoop(int coreId) {
    while (running) {
        std::shared_ptr<Process> proc = nullptr;
        {
            std::unique_lock<std::mutex> lock(queueMutex);
            cvWorkers[coreId].wait(lock, [this, coreId]() {
                return !running || (coreBusy[coreId] && coreAssignments[coreId] != nullptr);
            });

            if (!running) break;
            proc = coreAssignments[coreId];
        }

        if (proc) {
            bool killed = false;
            while (proc->currentLine < proc->totalLines && running) {
                if (!executeInstruction(proc, *mem, config, proc->flattenedInstructions[proc->currentLine], coreId)) {
                    killed = true;          // memory access violation -> do not advance, terminate
                    break;
                }
                proc->currentLine++;

                if (config.delayPerExec > 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(config.delayPerExec * 5));
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }

            bool finished = killed || proc->currentLine >= proc->totalLines;
            if (finished) mem->releaseProcess(proc);    // free its frames (before taking queueMutex)

            {
                std::unique_lock<std::mutex> lock(queueMutex);
                proc->state = killed ? ProcessState::TERMINATED : ProcessState::FINISHED;
                coreAssignments[coreId] = nullptr;
                coreBusy[coreId] = false;
                cvScheduler.notify_one();
            }
        }
    }
}

void FCFSScheduler::schedulerLoop() {
    while (running) {
        std::unique_lock<std::mutex> lock(queueMutex);
        cvScheduler.wait(lock, [this]() {
            return !running || !readyQueue.empty();
        });

        if (!running) break;

        for (int coreId = 0; coreId < config.numCpu; ++coreId) {
            if (!coreBusy[coreId] && !readyQueue.empty()) {
                auto proc = readyQueue.front();
                readyQueue.pop();

                proc->state = ProcessState::RUNNING;
                proc->assignedCore = coreId;
                coreAssignments[coreId] = proc;
                coreBusy[coreId] = true;

                cvWorkers[coreId].notify_one();
            }
        }
    }
}

void FCFSScheduler::start() {
    running = true;
    for (int i = 0; i < config.numCpu; ++i) {
        workerThreads.emplace_back(&FCFSScheduler::workerLoop, this, i);
    }
    schedulerThread = std::thread(&FCFSScheduler::schedulerLoop, this);
}

void FCFSScheduler::stop() {
    if (!running) return;
    running = false;
    cvScheduler.notify_all();
    for (auto& cv : cvWorkers) cv.notify_all();

    if (schedulerThread.joinable()) schedulerThread.join();
    for (auto& t : workerThreads) {
        if (t.joinable()) t.join();
    }
}

void FCFSScheduler::addProcess(std::shared_ptr<Process> proc) {
    std::unique_lock<std::mutex> lock(queueMutex);
    readyQueue.push(proc);
    cvScheduler.notify_one();
}

int FCFSScheduler::getUsedCoresCount() const {
    std::lock_guard<std::mutex> lock(queueMutex);   // coreBusy is written by worker/scheduler threads
    int count = 0;
    for (bool busy : coreBusy) {
        if (busy) count++;
    }
    return count;
}