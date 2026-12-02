#include "SystemEmulator.h"
#include "FCFSScheduler.h"
#include "RoundRobinScheduler.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <chrono>
#include <iomanip>
#include <cstdlib>

SystemEmulator::~SystemEmulator() {
    stop();
}

bool SystemEmulator::initialize() {
    if (initialized) {
        std::cout << "ERROR: System already initialized.\n";
        return false;
    }
    if (!config.load("config.txt")) {
        std::cout << "System failed to initialize.\n";
        return false;
    }

    // The memory manager must exist before the schedulers (they hold a pointer to it).
    memory = std::make_shared<MemoryManager>(config);

    if (config.scheduler == SchedulerAlgorithm::FCFS) {
        scheduler = std::unique_ptr<Scheduler>(new FCFSScheduler(config, memory));
    } else {
        scheduler = std::unique_ptr<Scheduler>(new RoundRobinScheduler(config, memory));
    }

    running = true;
    scheduler->start();
    generatorThread = std::thread(&SystemEmulator::generatorLoop, this);
    tickThread = std::thread(&SystemEmulator::tickLoop, this);

    initialized = true;
    return true;
}

bool SystemEmulator::isInitialized() const {
    return initialized;
}

void SystemEmulator::stop() {
    if (!running) return;
    running = false;
    generatorActive = false;

    if (generatorThread.joinable()) generatorThread.join();
    if (tickThread.joinable()) tickThread.join();
    if (scheduler) scheduler->stop();
}

void SystemEmulator::generatorLoop() {
    while (running) {
        // Sleep in seconds according to config.batchProcessFreq (1 tick = 1 second)
        std::this_thread::sleep_for(std::chrono::seconds(config.batchProcessFreq));
        if (!generatorActive) continue;

        std::stringstream ss;
        ss << "p" << std::setw(2) << std::setfill('0') << autoNameCounter++;
        createProcess(ss.str());
    }
}

// Idle/active tick accounting: every 5 ms, each core counts as active (busy) or idle.
void SystemEmulator::tickLoop() {
    while (running) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        int used = scheduler ? scheduler->getUsedCoresCount() : 0;
        if (used < 0) used = 0;
        if (used > config.numCpu) used = config.numCpu;
        activeTicks += used;
        idleTicks += config.numCpu - used;
    }
}

// Caller must hold systemMutex.
std::shared_ptr<Process> SystemEmulator::addProcessLocked(const std::string& name, uint32_t memSize,
                                                          const std::vector<Instruction>& insts) {
    auto proc = std::make_shared<Process>(processIdCounter++, name, insts);
    proc->memSize = memSize;
    memory->registerProcess(proc);      // page table only: NO frames are allocated (demand paging)
    allProcesses.push_back(proc);
    if (scheduler) scheduler->addProcess(proc);
    return proc;
}

void SystemEmulator::createProcess(const std::string& name, uint32_t memSize) {
    std::unique_lock<std::mutex> lock(systemMutex);
    if (memSize == 0) memSize = memory->pickProcessMemSize();

    int insCount = config.minIns;
    if (config.maxIns > config.minIns) {
        insCount += (rand() % (config.maxIns - config.minIns + 1));
    }
    auto insts = generateRandomInstructions(insCount, name, memSize, config.mem_per_frame);
    addProcessLocked(name, memSize, insts);
}

void SystemEmulator::createProcessWithInstructions(const std::string& name, uint32_t memSize,
                                                   const std::vector<Instruction>& insts) {
    std::unique_lock<std::mutex> lock(systemMutex);
    addProcessLocked(name, memSize, insts);
}

void SystemEmulator::startSchedulerGenerator() {
    generatorActive = true;
}

void SystemEmulator::stopSchedulerGenerator() {
    generatorActive = false;
}

std::shared_ptr<Process> SystemEmulator::findProcess(const std::string& name) {
    std::lock_guard<std::mutex> lock(systemMutex);
    for (const auto& proc : allProcesses) {
        if (proc->name == name) return proc;
    }
    return nullptr;
}

