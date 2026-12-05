#include "Scheduler.h"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <sstream>

#include "Utils.h"

namespace {

// Wall-clock length of one CPU tick.
constexpr std::chrono::milliseconds TICK_DURATION{10};

// batch-process-freq is counted in batch ticks of 100 ms (10 CPU ticks), so
// processes execute faster than they are generated and the CPU can go idle.
constexpr uint64_t CPU_TICKS_PER_BATCH_TICK = 10;

// Longest "Waiting processes" list printed by screen -ls / report-util.
constexpr size_t MAX_WAITING_LISTED = 20;

const std::string DIVIDER = "--------------------------------------";
const std::string SMI_DIVIDER = "--------------------------------------------";
const std::string SMI_DOUBLE_DIVIDER = "============================================";

const std::string BACKING_STORE_FILE = "csopesy-backing-store.txt";

std::string batchProcessName(uint64_t number) {
    return (number < 10 ? "p0" : "p") + std::to_string(number);
}

// Rolls a memory size M in [low, high] that stays a power of 2.
uint64_t rollMemorySize(uint64_t low, uint64_t high) {
    int lowExponent = 0;
    int highExponent = 0;
    while ((1ULL << lowExponent) < low) ++lowExponent;
    while ((1ULL << highExponent) < high) ++highExponent;
    return 1ULL << util::randomRange(lowExponent, highExponent);
}

std::string formatUtilization(uint64_t used, uint64_t total) {
    double percent = 100.0 * static_cast<double>(used) / static_cast<double>(total);
    std::ostringstream out;
    if (used * 100 % total == 0) {
        out << used * 100 / total;
    } else {
        out << std::fixed << std::setprecision(2) << percent;
    }
    return out.str() + "%";
}

}  // namespace

Scheduler::Scheduler(const Config& config)
    : config_(config),
      memory_(config.maxOverallMem, config.memPerFrame, BACKING_STORE_FILE),
      cores_(config.numCpu),
      tickBarrier_(static_cast<std::ptrdiff_t>(config.numCpu) + 1) {}

Scheduler::~Scheduler() {
    shutdown();
}

void Scheduler::start() {
    for (uint32_t i = 0; i < config_.numCpu; ++i) {
        coreThreads_.emplace_back(&Scheduler::coreLoop, this, i);
    }
    clockThread_ = std::thread(&Scheduler::clockLoop, this);
}

void Scheduler::shutdown() {
    stopRequested_ = true;
    if (clockThread_.joinable()) {
        clockThread_.join();
    }
    for (std::thread& thread : coreThreads_) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    coreThreads_.clear();
    memory_.flushBackingStore();
}

std::shared_ptr<Process> Scheduler::createProcess(const std::string& name, uint64_t memoryBytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (processes_.count(name) > 0) {
        return nullptr;
    }
    uint64_t length = util::randomRange(config_.minIns, config_.maxIns);
    return admitLocked(name, memoryBytes, generateProgram(name, length, memoryBytes));
}

std::shared_ptr<Process> Scheduler::createProcess(const std::string& name, uint64_t memoryBytes,
                                                  std::vector<Instruction> program, bool customProcess,
                                                  bool allowOvercommit) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (processes_.count(name) > 0) {
        return nullptr;
    }
    return admitLocked(name, memoryBytes, std::move(program), customProcess, allowOvercommit);
}

std::shared_ptr<Process> Scheduler::findProcess(const std::string& name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = processes_.find(name);
    return it == processes_.end() ? nullptr : it->second;
}

uint64_t Scheduler::rollDefaultMemorySize() const {
    return rollMemorySize(config_.minMemPerProc, config_.maxMemPerProc);
}

bool Scheduler::startGenerating() {
    return !generating_.exchange(true);
}

bool Scheduler::stopGenerating() {
    return generating_.exchange(false);
}

