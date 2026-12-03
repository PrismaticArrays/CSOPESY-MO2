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
    Instruction in = p.fetch();
    const uint32_t frame = mm.frameBytes();
    int faults = 0;
    auto ensure = [&](const uint32_t* pg, int n) { faults += mm.ensureResident(p, pg, n); };
    const uint32_t symPage = 0;                                   // symbol table = first 64 bytes <= frame size
    auto readVar = [&](uint8_t v) -> uint16_t {
        int s = p.slotFor(v, false);
        return s < 0 ? 0 : mm.read16(p, (uint32_t)s * 2);
    };
    auto value = [&](const Operand& o) -> uint16_t { return o.isVar ? readVar(o.var) : o.value; };
    auto usesVar = [](const Operand& o) { return o.isVar; };
    auto violation = [&](uint32_t addr) { p.violationAddr = addr; p.violationTime = nowHMS(); return Result::VIOLATION; };
    auto dataRange = [&](uint32_t addr, uint32_t out[2]) {        // pages touched by a 2-byte access
        out[0] = addr / frame; out[1] = (addr + 1) / frame; return out[0] == out[1] ? 1 : 2;
    };

    switch (in.op) {
    case Op::PRINT: {
        bool needs = false; for (auto& t : in.terms) needs |= t.isVar;
        if (needs) ensure(&symPage, 1);
        std::string msg;
        for (auto& t : in.terms) msg += t.isVar ? std::to_string(readVar(t.var)) : t.lit;
        p.addLog(coreId, msg);
        break;
    }
    case Op::DECLARE: {
        int s = p.slotFor(in.a.var, true);
        if (s < 0) break;                                         // symbol table full: instruction ignored
        ensure(&symPage, 1);
        mm.write16(p, (uint32_t)s * 2, value(in.b));
        break;
    }
    case Op::ADD: case Op::SUBTRACT: {
        int s = p.slotFor(in.a.var, true);
        if (s < 0) break;                                         // cannot create destination: ignored
        // undeclared source variables read as 0 (they are not allocated)
        ensure(&symPage, 1);
        int32_t x = value(in.b), y = value(in.c);
        int32_t r = (in.op == Op::ADD) ? x + y : x - y;
        r = std::max(0, std::min(65535, r));                      // clamp to uint16
        mm.write16(p, (uint32_t)s * 2, (uint16_t)r);
        break;
    }
    case Op::SLEEP:
        p.busyTicks += faults;
        ++p.currentLine;
        p.wakeTick = now + std::max<uint16_t>(in.b.value, 1);
        return Result::SLEEP;
    case Op::READ: {
        if ((uint64_t)in.addr + 2 > p.memSize) return violation(in.addr);      // access violation
        int s = p.slotFor(in.a.var, true);
        if (s < 0) break;                                         // no room for the destination variable
        uint32_t pg[2]; int n = dataRange(in.addr, pg);
        ensure(pg, n);
        uint16_t v = mm.read16(p, in.addr);                       // uninitialized memory reads as 0
        ensure(&symPage, 1);
        mm.write16(p, (uint32_t)s * 2, v);
        break;
    }
    case Op::WRITE: {
        if ((uint64_t)in.addr + 2 > p.memSize) return violation(in.addr);
        uint16_t v = in.b.value;
        if (usesVar(in.b)) { ensure(&symPage, 1); v = readVar(in.b.var); }
        uint32_t pg[2]; int n = dataRange(in.addr, pg);
        ensure(pg, n);
        mm.write16(p, in.addr, v);
        break;
    }
    }

    p.busyTicks += faults;
    p.busyTicks += cfg.delayPerExec;                              // delays-per-exec: busy waiting on the CPU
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

        if (r == Result::VIOLATION) {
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
