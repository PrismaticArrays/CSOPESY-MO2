#include "SystemEmulator.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <chrono>

SystemEmulator::~SystemEmulator() { stop(); }

bool SystemEmulator::initialize() {
    if (initialized) { std::cout << "ERROR: System already initialized.\n"; return false; }
    if (!config.load("config.txt")) { std::cout << "System failed to initialize.\n"; return false; }

    mm.reset(new MemoryManager(config));
    sched.reset(new Scheduler(config, *mm));
    running = true;
    initialized = true;
    clockThread = std::thread(&SystemEmulator::clockLoop, this);
    return true;
}

void SystemEmulator::stop() {
    if (!running.exchange(false)) return;
    if (clockThread.joinable()) clockThread.join();
    std::lock_guard<std::mutex> g(lock);
    if (mm) mm->flushBackingStore(true);
}

void SystemEmulator::clockLoop() {
    while (running) {
        { std::lock_guard<std::mutex> g(lock); tickOnce(); }
        std::this_thread::sleep_for(std::chrono::milliseconds(config.tickMs));
    }
}

void SystemEmulator::tickOnce() {
    ++tickCount;
    // batch-process-freq is expressed in CPU cycles (ticks): spawn one process every N ticks.
    if (generatorActive && tickCount % config.batchProcessFreq == 0) {
        std::string name;
        do { std::ostringstream ss; ss << "p" << std::setw(2) << std::setfill('0') << nextBatchNum++; name = ss.str(); }
        while (byName.count(name));
        auto p = makeProcess(name, pickProcessMemSize());
        uint64_t n = config.minIns;
        if (config.maxIns > config.minIns) n += rng() % (config.maxIns - config.minIns + 1);
        p->setupGenerated(n, rng());
        sched->addProcess(p);
    }
    sched->tick(tickCount);
}

uint32_t SystemEmulator::pickProcessMemSize() {
    // Assessment configurations may specify any positive allocation size, including
    // values below 64 bytes and values that are not powers of two.
    // Config validation guarantees min <= max and both fit in uint32_t.
    std::uniform_int_distribution<uint32_t> distribution(config.minMemPerProc, config.maxMemPerProc);
    return distribution(rng);
}

std::shared_ptr<Process> SystemEmulator::makeProcess(const std::string& name, uint32_t mem) {
    auto p = std::make_shared<Process>(nextPid++, name, mem);
    mm->registerProcess(*p);
    allProcesses.push_back(p);
    byName[name] = p;
    return p;
}

std::shared_ptr<Process> SystemEmulator::createProcess(const std::string& name, uint32_t memSize,
        const std::string& program, bool hasProgram, std::string& err) {
    std::lock_guard<std::mutex> g(lock);
    if (byName.count(name)) { err = "Process " + name + " already exists."; return nullptr; }

    std::vector<Instruction> prog; std::vector<std::string> names;
    if (hasProgram && !parseUserProgram(program, prog, names)) { err = "invalid command"; return nullptr; }

    auto p = makeProcess(name, memSize);
    if (hasProgram) p->setupUser(std::move(prog), std::move(names));
    else {
        uint64_t n = config.minIns;
        if (config.maxIns > config.minIns) n += rng() % (config.maxIns - config.minIns + 1);
        p->setupGenerated(n, rng());
    }
    sched->addProcess(p);
    return p;
}

void SystemEmulator::startSchedulerGenerator() { std::lock_guard<std::mutex> g(lock); generatorActive = true; }
void SystemEmulator::stopSchedulerGenerator()  { std::lock_guard<std::mutex> g(lock); generatorActive = false; }

std::shared_ptr<Process> SystemEmulator::attach(const std::string& name, std::string& msg) {
    std::lock_guard<std::mutex> g(lock);
    auto it = byName.find(name);
    if (it == byName.end() || it->second->state == ProcessState::FINISHED) {
        msg = "Process " + name + " not found."; return nullptr;
    }
    if (it->second->state == ProcessState::TERMINATED) {
        std::ostringstream ss;
        ss << "Process " << name << " shut down due to memory access violation error that occurred at "
           << it->second->violationTime << ". 0x" << std::uppercase << std::hex << it->second->violationAddr << " invalid.";
        msg = ss.str(); return nullptr;
    }
    return it->second;
}

std::string SystemEmulator::processScreenText(const std::shared_ptr<Process>& p) {
    std::lock_guard<std::mutex> g(lock);
    std::ostringstream ss;
    ss << "\nProcess name: " << p->name << "\nID: " << p->id << "\n";
    ss << "Memory: " << p->memSize << " bytes (" << p->pageTable.size() << " pages, "
       << p->residentPages() << " resident, " << p->pageFaults << " page faults)\n";
    ss << "Logs (showing latest entries):\n";
    size_t start = p->logs.size() > 20 ? p->logs.size() - 20 : 0;
    for (size_t i = start; i < p->logs.size(); ++i) ss << p->logs[i] << "\n";
    if (p->state == ProcessState::FINISHED) ss << "\nFinished!\n";
    else if (p->state == ProcessState::TERMINATED) {
        ss << "\nShut down due to memory access violation error that occurred at " << p->violationTime
           << ". 0x" << std::uppercase << std::hex << p->violationAddr << " invalid.\n";
    } else if (p->state == ProcessState::BLOCKED) {
        ss << "\nBlocked: insufficient physical memory to service this process.\n";
    } else {
        ss << "\nCurrent instruction line: " << p->currentLine << "\nLines of code: " << p->totalLines << "\n";
    }
    return ss.str();
}

