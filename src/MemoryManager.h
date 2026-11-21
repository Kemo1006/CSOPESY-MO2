#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Demand-paging memory manager.
//
// Physical memory is pre-allocated on startup as max-overall-mem bytes split
// into frames of mem-per-frame bytes. Each process gets a page table over its
// own virtual address space [0, memory size), with pages the same size as
// frames. A page is only brought into a frame when the process touches it
// (a page fault). If no frame is free, the page that was loaded first (FIFO)
// is evicted to the backing store, which is mirrored to a text file.
//
// All methods are thread safe; each read/write is atomic, including any page
// faults it triggers.
class MemoryManager {
public:
    struct ProcessUsage {
        int pid;
        std::string name;
        uint64_t residentBytes;
    };

    MemoryManager(uint64_t totalBytes, uint64_t frameBytes, std::string backingStorePath);

    // Creates an empty page table; no frames are allocated until a page fault.
    void registerProcess(int pid, const std::string& name, uint64_t memoryBytes);
    // Frees the process's frames and backing store pages.
    void releaseProcess(int pid);

    // Accesses a uint16 at a virtual address. The caller must have checked that
    // [address, address + 1] is inside the process's memory. Pages that are not
    // in a frame are paged in first.
    uint16_t read16(int pid, uint64_t address);
    void write16(int pid, uint64_t address, uint16_t value);

    uint64_t totalBytes() const { return totalBytes_; }
    uint64_t usedBytes() const;
    uint64_t pagesPagedIn() const;
    uint64_t pagesPagedOut() const;
    // Processes that currently occupy at least one frame, ordered by pid.
    std::vector<ProcessUsage> residentProcesses() const;

    // Rewrites the backing store file if its contents changed.
    void flushBackingStore();

private:
    struct ProcessEntry {
        std::string name;
        std::vector<int> pageTable;  // frame index per page, -1 if not in memory
    };
    struct Frame {
        int pid = -1;  // -1 if free
        size_t page = 0;
    };

    uint8_t& byteLocked(int pid, uint64_t address);
    void pageFaultLocked(int pid, size_t page);
    int takeFrameLocked();
    void writeBackingStoreLocked();

    const uint64_t totalBytes_;
    const uint64_t frameBytes_;
    const std::string backingStorePath_;

    mutable std::mutex mutex_;
    std::vector<uint8_t> physical_;
    std::vector<Frame> frames_;
    std::vector<int> freeFrames_;
    std::deque<int> loadOrder_;  // occupied frames, oldest first (FIFO victim at the front)
    std::unordered_map<int, ProcessEntry> processes_;
    std::map<std::pair<int, size_t>, std::vector<uint8_t>> backingStore_;  // (pid, page) -> bytes
    bool backingStoreDirty_ = true;
    uint64_t pagedIn_ = 0;
    uint64_t pagedOut_ = 0;
};
