#ifndef EXECUTOR_H
#define EXECUTOR_H

#include <memory>
#include <string>
#include "config.h"
#include "Process.h"
#include "MemoryManager.h"

std::string nowTimestamp();   // "%m/%d/%Y %I:%M:%S%p" (log format)
std::string nowHMS();         // "%H:%M:%S"           (violation message)

// Executes one instruction. Returns false if the process hit a memory access violation
// (the violation time/address are recorded on the process; the caller must terminate it).
bool executeInstruction(const std::shared_ptr<Process>& proc, MemoryManager& mem,
                        const Config& cfg, const Instruction& inst, int coreId);

#endif // EXECUTOR_H
