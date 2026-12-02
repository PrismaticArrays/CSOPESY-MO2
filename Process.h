#ifndef PROCESS_H
#define PROCESS_H

#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <atomic>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <cstdint>
#include "instruction.h"

enum class ProcessState { READY, RUNNING, FINISHED, TERMINATED };

// One entry per virtual page. Only touched by MemoryManager, under its lock.
struct PageTableEntry {
    int      frame = -1;       // -1 = not resident
    bool     valid = false;    // resident in physical memory?
    bool     dirty = false;    // modified since it was paged in?
    uint64_t loadTime = 0;     // FIFO order stamp
};

class Process {
public:
    int id;
    std::string name;
    std::string creationTime;
    std::vector<Instruction> flattenedInstructions;

    std::atomic<int> currentLine{0};
    int totalLines = 0;
    std::atomic<int> assignedCore{-1};
    std::atomic<ProcessState> state{ProcessState::READY};

    std::vector<std::string> logs;
    std::mutex processMutex;

    // ---- MO2 memory fields ----
    uint32_t memSize = 0;                       // bytes, set at creation
    std::vector<PageTableEntry> pageTable;      // sized by MemoryManager::registerProcess
    std::atomic<int> pageFaults{0};
    std::map<std::string, int> symbolSlots;     // variable name -> slot (0..31); VALUE lives in memory
    std::string violationTime;                  // "HH:MM:SS" of the access violation
    uint32_t violationAddr = 0;

    Process(int pId, const std::string& pName, const std::vector<Instruction>& insts, int maxAllowedLines = 200000)
        : id(pId), name(pName) {

        auto now = std::chrono::system_clock::now();
        std::time_t in_time_t = std::chrono::system_clock::to_time_t(now);
        std::stringstream ss;
        ss << std::put_time(std::localtime(&in_time_t), "%m/%d/%Y %I:%M:%S%p");
        creationTime = ss.str();

        flattenInstructions(insts, maxAllowedLines);
        totalLines = static_cast<int>(flattenedInstructions.size());
    }

    void addLog(const std::string& timestamp, int coreId, const std::string& msg) {
        std::lock_guard<std::mutex> lock(processMutex);
        std::stringstream ss;
        ss << "(" << timestamp << ") Core:" << coreId << " \"" << msg << "\"";
        logs.push_back(ss.str());
    }

    // Symbol table slot for a variable. Returns -1 if it doesn't exist (create=false)
    // or the 32-variable limit has been reached. Only the worker running this process calls it.
    int slotFor(const std::string& n, bool create) {
        auto it = symbolSlots.find(n);
        if (it != symbolSlots.end()) return it->second;
        if (!create || symbolSlots.size() >= 32) return -1;
        int s = static_cast<int>(symbolSlots.size());
        symbolSlots[n] = s;
        return s;
    }

private:
    void flattenInstructions(const std::vector<Instruction>& list, int maxAllowedLines) {
        for (const auto& inst : list) {
            if (static_cast<int>(flattenedInstructions.size()) >= maxAllowedLines) break;

            if (inst.type == InstructionType::FOR) {
                for (int r = 0; r < inst.loopCount; ++r) {
                    if (static_cast<int>(flattenedInstructions.size()) >= maxAllowedLines) break;
                    flattenInstructions(inst.subInstructions, maxAllowedLines);
                }
            } else {
                flattenedInstructions.push_back(inst);
            }
        }
    }
};

#endif // PROCESS_H
