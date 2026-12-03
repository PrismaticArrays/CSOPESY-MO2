# CSOPESY MO2 - Multitasking OS Emulator (demand paging + backing store)

Entry point (`main()`): **`main.cpp`**.  Group: Malicsi, Patrick - Marinas, Mervyn - Dumaran, Marc.

## Build & run
```bash
make                      # g++ -std=c++17 -pthread  ->  ./csopesy      (Linux / MSYS2)
make test                 # deterministic scheduler + paging regression tests (tests/sim_test.cpp)
```
Windows (PowerShell / MinGW-w64), from this folder:
```powershell
g++ -std=c++17 -O2 -pthread main.cpp SystemEmulator.cpp Scheduler.cpp MemoryManager.cpp Instruction.cpp -o csopesy.exe -static
.\csopesy.exe
```
`config.txt` must be in the working directory. Change parameters only - no recompiling is needed.

## config.txt
Space-separated `key value` lines (quotes around `"rr"` / `"fcfs"` are optional). Every value is range-checked on `initialize`.

| key | range | meaning |
|---|---|---|
| num-cpu | 1-128 | CPU cores |
| scheduler | fcfs / rr | algorithm |
| quantum-cycles | 1-2^32 | RR time slice, in CPU ticks |
| batch-process-freq | 1-2^32 | `scheduler-start` spawns one process every N **CPU ticks** |
| min-ins / max-ins | 1-2^32 | instructions per generated process |
| delays-per-exec | 0-2^32 | busy-wait ticks after each instruction (process keeps the core) |
| max-overall-mem | 2^6-2^16 | physical memory (bytes) |
| mem-per-frame | 2^6-2^16 | frame = page size (bytes); frames = max-overall-mem / mem-per-frame (>= 2) |
| min-mem-per-proc / max-mem-per-proc | 2^6-2^16 | process memory is a random power of two in this range |
| tick-ms *(optional, not in spec)* | 1-1000 | wall-clock length of one tick, default 1 ms |

## Commands
`initialize` must be run first; everything else (except `exit`) is rejected until then.

| command | effect |
|---|---|
| `scheduler-start` / `scheduler-test` / `scheduler-stop` | start / stop batch generation (`p01`, `p02`, ... with random PRINT/DECLARE/ADD/SUBTRACT/SLEEP/READ/WRITE) |
| `screen -s <name> <mem>` | create a process (random instructions) and attach. `<mem>` = power of 2 in [64, 65536], else `invalid memory allocation` |
| `screen -c <name> <mem> "<instr; instr; ...>"` | create a process from 1-50 user instructions, else `invalid command` |
| `screen -r <name>` | attach. Finished/unknown -> `Process <name> not found.`; killed by a violation -> `Process <name> shut down due to memory access violation error that occurred at HH:MM:SS. 0xADDR invalid.` |
| `screen -ls` | cores used/available, running, finished and terminated processes |
| `process-smi` | summary: CPU util, memory usage/util, per-process resident memory (inside a process screen: that process's logs/progress) |
| `vmstat` | total/used/free memory, idle/active/total CPU ticks, pages paged in/out, process and frame counts |
| `report-util` | writes the `screen -ls` report to `csopesy-log.txt` |
| `exit` | leave a process screen / quit |

Instruction set: `PRINT("text" + var)`, `DECLARE var value`, `ADD dst a b`, `SUBTRACT dst a b`, `SLEEP ticks`,
`READ var 0xADDR`, `WRITE 0xADDR value|var`.  uint16 values are clamped to [0, 65535].

## Design
* **Clock** - one tick thread advances a global tick counter; each tick every core executes one CPU cycle or counts as idle
  (`idle + active = total` ticks, shown by `vmstat`). `batch-process-freq`, `quantum-cycles`, `delays-per-exec` are all in ticks.
* **Scheduler** (`Scheduler.cpp`) - FCFS and RR share one implementation; RR preempts after `quantum-cycles` ticks. SLEEP releases the core.
* **Address space** - `[0x00,0x3F]` is the 64-byte symbol table (32 x uint16, variables live in emulated memory);
  `[0x40, memSize)` is data. Valid uint16 access: `addr + 2 <= memSize`; anything else is a memory access violation and
  the process is terminated. Writing into `[0x00,0x3F]` overwrites variables (like a real stack smash).
* **Demand paging** (`MemoryManager.cpp`) - nothing is loaded at creation. Before an instruction runs, every page it needs is made
  resident; a missing page is a page fault: take a free frame, else evict the FIFO victim (never a page the current instruction
  needs), write it to the backing store, load the page. Each page-in costs the process one extra tick. Faults only happen while the
  process holds a CPU core. Variable instructions fault on the symbol-table page; READ/WRITE fault on the data page(s).
* **Backing store** - pages that are swapped out are listed in `csopesy-backing-store.txt` (rewritten at most every 100 ms,
  and always on `vmstat`/`exit`); pages are removed from it when paged back in or when the process ends.
* **Memory footprint of processes** - batch processes generate their instructions lazily from a seed, so thousands of queued
  processes cost almost no RAM.
* **Threading** - one mutex protects all emulator state (CLI thread vs. tick thread).
