#ifndef PROCESS_H
#define PROCESS_H

#include <string>
#include <vector>
#include <deque>
#include <cstdint>
#include <ctime>
#include <chrono>
#include <iomanip>
#include <sstream>
#include "Instruction.h"

enum class ProcessState { READY, RUNNING, SLEEPING, BLOCKED, FINISHED, TERMINATED };

inline std::string formatTime(const char* fmt) {
    std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    std::ostringstream ss;
    ss << std::put_time(&tmv, fmt);
    return ss.str();
}
inline std::string nowStamp() { return formatTime("%m/%d/%Y %I:%M:%S%p"); }
inline std::string nowHMS()   { return formatTime("%H:%M:%S"); }

struct PageTableEntry {
    int      frame    = -1;
    bool     valid    = false;     // resident in a physical frame?
    uint64_t loadTime = 0;         // FIFO stamp
};

// Virtual address space of a process:   [0x0000, 0x003F]  symbol table segment (32 x uint16)
//                                       [0x0040, memSize) data
// All variable values live in (emulated) memory, so touching them can page-fault.
class Process {
public:
    static constexpr uint32_t kSymbolTableBytes = 64;
    static constexpr int      kMaxVariables     = 32;

    int          id;
    std::string  name;
    std::string  creationTime;
    uint32_t     memSize;
    std::vector<PageTableEntry> pageTable;

    ProcessState state = ProcessState::READY;
    int          core  = -1;
    uint64_t     currentLine = 0;
    uint64_t     totalLines  = 0;
    uint64_t     quantumUsed = 0;
    uint64_t     busyTicks   = 0;     // delay-per-exec busy waiting + page-fault service time
    uint64_t     wakeTick    = 0;
    uint64_t     pageFaults  = 0;

    std::deque<std::string> logs;     // latest entries only
    uint64_t     printCount = 0;
    static constexpr size_t kMaxLogs = 200;

    std::string  endTime;
    std::string  violationTime;       // HH:MM:SS
    uint32_t     violationAddr = 0;

    // ---- program ----
    bool        generated = false;
    uint64_t    seed = 0;
    std::vector<Instruction> program;
    std::vector<std::string> varNames;
    std::vector<int>         slotOf;  // varId -> symbol-table slot (-1 = not declared)
    int         nextSlot = 0;

    Process(int pid, const std::string& pname, uint32_t mem)
        : id(pid), name(pname), creationTime(nowStamp()), memSize(mem) {}

    void setupGenerated(uint64_t totalIns, uint64_t rngSeed) {
        generated = true; seed = rngSeed; totalLines = totalIns;
        for (int i = 0; i < kGeneratedVarCount; ++i) varNames.push_back("v" + std::to_string(i));
        slotOf.assign(varNames.size(), -1);
    }
    void setupUser(std::vector<Instruction>&& prog, std::vector<std::string>&& names) {
        generated = false; program = std::move(prog); varNames = std::move(names);
        totalLines = program.size(); slotOf.assign(varNames.size(), -1);
    }

    Instruction fetch() const {
        return generated ? generateInstruction(seed, currentLine, memSize, name) : program[currentLine];
    }

    // Slot of a variable; allocates one when 'create' is set. Returns -1 if undeclared / table full (32 vars).
    int slotFor(uint8_t var, bool create) {
        if (slotOf[var] >= 0) return slotOf[var];
        if (!create || nextSlot >= kMaxVariables) return -1;
        return slotOf[var] = nextSlot++;
    }

    void addLog(int coreId, const std::string& msg) {
        ++printCount;
        logs.push_back("(" + nowStamp() + ") Core:" + std::to_string(coreId) + " \"" + msg + "\"");
        if (logs.size() > kMaxLogs) logs.pop_front();
    }

    size_t residentPages() const {
        size_t n = 0; for (const auto& e : pageTable) if (e.valid) ++n; return n;
    }
    bool isDone() const { return state == ProcessState::FINISHED || state == ProcessState::TERMINATED; }
};

#endif // PROCESS_H
