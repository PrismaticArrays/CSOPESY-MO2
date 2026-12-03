#ifndef SYSTEMEMULATOR_H
#define SYSTEMEMULATOR_H

#include <memory>
#include <vector>
#include <string>
#include <unordered_map>
#include <mutex>
#include <thread>
#include <atomic>
#include <random>
#include "Config.h"
#include "Process.h"
#include "MemoryManager.h"
#include "Scheduler.h"

class SystemEmulator {
public:
    SystemEmulator() = default;
    ~SystemEmulator();

    bool initialize();
    bool isInitialized() const { return initialized; }
    void stop();

    // Validation helpers (the CLI prints the returned text on failure)
    static bool validProcessMem(unsigned long long v) { return isValidMemSize(v); }

    // screen -s / screen -c.  'program' empty => random instructions (min-ins..max-ins).
    // Returns nullptr and sets err ("Process X already exists.", "invalid command", ...) on failure.
    std::shared_ptr<Process> createProcess(const std::string& name, uint32_t memSize,
                                           const std::string& program, bool hasProgram, std::string& err);

    void startSchedulerGenerator();
    void stopSchedulerGenerator();

    // screen -r: returns nullptr and fills msg when the process cannot be attached.
    std::shared_ptr<Process> attach(const std::string& name, std::string& msg);

    std::string processScreenText(const std::shared_ptr<Process>& p);   // body of the per-process screen
    std::string getScreenListOutput();                                  // screen -ls
    std::string processSmi();                                           // process-smi (summary)
    std::string vmstat();                                               // vmstat (detailed)
    bool        generateReportUtil(std::string& path);

private:
    Config config;
    bool   initialized = false;

    std::unique_ptr<MemoryManager> mm;
    std::unique_ptr<Scheduler>     sched;
    std::vector<std::shared_ptr<Process>> allProcesses;
    std::unordered_map<std::string, std::shared_ptr<Process>> byName;
    std::mutex lock;                       // guards EVERYTHING above (tick thread vs. CLI thread)

    std::thread clockThread;
    std::atomic<bool> running{false};
    bool generatorActive = false;
    uint64_t tickCount = 0;
    int nextPid = 1;
    int nextBatchNum = 1;
    std::mt19937_64 rng{std::random_device{}()};

    void clockLoop();
    void tickOnce();                       // lock held
    std::shared_ptr<Process> makeProcess(const std::string& name, uint32_t mem);   // lock held
    uint32_t pickProcessMemSize();         // lock held
    std::string listLocked();
};

#endif
