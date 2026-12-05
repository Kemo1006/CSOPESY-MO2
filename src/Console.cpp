#include "Console.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "Utils.h"

namespace {

const std::string PROMPT = "root:\\> ";
const std::string CONFIG_FILE = "config.txt";
const std::string LOG_FILE = "csopesy-log.txt";
const std::string LAST_UPDATED = "11-21-2026";
constexpr size_t MIN_USER_INSTRUCTIONS = 1;
constexpr size_t MAX_USER_INSTRUCTIONS = 50;

const std::vector<std::string> DEVELOPERS = {
    "Colcol, Llandro Massimo",
    "Ong, Kyle Edward",
    "Tayzon, Hannah Moriah"
};

const std::vector<std::vector<std::string>> BANNER_GLYPHS = {
    {R"(  _____ )", R"( / ____|)", R"(| |     )", R"(| |     )", R"(| |____ )", R"( \_____|)"},
    {R"(  _____ )", R"( / ____|)", R"(| (___  )", R"( \___ \ )", R"( ____) |)", R"(|_____/ )"},
    {R"(  ____  )", R"( / __ \ )", R"(| |  | |)", R"(| |  | |)", R"(| |__| |)", R"( \____/ )"},
    {R"( _____  )", R"(|  __ \ )", R"(| |__) |)", R"(|  ___/ )", R"(| |     )", R"(|_|     )"},
    {R"( ______ )", R"(|  ____|)", R"(| |__   )", R"(|  __|  )", R"(| |____ )", R"(|______|)"},
    {R"(  _____ )", R"( / ____|)", R"(| (___  )", R"( \___ \ )", R"( ____) |)", R"(|_____/ )"},
    {R"(__     __)", R"(\ \   / /)", R"( \ \_/ / )", R"(  \   /  )", R"(   | |   )", R"(   |_|   )"},
};

const std::string DIVIDER = "-----------------------------------------------------";

// A process memory size: a power of 2 in [2^6, 2^16] bytes.
bool parseMemorySize(const std::string& text, uint64_t& out) {
    if (text.empty() || text.size() > 6 ||
        !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); })) {
        return false;
    }
    out = std::stoull(text);
    return isValidMemorySize(out);
}

// Reads the whitespace-separated token starting at or after `pos`.
std::string nextToken(const std::string& line, size_t& pos) {
    size_t start = line.find_first_not_of(" \t", pos);
    if (start == std::string::npos) {
        pos = line.size();
        return "";
    }
    size_t end = line.find_first_of(" \t", start);
    if (end == std::string::npos) end = line.size();
    pos = end;
    return line.substr(start, end - start);
}

// Turns \" into " and \\ into \.
std::string unescape(const std::string& text) {
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == '"' || text[i + 1] == '\\')) {
            ++i;
        }
        result += text[i];
    }
    return result;
}

}  // namespace

void Console::run() {
    util::clearScreen();
    printHeader();

    std::string line;
    while (true) {
        std::cout << PROMPT << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }
        std::vector<std::string> args = util::split(line);
        if (args.empty()) {
            continue;
        }
        const std::string& command = args[0];

        if (command == "exit") {
            break;
        }
        if (command == "initialize") {
            initialize();
            continue;
        }
        if (!scheduler_) {
            std::cout << "Please run \"initialize\" first.\n";
            continue;
        }

        if (command == "screen") {
            handleScreen(args, line);
        } else if (command == "screen-ls") {
            std::cout << scheduler_->utilizationReport() << "\n";
        } else if (command == "process-smi") {
            std::cout << scheduler_->processSmiReport();
        } else if (command == "vmstat") {
            std::cout << scheduler_->vmstatReport();
        } else if (command == "scheduler-start" || command == "scheduler-test") {
            if (scheduler_->startGenerating()) {
                std::cout << "Scheduler started. Generating dummy processes...\n";
            } else {
                std::cout << "Scheduler is already running.\n";
            }
        } else if (command == "scheduler-stop") {
            if (scheduler_->stopGenerating()) {
                std::cout << "Scheduler stopped. No longer generating dummy processes.\n";
            } else {
                std::cout << "Scheduler is not running.\n";
            }
        } else if (command == "report-util") {
            reportUtil();
        } else {
            std::cout << "Command not recognized: " << command << "\n";
        }
    }

    if (scheduler_) {
        scheduler_->shutdown();
    }
}

