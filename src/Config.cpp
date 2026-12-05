#include "Config.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace {

constexpr uint64_t TWO_POW_32 = 4294967296ULL;
constexpr uint64_t MIN_CONFIG_MEMORY_SIZE = 2;

bool parseNumber(const std::string& key, const std::string& value, uint64_t low, uint64_t high,
                 uint64_t& out, std::string& error) {
    bool allDigits = !value.empty() &&
                     std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c); });
    if (!allDigits || value.size() > 19) {
        error = "\"" + key + "\" must be a whole number, got \"" + value + "\".";
        return false;
    }
    uint64_t number = std::stoull(value);
    if (number < low || number > high) {
        error = "\"" + key + "\" must be in the range [" + std::to_string(low) + ", " + std::to_string(high) +
                "], got " + value + ".";
        return false;
    }
    out = number;
    return true;
}

bool parseConfigMemory(const std::string& key, const std::string& value, uint64_t& out, std::string& error) {
    if (!parseNumber(key, value, MIN_CONFIG_MEMORY_SIZE, MAX_MEMORY_SIZE, out, error)) return false;
    if ((out & (out - 1)) != 0) {
        error = "\"" + key + "\" must be a power of 2, got " + value + ".";
        return false;
    }
    return true;
}

std::string stripQuotes(const std::string& value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

}  // namespace

bool Config::load(const std::string& path, Config& out, std::string& error) {
    std::ifstream file(path);
    if (!file) {
        error = "Could not open \"" + path + "\".";
        return false;
    }

    Config config;
    std::string key;
    std::string rawValue;
    while (file >> key) {
        if (!(file >> rawValue)) {
            error = "Missing value for \"" + key + "\".";
            return false;
        }
        std::string value = stripQuotes(rawValue);
        uint64_t number = 0;

        if (key == "num-cpu") {
            if (!parseNumber(key, value, 1, 128, number, error)) return false;
            config.numCpu = static_cast<uint32_t>(number);
        } else if (key == "scheduler") {
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (value != "fcfs" && value != "rr") {
                error = "\"scheduler\" must be \"fcfs\" or \"rr\", got \"" + value + "\".";
                return false;
            }
            config.scheduler = value;
        } else if (key == "quantum-cycles") {
            if (!parseNumber(key, value, 0, TWO_POW_32, config.quantumCycles, error)) return false;
        } else if (key == "batch-process-freq") {
            if (!parseNumber(key, value, 1, TWO_POW_32, config.batchProcessFreq, error)) return false;
        } else if (key == "min-ins") {
            if (!parseNumber(key, value, 1, TWO_POW_32, config.minIns, error)) return false;
        } else if (key == "max-ins") {
            if (!parseNumber(key, value, 1, TWO_POW_32, config.maxIns, error)) return false;
        } else if (key == "delay-per-exec" || key == "delays-per-exec") {
            // The specs' table says "delays-per-exec"; its sample file says "delay-per-exec".
            if (!parseNumber(key, value, 0, TWO_POW_32, config.delayPerExec, error)) return false;
        } else if (key == "max-overall-mem") {
            if (!parseConfigMemory(key, value, config.maxOverallMem, error)) return false;
        } else if (key == "mem-per-frame") {
            if (!parseConfigMemory(key, value, config.memPerFrame, error)) return false;
        } else if (key == "min-mem-per-proc") {
            if (!parseConfigMemory(key, value, config.minMemPerProc, error)) return false;
        } else if (key == "max-mem-per-proc") {
            if (!parseConfigMemory(key, value, config.maxMemPerProc, error)) return false;
        } else {
            error = "Unknown parameter \"" + key + "\".";
            return false;
        }
    }

    if (config.isRoundRobin() && config.quantumCycles < 1) {
        error = "\"quantum-cycles\" must be at least 1 for \"rr\" scheduler.";
        return false;
    }

    if (config.minIns > config.maxIns) {
        error = "\"min-ins\" (" + std::to_string(config.minIns) + ") cannot be greater than \"max-ins\" (" +
                std::to_string(config.maxIns) + ").";
        return false;
    }
    if (config.minMemPerProc > config.maxMemPerProc) {
        error = "\"min-mem-per-proc\" (" + std::to_string(config.minMemPerProc) +
                ") cannot be greater than \"max-mem-per-proc\" (" + std::to_string(config.maxMemPerProc) + ").";
        return false;
    }
    if (config.memPerFrame > config.maxOverallMem) {
        error = "\"mem-per-frame\" (" + std::to_string(config.memPerFrame) +
                ") cannot be greater than \"max-overall-mem\" (" + std::to_string(config.maxOverallMem) + ").";
        return false;
    }

    out = config;
    return true;
}

bool isValidMemorySize(uint64_t bytes) {
    bool powerOfTwo = bytes != 0 && (bytes & (bytes - 1)) == 0;
    return powerOfTwo && bytes >= MIN_MEMORY_SIZE && bytes <= MAX_MEMORY_SIZE;
}
