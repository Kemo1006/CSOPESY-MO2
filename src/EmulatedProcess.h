#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "Instruction.h"
#include "MemoryManager.h"

// Terminated: shut down early by a memory access violation.
enum class ProcessState { Ready, Running, Sleeping, Finished, Terminated };

// Outcome of giving a process one CPU tick.
struct TickResult {
    enum class Kind { Continue, Sleep, Finished, AccessViolation };
    Kind kind = Kind::Continue;
    uint8_t sleepTicks = 0;
};

class Process {
public:
    using Clock = std::chrono::system_clock;

    Process(int id, std::string name, uint64_t memoryBytes, std::vector<Instruction> program,
            MemoryManager& memory, bool customProcess = false, bool allowOvercommit = false);
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    int id() const { return id_; }
    const std::string& name() const { return name_; }
    uint64_t memoryBytes() const { return memoryBytes_; }
    bool isCustomProcess() const { return customProcess_; }
    bool allowOvercommit() const { return allowOvercommit_; }
    Clock::time_point createdAt() const { return createdAt_; }
    uint64_t totalInstructions() const { return total_; }

    // Runs one CPU tick on `coreId`: either one busy-wait cycle of
    // delay-per-exec or the next instruction.
    TickResult executeTick(int coreId, uint64_t delayPerExec);

    uint64_t executedInstructions() const;
    bool isFinished() const;
    std::vector<std::string> logs() const;

    // Set when the process was shut down by a memory access violation.
    bool hasAccessViolation() const;
    Clock::time_point violationTime() const;
    uint64_t violationAddress() const;

    // Scheduling bookkeeping, guarded by the Scheduler's mutex.
    ProcessState state = ProcessState::Ready;
    int coreId = -1;
    uint64_t ticksOnCore = 0;
    uint64_t wakeTick = 0;
    Clock::time_point finishedAt{};

private:
    // One level of the FOR-loop stack; the bottom frame is the program itself.
    struct Frame {
        const std::vector<Instruction>* instructions;
        size_t pc;
        uint64_t iterationsLeft;
    };

    const Instruction* nextInstruction();
    // Returns false if the instruction caused a memory access violation.
    bool execute(const Instruction& instruction, int coreId);
    bool isValidAddress(uint64_t address) const;

    // Symbol table: each variable owns a 2-byte slot at address 2 * slot.
    // Returns -1 if the variable is new and the table is full.
    int slotFor(const std::string& name);
    uint16_t readVariable(const std::string& name);
    void writeVariable(const std::string& name, uint16_t value);
    uint16_t resolve(const Operand& operand);

    const int id_;
    const std::string name_;
    const uint64_t memoryBytes_;
    const bool customProcess_;
    const bool allowOvercommit_;
    const std::vector<Instruction> program_;
    const uint64_t total_;
    const Clock::time_point createdAt_;
    MemoryManager& memory_;

    mutable std::mutex mutex_;
    std::vector<Frame> frames_;
    std::unordered_map<std::string, int> symbolTable_;  // variable name -> slot
    std::vector<std::string> logs_;
    uint64_t executed_ = 0;
    uint64_t busyWait_ = 0;
    bool violated_ = false;
    Clock::time_point violationTime_{};
    uint64_t violationAddress_ = 0;
};
