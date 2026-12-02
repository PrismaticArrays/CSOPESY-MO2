#ifndef INSTRUCTION_H
#define INSTRUCTION_H

#include <string>
#include <vector>
#include <cstdint>
#include <random>

enum class InstructionType { PRINT, DECLARE, ADD, SUBTRACT, SLEEP, FOR, READ, WRITE };

// An operand is either a literal uint16 or the name of a variable.
struct Operand {
    bool isVar = false;
    std::string name;
    uint16_t value = 0;
};

struct Instruction {
    InstructionType type = InstructionType::PRINT;
    std::string var1;          // destination variable: DECLARE / ADD / SUBTRACT / READ
    Operand a, b;              // DECLARE var1 a | ADD var1 a b | WRITE address a
    uint32_t address = 0;      // READ / WRITE virtual address
    std::string text;          // PRINT: literal text
    std::string printVar;      // PRINT: optional variable appended after the text
    uint8_t sleepTicks = 0;
    int loopCount = 1;
    std::vector<Instruction> subInstructions;
};

inline Operand makeLiteral(uint16_t v) { Operand o; o.value = v; return o; }
inline Operand makeVar(const std::string& n) { Operand o; o.isVar = true; o.name = n; return o; }

constexpr uint32_t SYMBOL_TABLE_BYTES = 64;   // 32 uint16 variables

// Used by "scheduler-start" and "screen -s". memSize is the process's memory in bytes.
inline std::vector<Instruction> generateRandomInstructions(int count, const std::string& procName,
                                                           uint32_t memSize, uint32_t frameSize) {
    std::vector<Instruction> list;
    static std::mt19937 rng(1337);

    // Data area = everything after the 64-byte symbol table.
    uint32_t dataBytes = (memSize > SYMBOL_TABLE_BYTES) ? memSize - SYMBOL_TABLE_BYTES : 0;
    uint32_t dataWords = dataBytes / 2;

    // Locality: a small hot set of data addresses reused most of the time.
    uint32_t hot[3] = {0, 0, 0};
    if (dataWords > 0) {
        for (int i = 0; i < 3; ++i)
            hot[i] = SYMBOL_TABLE_BYTES + (rng() % dataWords) * 2;
    }

    for (int i = 0; i < count; ++i) {
        Instruction inst;
        if (i == 0) {
            inst.type = InstructionType::DECLARE;       // x lives in the symbol table (page 0)
            inst.var1 = "x";
            inst.a = makeLiteral(0);
        } else if (dataWords > 0 && rng() % 100 < 35) {
            uint32_t addr = (rng() % 100 < 80) ? hot[rng() % 3]
                                               : SYMBOL_TABLE_BYTES + (rng() % dataWords) * 2;
            inst.address = addr;
            if (rng() % 2) {
                inst.type = InstructionType::WRITE;
                inst.a = makeLiteral((uint16_t)(rng() % 1000));
            } else {
                inst.type = InstructionType::READ;
                inst.var1 = "m";
            }
        } else if (i % 2 == 0) {
            inst.type = InstructionType::PRINT;
            inst.text = "Value from: ";
            inst.printVar = "x";
        } else {
            inst.type = InstructionType::ADD;
            inst.var1 = "x";
            inst.a = makeVar("x");
            inst.b = makeLiteral((uint16_t)((rng() % 10) + 1));
        }
        list.push_back(inst);
    }
    return list;
}

#endif // INSTRUCTION_H
