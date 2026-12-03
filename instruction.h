#ifndef INSTRUCTION_H
#define INSTRUCTION_H

#include <string>
#include <vector>
#include <cstdint>

// Supported process instructions.
//   PRINT("text" + var ...)          DECLARE var value
//   ADD dst a b / SUBTRACT dst a b   SLEEP ticks
//   READ var 0xADDR                  WRITE 0xADDR value|var
enum class Op : uint8_t { PRINT, DECLARE, ADD, SUBTRACT, SLEEP, READ, WRITE };

struct Operand {
    bool     isVar = false;
    uint8_t  var   = 0;        // index into Process::varNames
    uint16_t value = 0;
};

struct PrintTerm {
    bool        isVar = false;
    uint8_t     var   = 0;
    std::string lit;
};

struct Instruction {
    Op op = Op::PRINT;
    Operand a, b, c;
    uint32_t addr = 0;                 // READ / WRITE virtual address
    std::vector<PrintTerm> terms;      // PRINT only
};

// Parse "instr1; instr2; ..." (1..50 instructions). Variable names are interned into varNames.
// Returns false (and leaves 'out' unspecified) if the string is not a valid program.
bool parseUserProgram(const std::string& src, std::vector<Instruction>& out,
                      std::vector<std::string>& varNames);

// Deterministic, lazily generated instruction #index of a batch process (keeps RAM O(1) per process).
// Generated programs use variables v0..v9 (see kGeneratedVarCount).
constexpr int kGeneratedVarCount = 10;
Instruction generateInstruction(uint64_t seed, uint64_t index, uint32_t procMemSize,
                                const std::string& procName);

#endif // INSTRUCTION_H
