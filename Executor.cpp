#include "Executor.h"
#include <chrono>
#include <thread>
#include <ctime>
#include <iomanip>
#include <sstream>

static std::string formatNow(const char* fmt) {
    std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    std::stringstream ss;
    ss << std::put_time(&tmv, fmt);
    return ss.str();
}

std::string nowTimestamp() { return formatNow("%m/%d/%Y %I:%M:%S%p"); }
std::string nowHMS()       { return formatNow("%H:%M:%S"); }

static uint16_t clamp16(int v) {
    return v < 0 ? 0 : (v > 65535 ? 65535 : static_cast<uint16_t>(v));
}

bool executeInstruction(const std::shared_ptr<Process>& proc, MemoryManager& mem,
                        const Config& cfg, const Instruction& inst, int coreId) {
    MemAccessResult acc;     // gathers faults / page-outs / violation for this one instruction
    bool ignored = false;    // symbol table full -> instruction is ignored

    // Variables live in the symbol table = process addresses 0..63, so touching one
    // goes through the page table and may page-fault on page 0.
    auto getVal = [&](const Operand& o) -> uint16_t {
        if (!o.isVar) return o.value;
        int slot = proc->slotFor(o.name, false);
        if (slot < 0) return 0;                       // undeclared variable reads as 0
        uint16_t v = 0;
        mem.read(*proc, static_cast<uint32_t>(slot) * 2, v, acc);
        return v;
    };
    auto setVar = [&](const std::string& n, uint16_t v) {
        int slot = proc->slotFor(n, true);
        if (slot < 0) { ignored = true; return; }     // 32-variable limit reached
        mem.write(*proc, static_cast<uint32_t>(slot) * 2, v, acc);
    };

    switch (inst.type) {
    case InstructionType::DECLARE:
        setVar(inst.var1, getVal(inst.a));
        break;
    case InstructionType::ADD: {
        uint16_t a = getVal(inst.a), b = getVal(inst.b);
        setVar(inst.var1, clamp16(static_cast<int>(a) + b));
        break;
    }
    case InstructionType::SUBTRACT: {
        uint16_t a = getVal(inst.a), b = getVal(inst.b);
        setVar(inst.var1, clamp16(static_cast<int>(a) - b));
        break;
    }
    case InstructionType::WRITE: {
        uint16_t v = getVal(inst.a);
        if (!acc.violation) mem.write(*proc, inst.address, v, acc);
        break;
    }
    case InstructionType::READ: {
        uint16_t v = 0;
        if (mem.read(*proc, inst.address, v, acc)) setVar(inst.var1, v);   // uninitialized -> 0
        break;
    }
    case InstructionType::PRINT: {
        std::string msg = inst.text;
        if (!inst.printVar.empty()) msg += std::to_string(getVal(makeVar(inst.printVar)));
        if (inst.text.empty() && inst.printVar.empty()) msg = "Hello world from " + proc->name + "!";
        proc->addLog(nowTimestamp(), coreId, msg);
        break;
    }
    case InstructionType::SLEEP:
        std::this_thread::sleep_for(std::chrono::milliseconds(inst.sleepTicks * 5));
        break;
    default:
        break;
    }
    (void)ignored;

    if (acc.violation) {
        proc->violationAddr = acc.badAddr;
        proc->violationTime = nowHMS();
        proc->addLog(nowTimestamp(), coreId, "Memory access violation");
        return false;
    }

    // Simulated disk latency. Slept AFTER the memory lock is released so other cores keep running.
    uint32_t ms = acc.pageIns * cfg.pageInDelayMs + acc.pageOuts * cfg.pageOutDelayMs;
    if (ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return true;
}