std::string SystemEmulator::listLocked() {
    std::ostringstream ss;
    int used = sched->usedCores();
    ss << "CPU utilization: " << (used * 100 / config.numCpu) << "%\n";
    ss << "Cores used: " << used << "\n";
    ss << "Cores available: " << (config.numCpu - used) << "\n\n";
    ss << "--------------------------------------------------\n";
    ss << "Running processes:\n";
    for (const auto& p : allProcesses)
        if (p->state == ProcessState::RUNNING)
            ss << std::left << std::setw(12) << p->name << "(" << p->creationTime << ")    Core: " << p->core
               << "    " << p->currentLine << " / " << p->totalLines << "\n";
    ss << "\nBlocked processes (insufficient physical memory):\n";
    for (const auto& p : allProcesses)
        if (p->state == ProcessState::BLOCKED)
            ss << std::left << std::setw(12) << p->name << "(" << p->creationTime << ")    Blocked    "
               << p->currentLine << " / " << p->totalLines << "\n";
    ss << "\nFinished processes:\n";
    for (const auto& p : allProcesses)
        if (p->state == ProcessState::FINISHED)
            ss << std::left << std::setw(12) << p->name << "(" << p->creationTime << ")    Finished    "
               << p->currentLine << " / " << p->totalLines << "\n";
    for (const auto& p : allProcesses)
        if (p->state == ProcessState::TERMINATED)
            ss << std::left << std::setw(12) << p->name << "(" << p->creationTime << ")    Terminated (memory access violation at "
               << p->violationTime << ", 0x" << std::uppercase << std::hex << p->violationAddr << std::dec << ")    "
               << p->currentLine << " / " << p->totalLines << "\n";
    ss << "--------------------------------------------------\n";
    return ss.str();
}

std::string SystemEmulator::getScreenListOutput() { std::lock_guard<std::mutex> g(lock); return listLocked(); }

std::string SystemEmulator::processSmi() {
    std::lock_guard<std::mutex> g(lock);
    MemStats m = mm->stats();
    int used = sched->usedCores();
    std::ostringstream ss;
    ss << "\n--------------------------------------------------\n";
    ss << "| PROCESS-SMI V01.00        Driver Version: 01.00 |\n";
    ss << "--------------------------------------------------\n";
    ss << "CPU-Util: " << (used * 100 / config.numCpu) << "%\n";
    ss << "Memory Usage: " << m.usedBytes << "B / " << m.totalBytes << "B\n";
    ss << "Memory Util: " << (m.totalBytes ? (uint64_t)m.usedBytes * 100 / m.totalBytes : 0) << "%\n\n";
    ss << "==================================================\n";
    ss << "Running processes and memory usage:\n";
    ss << "--------------------------------------------------\n";
    int shown = 0;
    for (const auto& p : allProcesses) {
        if (p->isDone()) continue;
        uint32_t res = mm->residentBytes(*p);
        if (res == 0) continue;
        ss << std::left << std::setw(12) << p->name << std::right << std::setw(7) << res << "B resident / "
           << p->memSize << "B allocated\n";
        ++shown;
    }
    if (!shown) ss << "(no process currently holds physical memory)\n";
    ss << "--------------------------------------------------\n";
    return ss.str();
}

std::string SystemEmulator::vmstat() {
    std::lock_guard<std::mutex> g(lock);
    mm->flushBackingStore(true);
    MemStats m = mm->stats();
    size_t runningN = 0, blocked = 0, ready = sched->readyCount(), sleeping = sched->sleepingCount(), fin = 0, term = 0;
    for (const auto& p : allProcesses) {
        if (p->state == ProcessState::RUNNING) ++runningN;
        else if (p->state == ProcessState::BLOCKED) ++blocked;
        else if (p->state == ProcessState::FINISHED) ++fin;
        else if (p->state == ProcessState::TERMINATED) ++term;
    }
    uint64_t idle = sched->idleTicks(), act = sched->activeTicks();
    std::ostringstream ss;
    auto row = [&](uint64_t v, const char* label) { ss << std::right << std::setw(14) << v << " " << label << "\n"; };
    row(m.totalBytes, "bytes total memory");
    row(m.usedBytes,  "bytes used memory");
    row(m.freeBytes,  "bytes free memory");
    row(idle,         "idle cpu ticks");
    row(act,          "active cpu ticks");
    row(idle + act,   "total cpu ticks");
    row(m.pagesIn,    "pages paged in");
    row(m.pagesOut,   "pages paged out");
    ss << "\n";
    row(runningN,     "active processes (running on a core)");
    row(ready + sleeping + blocked, "inactive processes (ready/sleeping/blocked)");
    row(fin,          "finished processes");
    row(term,         "processes terminated (memory violation)");
    row(m.frameSize,  "bytes per page/frame");
    row(m.numFrames,  "total frames");
    row(m.usedFrames, "used frames");
    row(m.numFrames - m.usedFrames, "free frames");
    row(mm->swappedPages(), "pages currently in backing store (csopesy-backing-store.txt)");
    return ss.str();
}

bool SystemEmulator::generateReportUtil(std::string& path) {
    path = "csopesy-log.txt";
    std::ofstream report(path);
    if (!report.is_open()) return false;
    std::lock_guard<std::mutex> g(lock);
    report << "CSOPESY Utilization Report\n" << listLocked();
    return true;
}
