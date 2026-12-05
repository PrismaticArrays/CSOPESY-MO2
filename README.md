# CSOPESY MO2 - Multitasking OS Emulator

A command-line operating system emulator written in C++17. It simulates a multi-core CPU with an FCFS or Round Robin
scheduler, processes that run a small instruction set, and a **demand-paging memory manager** with a text-file
**backing store**. Built for the CSOPESY Major Output 2 (Multitasking OS) specification.

**Entry point (`main()`):** `main.cpp`
**Developers:** Malicsi, Patrick - Marinas, Mervyn - Dumaran, Marc

---

## Table of contents
1. [Features](#features)
2. [Requirements](#requirements)
3. [Build](#build)
4. [Launch](#launch)
5. [Configuration (`config.txt`)](#configuration-configtxt)
6. [Command reference](#command-reference)
7. [Instruction set](#instruction-set)
8. [Example session](#example-session)
9. [How it works](#how-it-works)
10. [Output reference (`process-smi`, `vmstat`)](#output-reference)
11. [Project structure](#project-structure)
12. [Testing](#testing)
13. [Troubleshooting](#troubleshooting)
14. [Known limitations](#known-limitations)

---

## Features
- **Initialization gate:** nothing works until `initialize` has loaded and validated `config.txt`.
- **Two schedulers:** First-Come First-Served (non-preemptive) and Round Robin (time-sliced), selected in `config.txt`.
- **Demand paging:** pages are loaded only when referenced; page faults are handled before the instruction runs; FIFO page replacement.
- **Backing store:** evicted pages are written to `csopesy-backing-store.txt`, which can be opened at any time.
- **Per-process memory:** `screen -s <name> <size>` with sizes that are powers of two in [64, 65536] bytes.
- **Memory instructions:** `READ` / `WRITE` on uint16 values, with memory access violations that terminate the process.
- **User-defined programs:** `screen -c` runs 1-50 user-written instructions.
- **Monitoring:** `process-smi` (summary), `vmstat` (detailed), `screen -ls`, `report-util`.

## Requirements
- A C++17 compiler: `g++` 8+ (Linux, macOS, or MinGW-w64 / MSYS2 on Windows).
- POSIX threads (`-pthread`; included with MinGW-w64).
- `make` is optional.

## Build

**Linux / macOS / MSYS2 shell (with make):**
```bash
make
```

**Any platform (plain g++):**
```bash
g++ -std=c++17 -O2 -Wall -pthread main.cpp SystemEmulator.cpp Scheduler.cpp MemoryManager.cpp Instruction.cpp -o csopesy
```

**Windows (PowerShell / Command Prompt with MinGW-w64):**
```powershell
g++ -std=c++17 -O2 -Wall -pthread main.cpp SystemEmulator.cpp Scheduler.cpp MemoryManager.cpp Instruction.cpp -o csopesy.exe -static
```
If `-static` gives linker errors, drop it (the exe then needs the MinGW DLLs beside it).

**VS Code:** `Ctrl+Shift+B` runs the "Build csopesy (all sources)" task from `.vscode/tasks.json`.

All five `.cpp` files are required. Headers are found automatically.

## Launch
`config.txt` is read from the **current working directory**, so run the program from the folder that contains it:

```bash
./csopesy          # Linux / macOS
.\csopesy.exe      # Windows
```

Then type `initialize`. Until you do, every command except `exit` is rejected with
`Please initialize the application first using 'initialize'.`

Parameters are changed in `config.txt` only - **no recompiling is needed**. To change a parameter, edit the file,
restart the program, and run `initialize` again (`initialize` can run once per session).

## Configuration (`config.txt`)
Space-separated `key value` pairs, one per line. Quotes around `"rr"` / `"fcfs"` are optional. Windows (CRLF) line endings are fine.
Every value is range-checked on `initialize`; an invalid file prints an `ERROR:` line and the system stays uninitialized.

```text
num-cpu 4
scheduler "rr"
quantum-cycles 5
batch-process-freq 1
min-ins 1000
max-ins 2000
delays-per-exec 0
max-overall-mem 16384
mem-per-frame 256
min-mem-per-proc 512
max-mem-per-proc 4096
```

| Key | Range | Meaning |
|---|---|---|
| `num-cpu` | 1 - 128 | Number of CPU cores. |
| `scheduler` | `fcfs` / `rr` | Scheduling algorithm. |
| `quantum-cycles` | 1 - 2^32 | Round Robin time slice in CPU ticks. No effect under FCFS. |
| `batch-process-freq` | 1 - 2^32 | `scheduler-start` creates one process every N CPU ticks (1 = every tick). |
| `min-ins`, `max-ins` | 1 - 2^32 | Instruction count of each generated process is random in this range (`min-ins <= max-ins`). |
| `delays-per-exec` | 0 - 2^32 | Busy-wait ticks after each instruction; the process keeps its core. 0 = one instruction per tick. |
| `max-overall-mem` | 2^6 - 2^16 | Total physical memory in bytes (power of 2). |
| `mem-per-frame` | 2^6 - 2^16 | Frame / page size in bytes (power of 2). Frames = `max-overall-mem / mem-per-frame`; at least one frame is required. |
| `min-mem-per-proc`, `max-mem-per-proc` | 2^6 - 2^16 | A generated process gets a random power of two in this range (`min <= max`). |
| `tick-ms` *(optional, not in the spec)* | 1 - 1000 | Wall-clock length of one CPU tick. Default 1 ms. Omit it unless you need a slower or faster simulation. |

`delay-per-exec` is accepted as an alias of `delays-per-exec`. Missing memory keys fall back to defaults with a warning; unknown keys are ignored with a warning.

## Command reference

| Command | Description |
|---|---|
| `initialize` | Reads `config.txt`, builds the CPU cores and memory, starts the clock. Must be run first. |
| `scheduler-start` (alias `scheduler-test`) | Starts batch generation of processes named `p01`, `p02`, ... with random instructions (including `READ`/`WRITE`). |
| `scheduler-stop` | Stops batch generation. Existing processes keep running. |
| `screen -s <name> <mem>` | Creates a process with `<mem>` bytes and random instructions, then opens its screen. |
| `screen -c <name> <mem> "<instructions>"` | Creates a process from 1-50 semicolon-separated instructions, then opens its screen. |
| `screen -r <name>` | Opens a running process's screen. |
| `screen -ls` (alias `screen-ls`) | Shows CPU utilization, cores used/available, running, finished and terminated processes. |
| `process-smi` | Summary of memory and CPU usage with each process's resident memory. |
| `vmstat` | Detailed memory, CPU tick, paging and process statistics. |
| `report-util` | Saves the `screen -ls` report to `csopesy-log.txt`. |
| `exit` | Leaves a process screen; at the main menu, quits the emulator. |

**Inside a process screen:** `process-smi` refreshes the process's logs, instruction progress and memory info; `exit` returns to the main menu.

**Error messages**
- `invalid memory allocation` - memory size is not a power of 2 in [64, 65536].
- `invalid command` - `screen -c` instruction string is empty, has more than 50 instructions, or contains a malformed instruction.
- `Process <name> already exists.` - duplicate process name.
- `Process <name> not found.` - unknown process, or one that already finished.
- `Process <name> shut down due to memory access violation error that occurred at HH:MM:SS. 0xADDR invalid.` - the process was terminated by an out-of-range `READ`/`WRITE`.

## Instruction set

| Instruction | Effect |
|---|---|
| `PRINT("text")`, `PRINT("text" + var)` | Appends a line to the process log. |
| `DECLARE var value` | Declares a uint16 variable. |
| `ADD dst a b` | `dst = a + b`, clamped to 65535. `a`, `b` are variables or numbers. |
| `SUBTRACT dst a b` | `dst = a - b`, clamped to 0. |
| `SLEEP ticks` | Releases the CPU for the given number of ticks. |
| `READ var 0xADDR` | Reads the uint16 at the hex address into `var` (uninitialized memory reads as 0). |
| `WRITE 0xADDR value` | Writes a uint16 (number or variable) to the hex address. |

Rules:
- Variables are uint16 (2 bytes each), stored in the process's 64-byte **symbol table**: at most **32 variables**. Once the table is full, later instructions that would need a new variable are ignored.
- Using an undeclared variable as an `ADD`/`SUBTRACT` destination or `READ` target declares it; as a source it reads as 0.
- Numbers may be decimal or `0x` hex and are clamped to [0, 65535]. Addresses must be `0x` hex.
- Keywords are case-insensitive; variable names are case-sensitive.

## Example session
```text
root:\> initialize
Processor configuration initialized successfully.
root:\> screen -c process2 2048 "DECLARE varA 10; DECLARE varB 5; ADD varA varA varB; WRITE 0x500 varA; READ varC 0x500; PRINT(\"Result: \" + varC)"
...
root:\> process-smi
Process name: process2
Logs (showing latest entries):
(12/03/2026 12:52:47AM) Core:1 "Result: 15"

Finished!
root:\> exit
root:\> screen -c bad 256 "WRITE 0x500 1"
root:\> screen -r bad
Process bad shut down due to memory access violation error that occurred at 00:52:47. 0x500 invalid.
root:\> scheduler-start
Batch process generator started.
root:\> vmstat
```
Inside the quoted instruction string you can type the inner quotes plainly (`PRINT("Result: " + varC)`) or escaped (`\"`); both work.

## How it works
- **Clock and cores.** One tick thread advances a global tick counter. On every tick each core either runs one CPU cycle of its process or counts as idle, so `idle + active = total` ticks. Quantum, batch frequency and delays are all measured in ticks.
- **Schedulers.** FCFS and RR share one implementation (`Scheduler.cpp`); RR additionally preempts a process after `quantum-cycles` ticks and puts it at the back of the ready queue. `SLEEP` releases the core. Freed cores are refilled at the end of each tick so utilization stays accurate.
- **Address space.** `[0x00, 0x3F]` is the symbol table; `[0x40, memSize)` is data. A uint16 access is valid when `addr + 2 <= memSize`. Anything else is a **memory access violation**: the process is terminated and its memory released.
- **Demand paging.** Nothing is loaded at process creation. Before an instruction runs, every page it needs must be resident; a missing page triggers a fault: use a free frame, otherwise evict the **FIFO** victim (never a page the current instruction needs), write it to the backing store, then load the page. The fault repeats until a valid frame is found, then the instruction runs. Each page-in costs the process one extra tick. Faults only occur while the process is on a CPU core.
- **What faults.** `DECLARE`, `ADD`, `SUBTRACT`, and `PRINT` with variables touch the symbol-table page; `READ`/`WRITE` also touch the data page(s). A uint16 straddling a page boundary touches two pages.
- **Backing store.** `csopesy-backing-store.txt` lists the pages currently swapped out (`pid process page : hex bytes`). It is refreshed at most every 100 ms and always on `vmstat` and `exit`. Entries are removed when the page is paged back in or the process ends.
- **Batch processes** generate their instructions lazily from a seed, so thousands of queued processes use almost no RAM.
- **Thread safety.** One mutex guards all emulator state shared between the CLI thread and the tick thread.

## Output reference

**`process-smi`**
```text
--------------------------------------------------
| PROCESS-SMI V01.00        Driver Version: 01.00 |
--------------------------------------------------
CPU-Util: 100%
Memory Usage: 16384B / 16384B
Memory Util: 100%

==================================================
Running processes and memory usage:
--------------------------------------------------
p01             512B resident / 2048B allocated
p04             256B resident / 2048B allocated
--------------------------------------------------
```

**`vmstat`**
```text
           256 bytes total memory
             0 bytes used memory
           256 bytes free memory
          2060 idle cpu ticks
            44 active cpu ticks
          2104 total cpu ticks
            19 pages paged in
            15 pages paged out

             0 active processes (running on a core)
             0 inactive processes (ready/sleeping)
             1 finished processes
             0 processes terminated (memory violation)
            64 bytes per page/frame
             4 total frames
             0 used frames
             4 free frames
             0 pages currently in backing store (csopesy-backing-store.txt)
```
Used memory = bytes held by resident pages. Paged out counts every eviction to the backing store; paged in counts every fault serviced (including first-touch zero pages).

## Project structure
```text
main.cpp               CLI loop, screen -s/-c/-r/-ls, process screens
SystemEmulator.h/.cpp  Owns config, memory, scheduler, process table, clock thread; builds process-smi / vmstat / reports
Scheduler.h/.cpp       FCFS + Round Robin, per-tick execution, page-fault handling before each instruction
MemoryManager.h/.cpp   Frames, page tables, FIFO replacement, backing store file
Process.h              Process state, page table, symbol table, logs
Instruction.h/.cpp     Instruction set, user-program parser, lazy random instruction generator
Config.h               config.txt parsing and validation
config.txt             Runtime parameters
tests/sim_test.cpp     Deterministic regression tests
Makefile               make / make test / make clean
```
Files created at runtime: `csopesy-backing-store.txt`, `csopesy-log.txt` (both git-ignored).

## Testing
```bash
make test
```
Runs 15 deterministic checks (no timing dependence, with AddressSanitizer/UBSan): RR and FCFS ordering, demand paging, eviction and
backing-store round trips with only 2 frames, memory access violations, and `delays-per-exec` tick accounting. Re-run after any change to the scheduler or memory manager.

## Troubleshooting

| Symptom | Fix |
|---|---|
| `ERROR: Config file 'config.txt' not found.` | Run the program from the folder containing `config.txt`. |
| `ERROR: memory parameters must be powers of 2 in [64, 65536].` | Fix the four memory keys in `config.txt`. |
| `ERROR: mem-per-frame must not exceed max-overall-mem` | Make `max-overall-mem / mem-per-frame >= 2`. |
| `Please initialize the application first...` | Type `initialize` first. |
| `ERROR: System already initialized.` | Restart the program to load a changed config. |
| Linker errors about `pthread` | Add `-pthread`; on MinGW try without `-static`. |
| Include errors on Linux | File names are case-sensitive; use the names exactly as in this repo (`Config.h`, `Instruction.h`, ...). |
| Process screen shows no logs right after `screen -s` | The process may not have run yet; type `process-smi` to refresh. |

A generated process whose configured memory allocation exceeds physical memory is parked in a blocked state. This matches the insufficient-memory assessment scenario and prevents repeated page-fault attempts that cannot be satisfied.\n\n## Known limitations
- `FOR` loops are not supported (neither in generated programs nor in `screen -c`).
- Addresses `0x00`-`0x3F` overlap the symbol table; writing there overwrites variables (they are not rejected as violations).
- The backing-store file mirrors an in-memory copy and can lag by up to 100 ms between flushes.
