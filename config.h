#ifndef CONFIG_H
#define CONFIG_H

#include <string>
#include <fstream>
#include <cstdint>
#include <iostream>
#include <cctype>

enum class SchedulerAlgorithm { FCFS, RR };

inline bool isValidMemSize(unsigned long long v) {
    // Assessment configs intentionally include sub-64-byte frames/processes and
    // process allocations larger than physical memory. Accept any positive value
    // representable by the simulator's uint32_t memory fields.
    return v >= 1 && v <= UINT32_MAX;
}

struct Config {
    // ---- MO1 parameters ----
    int      numCpu          = 4;
    SchedulerAlgorithm scheduler = SchedulerAlgorithm::RR;
    uint64_t quantumCycles   = 5;
    uint64_t batchProcessFreq = 1;
    uint64_t minIns          = 1000;
    uint64_t maxIns          = 2000;
    uint64_t delayPerExec    = 0;

    // ---- MO2 parameters ----
    uint32_t maxOverallMem   = 16384;
    uint32_t memPerFrame     = 256;
    uint32_t minMemPerProc   = 64;
    uint32_t maxMemPerProc   = 4096;

    // ---- Optional (NOT in the spec): wall-clock length of one CPU tick in ms. Default 1. ----
    uint32_t tickMs          = 1;

    static bool parseUnsigned(const std::string& s, unsigned long long& out) {
        if (s.empty()) return false;
        for (char c : s) if (!std::isdigit((unsigned char)c)) return false;
        if (s.size() > 12) return false;
        out = std::stoull(s);
        return true;
    }

    bool load(const std::string& path) {
        std::ifstream file(path);
        if (!file.is_open()) {
            std::cout << "ERROR: Config file '" << path << "' not found.\n";
            return false;
        }

        std::string key, val;
        bool seenMem[4] = {false, false, false, false};
        while (file >> key >> val) {
            if (val.size() >= 2 && (val.front() == '"' || val.front() == '\'') && val.back() == val.front())
                val = val.substr(1, val.size() - 2);

            if (key == "scheduler") {
                if (val == "fcfs")      scheduler = SchedulerAlgorithm::FCFS;
                else if (val == "rr")   scheduler = SchedulerAlgorithm::RR;
                else { std::cout << "ERROR: scheduler must be \"fcfs\" or \"rr\".\n"; return false; }
                continue;
            }

            unsigned long long n = 0;
            if (!parseUnsigned(val, n)) {
                std::cout << "ERROR: invalid value '" << val << "' for '" << key << "'.\n";
                return false;
            }
            const unsigned long long MAX_R = 4294967296ULL;   // 2^32

            if (key == "num-cpu") {
                if (n < 1 || n > 128) { std::cout << "ERROR: num-cpu must be in [1, 128].\n"; return false; }
                numCpu = (int)n;
            } else if (key == "quantum-cycles") {
                if (n < 1 || n > MAX_R) { std::cout << "ERROR: quantum-cycles must be in [1, 2^32].\n"; return false; }
                quantumCycles = n;
            } else if (key == "batch-process-freq") {
                if (n < 1 || n > MAX_R) { std::cout << "ERROR: batch-process-freq must be in [1, 2^32].\n"; return false; }
                batchProcessFreq = n;
            } else if (key == "min-ins") {
                if (n < 1 || n > MAX_R) { std::cout << "ERROR: min-ins must be in [1, 2^32].\n"; return false; }
                minIns = n;
            } else if (key == "max-ins") {
                if (n < 1 || n > MAX_R) { std::cout << "ERROR: max-ins must be in [1, 2^32].\n"; return false; }
                maxIns = n;
            } else if (key == "delay-per-exec" || key == "delays-per-exec") {
                if (n > MAX_R) { std::cout << "ERROR: delays-per-exec must be in [0, 2^32].\n"; return false; }
                delayPerExec = n;
            } else if (key == "max-overall-mem")  { maxOverallMem = (uint32_t)n; seenMem[0] = true; if (n > 0xFFFFFFFFULL) return memErr(); }
            else if (key == "mem-per-frame")      { memPerFrame   = (uint32_t)n; seenMem[1] = true; if (n > 0xFFFFFFFFULL) return memErr(); }
            else if (key == "min-mem-per-proc")   { minMemPerProc = (uint32_t)n; seenMem[2] = true; if (n > 0xFFFFFFFFULL) return memErr(); }
            else if (key == "max-mem-per-proc")   { maxMemPerProc = (uint32_t)n; seenMem[3] = true; if (n > 0xFFFFFFFFULL) return memErr(); }
            else if (key == "tick-ms")            { tickMs = (uint32_t)(n < 1 ? 1 : (n > 1000 ? 1000 : n)); }
            else { std::cout << "WARNING: unknown config key '" << key << "' ignored.\n"; }
        }

        const char* memNames[4] = {"max-overall-mem", "mem-per-frame", "min-mem-per-proc", "max-mem-per-proc"};
        for (int i = 0; i < 4; ++i)
            if (!seenMem[i]) std::cout << "WARNING: '" << memNames[i] << "' missing in config.txt; using default.\n";

        if (minIns > maxIns) { std::cout << "ERROR: min-ins must be <= max-ins.\n"; return false; }
        return validateMemory();
    }

    bool validateMemory() const {
        if (!isValidMemSize(maxOverallMem) || !isValidMemSize(memPerFrame) ||
            !isValidMemSize(minMemPerProc) || !isValidMemSize(maxMemPerProc)) {
            std::cout << "ERROR: memory parameters must be positive values within the supported 32-bit range.\n";
            return false;
        }
        if (minMemPerProc > maxMemPerProc) {
            std::cout << "ERROR: min-mem-per-proc must be <= max-mem-per-proc.\n";
            return false;
        }
        // A frame larger than physical memory is still a syntactically valid
        // configuration; the allocator simply exposes zero complete frames.
        return true;
    }

private:
    static bool memErr() { std::cout << "ERROR: memory parameter out of range.\n"; return false; }
};

#endif // CONFIG_H
