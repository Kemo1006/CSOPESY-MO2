#pragma once

#include <cstdint>
#include <string>

// Parameters read from config.txt by the "initialize" command.
struct Config {
    // From MO1 - OS Scheduler
    uint32_t numCpu = 4;
    std::string scheduler = "rr";  // "fcfs" or "rr"
    uint64_t quantumCycles = 5;
    uint64_t batchProcessFreq = 1;
    uint64_t minIns = 1000;
    uint64_t maxIns = 2000;
    uint64_t delayPerExec = 0;

    // From MO2 - Multitasking OS. All are powers of 2 in [2^6, 2^16] bytes.
    uint64_t maxOverallMem = 16384;
    uint64_t memPerFrame = 256;
    uint64_t minMemPerProc = 1024;
    uint64_t maxMemPerProc = 4096;

    bool isRoundRobin() const { return scheduler == "rr"; }
    uint64_t numFrames() const { return maxOverallMem / memPerFrame; }

    // Reads a space-separated "key value" file. Returns false and fills
    // `error` if the file is missing or a parameter is invalid.
    static bool load(const std::string& path, Config& out, std::string& error);
};

constexpr uint64_t MIN_MEMORY_SIZE = 64;     // 2^6
constexpr uint64_t MAX_MEMORY_SIZE = 65536;  // 2^16

// True if `bytes` is a power of 2 in [2^6, 2^16].
bool isValidMemorySize(uint64_t bytes);
