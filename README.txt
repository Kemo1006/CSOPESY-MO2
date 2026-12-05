CSOPESY-MO2: Multitasking OS
============================

Group Number: 19
Developers:
- Colcol, Llandro Massimo
- Ong, Kyle Edward
- Tayzon, Hannah Moriah

Entry Point (main function):
- src/main.cpp (int main())

Build Instructions:
1. Ensure g++ with C++20 support is installed on Windows (e.g., MSYS2 UCRT64 at C:\msys64\ucrt64\bin\g++.exe).
2. Run build.bat from the project root directory (or use VS Code Run/Debug via .vscode\tasks.json and .vscode\launch.json).
   This compiles src\*.cpp and produces csopesy.exe in the project root directory.

Run Instructions:
1. Ensure config.txt is located in the same working directory as csopesy.exe.
2. Run csopesy.exe (or launch via VS Code Run/Debug).
3. Enter "initialize" first to load config.txt and start the scheduler and memory manager.
   No other command (except "exit") is recognized before "initialize".

Supported Main Menu Commands:
- initialize                              Load config.txt and start the OS emulator
- screen -s <name> <memory_size>          Create a process (memory in [64, 65536], power of 2) and attach
- screen -c <name> [<memory_size>] "<instructions>"
                                          Create a process with 1-50 semicolon-separated instructions
- screen -r <name>                        Reattach to a process screen or view access violation error
- screen -ls / screen-ls                  Display CPU utilization and running/waiting/finished processes
- scheduler-start / scheduler-test        Start generating batch processes
- scheduler-stop                          Stop generating batch processes
- report-util                             Write utilization report to csopesy-log.txt
- process-smi                             Show summarized CPU/memory usage and resident processes
- vmstat                                  Show detailed memory, CPU ticks, and paging statistics
- exit                                    Shut down the emulator

Backing Store:
- Written to csopesy-backing-store.txt in the working directory.
