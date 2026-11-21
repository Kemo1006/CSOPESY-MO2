# CSOPESY-MO2: Multitasking OS

A command-line OS emulator with a CPU scheduler (FCFS / Round Robin) and a demand-paging memory manager, built for CSOPESY Major Output 2.

## Developers

- Colcol, Llandro Massimo
- Ong, Kyle Edward
- Tayzon, Hannah Moriah

## Building

Requires g++ with C++20 support on Windows (e.g. MSYS2 UCRT64).

```
build.bat
```

This produces `csopesy.exe` in the project folder. The entry point (`main`) is in [src/main.cpp](src/main.cpp).

## Running

```
csopesy.exe
```

`config.txt` must be in the folder you run `csopesy.exe` from. Type `initialize` first; no other command is recognized before it.

## Commands

### Main menu

| Command | Description |
|---|---|
| `initialize` | Read `config.txt` and start the scheduler |
| `screen -s <name> <mem>` | Create a process with `<mem>` bytes of memory and attach to its screen |
| `screen -c <name> <mem> "<instructions>"` | Create a process that runs 1–50 semicolon-separated instructions |
| `screen -r <name>` | Reattach to a running process |
| `screen -ls` | Show CPU utilization and running, waiting and finished processes |
| `scheduler-start` | Start generating dummy processes |
| `scheduler-stop` | Stop generating dummy processes |
| `report-util` | Save the `screen -ls` report to `csopesy-log.txt` |
| `process-smi` | Summarized CPU/memory utilization and the memory used by each process |
| `vmstat` | Detailed memory, CPU tick and paging statistics |
| `exit` | Quit the emulator |

### Inside a process screen

| Command | Description |
|---|---|
| `process-smi` | Show the process's logs and current instruction line |
| `exit` | Return to the main menu |

### Example

```
screen -c process2 2048 "DECLARE varA 10; DECLARE varB 5; ADD varA varA varB; WRITE 0x500 varA; READ varC 0x500; PRINT(\"Result: \" + varC)"
```

## Process instructions

| Instruction | Description |
|---|---|
| `PRINT("text" + var)` | Print a message; text and variables can be joined with `+` |
| `DECLARE var value` | Declare a uint16 variable |
| `ADD var a b` / `SUBTRACT var a b` | `var = a + b` / `var = a - b` (each operand is a variable or a number) |
| `SLEEP ticks` | Give up the CPU for the given number of ticks |
| `FOR([instructions], repeats)` | Repeat instructions; up to 3 levels of nesting |
| `READ var 0xADDR` | Read the uint16 at a hexadecimal address into `var` (uninitialized memory reads as 0) |
| `WRITE 0xADDR value` | Write a uint16 to a hexadecimal address |

uint16 values are clamped to [0, 65535]. Variables are stored in a 64-byte symbol table at the start of each process's memory (2 bytes each, at most 32 variables; any further declarations are ignored). Reading or writing outside the process's memory shuts the process down with a memory access violation, which `screen -r` reports.

## config.txt

Space-separated `key value` pairs:

| Parameter | Description | Range |
|---|---|---|
| `num-cpu` | Number of CPU cores | [1, 128] |
| `scheduler` | `"fcfs"` or `"rr"` | |
| `quantum-cycles` | Round Robin time slice, in CPU cycles | [1, 2^32] |
| `batch-process-freq` | How often `scheduler-start` generates a process | [1, 2^32] |
| `min-ins` / `max-ins` | Instructions per generated process | [1, 2^32] |
| `delay-per-exec` | Busy-wait cycles between instructions | [0, 2^32] |
| `max-overall-mem` | Total memory, in bytes | power of 2 in [64, 65536] |
| `mem-per-frame` | Frame size, which is also the page size, in bytes | power of 2 in [64, 65536] |
| `min-mem-per-proc` / `max-mem-per-proc` | Memory per generated process, in bytes | power of 2 in [64, 65536] |

Process memory sizes given to `screen -s` and `screen -c` follow the same rule: a power of 2 between 64 and 65536 bytes.

## Memory management

- Physical memory (`max-overall-mem` bytes) is allocated on startup and split into `max-overall-mem / mem-per-frame` frames.
- Each process has a page table over its own virtual address space. A page is loaded into a frame only when the process first touches it (demand paging).
- When no frame is free, the page that has been in memory the longest is evicted (FIFO) to the backing store.
- The backing store is written to `csopesy-backing-store.txt` in the folder you run `csopesy.exe` from, and can be opened at any time.
- A process's frames and backing store pages are freed when it finishes or is shut down.

## Source files

| File | Contents |
|---|---|
| [src/main.cpp](src/main.cpp) | Entry point |
| [src/Console.cpp](src/Console.cpp) | Main menu, command recognition, process screens |
| [src/Config.cpp](src/Config.cpp) | `config.txt` loading and validation |
| [src/Scheduler.cpp](src/Scheduler.cpp) | CPU scheduler, core threads, `screen -ls` / `process-smi` / `vmstat` reports |
| [src/EmulatedProcess.cpp](src/EmulatedProcess.cpp) | Process execution, symbol table, memory access checks |
| [src/Instruction.cpp](src/Instruction.cpp) | Instruction generation and the `screen -c` parser |
| [src/MemoryManager.cpp](src/MemoryManager.cpp) | Demand paging, FIFO page replacement, backing store |
| [src/Utils.cpp](src/Utils.cpp) | Time formatting, string and random helpers |