void Console::printHeader() const {
    for (size_t row = 0; row < BANNER_GLYPHS.front().size(); ++row) {
        std::string bannerLine;
        for (const auto& glyph : BANNER_GLYPHS) {
            bannerLine += glyph[row];
        }
        std::cout << bannerLine << "\n";
    }
    std::cout << DIVIDER << "\n";
    std::cout << "Welcome to CSOPESY Emulator!\n\n";
    std::cout << "Developers:\n";
    for (const std::string& developer : DEVELOPERS) {
        std::cout << developer << "\n";
    }
    std::cout << "\nLast updated: " << LAST_UPDATED << "\n";
    std::cout << DIVIDER << "\n\n";
}

void Console::initialize() {
    if (scheduler_) {
        std::cout << "The emulator is already initialized.\n";
        return;
    }

    Config config;
    std::string error;
    if (!Config::load(CONFIG_FILE, config, error)) {
        std::cout << "Initialization failed: " << error << "\n";
        return;
    }

    scheduler_ = std::make_unique<Scheduler>(config);
    scheduler_->start();

    std::cout << "Initialized from " << CONFIG_FILE << ":\n"
              << "  num-cpu " << config.numCpu << "\n"
              << "  scheduler " << config.scheduler << "\n"
              << "  quantum-cycles " << config.quantumCycles << "\n"
              << "  batch-process-freq " << config.batchProcessFreq << "\n"
              << "  min-ins " << config.minIns << "\n"
              << "  max-ins " << config.maxIns << "\n"
              << "  delay-per-exec " << config.delayPerExec << "\n"
              << "  max-overall-mem " << config.maxOverallMem << "\n"
              << "  mem-per-frame " << config.memPerFrame << "\n"
              << "  min-mem-per-proc " << config.minMemPerProc << "\n"
              << "  max-mem-per-proc " << config.maxMemPerProc << "\n";
}

void Console::handleScreen(const std::vector<std::string>& args, const std::string& line) {
    if (args.size() == 2 && args[1] == "-ls") {
        std::cout << scheduler_->utilizationReport() << "\n";
        return;
    }

    if (args.size() == 4 && args[1] == "-s") {
        uint64_t memoryBytes = 0;
        if (!parseMemorySize(args[3], memoryBytes)) {
            std::cout << "invalid memory allocation\n";
            return;
        }
        std::shared_ptr<Process> process = scheduler_->createProcess(args[2], memoryBytes);
        if (!process) {
            std::cout << "Process " << args[2] << " already exists.\n";
            return;
        }
        attachScreen(process);
        return;
    }

    if (args.size() >= 2 && args[1] == "-c") {
        createUserProcess(line);
        return;
    }

    if (args.size() == 3 && args[1] == "-r") {
        std::shared_ptr<Process> process = scheduler_->findProcess(args[2]);
        if (process && process->hasAccessViolation()) {
            std::cout << "Process " << args[2] << " shut down due to memory access violation error that occurred at "
                      << util::formatTime(process->violationTime()) << ". "
                      << formatAddress(process->violationAddress()) << " invalid.\n";
            return;
        }
        if (!process || (process->isFinished() && !process->isCustomProcess())) {
            std::cout << "Process " << args[2] << " not found.\n";
            return;
        }
        attachScreen(process);
        return;
    }

    std::cout << "Usage:\n"
              << "  screen -s <process name> <memory size>   Create a new process and attach to its screen\n"
              << "  screen -c <process name> <memory size> \"<instructions>\"\n"
              << "                                           Create a process running 1-50 ';'-separated "
                 "instructions\n"
              << "  screen -r <process name>                 Reattach to a running process's screen\n"
              << "  screen -ls                               List CPU utilization and running/finished "
                 "processes\n";
}

