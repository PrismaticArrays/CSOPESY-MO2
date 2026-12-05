// Deterministic regression tests (no threads, no sleeping): drives Scheduler::tick() directly.
// Build & run:  make test
#include <cassert>
#include <iostream>
#include <memory>
#include <string>
#include "../config.h"
#include "../MemoryManager.h"
#include "../Scheduler.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::cout << "FAIL: " << msg << "\n"; ++failures; } else std::cout << "ok:   " << msg << "\n"; } while (0)

static std::shared_ptr<Process> userProc(MemoryManager& mm, Scheduler& s, int id, const std::string& name,
                                         uint32_t mem, const std::string& code) {
    auto p = std::make_shared<Process>(id, name, mem);
    mm.registerProcess(*p);
    std::vector<Instruction> prog; std::vector<std::string> names;
    bool ok = parseUserProgram(code, prog, names);
    assert(ok); (void)ok;
    p->setupUser(std::move(prog), std::move(names));
    s.addProcess(p);
    return p;
}

static std::string prints(int n, const char* tag) {
    std::string s;
    for (int i = 0; i < n; ++i) s += std::string("PRINT(\"") + tag + "\");";
    return s;
}

int main() {
    { // Assessment config memory values are accepted even when below 64 bytes or above RAM.
        Config c;
        c.maxOverallMem = 32768; c.memPerFrame = 32; c.minMemPerProc = 8; c.maxMemPerProc = 8;
        CHECK(c.validateMemory(), "assessment case 1 accepts 32-byte frames and 8-byte process allocations");
        c.maxOverallMem = 16384; c.memPerFrame = 8; c.minMemPerProc = 32768; c.maxMemPerProc = 32768;
        CHECK(c.validateMemory(), "assessment case 5 accepts 8-byte frames and process allocations larger than RAM");
        c.maxOverallMem = 1024; c.memPerFrame = 256; c.minMemPerProc = 1024; c.maxMemPerProc = 1024;
        CHECK(c.validateMemory(), "assessment case 2 accepts a single-process-sized allocation");
        c.maxOverallMem = 4096; c.memPerFrame = 64; c.minMemPerProc = 512; c.maxMemPerProc = 512;
        CHECK(c.validateMemory(), "assessment case 3 memory values are accepted");
        c.minMemPerProc = 128; c.maxMemPerProc = 512;
        CHECK(c.validateMemory(), "assessment case 4 memory range is accepted");
    }

    Config cfg; cfg.numCpu = 1; cfg.quantumCycles = 3; cfg.delayPerExec = 0;
    cfg.maxOverallMem = 256; cfg.memPerFrame = 64;

    { // ---- RR: A and B alternate every 3 cycles
        cfg.scheduler = SchedulerAlgorithm::RR;
        MemoryManager mm(cfg); Scheduler s(cfg, mm);
        auto A = userProc(mm, s, 1, "A", 64, prints(7, "a"));
        auto B = userProc(mm, s, 2, "B", 64, prints(7, "b"));
        std::string order;
        for (uint64_t t = 1; t <= 14; ++t) {
            uint64_t a0 = A->currentLine, b0 = B->currentLine;
            s.tick(t);
            if (A->currentLine > a0) order += 'A';
            if (B->currentLine > b0) order += 'B';
        }
        CHECK(order == "AAABBBAAABBBAB", "RR interleaves with quantum 3 (got " + order + ")");
        CHECK(A->state == ProcessState::FINISHED && B->state == ProcessState::FINISHED, "RR: both finish");
    }
    { // ---- FCFS: A runs to completion before B starts
        cfg.scheduler = SchedulerAlgorithm::FCFS;
        MemoryManager mm(cfg); Scheduler s(cfg, mm);
        auto A = userProc(mm, s, 1, "A", 64, prints(7, "a"));
        auto B = userProc(mm, s, 2, "B", 64, prints(7, "b"));
        std::string order;
        for (uint64_t t = 1; t <= 14; ++t) {
            uint64_t a0 = A->currentLine, b0 = B->currentLine;
            s.tick(t);
            if (A->currentLine > a0) order += 'A';
            if (B->currentLine > b0) order += 'B';
        }
        CHECK(order == "AAAAAAABBBBBBB", "FCFS is non-preemptive (got " + order + ")");
    }
    { // ---- demand paging: nothing resident until first touch; fault happens BEFORE the instruction
        cfg.scheduler = SchedulerAlgorithm::FCFS;
        MemoryManager mm(cfg); Scheduler s(cfg, mm);
        auto P = userProc(mm, s, 1, "P", 256, "DECLARE x 5; WRITE 0xC0 x; READ y 0xC0; PRINT(\"y=\" + y)");
        CHECK(P->residentPages() == 0, "no page is resident at creation");
        s.tick(1);
        CHECK(P->pageTable[0].valid && P->pageFaults == 1, "DECLARE faults in the symbol-table page");
        for (uint64_t t = 2; t <= 20; ++t) s.tick(t);
        CHECK(P->state == ProcessState::FINISHED, "process finishes");
        CHECK(!P->logs.empty() && P->logs.back().find("\"y=5\"") != std::string::npos, "value round-trips through memory");
        CHECK(mm.stats().usedBytes == 0, "frames are released when the process ends");
    }
    { // ---- eviction + backing store round trip with only 2 frames
        Config c2 = cfg; c2.maxOverallMem = 128; c2.memPerFrame = 64; c2.scheduler = SchedulerAlgorithm::FCFS;
        MemoryManager mm(c2); Scheduler s(c2, mm);
        auto P = userProc(mm, s, 1, "P", 512,
            "WRITE 0x100 11; WRITE 0x140 22; WRITE 0x180 33; READ a 0x100; READ b 0x140; READ c 0x180; "
            "PRINT(\"a=\" + a); PRINT(\"b=\" + b); PRINT(\"c=\" + c)");
        for (uint64_t t = 1; t <= 60; ++t) s.tick(t);
        std::string all; for (auto& l : P->logs) all += l;
        CHECK(P->state == ProcessState::FINISHED, "2-frame process finishes (no livelock)");
        CHECK(all.find("a=11") != std::string::npos && all.find("b=22") != std::string::npos && all.find("c=33") != std::string::npos,
              "values survive eviction to the backing store");
        CHECK(mm.stats().pagesOut > 0 && mm.stats().pagesIn > 0, "page-in/page-out counters advance");
    }
    { // ---- memory access violation
        MemoryManager mm(cfg); Scheduler s(cfg, mm);
        auto P = userProc(mm, s, 1, "V", 128, "WRITE 0x7F 1; PRINT(\"unreachable\")");   // 0x7F + 2 bytes > 128
        for (uint64_t t = 1; t <= 5; ++t) s.tick(t);
        CHECK(P->state == ProcessState::TERMINATED && P->violationAddr == 0x7F, "out-of-range WRITE terminates the process");
        CHECK(P->logs.size() == 1, "no instruction after the violation runs");
        auto Q = userProc(mm, s, 2, "Q", 128, "WRITE 0x7E 1; PRINT(\"ok\")");           // last valid uint16
        for (uint64_t t = 6; t <= 12; ++t) s.tick(t);
        CHECK(Q->state == ProcessState::FINISHED, "last in-range uint16 address is accepted");
    }
    { // ---- delays-per-exec = busy waiting on the CPU
        Config c3 = cfg; c3.delayPerExec = 4; c3.scheduler = SchedulerAlgorithm::FCFS;
        MemoryManager mm(c3); Scheduler s(c3, mm);
        auto P = userProc(mm, s, 1, "D", 64, prints(3, "d"));
        for (uint64_t t = 1; t <= 40; ++t) s.tick(t);
        CHECK(s.activeTicks() == 15, "3 instructions x (1 exec + 4 delay) = 15 active ticks");
    }
    { // ---- sub-64-byte generated processes still have room for the fixed symbol table
        Config small = cfg;
        small.numCpu = 4; small.scheduler = SchedulerAlgorithm::RR; small.quantumCycles = 4;
        small.maxOverallMem = 32768; small.memPerFrame = 32;
        small.minMemPerProc = 8; small.maxMemPerProc = 8;
        MemoryManager mm(small); Scheduler s(small, mm);
        auto P = std::make_shared<Process>(4, "small", 8);
        mm.registerProcess(*P);
        P->setupGenerated(100, 123456);
        s.addProcess(P);
        CHECK(P->pageTable.size() == 2, "8-byte process reserves virtual pages for the 64-byte symbol table");
        for (uint64_t tick = 1; tick <= 300; ++tick) s.tick(tick);
        CHECK(P->state == ProcessState::FINISHED, "generated 8-byte process executes without page-table overrun");
    }
    { // ---- a single frame is a valid configuration; an oversized process blocks safely
        Config c4 = cfg; c4.maxOverallMem = 64; c4.memPerFrame = 64; c4.scheduler = SchedulerAlgorithm::FCFS;
        CHECK(c4.validateMemory(), "one physical frame is permitted by the configuration rules");
        MemoryManager mm(c4); Scheduler s(c4, mm);
        auto P = std::make_shared<Process>(3, "B", 128);
        mm.registerProcess(*P);
        P->setupGenerated(2, 12345);
        s.addProcess(P);
        s.tick(1);
        CHECK(P->state == ProcessState::BLOCKED, "process larger than physical memory is blocked without crashing");
        CHECK(s.usedCores() == 0, "blocked process releases its CPU core");
    }
    std::cout << (failures ? "\nSOME TESTS FAILED\n" : "\nALL TESTS PASSED\n");
    return failures ? 1 : 0;
}
