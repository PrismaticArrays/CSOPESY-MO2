#ifndef SYSTEMEMULATOR_H
#define SYSTEMEMULATOR_H

#include <memory>
#include <vector>
#include <string>
#include <mutex>
#include <thread>
#include <atomic>
#include "config.h"
#include "Process.h"
#include "Scheduler.h"
#include "MemoryManager.h"

class SystemEmulator {
private:
    Config config;
    bool initialized = false;

    std::shared_ptr<MemoryManager> memory;
    std::unique_ptr<Scheduler> scheduler;
    std::vector<std::shared_ptr<Process>> allProcesses;
    std::mutex systemMutex;

    std::thread generatorThread;
    std::thread tickThread;
    std::atomic<bool> generatorActive{false};
    std::atomic<bool> running{false};

    // CPU tick accounting for vmstat (sampled every 5 ms across all cores)
    std::atomic<uint64_t> activeTicks{0};
    std::atomic<uint64_t> idleTicks{0};

    int processIdCounter = 1;
    int autoNameCounter = 1;

    void generatorLoop();
    void tickLoop();
    std::shared_ptr<Process> addProcessLocked(const std::string& name, uint32_t memSize,
                                              const std::vector<Instruction>& insts);

public:
    SystemEmulator() = default;
    ~SystemEmulator();

    bool initialize();
    bool isInitialized() const;
    void stop();

    // memSize == 0 -> random size from config. Instructions are randomly generated.
    void createProcess(const std::string& name, uint32_t memSize = 0);
    // "screen -c": user-supplied instructions
    void createProcessWithInstructions(const std::string& name, uint32_t memSize,
                                       const std::vector<Instruction>& insts);
    void startSchedulerGenerator();
    void stopSchedulerGenerator();

    std::shared_ptr<Process> findProcess(const std::string& name);
    std::string getScreenListOutput();
    std::string getProcessSmi();
    std::string getVmStat();
    void generateReportUtil();
};

#endif // SYSTEMEMULATOR_H
