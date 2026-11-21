#include "MemoryManager.h"

#include <algorithm>
#include <cstdio>
#include <fstream>

MemoryManager::MemoryManager(uint64_t totalBytes, uint64_t frameBytes, std::string backingStorePath)
    : totalBytes_(totalBytes),
      frameBytes_(frameBytes),
      backingStorePath_(std::move(backingStorePath)),
      physical_(totalBytes, 0),
      frames_(totalBytes / frameBytes) {
    // Lowest frame numbers are handed out first.
    for (int frame = static_cast<int>(frames_.size()) - 1; frame >= 0; --frame) {
        freeFrames_.push_back(frame);
    }
    flushBackingStore();  // start with an empty backing store file
}

void MemoryManager::registerProcess(int pid, const std::string& name, uint64_t memoryBytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    // P = M / mem-per-frame; a process smaller than one frame still needs one page.
    size_t pages = static_cast<size_t>(std::max<uint64_t>(1, memoryBytes / frameBytes_));
    processes_[pid] = ProcessEntry{name, std::vector<int>(pages, -1)};
}

void MemoryManager::releaseProcess(int pid) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = processes_.find(pid);
    if (it == processes_.end()) {
        return;
    }
    for (int frame : it->second.pageTable) {
        if (frame < 0) {
            continue;
        }
        frames_[frame] = Frame{};
        freeFrames_.push_back(frame);
        loadOrder_.erase(std::find(loadOrder_.begin(), loadOrder_.end(), frame));
    }
    processes_.erase(it);

    for (auto page = backingStore_.begin(); page != backingStore_.end();) {
        if (page->first.first == pid) {
            page = backingStore_.erase(page);
            backingStoreDirty_ = true;
        } else {
            ++page;
        }
    }
}

uint16_t MemoryManager::read16(int pid, uint64_t address) {
    std::lock_guard<std::mutex> lock(mutex_);
    // Little-endian; each byte may live on a different page.
    uint16_t low = byteLocked(pid, address);
    uint16_t high = byteLocked(pid, address + 1);
    return static_cast<uint16_t>(low | (high << 8));
}

void MemoryManager::write16(int pid, uint64_t address, uint16_t value) {
    std::lock_guard<std::mutex> lock(mutex_);
    byteLocked(pid, address) = static_cast<uint8_t>(value & 0xFF);
    byteLocked(pid, address + 1) = static_cast<uint8_t>(value >> 8);
}

uint64_t MemoryManager::usedBytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return loadOrder_.size() * frameBytes_;
}

uint64_t MemoryManager::pagesPagedIn() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pagedIn_;
}

uint64_t MemoryManager::pagesPagedOut() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pagedOut_;
}

std::vector<MemoryManager::ProcessUsage> MemoryManager::residentProcesses() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ProcessUsage> usage;
    for (const auto& [pid, entry] : processes_) {
        uint64_t resident = 0;
        for (int frame : entry.pageTable) {
            if (frame >= 0) resident += frameBytes_;
        }
        if (resident > 0) {
            usage.push_back({pid, entry.name, resident});
        }
    }
    std::sort(usage.begin(), usage.end(), [](const auto& a, const auto& b) { return a.pid < b.pid; });
    return usage;
}

void MemoryManager::flushBackingStore() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (backingStoreDirty_) {
        writeBackingStoreLocked();
    }
}

uint8_t& MemoryManager::byteLocked(int pid, uint64_t address) {
    std::vector<int>& pageTable = processes_.at(pid).pageTable;
    size_t page = static_cast<size_t>(address / frameBytes_);
    if (pageTable[page] < 0) {
        pageFaultLocked(pid, page);
    }
    return physical_[static_cast<size_t>(pageTable[page]) * frameBytes_ + address % frameBytes_];
}

void MemoryManager::pageFaultLocked(int pid, size_t page) {
    int frame = takeFrameLocked();
    uint8_t* bytes = &physical_[static_cast<size_t>(frame) * frameBytes_];

    auto stored = backingStore_.find({pid, page});
    if (stored != backingStore_.end()) {
        std::copy(stored->second.begin(), stored->second.end(), bytes);
        backingStore_.erase(stored);
        backingStoreDirty_ = true;
    } else {
        // Never touched before: uninitialized memory reads as 0.
        std::fill(bytes, bytes + frameBytes_, 0);
    }

    frames_[frame] = Frame{pid, page};
    processes_.at(pid).pageTable[page] = frame;
    loadOrder_.push_back(frame);
    ++pagedIn_;
}

int MemoryManager::takeFrameLocked() {
    if (!freeFrames_.empty()) {
        int frame = freeFrames_.back();
        freeFrames_.pop_back();
        return frame;
    }

    // No free frame: evict the page that has been in memory the longest.
    int victim = loadOrder_.front();
    loadOrder_.pop_front();
    Frame& owner = frames_[victim];
    const uint8_t* bytes = &physical_[static_cast<size_t>(victim) * frameBytes_];
    backingStore_[{owner.pid, owner.page}] = std::vector<uint8_t>(bytes, bytes + frameBytes_);
    processes_.at(owner.pid).pageTable[owner.page] = -1;
    owner = Frame{};
    backingStoreDirty_ = true;
    ++pagedOut_;
    return victim;
}

void MemoryManager::writeBackingStoreLocked() {
    std::ofstream file(backingStorePath_, std::ios::trunc);
    if (!file) {
        return;  // e.g. the file is locked by another program; retried on the next flush
    }
    file << "CSOPESY backing store\n";
    file << "Page size: " << frameBytes_ << " bytes\n";
    file << "Pages stored: " << backingStore_.size() << "\n";
    file << "Format: <process name> (pid <id>) page <page number> [0x<start address>]: <bytes in hex>\n\n";

    char hex[24];
    for (const auto& [key, bytes] : backingStore_) {
        const auto& [pid, page] = key;
        auto process = processes_.find(pid);
        std::string name = process == processes_.end() ? "?" : process->second.name;
        std::snprintf(hex, sizeof(hex), "%X", static_cast<unsigned>(page * frameBytes_));
        file << name << " (pid " << pid << ") page " << page << " [0x" << hex << "]:";
        for (uint8_t byte : bytes) {
            std::snprintf(hex, sizeof(hex), " %02X", byte);
            file << hex;
        }
        file << "\n";
    }
    backingStoreDirty_ = false;
}
