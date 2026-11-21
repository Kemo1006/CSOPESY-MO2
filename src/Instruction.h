#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class InstructionType { Print, Declare, Add, Subtract, Sleep, For, Read, Write };

// Either a reference to a uint16 variable or a uint16 literal.
struct Operand {
    bool isVariable = false;
    std::string variable;
    uint16_t value = 0;
};

// One piece of a PRINT message: a string literal or a variable's value,
// e.g. PRINT("Result: " + varC) has two parts.
struct PrintPart {
    bool isVariable = false;
    std::string text;  // literal text, or the variable name
};

struct Instruction {
    InstructionType type = InstructionType::Print;
    std::vector<PrintPart> printParts;  // PRINT
    std::string target;                 // DECLARE / ADD / SUBTRACT / READ: destination variable
    Operand lhs;                        // DECLARE: value; ADD / SUBTRACT: first operand; WRITE: value
    Operand rhs;                        // ADD / SUBTRACT: second operand
    uint64_t address = 0;               // READ / WRITE: memory address
    uint8_t sleepTicks = 0;             // SLEEP
    uint64_t repeats = 0;               // FOR
    std::vector<Instruction> body;      // FOR
};

constexpr int MAX_FOR_NESTING = 3;

// uint16 variables live in a fixed 64-byte symbol table at the start of each
// process's memory, 2 bytes each, so at most 32 variables.
constexpr uint64_t SYMBOL_TABLE_BYTES = 64;
constexpr size_t MAX_VARIABLES = SYMBOL_TABLE_BYTES / 2;

// Number of instructions the program executes, with FOR bodies expanded
// by their repeat counts. FOR itself is control flow and is not counted.
uint64_t countInstructions(const std::vector<Instruction>& program);

// Builds a random program that executes exactly `length` instructions.
// READ / WRITE addresses are inside a process memory of `memoryBytes`.
std::vector<Instruction> generateProgram(const std::string& processName, uint64_t length, uint64_t memoryBytes);

// Parses semicolon-separated user instructions, e.g.
//   DECLARE varA 10; ADD varA varA varB; WRITE 0x500 varA; PRINT("Result: " + varA)
// Returns false and fills `error` if any instruction is malformed.
bool parseProgram(const std::string& text, std::vector<Instruction>& out, std::string& error);

// Formats an address as uppercase hexadecimal, e.g. "0x500".
std::string formatAddress(uint64_t address);