std::string Scheduler::utilizationReport() const {
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<std::shared_ptr<Process>> running;
    for (const Core& core : cores_) {
        if (core.process) {
            running.push_back(core.process);
        }
    }

    // Processes that are not on a core and not finished: queued (Ready) or Sleeping.
    // Only the first MAX_WAITING_LISTED are listed so the report stays readable.
    std::vector<std::shared_ptr<Process>> waiting;
    waiting.insert(waiting.end(), readyQueue_.begin(), readyQueue_.end());
    waiting.insert(waiting.end(), sleeping_.begin(), sleeping_.end());
    size_t waitingShown = std::min(waiting.size(), MAX_WAITING_LISTED);

    size_t nameWidth = 10;
    for (size_t i = 0; i < waitingShown; ++i) nameWidth = std::max(nameWidth, waiting[i]->name().size() + 2);
    for (const auto& process : running) nameWidth = std::max(nameWidth, process->name().size() + 2);
    for (const auto& process : finished_) nameWidth = std::max(nameWidth, process->name().size() + 2);

    std::ostringstream out;
    out << "CPU utilization: " << formatUtilization(running.size(), cores_.size()) << "\n";
    out << "Cores used: " << running.size() << "\n";
    out << "Cores available: " << cores_.size() - running.size() << "\n";
    out << "\n" << DIVIDER << "\n";

    out << "Running processes:\n";
    for (const auto& process : running) {
        out << std::left << std::setw(static_cast<int>(nameWidth)) << process->name() << "("
            << util::formatTimestamp(process->createdAt()) << ")   Core: " << std::setw(4) << process->coreId
            << "   " << process->executedInstructions() << " / " << process->totalInstructions() << "\n";
    }

    out << "\nWaiting processes:\n";
    for (size_t i = 0; i < waitingShown; ++i) {
        const auto& process = waiting[i];
        out << std::left << std::setw(static_cast<int>(nameWidth)) << process->name() << "("
            << util::formatTimestamp(process->createdAt()) << ")   "
            << std::setw(13) << (process->state == ProcessState::Sleeping ? "Sleeping" : "Ready")
            << process->executedInstructions() << " / " << process->totalInstructions() << "\n";
    }
    if (waiting.size() > waitingShown) {
        out << "... and " << waiting.size() - waitingShown << " more waiting\n";
    }

    out << "\nFinished processes:\n";
    for (const auto& process : finished_) {
        // A process shut down by a memory access violation stops before its last instruction.
        bool terminated = process->state == ProcessState::Terminated;
        out << std::left << std::setw(static_cast<int>(nameWidth)) << process->name() << "("
            << util::formatTimestamp(process->finishedAt) << ")   " << std::setw(13)
            << (terminated ? "Terminated" : "Finished") << process->executedInstructions() << " / "
            << process->totalInstructions() << "\n";
    }
    out << DIVIDER << "\n";
    return out.str();
}

std::string Scheduler::processSmiReport() const {
    std::lock_guard<std::mutex> lock(mutex_);
    memory_.flushBackingStore();
    uint64_t total = memory_.totalBytes();
    uint64_t used = memory_.usedBytes();

    std::ostringstream out;
    out << SMI_DIVIDER << "\n";
    out << "| PROCESS-SMI V01.00 Driver Version: 01.00 |\n";
    out << SMI_DIVIDER << "\n";
    out << "CPU-Util: " << formatUtilization(coresInUseLocked(), cores_.size()) << "\n";
    out << "Memory Usage: " << used << "B / " << total << "B\n";
    out << "Memory Util: " << formatUtilization(used, total) << "\n";
    out << "\n" << SMI_DOUBLE_DIVIDER << "\n";
    out << "Running processes and memory usage:\n";
    out << SMI_DIVIDER << "\n";
    for (const MemoryManager::ProcessUsage& usage : memory_.residentProcesses()) {
        out << usage.name << " " << usage.residentBytes << "B\n";
    }
    out << SMI_DIVIDER << "\n";
    return out.str();
}

std::string Scheduler::vmstatReport() const {
    std::lock_guard<std::mutex> lock(mutex_);
    memory_.flushBackingStore();
    uint64_t total = memory_.totalBytes();
    uint64_t used = memory_.usedBytes();
    size_t active = coresInUseLocked();
    size_t inactive = readyQueue_.size() + sleeping_.size();

    std::ostringstream out;
    auto line = [&out](uint64_t value, const std::string& label) {
        out << std::right << std::setw(12) << value << " " << label << "\n";
    };
    line(total, "B total memory");
    line(used, "B used memory");
    line(total - used, "B free memory");
    line(active, "active processes");
    line(inactive, "inactive processes");
    line(idleCoreTicks_, "idle cpu ticks");
    line(activeCoreTicks_, "active cpu ticks");
    line(idleCoreTicks_ + activeCoreTicks_, "total cpu ticks");
    line(memory_.pagesPagedIn(), "pages paged in");
    line(memory_.pagesPagedOut(), "pages paged out");
    return out.str();
}

size_t Scheduler::coresInUseLocked() const {
    return static_cast<size_t>(
        std::count_if(cores_.begin(), cores_.end(), [](const Core& core) { return core.process != nullptr; }));
}

void Scheduler::clockLoop() {
    auto nextTick = std::chrono::steady_clock::now();
    while (true) {
        nextTick += TICK_DURATION;
        std::this_thread::sleep_until(nextTick);

        quitting_ = stopRequested_.load();
        if (quitting_) {
            tickBarrier_.arrive_and_wait();  // releases the cores so they can see quitting_
            return;
        }

        ++cpuTicks_;
        tickBarrier_.arrive_and_wait();  // cores execute this tick
        tickBarrier_.arrive_and_wait();  // all cores are done

        {
            std::lock_guard<std::mutex> lock(mutex_);
            countCoreTicksLocked();
            collectCoreResultsLocked();
            // With a frequency of 1, a new process is generated at the end of every batch tick
            // (CPU_TICKS_PER_BATCH_TICK CPU cycles).
            if (generating_ && cpuTicks_ % (config_.batchProcessFreq * CPU_TICKS_PER_BATCH_TICK) == 0) {
                generateBatchProcessLocked();
            }
            wakeSleepersLocked();
            dispatchLocked();
        }
        if (cpuTicks_ % 25 == 0) {
            memory_.flushBackingStore();  // keep csopesy-backing-store.txt current
        }
    }
}