// screen -c <process_name> [<process_memory_size>] "<instructions>"
void Console::createUserProcess(const std::string& line) {
    size_t pos = 0;
    nextToken(line, pos);  // "screen"
    nextToken(line, pos);  // "-c"
    std::string name = nextToken(line, pos);
    std::string rest = util::trim(line.substr(pos));

    uint64_t memoryBytes = 0;
    bool allowOvercommit = false;
    std::string quoted;
    if (!rest.empty() && rest.front() == '"') {
        memoryBytes = std::max<uint64_t>(scheduler_->rollDefaultMemorySize(), 2048);
        allowOvercommit = true;
        quoted = rest;
    } else {
        std::string memoryText = nextToken(line, pos);
        quoted = util::trim(line.substr(pos));
        if (name.empty() || memoryText.empty() || quoted.size() < 2 || quoted.front() != '"' || quoted.back() != '"') {
            std::cout << "invalid command\n";
            return;
        }
        if (!parseMemorySize(memoryText, memoryBytes)) {
            std::cout << "invalid memory allocation\n";
            return;
        }
    }

    if (name.empty() || quoted.size() < 2 || quoted.front() != '"' || quoted.back() != '"') {
        std::cout << "invalid command\n";
        return;
    }

    std::vector<Instruction> program;
    std::string error;
    if (!parseProgram(unescape(quoted.substr(1, quoted.size() - 2)), program, error)) {
        std::cout << "invalid command: " << error << "\n";
        return;
    }
    if (program.size() < MIN_USER_INSTRUCTIONS || program.size() > MAX_USER_INSTRUCTIONS) {
        std::cout << "invalid command: " << program.size() << " instructions given, expected "
                  << MIN_USER_INSTRUCTIONS << " - " << MAX_USER_INSTRUCTIONS << "\n";
        return;
    }

    if (!scheduler_->createProcess(name, memoryBytes, std::move(program), true, allowOvercommit)) {
        std::cout << "Process " << name << " already exists.\n";
        return;
    }
    std::cout << "Process " << name << " created with " << memoryBytes << " bytes of memory.\n";
}

void Console::attachScreen(const std::shared_ptr<Process>& process) {
    util::clearScreen();
    printProcessInfo(*process);

    std::string line;
    while (true) {
        std::cout << "\n" << PROMPT << std::flush;
        if (!std::getline(std::cin, line)) {
            return;
        }
        std::vector<std::string> args = util::split(line);
        if (args.empty()) {
            continue;
        }

        if (args[0] == "process-smi") {
            std::cout << "\n";
            printProcessInfo(*process);
        } else if (args[0] == "exit") {
            break;
        } else {
            std::cout << "Command not recognized: " << args[0] << "\n";
        }
    }

    util::clearScreen();
    printHeader();
}

void Console::printProcessInfo(const Process& process) const {
    // Read progress before the logs so a finished process never shows logs missing.
    uint64_t executed = process.executedInstructions();
    std::vector<std::string> logs = process.logs();

    std::cout << "Process name: " << process.name() << "\n";
    std::cout << "ID: " << process.id() << "\n";
    std::cout << "Logs:\n";
    for (const std::string& log : logs) {
        std::cout << log << "\n";
    }
    std::cout << "\n";

    if (executed >= process.totalInstructions()) {
        std::cout << "Finished!\n";
    } else {
        std::cout << "Current instruction line: " << executed << "\n";
        std::cout << "Lines of code: " << process.totalInstructions() << "\n";
    }
}

void Console::reportUtil() const {
    std::ofstream file(LOG_FILE);
    if (!file) {
        std::cout << "Could not write " << LOG_FILE << ".\n";
        return;
    }
    file << scheduler_->utilizationReport();
    file.close();
    std::cout << "Report generated at " << std::filesystem::absolute(LOG_FILE).generic_string() << "!\n";
}