std::string SystemEmulator::getScreenListOutput() {
    std::lock_guard<std::mutex> lock(systemMutex);
    std::stringstream ss;

    int usedCores = scheduler ? scheduler->getUsedCoresCount() : 0;
    int availableCores = config.numCpu - usedCores;
    double utilization = (config.numCpu > 0) ? ((double)usedCores / config.numCpu) * 100.0 : 0.0;

    ss << "CPU utilization: " << (int)utilization << "%\n";
    ss << "Cores used: " << usedCores << "\n";
    ss << "Cores available: " << availableCores << "\n\n";
    ss << "--------------------------------------------------\n";
    ss << "Running processes:\n";

    for (const auto& proc : allProcesses) {
        if (proc->state == ProcessState::RUNNING) {
            ss << std::left << std::setw(12) << proc->name
               << "(" << proc->creationTime << ")    "
               << "Core: " << proc->assignedCore << "    "
               << proc->currentLine << " / " << proc->totalLines << "\n";
        }
    }

    ss << "\nFinished processes:\n";
    for (const auto& proc : allProcesses) {
        if (proc->state == ProcessState::FINISHED) {
            ss << std::left << std::setw(12) << proc->name
               << "(" << proc->creationTime << ")    "
               << "Finished    "
               << proc->currentLine << " / " << proc->totalLines << "\n";
        }
    }

    bool anyTerminated = false;
    for (const auto& proc : allProcesses)
        if (proc->state == ProcessState::TERMINATED) { anyTerminated = true; break; }
    if (anyTerminated) {
        ss << "\nTerminated processes (memory access violation):\n";
        for (const auto& proc : allProcesses) {
            if (proc->state == ProcessState::TERMINATED) {
                ss << std::left << std::setw(12) << proc->name
                   << "(" << proc->creationTime << ")    "
                   << "Terminated  " << proc->currentLine << " / " << proc->totalLines
                   << "    at " << proc->violationTime << " 0x" << std::hex << std::uppercase
                   << proc->violationAddr << std::dec << "\n";
            }
        }
    }
    ss << "--------------------------------------------------\n";
    return ss.str();
}

std::string SystemEmulator::getProcessSmi() {
    std::lock_guard<std::mutex> lock(systemMutex);
    MemStats m = memory->stats();
    int used = scheduler ? scheduler->getUsedCoresCount() : 0;
    int cpuUtil = config.numCpu > 0 ? (used * 100 / config.numCpu) : 0;
    int memUtil = m.totalBytes > 0 ? (int)((uint64_t)m.usedBytes * 100 / m.totalBytes) : 0;

    std::stringstream ss;
    ss << "--------------------------------------------\n"
       << "| PROCESS-SMI V01.00 Driver Version: 01.00 |\n"
       << "--------------------------------------------\n"
       << "CPU-Util: " << cpuUtil << "%\n"
       << "Memory Usage: " << m.usedBytes << "B / " << m.totalBytes << "B\n"
       << "Memory Util: " << memUtil << "%\n\n"
       << "============================================\n"
       << "Running processes and memory usage:\n"
       << "--------------------------------------------\n";
    for (const auto& p : allProcesses) {
        if (p->state == ProcessState::FINISHED || p->state == ProcessState::TERMINATED) continue;
        uint32_t r = memory->residentBytes(*p);
        if (r > 0) ss << std::left << std::setw(14) << p->name << r << "B\n";
    }
    ss << "--------------------------------------------\n";
    return ss.str();
}

std::string SystemEmulator::getVmStat() {
    std::lock_guard<std::mutex> lock(systemMutex);
    MemStats m = memory->stats();
    int active = 0, inactive = 0;
    for (const auto& p : allProcesses) {
        if (p->state == ProcessState::FINISHED || p->state == ProcessState::TERMINATED) ++inactive;
        else ++active;
    }
    uint64_t a = activeTicks, i = idleTicks;

    std::stringstream ss;
    ss << std::setw(12) << m.totalBytes << " B total memory\n"
       << std::setw(12) << m.usedBytes  << " B used memory\n"
       << std::setw(12) << m.freeBytes  << " B free memory\n"
       << std::setw(12) << active       << " active processes\n"
       << std::setw(12) << inactive     << " inactive processes\n"
       << std::setw(12) << i            << " idle cpu ticks\n"
       << std::setw(12) << a            << " active cpu ticks\n"
       << std::setw(12) << (a + i)      << " total cpu ticks\n"
       << std::setw(12) << m.pagesIn    << " pages paged in\n"
       << std::setw(12) << m.pagesOut   << " pages paged out\n";
    return ss.str();
}

void SystemEmulator::generateReportUtil() {
    std::ofstream report("csopesy-log.txt");
    if (report.is_open()) {
        report << "CSOPESY Utilization Report\n";
        report << getScreenListOutput();
        report.close();
        std::cout << "Report generated at C:/csopesy-log.txt!\n";
    } else {
        std::cout << "Failed to generate report file.\n";
    }
}
