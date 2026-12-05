#include "Instruction.h"

#include <algorithm>
#include <cctype>
#include <limits>
#include <sstream>

#include "Utils.h"

namespace {

const std::vector<std::string> VARIABLE_NAMES = {"x", "y", "z", "a", "b", "c"};
constexpr uint64_t MAX_FOR_REPEATS = 5;
constexpr uint64_t MAX_FOR_BODY = 5;
constexpr uint8_t MAX_GENERATED_SLEEP = 10;

std::string randomVariable() {
    return VARIABLE_NAMES[util::randomRange(0, VARIABLE_NAMES.size() - 1)];
}

uint16_t randomUint16() {
    return static_cast<uint16_t>(util::randomRange(0, std::numeric_limits<uint16_t>::max()));
}

Operand randomOperand() {
    Operand operand;
    if (util::randomRange(0, 1) == 0) {
        operand.isVariable = true;
        operand.variable = randomVariable();
    } else {
        operand.value = randomUint16();
    }
    return operand;
}

// Random even address for a uint16 in the process memory, past the 64-byte
// symbol table when the process has room for it.
uint64_t randomAddress(uint64_t memoryBytes) {
    if (memoryBytes < 2) {
        return 0;
    }
    uint64_t low = memoryBytes > SYMBOL_TABLE_BYTES ? SYMBOL_TABLE_BYTES : 0;
    return util::randomRange(low / 2, (memoryBytes - 2) / 2) * 2;
}

Instruction randomLeaf(const std::string& processName, uint64_t memoryBytes) {
    Instruction instruction;
    switch (util::randomRange(0, 6)) {
        case 0:
            instruction.type = InstructionType::Print;
            instruction.printParts.push_back({false, "Hello world from " + processName + "!"});
            break;
        case 1:
            instruction.type = InstructionType::Declare;
            instruction.target = randomVariable();
            instruction.lhs.value = randomUint16();
            break;
        case 2:
            instruction.type = InstructionType::Add;
            instruction.target = randomVariable();
            instruction.lhs = randomOperand();
            instruction.rhs = randomOperand();
            break;
        case 3:
            instruction.type = InstructionType::Subtract;
            instruction.target = randomVariable();
            instruction.lhs = randomOperand();
            instruction.rhs = randomOperand();
            break;
        case 4:
            instruction.type = InstructionType::Sleep;
            instruction.sleepTicks = static_cast<uint8_t>(util::randomRange(1, MAX_GENERATED_SLEEP));
            break;
        case 5:
            instruction.type = InstructionType::Read;
            instruction.target = randomVariable();
            instruction.address = randomAddress(memoryBytes);
            break;
        default:
            instruction.type = InstructionType::Write;
            instruction.address = randomAddress(memoryBytes);
            instruction.lhs = randomOperand();
            break;
    }
    return instruction;
}

std::vector<Instruction> generateBlock(const std::string& processName, uint64_t length, uint64_t memoryBytes,
                                       int depth) {
    std::vector<Instruction> block;
    uint64_t remaining = length;
    while (remaining > 0) {
        bool canLoop = depth < MAX_FOR_NESTING && remaining >= 2;
        // FOR is one of the eight instruction types, so it is picked 1 in 8 times when allowed.
        if (canLoop && util::randomRange(0, 7) == 0) {
            Instruction loop;
            loop.type = InstructionType::For;
            loop.repeats = util::randomRange(2, std::min(remaining, MAX_FOR_REPEATS));
            uint64_t bodyLength = util::randomRange(1, std::min(remaining / loop.repeats, MAX_FOR_BODY));
            loop.body = generateBlock(processName, bodyLength, memoryBytes, depth + 1);
            remaining -= bodyLength * loop.repeats;
            block.push_back(std::move(loop));
        } else {
            block.push_back(randomLeaf(processName, memoryBytes));
            --remaining;
        }
    }
    return block;
}

// ---- Parser for user-defined instructions (screen -c) ----

std::string toUpper(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return text;
}

bool isIdentifier(const std::string& text) {
    if (text.empty() || !(std::isalpha(static_cast<unsigned char>(text[0])) || text[0] == '_')) {
        return false;
    }
    return std::all_of(text.begin(), text.end(),
                       [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

// Splits on `separator` where it is not inside quotes, (), or [].
std::vector<std::string> splitTopLevel(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::string current;
    bool inQuote = false;
    int depth = 0;
    for (char c : text) {
        if (c == '"') {
            inQuote = !inQuote;
        } else if (!inQuote && (c == '(' || c == '[')) {
            ++depth;
        } else if (!inQuote && (c == ')' || c == ']')) {
            --depth;
        } else if (!inQuote && depth == 0 && c == separator) {
            parts.push_back(current);
            current.clear();
            continue;
        }
        current += c;
    }
    parts.push_back(current);
    return parts;
}

// Decimal literal, clamped to [0, max(uint16)].
bool parseLiteral(const std::string& text, uint16_t& out) {
    size_t start = (!text.empty() && (text[0] == '-' || text[0] == '+')) ? 1 : 0;
    if (start == text.size() ||
        !std::all_of(text.begin() + static_cast<std::ptrdiff_t>(start), text.end(),
                     [](unsigned char c) { return std::isdigit(c); })) {
        return false;
    }
    if (text[0] == '-') {
        out = 0;
    } else if (text.size() - start > 5) {
        out = std::numeric_limits<uint16_t>::max();
    } else {
        out = static_cast<uint16_t>(std::min<uint64_t>(std::stoull(text.substr(start)),
                                                       std::numeric_limits<uint16_t>::max()));
    }
    return true;
}

bool parseOperand(const std::string& text, Operand& out) {
    if (parseLiteral(text, out.value)) {
        out.isVariable = false;
        return true;
    }
    if (isIdentifier(text)) {
        out.isVariable = true;
        out.variable = text;
        return true;
    }
    return false;
}

// Hexadecimal address with a 0x prefix, e.g. 0x500.
bool parseAddress(const std::string& text, uint64_t& out) {
    if (text.size() < 3 || text[0] != '0' || (text[1] != 'x' && text[1] != 'X') ||
        !std::all_of(text.begin() + 2, text.end(), [](unsigned char c) { return std::isxdigit(c); })) {
        return false;
    }
    std::string digits = text.substr(2);
    size_t firstNonZero = digits.find_first_not_of('0');
    if (firstNonZero == std::string::npos) {
        out = 0;
    } else if (digits.size() - firstNonZero > 16) {
        out = std::numeric_limits<uint64_t>::max();  // far outside any process memory
    } else {
        out = std::stoull(digits, nullptr, 16);
    }
    return true;
}

bool parseBlock(const std::string& text, int depth, std::vector<Instruction>& out, std::string& error);

// PRINT("text" + var + ...)
bool parsePrint(const std::string& arguments, Instruction& out) {
    out.type = InstructionType::Print;
    std::string inner = util::trim(arguments.substr(1, arguments.size() - 2));
    if (inner.empty()) {
        return true;
    }
    for (const std::string& rawPart : splitTopLevel(inner, '+')) {
        std::string part = util::trim(rawPart);
        if (part.size() >= 2 && part.front() == '"' && part.back() == '"') {
            out.printParts.push_back({false, part.substr(1, part.size() - 2)});
        } else if (isIdentifier(part)) {
            out.printParts.push_back({true, part});
        } else {
            return false;
        }
    }
    return true;
}

// FOR([instruction; instruction; ...], repeats)
bool parseFor(const std::string& arguments, int depth, Instruction& out, std::string& error) {
    out.type = InstructionType::For;
    if (depth >= MAX_FOR_NESTING) {
        error = "FOR loops can only be nested " + std::to_string(MAX_FOR_NESTING) + " levels deep";
        return false;
    }
    std::string inner = util::trim(arguments.substr(1, arguments.size() - 2));
    std::vector<std::string> pieces = splitTopLevel(inner, ',');
    if (pieces.size() != 2) {
        return false;
    }
    std::string body = util::trim(pieces[0]);
    std::string repeats = util::trim(pieces[1]);
    if (body.size() < 2 || body.front() != '[' || body.back() != ']' || repeats.empty() ||
        repeats.size() > 19 || !std::all_of(repeats.begin(), repeats.end(), [](unsigned char c) {
            return std::isdigit(c);
        })) {
        return false;
    }
    out.repeats = std::stoull(repeats);
    return parseBlock(body.substr(1, body.size() - 2), depth + 1, out.body, error);
}

bool parseStatement(const std::string& statement, int depth, Instruction& out, std::string& error) {
    size_t keywordEnd = 0;
    while (keywordEnd < statement.size() && std::isalpha(static_cast<unsigned char>(statement[keywordEnd]))) {
        ++keywordEnd;
    }
    std::string keyword = toUpper(statement.substr(0, keywordEnd));
    std::string arguments = util::trim(statement.substr(keywordEnd));
    bool parenthesized = arguments.size() >= 2 && arguments.front() == '(' && arguments.back() == ')';

    if (keyword == "PRINT") {
        return parenthesized && parsePrint(arguments, out);
    }
    if (keyword == "FOR") {
        return parenthesized && parseFor(arguments, depth, out, error);
    }

    // The remaining instructions accept both "ADD a b c" and "ADD(a, b, c)".
    std::string flattened = arguments;
    for (char& c : flattened) {
        if (c == '(' || c == ')' || c == ',') c = ' ';
    }
    std::vector<std::string> args = util::split(flattened);

    if (keyword == "DECLARE") {
        out.type = InstructionType::Declare;
        out.target = args.size() == 2 ? args[0] : "";
        return args.size() == 2 && isIdentifier(args[0]) && parseLiteral(args[1], out.lhs.value);
    }
    if (keyword == "ADD" || keyword == "SUBTRACT") {
        out.type = keyword == "ADD" ? InstructionType::Add : InstructionType::Subtract;
        out.target = args.size() == 3 ? args[0] : "";
        return args.size() == 3 && isIdentifier(args[0]) && parseOperand(args[1], out.lhs) &&
               parseOperand(args[2], out.rhs);
    }
    if (keyword == "SLEEP") {
        out.type = InstructionType::Sleep;
        uint16_t ticks = 0;
        if (args.size() != 1 || !parseLiteral(args[0], ticks)) return false;
        out.sleepTicks = static_cast<uint8_t>(std::min<uint16_t>(ticks, std::numeric_limits<uint8_t>::max()));
        return true;
    }
    if (keyword == "READ") {
        out.type = InstructionType::Read;
        out.target = args.size() == 2 ? args[0] : "";
        return args.size() == 2 && isIdentifier(args[0]) && parseAddress(args[1], out.address);
    }
    if (keyword == "WRITE") {
        out.type = InstructionType::Write;
        return args.size() == 2 && parseAddress(args[0], out.address) && parseOperand(args[1], out.lhs);
    }
    return false;
}

bool parseBlock(const std::string& text, int depth, std::vector<Instruction>& out, std::string& error) {
    for (const std::string& rawStatement : splitTopLevel(text, ';')) {
        std::string statement = util::trim(rawStatement);
        if (statement.empty()) {
            continue;  // e.g. a trailing semicolon
        }
        Instruction instruction;
        if (!parseStatement(statement, depth, instruction, error)) {
            if (error.empty()) {
                error = "could not parse \"" + statement + "\"";
            }
            return false;
        }
        out.push_back(std::move(instruction));
    }
    if (out.empty()) {
        error = "no instructions given";
        return false;
    }
    return true;
}

}  // namespace

uint64_t countInstructions(const std::vector<Instruction>& program) {
    uint64_t count = 0;
    for (const Instruction& instruction : program) {
        if (instruction.type == InstructionType::For) {
            count += instruction.repeats * countInstructions(instruction.body);
        } else {
            ++count;
        }
    }
    return count;
}

std::vector<Instruction> generateProgram(const std::string& processName, uint64_t length, uint64_t memoryBytes) {
    return generateBlock(processName, length, memoryBytes, 0);
}

bool parseProgram(const std::string& text, std::vector<Instruction>& out, std::string& error) {
    out.clear();
    error.clear();
    return parseBlock(text, 0, out, error);
}

std::string formatAddress(uint64_t address) {
    std::ostringstream out;
    out << "0x" << std::uppercase << std::hex << address;
    return out.str();
}
