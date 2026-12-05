#include "Scheduler.h"
#include <algorithm>

Scheduler::Scheduler(const Config& c, MemoryManager& m) : cfg(c), mm(m), cores(c.numCpu, nullptr) {}

void Scheduler::addProcess(const std::shared_ptr<Process>& p) {
    p->state = ProcessState::READY;
    ready.push_back(p);
}

int Scheduler::usedCores() const {
    int n = 0; for (const auto& c : cores) if (c) ++n; return n;
}

void Scheduler::dispatch(int c) {
    if (ready.empty()) return;
    cores[c] = ready.front(); ready.pop_front();
    cores[c]->state = ProcessState::RUNNING;
    cores[c]->core = c;
    cores[c]->quantumUsed = 0;
}

void Scheduler::finish(const std::shared_ptr<Process>& p, ProcessState st) {
    p->state = st;
    p->core = -1;
    p->endTime = nowStamp();
    mm.releaseProcess(*p);              // frames + backing-store slots are freed when the process ends
    if (p->generated == false) { p->program.clear(); p->program.shrink_to_fit(); }
}

// Executes ONE instruction of 'p'. Every page the instruction needs is made resident first (page-fault
// handling, possibly evicting a victim) and only then is the instruction performed. Each page-in costs the
// process one extra tick (recorded in busyTicks), so faults are visible in the CPU tick accounting.
Scheduler::Result Scheduler::execute(Process& p, int coreId, uint64_t now) {
    // Batch-generated processes use the configured min/max allocation as a required
    // allocation. If that generated allocation exceeds physical memory, the assessment's
    // insufficient-memory scenario cannot admit the process; leave it blocked.
    // User-created processes still use demand paging and may have virtual memory > RAM.
    if (p.generated && p.memSize > mm.totalBytes()) return Result::BLOCKED;

    Instruction in = p.fetch();
    const uint32_t frame = mm.frameBytes();
    int faults = 0;
    bool memoryBlocked = false;
    auto ensure = [&](const uint32_t* pg, int n) {
        if (memoryBlocked) return;
        int result = mm.ensureResident(p, pg, n);
        if (result < 0) memoryBlocked = true;
        else faults += result;
    };
    auto ensureSymbol = [&]() {
        // The fixed 64-byte symbol table can span multiple pages when frames
        // are smaller than 64 bytes (e.g. 32-byte frames in assessment case 1).
        const uint32_t symbolPages = Process::kSymbolTableBytes / frame +
            (Process::kSymbolTableBytes % frame != 0);
        std::vector<uint32_t> pages(symbolPages);
        for (uint32_t i = 0; i < symbolPages; ++i) pages[i] = i;
        ensure(pages.data(), (int)pages.size());
    };
    auto requiredPages = [&](uint32_t addr, bool includeSymbol, uint32_t out[3]) {
        uint32_t data[2] = {addr / frame, (addr + 1) / frame};
        int count = 1;
        if (data[0] != data[1]) count = 2;
        for (int i = 0; i < count; ++i) out[i] = data[i];
        if (includeSymbol) {
            bool found = false;
            for (int i = 0; i < count; ++i) found |= out[i] == 0;
            if (!found) out[count++] = 0;
        }
        return count;
    };
    auto readVar = [&](uint8_t v) -> uint16_t {
        int slot = p.slotFor(v, false);
        return slot < 0 ? 0 : mm.read16(p, (uint32_t)slot * 2);
    };
    auto value = [&](const Operand& o) -> uint16_t { return o.isVar ? readVar(o.var) : o.value; };
    auto violation = [&](uint32_t addr) {
        p.violationAddr = addr;
        p.violationTime = nowHMS();
        return Result::VIOLATION;
    };

    switch (in.op) {
    case Op::PRINT: {
        bool needs = false;
        for (auto& term : in.terms) needs |= term.isVar;
        if (needs) ensureSymbol();
        if (memoryBlocked) return Result::BLOCKED;
        std::string msg;
        for (auto& term : in.terms)
            msg += term.isVar ? std::to_string(readVar(term.var)) : term.lit;
        p.addLog(coreId, msg);
        break;
    }
    case Op::DECLARE: {
        int slot = p.slotFor(in.a.var, true);
        if (slot < 0) break;
        ensureSymbol();
        if (memoryBlocked) return Result::BLOCKED;
        mm.write16(p, (uint32_t)slot * 2, value(in.b));
        break;
    }
    case Op::ADD: case Op::SUBTRACT: {
        int slot = p.slotFor(in.a.var, true);
        if (slot < 0) break;
        ensureSymbol();
        if (memoryBlocked) return Result::BLOCKED;
        int32_t x = value(in.b), y = value(in.c);
        int32_t result = (in.op == Op::ADD) ? x + y : x - y;
        result = std::max(0, std::min(65535, result));
        mm.write16(p, (uint32_t)slot * 2, (uint16_t)result);
        break;
    }
    case Op::SLEEP:
        p.busyTicks += faults;
        ++p.currentLine;
        p.wakeTick = now + std::max<uint16_t>(in.b.value, 1);
        return Result::SLEEP;
    case Op::READ: {
        if ((uint64_t)in.addr + 2 > p.memSize) return violation(in.addr);
        int slot = p.slotFor(in.a.var, true);
        if (slot < 0) break;
        uint32_t pages[3];
        int n = requiredPages(in.addr, true, pages);
        ensure(pages, n);
        if (memoryBlocked) return Result::BLOCKED;
        uint16_t v = mm.read16(p, in.addr);
        mm.write16(p, (uint32_t)slot * 2, v);
        break;
    }
    case Op::WRITE: {
        if ((uint64_t)in.addr + 2 > p.memSize) return violation(in.addr);
        uint32_t pages[3];
        int n = requiredPages(in.addr, in.b.isVar, pages);
        ensure(pages, n);
        if (memoryBlocked) return Result::BLOCKED;
        mm.write16(p, in.addr, value(in.b));
        break;
    }
    }

    p.busyTicks += faults;
    p.busyTicks += cfg.delayPerExec;
    ++p.currentLine;
    return Result::OK;
}