void Scheduler::coreLoop(uint32_t coreId) {
    while (true) {
        tickBarrier_.arrive_and_wait();
        if (quitting_) {
            return;
        }
        Core& core = cores_[coreId];
        if (core.process) {
            core.result = core.process->executeTick(static_cast<int>(coreId), config_.delayPerExec);
        }
        tickBarrier_.arrive_and_wait();
    }
}

std::shared_ptr<Process> Scheduler::admitLocked(const std::string& name, uint64_t memoryBytes,
                                                std::vector<Instruction> program, bool customProcess,
                                                bool allowOvercommit) {
    int pid = nextPid_++;
    // Only the page table is set up here; frames are allocated by page faults
    // once the process runs on a CPU core.
    memory_.registerProcess(pid, name, memoryBytes);
    auto process = std::make_shared<Process>(pid, name, memoryBytes, std::move(program), memory_, customProcess,
                                             allowOvercommit);
    processes_.emplace(name, process);
    readyQueue_.push_back(process);
    return process;
}

void Scheduler::generateBatchProcessLocked() {
    std::string name;
    do {
        name = batchProcessName(nextBatchNumber_++);
    } while (processes_.count(name) > 0);
    uint64_t memoryBytes = rollMemorySize(config_.minMemPerProc, config_.maxMemPerProc);
    uint64_t length = util::randomRange(config_.minIns, config_.maxIns);
    admitLocked(name, memoryBytes, generateProgram(name, length, memoryBytes));
}

void Scheduler::countCoreTicksLocked() {
    // Busy-waiting on delay-per-exec keeps the process on the core, so it counts as active.
    size_t active = coresInUseLocked();
    activeCoreTicks_ += active;
    idleCoreTicks_ += cores_.size() - active;
}

void Scheduler::collectCoreResultsLocked() {
    for (Core& core : cores_) {
        if (!core.process) {
            continue;
        }
        std::shared_ptr<Process> process = core.process;
        ++process->ticksOnCore;

        switch (core.result.kind) {
            case TickResult::Kind::Finished:
                process->state = ProcessState::Finished;
                process->finishedAt = Process::Clock::now();
                finished_.push_back(process);
                memory_.releaseProcess(process->id());
                break;
            case TickResult::Kind::AccessViolation:
                process->state = ProcessState::Terminated;
                process->finishedAt = Process::Clock::now();
                finished_.push_back(process);
                memory_.releaseProcess(process->id());
                break;
            case TickResult::Kind::Sleep:
                // Executed SLEEP(X) this tick; it sits out the next X ticks.
                process->state = ProcessState::Sleeping;
                process->wakeTick = cpuTicks_ + core.result.sleepTicks + 1;
                sleeping_.push_back(process);
                break;
            case TickResult::Kind::Continue:
                if (config_.isRoundRobin() && process->ticksOnCore >= config_.quantumCycles) {
                    process->state = ProcessState::Ready;
                    readyQueue_.push_back(process);
                    break;
                }
                continue;  // keeps the core
        }
        process->coreId = -1;
        core.process.reset();
    }
}

void Scheduler::wakeSleepersLocked() {
    // Processes due on the next tick rejoin the ready queue now so they can be dispatched for it.
    auto stillSleeping = std::stable_partition(sleeping_.begin(), sleeping_.end(), [this](const auto& process) {
        return process->wakeTick > cpuTicks_ + 1;
    });
    for (auto it = stillSleeping; it != sleeping_.end(); ++it) {
        (*it)->state = ProcessState::Ready;
        readyQueue_.push_back(*it);
    }
    sleeping_.erase(stillSleeping, sleeping_.end());
}

void Scheduler::dispatchLocked() {
    size_t maxActiveCores = std::min<size_t>(cores_.size(), static_cast<size_t>(config_.numFrames()));
    size_t activeCores = coresInUseLocked();
    for (size_t i = 0; i < cores_.size() && activeCores < maxActiveCores && !readyQueue_.empty(); ++i) {
        if (cores_[i].process) {
            continue;
        }
        auto it = std::find_if(readyQueue_.begin(), readyQueue_.end(), [this](const auto& process) {
            return process->allowOvercommit() || process->memoryBytes() <= config_.maxOverallMem;
        });
        if (it == readyQueue_.end()) {
            break;
        }
        std::shared_ptr<Process> process = *it;
        readyQueue_.erase(it);
        process->state = ProcessState::Running;
        process->coreId = static_cast<int>(i);
        process->ticksOnCore = 0;
        cores_[i].process = process;
        cores_[i].result = {};
        ++activeCores;
    }
}
