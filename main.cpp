#include <iostream>
#include <sstream>
#include <string>
#include <algorithm>
#include <iomanip>
#include "SystemEmulator.h"
#include "InstructionParser.h"

#ifdef _WIN32
#include <windows.h>
#endif

void printBanner() {
#ifdef _WIN32
    UINT oldCP = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
#endif

    std::cout << "  ___  ____   ___  ____  _____ ____  _  _\n";
    std::cout << " / __)/ ___)/ _ \\(  _ \\(  _  )/ ___)( \\/ )\n";
    std::cout << "( (__ \\___ \\( (_) ))___/ )(_)( \\___ \\ \\  /\n";
    std::cout << " \\___)(____/\\___/(__)  (____/ (____/ (__/ \n\n";
    std::cout << "Welcome to CSOPESY Emulator!\n";
    std::cout << "Developers:\n";
    std::cout << "Malicsi, Patrick\n";
    std::cout << "Marinas, Mervyn\n";
    std::cout << "Dumaran, Marc\n";
    std::cout << "Last updated: 11-02-2026\n\n";

#ifdef _WIN32
    SetConsoleOutputCP(oldCP);
#endif
}

void printViolation(const std::shared_ptr<Process>& proc) {
    std::cout << "Process " << proc->name << " shut down due to memory access violation error that occurred at "
              << proc->violationTime << ". 0x" << std::hex << std::uppercase << proc->violationAddr
              << std::dec << " invalid.\n";
}

void enterProcessScreen(const std::shared_ptr<Process>& proc) {
    while (true) {
        {
            std::lock_guard<std::mutex> lock(proc->processMutex);
            std::cout << "\nProcess name: " << proc->name << "\n";
            std::cout << "ID: " << proc->id << "\n";
            std::cout << "Logs (showing latest entries):\n";

            // Cap output to the latest 20 log lines to eliminate terminal flooding when delay-per-exec is 0
            int totalLogs = static_cast<int>(proc->logs.size());
            int startIdx = std::max(0, totalLogs - 20);
            for (int i = startIdx; i < totalLogs; ++i) {
                std::cout << proc->logs[i] << "\n";
            }

            if (proc->state == ProcessState::TERMINATED) {
                std::cout << "\n";
                printViolation(proc);
            } else if (proc->state == ProcessState::FINISHED) {
                std::cout << "\nFinished!\n";
            } else {
                std::cout << "\nCurrent instruction line: " << proc->currentLine << "\n";
                std::cout << "Lines of code: " << proc->totalLines << "\n";
            }
        }

        std::cout << "\nroot:\\> ";
        std::string cmd;
        if (!std::getline(std::cin, cmd)) break;

        if (cmd == "process-smi") {
            continue;
        } else if (cmd == "exit") {
            break;
        } else if (!cmd.empty()) {
            std::cout << "Unknown screen command: " << cmd << "\n";
        }
    }
}

int main() {
    SystemEmulator emulator;
    printBanner();

    std::string input;
    while (true) {
        std::cout << "root:\\> ";
        if (!std::getline(std::cin, input)) break;

        std::stringstream ss(input);
        std::string cmd;
        ss >> cmd;

        // Alias screen-ls (without space) to screen -ls
        if (cmd == "screen-ls") {
            if (emulator.isInitialized()) {
                std::cout << emulator.getScreenListOutput() << "\n";
            } else {
                std::cout << "Please initialize the application first using 'initialize'.\n";
            }
            continue;
        }

        if (cmd == "exit") {
            break;
        } else if (cmd == "initialize") {
            if (emulator.initialize()) {
                std::cout << "Processor configuration initialized successfully.\n";
            }
        } else if (!emulator.isInitialized()) {
            std::cout << "Please initialize the application first using 'initialize'.\n";
        } else if (cmd == "screen") {
            std::string flag, procName;
            ss >> flag >> procName;

            if (flag == "-s" && !procName.empty()) {
                // screen -s <name> <process_memory_size>
                long long size = -1;
                if (!(ss >> size) || !isValidMemSize((unsigned long long)(size < 0 ? 0 : size))) {
                    std::cout << "invalid memory allocation\n";
                } else {
                    emulator.createProcess(procName, (uint32_t)size);
                    auto proc = emulator.findProcess(procName);
                    if (proc) enterProcessScreen(proc);
                }
            } else if (flag == "-r" && !procName.empty()) {
                auto proc = emulator.findProcess(procName);
                if (proc && proc->state == ProcessState::TERMINATED) {
                    printViolation(proc);
                } else if (proc && proc->state != ProcessState::FINISHED) {
                    enterProcessScreen(proc);
                } else {
                    std::cout << "Process " << procName << " not found.\n";
                }
            } else if (flag == "-ls") {
                std::cout << emulator.getScreenListOutput() << "\n";
            } else if (flag == "-c" && !procName.empty()) {
                // screen -c <name> <process_memory_size> "<instructions>"
                long long size = -1;
                ss >> size;
                std::string rest;
                std::getline(ss, rest);
                size_t q1 = rest.find('"'), q2 = rest.rfind('"');

                if (!isValidMemSize((unsigned long long)(size < 0 ? 0 : size))) {
                    std::cout << "invalid memory allocation\n";
                } else {
                    std::vector<Instruction> insts;
                    bool ok = (q1 != std::string::npos && q2 > q1) &&
                              parser::parseInstructions(
                                  parser::unescapeQuotes(rest.substr(q1 + 1, q2 - q1 - 1)), insts) &&
                              insts.size() >= 1 && insts.size() <= 50;
                    if (!ok) {
                        std::cout << "invalid command\n";
                    } else {
                        emulator.createProcessWithInstructions(procName, (uint32_t)size, insts);
                        auto proc = emulator.findProcess(procName);
                        if (proc) enterProcessScreen(proc);
                    }
                }
            } else {
                std::cout << "Usage: screen -s <name> | screen -r <name> | screen -ls\n";
            }
        // Accepts both scheduler-start and scheduler-test aliases
        } else if (cmd == "scheduler-start" || cmd == "scheduler-test") {
            emulator.startSchedulerGenerator();
            std::cout << "Batch process generator started.\n";
        } else if (cmd == "scheduler-stop") {
            emulator.stopSchedulerGenerator();
            std::cout << "Batch process generator stopped.\n";
        } else if (cmd == "process-smi") {
            std::cout << emulator.getProcessSmi() << "\n";
        } else if (cmd == "vmstat") {
            std::cout << emulator.getVmStat() << "\n";
        } else if (cmd == "report-util") {
            emulator.generateReportUtil();
        } else if (!cmd.empty()) {
            std::cout << "Unknown command: " << cmd << "\n";
        }
    }

    emulator.stop();
    return 0;
}