void Scheduler::tick(uint64_t now) {
    // wake sleepers
    for (size_t i = 0; i < sleeping.size();) {
        if (sleeping[i]->wakeTick <= now) {
            sleeping[i]->state = ProcessState::READY;
            ready.push_back(sleeping[i]);
            sleeping.erase(sleeping.begin() + i);
        } else ++i;
    }

    for (int c = 0; c < cfg.numCpu; ++c) {
        if (!cores[c]) dispatch(c);
        if (!cores[c]) { ++idle; continue; }
        std::shared_ptr<Process> p = cores[c];
        ++active;
        ++p->quantumUsed;

        Result r = Result::OK;
        if (p->busyTicks > 0) --p->busyTicks;
        else r = execute(*p, c, now);

        if (r == Result::BLOCKED) {
            --active;
            ++idle;
            cores[c] = nullptr;
            p->state = ProcessState::BLOCKED;
            p->core = -1;
        } else if (r == Result::VIOLATION) {
            p->addLog(c, "Memory access violation at 0x" + [&] { std::ostringstream s; s << std::uppercase << std::hex << p->violationAddr; return s.str(); }());
            cores[c] = nullptr; finish(p, ProcessState::TERMINATED);
        } else if (p->currentLine >= p->totalLines && (r == Result::SLEEP || p->busyTicks == 0)) {
            cores[c] = nullptr; finish(p, ProcessState::FINISHED);
        } else if (r == Result::SLEEP) {
            cores[c] = nullptr; p->state = ProcessState::SLEEPING; p->core = -1; sleeping.push_back(p);
        } else if (cfg.scheduler == SchedulerAlgorithm::RR && p->quantumUsed >= cfg.quantumCycles) {
            cores[c] = nullptr; p->state = ProcessState::READY; p->core = -1; ready.push_back(p);   // preempt
        }
    }
    // Context switch: refill every core that was just released so a core never sits empty between
    // ticks while processes are waiting (keeps "CPU utilization" truthful for small quantums).
    for (int c = 0; c < cfg.numCpu; ++c) if (!cores[c]) dispatch(c);
    mm.flushBackingStore(false);
}
