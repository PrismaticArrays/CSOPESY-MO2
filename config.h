#ifndef CONFIG_H
#define CONFIG_H

#include <string>
#include <fstream>
#include <cstdint>
#include <iostream>
#include <stdexcept>

enum class SchedulerAlgorithm { FCFS, RR };

// MO2: memory sizes must be a power of 2 in [2^6, 2^16]
inline bool isValidMemSize(unsigned long long v) {
    return v >= 64 && v <= 65536 && (v & (v - 1)) == 0;
}

struct Config {
    int numCpu = 4;
    SchedulerAlgorithm scheduler = SchedulerAlgorithm::RR;
    uint32_t quantumCycles = 5;
    uint32_t batchProcessFreq = 1;
    uint32_t minIns = 1000;
    uint32_t maxIns = 2000;
    uint32_t delayPerExec = 0;

    // ---- MO2 memory parameters ----
    uint32_t max_overall_mem = 16384;
    uint32_t mem_per_frame = 256;
    uint32_t min_mem_per_proc = 512;
    uint32_t max_mem_per_proc = 4096;

    // Simulated disk latency (not read from config.txt)
    uint32_t pageInDelayMs = 20;
    uint32_t pageOutDelayMs = 20;

    bool load(const std::string& path) {
        std::ifstream file(path);
        if (!file.is_open()) {
            std::cout << "ERROR: Config file not found.\n";
            return false;
        }

        std::string key, val;
        while (file >> key >> val) {
            try {
                if (!val.empty() && (val.front() == '"' || val.front() == '\'')) {
                    val = val.substr(1, val.size() - 2);
                }
                if (key == "num-cpu") {
                    numCpu = std::stoi(val);
                } else if (key == "scheduler") {
                    scheduler = (val == "fcfs") ? SchedulerAlgorithm::FCFS : SchedulerAlgorithm::RR;
                } else if (key == "quantum-cycles") {
                    quantumCycles = std::stoul(val);
                } else if (key == "batch-process-freq") {
                    batchProcessFreq = std::stoul(val);
                } else if (key == "min-ins") {
                    minIns = std::stoul(val);
                } else if (key == "max-ins") {
                    maxIns = std::stoul(val);
                } else if (key == "delay-per-exec" || key == "delays-per-exec") {
                    delayPerExec = std::stoul(val);
                } else if (key == "max-overall-mem") {
                    max_overall_mem = std::stoul(val);
                } else if (key == "mem-per-frame") {
                    mem_per_frame = std::stoul(val);
                } else if (key == "min-mem-per-proc") {
                    min_mem_per_proc = std::stoul(val);
                } else if (key == "max-mem-per-proc") {
                    max_mem_per_proc = std::stoul(val);
                }
            } catch (...) {
                return false;
            }
        }
        return validateMemory();
    }

    // Reject configs the memory manager cannot run with.
    bool validateMemory() const {
        if (!isValidMemSize(max_overall_mem) || !isValidMemSize(mem_per_frame) ||
            !isValidMemSize(min_mem_per_proc) || !isValidMemSize(max_mem_per_proc)) {
            std::cout << "ERROR: memory parameters must be powers of 2 in [64, 65536].\n";
            return false;
        }
        if (min_mem_per_proc > max_mem_per_proc) {
            std::cout << "ERROR: min-mem-per-proc must be <= max-mem-per-proc.\n";
            return false;
        }
        // One instruction can touch the symbol-table page AND a data page, so >= 2 frames.
        if (max_overall_mem / mem_per_frame < 2) {
            std::cout << "ERROR: need at least 2 frames (max-overall-mem / mem-per-frame).\n";
            return false;
        }
        return true;
    }
};

#endif // CONFIG_H
