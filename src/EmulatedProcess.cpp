#include "EmulatedProcess.h"

#include <limits>

#include "Utils.h"

namespace {

uint16_t clampUint16(int64_t value) {
    if (value < 0) return 0;
    if (value > std::numeric_limits<uint16_t>::max()) return std::numeric_limits<uint16_t>::max();
    return static_cast<uint16_t>(value);
}

}  // namespace

Process::Process(int id, std::string name, uint64_t memoryBytes, std::vector<Instruction> program,
                 MemoryManager& memory, bool customProcess, bool allowOvercommit)
    : id_(id),
      name_(std::move(name)),
      memoryBytes_(memoryBytes),
      customProcess_(customProcess),
      allowOvercommit_(allowOvercommit),
      program_(std::move(program)),
      total_(countInstructions(program_)),
      createdAt_(Clock::now()),
      memory_(memory) {
    frames_.push_back({&program_, 0, 1});
}

TickResult Process::executeTick(int coreId, uint64_t delayPerExec) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (violated_) {
        return {TickResult::Kind::AccessViolation};
    }
    if (executed_ >= total_) {
        return {TickResult::Kind::Finished};
    }
    if (busyWait_ > 0) {
        --busyWait_;
        return {};
    }

    const Instruction* instruction = nextInstruction();
    if (instruction == nullptr) {
        executed_ = total_;
        return {TickResult::Kind::Finished};
    }
    if (!execute(*instruction, coreId)) {
        return {TickResult::Kind::AccessViolation};
    }
    ++executed_;

    if (executed_ >= total_) {
        return {TickResult::Kind::Finished};
    }
    if (instruction->type == InstructionType::Sleep && instruction->sleepTicks > 0) {
        return {TickResult::Kind::Sleep, instruction->sleepTicks};
    }
    busyWait_ = delayPerExec;
    return {};
}

uint64_t Process::executedInstructions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return executed_;
}

bool Process::isFinished() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return executed_ >= total_;
}

std::vector<std::string> Process::logs() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return logs_;
}

bool Process::hasAccessViolation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return violated_;
}

Process::Clock::time_point Process::violationTime() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return violationTime_;
}

uint64_t Process::violationAddress() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return violationAddress_;
}

const Instruction* Process::nextInstruction() {
    while (!frames_.empty()) {
        Frame& frame = frames_.back();
        if (frame.pc >= frame.instructions->size()) {
            if (--frame.iterationsLeft > 0) {
                frame.pc = 0;
            } else {
                frames_.pop_back();
            }
            continue;
        }

        const Instruction& instruction = (*frame.instructions)[frame.pc++];
        if (instruction.type != InstructionType::For) {
            return &instruction;
        }
        if (instruction.repeats > 0 && !instruction.body.empty()) {
            frames_.push_back({&instruction.body, 0, instruction.repeats});
        }
    }
    return nullptr;
}

bool Process::execute(const Instruction& instruction, int coreId) {
    switch (instruction.type) {
        case InstructionType::Print: {
            std::string message;
            for (const PrintPart& part : instruction.printParts) {
                message += part.isVariable ? std::to_string(readVariable(part.text)) : part.text;
            }
            logs_.push_back("(" + util::formatTimestamp(Clock::now()) + ") Core:" + std::to_string(coreId) + " \"" +
                            message + "\"");
            break;
        }
        case InstructionType::Declare:
            writeVariable(instruction.target, instruction.lhs.value);
            break;
        case InstructionType::Add: {
            int64_t sum = static_cast<int64_t>(resolve(instruction.lhs)) + resolve(instruction.rhs);
            writeVariable(instruction.target, clampUint16(sum));
            break;
        }
        case InstructionType::Subtract: {
            int64_t difference = static_cast<int64_t>(resolve(instruction.lhs)) - resolve(instruction.rhs);
            writeVariable(instruction.target, clampUint16(difference));
            break;
        }
        case InstructionType::Read:
            if (!isValidAddress(instruction.address)) {
                violated_ = true;
                violationTime_ = Clock::now();
                violationAddress_ = instruction.address;
                return false;
            }
            writeVariable(instruction.target, memory_.read16(id_, instruction.address));
            break;
        case InstructionType::Write:
            if (!isValidAddress(instruction.address)) {
                violated_ = true;
                violationTime_ = Clock::now();
                violationAddress_ = instruction.address;
                return false;
            }
            memory_.write16(id_, instruction.address, resolve(instruction.lhs));
            break;
        case InstructionType::Sleep:
            // The scheduler moves the process off the CPU; see executeTick.
            break;
        case InstructionType::For:
            // Expanded by nextInstruction, never executed directly.
            break;
    }
    return true;
}

bool Process::isValidAddress(uint64_t address) const {
    // A uint16 occupies [address, address + 1], which must be inside the process memory.
    return address < memoryBytes_ && memoryBytes_ - address >= 2;
}

int Process::slotFor(const std::string& name) {
    auto it = symbolTable_.find(name);
    if (it != symbolTable_.end()) {
        return it->second;
    }
    size_t maxSlots = std::min<size_t>(MAX_VARIABLES, static_cast<size_t>(memoryBytes_ / 2));
    if (symbolTable_.size() >= maxSlots) {
        return -1;  // symbol table full: the declaration is ignored
    }
    int slot = static_cast<int>(symbolTable_.size());
    symbolTable_.emplace(name, slot);
    // Undeclared variables are automatically declared with a value of 0.
    memory_.write16(id_, static_cast<uint64_t>(slot) * 2, 0);
    return slot;
}

uint16_t Process::readVariable(const std::string& name) {
    int slot = slotFor(name);
    return slot < 0 ? 0 : memory_.read16(id_, static_cast<uint64_t>(slot) * 2);
}

void Process::writeVariable(const std::string& name, uint16_t value) {
    int slot = slotFor(name);
    if (slot >= 0) {
        memory_.write16(id_, static_cast<uint64_t>(slot) * 2, value);
    }
}

uint16_t Process::resolve(const Operand& operand) {
    return operand.isVariable ? readVariable(operand.variable) : operand.value;
}
