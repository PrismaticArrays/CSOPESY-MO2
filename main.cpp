#include <iostream>
#include <sstream>
#include <string>
#include <algorithm>
#include "SystemEmulator.h"

#ifdef _WIN32
#include <windows.h>
#endif

static void printBanner() {
#ifdef _WIN32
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
    std::cout << "Last updated: 12-03-2026\n\n";
}

// Inside "screen -s/-r/-c": header once, then re-print on 'process-smi'.
static void enterProcessScreen(SystemEmulator& emu, const std::shared_ptr<Process>& proc) {
    std::cout << emu.processScreenText(proc);
    while (true) {
        std::cout << "\nroot:\\> ";
        std::string cmd;
        if (!std::getline(std::cin, cmd)) break;
        while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == ' ')) cmd.pop_back();
        if (cmd == "process-smi") std::cout << emu.processScreenText(proc);
        else if (cmd == "exit") break;
        else if (!cmd.empty()) std::cout << "Unknown screen command: " << cmd << "\n";
    }
}

static bool parseMem(const std::string& tok, uint32_t& out) {
    unsigned long long v = 0;
    if (!Config::parseUnsigned(tok, v) || !SystemEmulator::validProcessMem(v)) return false;
    out = (uint32_t)v;
    return true;
}

// screen -c <name> <mem> "<instructions>"
static void handleScreenC(SystemEmulator& emu, const std::string& line) {
    std::istringstream ss(line);
    std::string cmd, flag, name, memTok;
    ss >> cmd >> flag >> name >> memTok;
    if (name.empty() || memTok.empty()) {
        std::cout << "Usage: screen -c <process_name> <process_memory_size> \"<instructions>\"\n"; return;
    }
    uint32_t mem;
    if (!parseMem(memTok, mem)) { std::cout << "invalid memory allocation\n"; return; }

    size_t memPos = line.find(memTok, line.find(name) + name.size());
    size_t q1 = line.find('"', memPos + memTok.size());
    size_t q2 = line.rfind('"');
    if (q1 == std::string::npos || q2 == std::string::npos || q2 <= q1) { std::cout << "invalid command\n"; return; }
    std::string prog = line.substr(q1 + 1, q2 - q1 - 1);

    std::string err;
    auto p = emu.createProcess(name, mem, prog, true, err);
    if (!p) { std::cout << err << "\n"; return; }
    enterProcessScreen(emu, p);
}

int main() {
    SystemEmulator emu;
    printBanner();

    std::string input;
    while (true) {
        std::cout << "root:\\> ";
        if (!std::getline(std::cin, input)) break;
        while (!input.empty() && (input.back() == '\r' || input.back() == ' ')) input.pop_back();

        std::stringstream ss(input);
        std::string cmd;
        ss >> cmd;
        if (cmd.empty()) continue;

        if (cmd == "exit") break;
        if (cmd == "initialize") {
            if (emu.initialize()) std::cout << "Processor configuration initialized successfully.\n";
            continue;
        }
        if (!emu.isInitialized()) { std::cout << "Please initialize the application first using 'initialize'.\n"; continue; }

        if (cmd == "screen-ls") {
            std::cout << emu.getScreenListOutput() << "\n";
        } else if (cmd == "screen") {
            std::string flag, name, memTok;
            ss >> flag >> name >> memTok;
            if (flag == "-s") {
                if (name.empty() || memTok.empty()) { std::cout << "Usage: screen -s <process_name> <process_memory_size>\n"; continue; }
                uint32_t mem;
                if (!parseMem(memTok, mem)) { std::cout << "invalid memory allocation\n"; continue; }
                std::string err;
                auto p = emu.createProcess(name, mem, "", false, err);
                if (!p) std::cout << err << "\n"; else enterProcessScreen(emu, p);
            } else if (flag == "-c") {
                handleScreenC(emu, input);
            } else if (flag == "-r" && !name.empty()) {
                std::string msg;
                auto p = emu.attach(name, msg);
                if (p) enterProcessScreen(emu, p); else std::cout << msg << "\n";
            } else if (flag == "-ls") {
                std::cout << emu.getScreenListOutput() << "\n";
            } else {
                std::cout << "Usage: screen -s <name> <mem> | screen -c <name> <mem> \"<instructions>\" | screen -r <name> | screen -ls\n";
            }
        } else if (cmd == "scheduler-start" || cmd == "scheduler-test") {
            emu.startSchedulerGenerator();
            std::cout << "Batch process generator started.\n";
        } else if (cmd == "scheduler-stop") {
            emu.stopSchedulerGenerator();
            std::cout << "Batch process generator stopped.\n";
        } else if (cmd == "report-util") {
            std::string path;
            if (emu.generateReportUtil(path)) std::cout << "Report generated at " << path << "!\n";
            else std::cout << "Failed to generate report file.\n";
        } else if (cmd == "process-smi") {
            std::cout << emu.processSmi();
        } else if (cmd == "vmstat") {
            std::cout << emu.vmstat();
        } else {
            std::cout << "Unknown command: " << cmd << "\n";
        }
    }

    emu.stop();
    return 0;
}
