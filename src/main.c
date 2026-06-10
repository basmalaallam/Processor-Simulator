#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>

/*
    CSEN601 Processor Simulator - Package 4
    Harvard architecture, 3-stage pipeline: Fetch, Decode, Execute

    Compile:
        gcc main.c -o simulator

    Run:
        ./simulator program.asm

    Notes:
    - Registers are 8-bit: R0 to R63.
    - Instruction memory: 1024 rows, each row stores one 16-bit instruction.
    - Data memory: 2048 rows, each row stores one byte.
    - The code is intentionally simple and heavily commented for readability.
*/

#define INSTRUCTION_MEMORY_SIZE 1024
#define DATA_MEMORY_SIZE 2048
#define REGISTER_COUNT 64
#define MAX_LINE_LENGTH 200
#define MAX_CYCLES 10000

/* Set this to 1 if your TA requires printing every single memory location. */
#define PRINT_FULL_DATA_MEMORY 0
#define PRINT_FULL_INSTRUCTION_MEMORY 1

typedef enum {
    OP_ADD  = 0,
    OP_SUB  = 1,
    OP_MUL  = 2,
    OP_LDI = 3,
    OP_BEQZ = 4,
    OP_AND  = 5,
    OP_OR   = 6,
    OP_JR   = 7,
    OP_SAL  = 8,
    OP_SAR  = 9,
    OP_LB   = 10,
    OP_SB   = 11,
    OP_INVALID = -1
} Opcode;

typedef struct {
    int valid;                  /* 1 if this pipeline stage contains an instruction */
    int pc;                     /* address of this instruction */
    int opcode;
    int r1;
    int r2;
    int imm;
    int isRType;                /* 1 = R-format, 0 = I-format */
    uint16_t machineCode;
    char text[MAX_LINE_LENGTH];
} Instruction;

static uint16_t instructionMemory[INSTRUCTION_MEMORY_SIZE];
static Instruction originalInstructions[INSTRUCTION_MEMORY_SIZE];
static int instructionCount = 0;

static uint8_t dataMemory[DATA_MEMORY_SIZE];
static uint8_t registersFile[REGISTER_COUNT];
static uint8_t SREG = 0;
static uint16_t PC = 0;

static Instruction fetchStage;
static Instruction decodeStage;
static Instruction executeStage;

static int cycleNumber = 0;
static int branchOrJumpTaken = 0;
static uint16_t branchTarget = 0;
static char cycleUpdate[1000];
static int finalOutputMode = 0;

/* ----------------------------- Utility functions ----------------------------- */

static void clearInstruction(Instruction *instructionCell) {
    memset(instructionCell, 0, sizeof(Instruction));
    instructionCell->valid = 0;
    instructionCell->opcode = OP_INVALID;
}

static void resetSimulator(void) {
    memset(instructionMemory, 0, sizeof(instructionMemory));
    memset(originalInstructions, 0, sizeof(originalInstructions));
    memset(dataMemory, 0, sizeof(dataMemory));
    memset(registersFile, 0, sizeof(registersFile));
    SREG = 0;
    PC = 0;
    instructionCount = 0;
    cycleNumber = 0;
    branchOrJumpTaken = 0;
    branchTarget = 0;
    clearInstruction(&fetchStage);
    clearInstruction(&decodeStage);
    clearInstruction(&executeStage);
}

static void removeNewline(char *s) {
    size_t len = strlen(s);
    if (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) s[len - 1] = '\0';
    len = strlen(s);
    if (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) s[len - 1] = '\0';
}

static void trimSpaces(char *s) {
    int start = 0;
    int end = (int)strlen(s) - 1;

    while (s[start] && isspace((unsigned char)s[start])) start++;
    while (end >= start && isspace((unsigned char)s[end])) end--;

    int j = 0;
    for (int i = start; i <= end; i++) s[j++] = s[i];
    s[j] = '\0';
}

static void upperString(char *s) {
    for (int i = 0; s[i]; i++) s[i] = (char)toupper((unsigned char)s[i]);
}

static void removeComment(char *s) {
    char *p;
    p = strstr(s, "//"); if (p) *p = '\0';
    p = strchr(s, '#');   if (p) *p = '\0';
    p = strchr(s, ';');   if (p) *p = '\0';
}

static int parseRegister(const char *token) {
    if (token == NULL || token[0] != 'R') return -1;
    char *endPtr;
    long value = strtol(token + 1, &endPtr, 10);
    if (*endPtr != '\0') return -1;
    if (value < 0 || value >= REGISTER_COUNT) return -1;
    return (int)value;
}

static int parseNumber(const char *token, int *ok) {
    char *endPtr;
    long value = strtol(token, &endPtr, 0); /* base 0 supports decimal and 0xHEX */
    if (*endPtr != '\0') {
        *ok = 0;
        return 0;
    }
    *ok = 1;
    return (int)value;
}

static int signExtend6(int value) {
    value = value & 0x3F;
    if (value & 0x20) return value | ~0x3F;
    return value;
}

/* Kept for debugging if needed. */
static const char *opcodeName(int opcode) {
    switch (opcode) {
        case OP_ADD: return "ADD";
        case OP_SUB: return "SUB";
        case OP_MUL: return "MUL";
        case OP_LDI: return "LDI";
        case OP_BEQZ: return "BEQZ";
        case OP_AND: return "AND";
        case OP_OR: return "OR";
        case OP_JR: return "JR";
        case OP_SAL: return "SAL";
        case OP_SAR: return "SAR";
        case OP_LB: return "LB";
        case OP_SB: return "SB";
        default: return "INVALID";
    }
}

static int isRTypeOpcode(int opcode) {
    return opcode == OP_ADD || opcode == OP_SUB || opcode == OP_MUL ||
           opcode == OP_AND || opcode == OP_OR || opcode == OP_JR;
}

static int isITypeOpcode(int opcode) {
    return opcode == OP_LDI || opcode == OP_BEQZ || opcode == OP_SAL ||
           opcode == OP_SAR || opcode == OP_LB || opcode == OP_SB;
}

static void printBinary16(uint16_t value) {
    for (int i = 15; i >= 0; i--) {
        printf("%d", (value >> i) & 1);
        if (i == 12 || i == 6) printf(" ");
    }
}

/* ----------------------------- SREG flag helpers ----------------------------- */

/* Flag bit positions inside SREG. */
#define FLAG_Z 0x01
#define FLAG_S 0x02
#define FLAG_N 0x04
#define FLAG_V 0x08
#define FLAG_C 0x10

static void setFlag(int bit, int value) {
    uint8_t bitMask = 0;

    switch (bit) {
        case 0: bitMask = FLAG_Z; break;
        case 1: bitMask = FLAG_S; break;
        case 2: bitMask = FLAG_N; break;
        case 3: bitMask = FLAG_V; break;
        case 4: bitMask = FLAG_C; break;
        default: return;
    }

    if (value != 0) {
        SREG = SREG | bitMask;
    } else {
        SREG = SREG & (uint8_t)~bitMask;
    }

    /* Only the lower 5 bits are used in SREG. */
    SREG = SREG & 0x1F;
}

static int getFlag(int bit) {
    uint8_t bitMask = 0;

    switch (bit) {
        case 0: bitMask = FLAG_Z; break;
        case 1: bitMask = FLAG_S; break;
        case 2: bitMask = FLAG_N; break;
        case 3: bitMask = FLAG_V; break;
        case 4: bitMask = FLAG_C; break;
        default: return 0;
    }

    return (SREG & bitMask) ? 1 : 0;
}

static void updateNZ(uint8_t calculationResult) {
    setFlag(2, (calculationResult & 0x80) != 0); /* N */
    setFlag(0, calculationResult == 0);           /* Z */
}

static void updateSFromNV(void) {
    setFlag(1, getFlag(2) ^ getFlag(3)); /* S = N XOR V */
}

static void updateFlagsADD(uint8_t firstValue, uint8_t secondValue, uint8_t calculationResult) {
    int unsignedSum = (int)firstValue + (int)secondValue;
    int overflow = ((~(firstValue ^ secondValue) & (firstValue ^ calculationResult) & 0x80) != 0);

    setFlag(4, unsignedSum > 255); /* C */
    setFlag(3, overflow);          /* V */
    updateNZ(calculationResult);   /* N and Z */
    updateSFromNV();               /* S */
}

static void updateFlagsSUB(uint8_t firstValue, uint8_t secondValue, uint8_t calculationResult) {
    int overflow = (((firstValue ^ secondValue) & (firstValue ^ calculationResult) & 0x80) != 0);

    /* According to Package 4 notes, C is updated by ADD. SUB updates V, N, S, Z. */
    setFlag(3, overflow);          /* V */
    updateNZ(calculationResult);   /* N and Z */
    updateSFromNV();               /* S */
}

static void updateFlagsLogicOrShift(uint8_t calculationResult) {
    /* MUL, AND, OR, shifts update N and Z only. Other flags keep their old values. */
    updateNZ(calculationResult);
}

static void addRegisterChangeMessage(int registerNumber, uint8_t oldValue, uint8_t newValue) {
    char message[160];

    if (oldValue == newValue) return;

    snprintf(message, sizeof(message),
             "\nExecute Stage changed R%d from %u to %u.",
             registerNumber, oldValue, newValue);
    strncat(cycleUpdate, message, sizeof(cycleUpdate) - strlen(cycleUpdate) - 1);
}

static void addMemoryChangeMessage(int memoryAddress, uint8_t oldValue, uint8_t newValue) {
    char message[160];

    if (oldValue == newValue) return;

    snprintf(message, sizeof(message),
             "\nExecute Stage changed DataMemory[%d] from %u to %u.",
             memoryAddress, oldValue, newValue);
    strncat(cycleUpdate, message, sizeof(cycleUpdate) - strlen(cycleUpdate) - 1);
}

/* ----------------------------- Parser and loader ----------------------------- */

static int instructionNameToOpcode(const char *instructionName) {
    if (strcmp(instructionName, "ADD") == 0) return OP_ADD;
    if (strcmp(instructionName, "SUB") == 0) return OP_SUB;
    if (strcmp(instructionName, "MUL") == 0) return OP_MUL;
    if (strcmp(instructionName, "LDI") == 0) return OP_LDI;
    if (strcmp(instructionName, "BEQZ") == 0) return OP_BEQZ;
    if (strcmp(instructionName, "AND") == 0) return OP_AND;
    if (strcmp(instructionName, "OR") == 0) return OP_OR;
    if (strcmp(instructionName, "JR") == 0) return OP_JR;
    if (strcmp(instructionName, "SAL") == 0) return OP_SAL;
    if (strcmp(instructionName, "SAR") == 0) return OP_SAR;
    if (strcmp(instructionName, "LB") == 0) return OP_LB;
    if (strcmp(instructionName, "SB") == 0) return OP_SB;

    return OP_INVALID;
}

static uint16_t encodeInstruction(const Instruction *inst) {
    if (inst->isRType) {
        return (uint16_t)((inst->opcode << 12) | (inst->r1 << 6) | inst->r2);
    }
    return (uint16_t)((inst->opcode << 12) | (inst->r1 << 6) | (inst->imm & 0x3F));
}

static int parseAssemblyLine(char *assemblyLine, Instruction *currentInstruction, int programCounter, int lineNumber) {
    char normalizedLine[MAX_LINE_LENGTH];
    char *parts[4];
    int partCount = 0;

    clearInstruction(currentInstruction);

    /* Step 1: clean the raw line before parsing. */
    removeComment(assemblyLine);
    trimSpaces(assemblyLine);
    if (strlen(assemblyLine) == 0) return 0; /* empty/comment line */

    /* Step 2: normalize text so parsing is case-insensitive. */
    strncpy(normalizedLine, assemblyLine, sizeof(normalizedLine) - 1);
    normalizedLine[sizeof(normalizedLine) - 1] = '\0';
    upperString(normalizedLine);

    /* Step 3: turn commas into spaces so tokenization is simple. */
    /* Allow commas: ADD R1, R2 becomes ADD R1 R2 */
    for (int i = 0; normalizedLine[i]; i++) {
        if (normalizedLine[i] == ',') normalizedLine[i] = ' ';
    }

    /* Step 4: split the line into 3 parts. */
    char *part = strtok(normalizedLine, " \t");
    while (part && partCount < 4) {
        parts[partCount++] = part;
        part = strtok(NULL, " \t");
    }

    if (partCount != 3) {
        printf("Parser error at line %d: every instruction must have exactly 3 parts.\n", lineNumber);
        printf("Bad line: %s\n", assemblyLine);
        exit(1);
    }

    /* Step 5: convert the instruction name to an opcode. */
    int opcode = instructionNameToOpcode(parts[0]);
    if (opcode == OP_INVALID) {
        printf("Parser error at line %d: unknown instruction name '%s'.\n", lineNumber, parts[0]);
        exit(1);
    }

    /* Step 6: convert the first register to a numeric register index. */
    int r1 = parseRegister(parts[1]);
    if (r1 < 0) {
        printf("Parser error at line %d: invalid first register '%s'.\n", lineNumber, parts[1]);
        exit(1);
    }

    currentInstruction->valid = 1;
    currentInstruction->pc = programCounter;
    currentInstruction->opcode = opcode;
    currentInstruction->r1 = r1;
    strncpy(currentInstruction->text, assemblyLine, sizeof(currentInstruction->text) - 1);

    /* Step 7: decide whether this is an R-type or I-type instruction. */
    if (isRTypeOpcode(opcode)) {
        /* Step 8a: parse the second register for R-type instructions. */
        int r2 = parseRegister(parts[2]);
        if (r2 < 0) {
            printf("Parser error at line %d: invalid second register '%s'.\n", lineNumber, parts[2]);
            exit(1);
        }
        currentInstruction->isRType = 1;
        currentInstruction->r2 = r2;
        currentInstruction->imm = 0;
    } else if (isITypeOpcode(opcode)) {
        /* Step 8b: parse the immediate/address for I-type instructions. */
        int ok;
        int imm = parseNumber(parts[2], &ok);
        if (!ok) {
            printf("Parser error at line %d: invalid immediate/address '%s'.\n", lineNumber, parts[2]);
            exit(1);
        }

        /* The actual instruction format keeps only 6 bits. */
        currentInstruction->isRType = 0;
        currentInstruction->r2 = 0;
        currentInstruction->imm = imm;
    } else {
        printf("Internal parser error.\n");
        exit(1);
    }

    /* Step 9: pack the parsed fields into the 16-bit machine code. */
    currentInstruction->machineCode = encodeInstruction(currentInstruction);
    return 1;
}

static void loadProgram(const char *filename) {
    FILE *file = fopen(filename, "r");
    if (!file) {
        printf("Could not open input file: %s\n", filename);
        exit(1);
    }

    char assemblyLine[MAX_LINE_LENGTH];
    int lineNumber = 0;

    /* Step 10: read and parse the full assembly file one line at a time. */
    while (fgets(assemblyLine, sizeof(assemblyLine), file)) {
        lineNumber++;
        removeNewline(assemblyLine);

        if (instructionCount >= INSTRUCTION_MEMORY_SIZE) {
            printf("Program is too large. Maximum is %d instructions.\n", INSTRUCTION_MEMORY_SIZE);
            exit(1);
        }

        Instruction parsedInstruction;
        if (parseAssemblyLine(assemblyLine, &parsedInstruction, instructionCount, lineNumber)) {
            originalInstructions[instructionCount] = parsedInstruction;
            instructionMemory[instructionCount] = parsedInstruction.machineCode;
            instructionCount++;
        }
    }

    fclose(file);
}

/* ----------------------------- Pipeline execution ----------------------------- */

static Instruction fetchInstruction(void) {
    Instruction fetchedInstruction;
    clearInstruction(&fetchedInstruction);

    /* Step 11: fetch the next instruction from instruction memory. */
    if (PC < instructionCount) {
        fetchedInstruction = originalInstructions[PC];
        fetchedInstruction.valid = 1;
        PC++;
    }

    return fetchedInstruction;
}

static void executeInstruction(const Instruction *currentInstruction) {
    cycleUpdate[0] = '\0';
    branchOrJumpTaken = 0;

    /* Step 12: if the Execute stage is empty, do nothing this cycle. */
    if (!currentInstruction->valid) {
        strcpy(cycleUpdate, "No instruction executed in this cycle.");
        return;
    }

    uint8_t firstValue, secondValue, calculationResult;
    int signedImmediate = signExtend6(currentInstruction->imm);
    int maskedImmediate = currentInstruction->imm & 0x3F;
    int memoryAddress;

    /* Step 13: run the actual instruction behavior based on opcode. */
    switch (currentInstruction->opcode) {
        case OP_ADD:
            firstValue = registersFile[currentInstruction->r1];
            secondValue = registersFile[currentInstruction->r2];
            calculationResult = (uint8_t)((firstValue + secondValue) & 0xFF);
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsADD(firstValue, secondValue, calculationResult);
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "ADD: R%d = %u + %u = %u", currentInstruction->r1, firstValue, secondValue, calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_SUB:
            firstValue = registersFile[currentInstruction->r1];
            secondValue = registersFile[currentInstruction->r2];
            calculationResult = (uint8_t)((firstValue - secondValue) & 0xFF);
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsSUB(firstValue, secondValue, calculationResult);
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "SUB: R%d = %u - %u = %u", currentInstruction->r1, firstValue, secondValue, calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_MUL:
            firstValue = registersFile[currentInstruction->r1];
            secondValue = registersFile[currentInstruction->r2];
            calculationResult = (uint8_t)((firstValue * secondValue) & 0xFF);
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsLogicOrShift(calculationResult);
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "MUL: R%d = %u * %u = %u", currentInstruction->r1, firstValue, secondValue, calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_LDI:
            firstValue = registersFile[currentInstruction->r1];
            calculationResult = (uint8_t)(signedImmediate & 0xFF);
            registersFile[currentInstruction->r1] = calculationResult;
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "LDI: R%d = %d (stored as unsigned %u)", currentInstruction->r1, signedImmediate, calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_BEQZ:
            if (registersFile[currentInstruction->r1] == 0) {
                int target = currentInstruction->pc + 1 + signedImmediate;
                if (target < 0) target = 0;
                branchTarget = (uint16_t)target;
                PC = branchTarget;
                if (PC >= INSTRUCTION_MEMORY_SIZE) {
                    printf("PC out of bounds after BEQZ: %u\n", PC);
                    exit(1);
                }
                branchOrJumpTaken = 1;
                snprintf(cycleUpdate, sizeof(cycleUpdate),
                         "BEQZ taken: R%d is zero, PC = %d + 1 + (%d) = %u. Fetch/Decode flushed.",
                         currentInstruction->r1, currentInstruction->pc, signedImmediate, PC);
            } else {
                snprintf(cycleUpdate, sizeof(cycleUpdate),
                         "BEQZ not taken: R%d = %u, PC stays %u", currentInstruction->r1, registersFile[currentInstruction->r1], PC);
            }
            break;

        case OP_AND:
            firstValue = registersFile[currentInstruction->r1];
            secondValue = registersFile[currentInstruction->r2];
            calculationResult = (uint8_t)(firstValue & secondValue);
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsLogicOrShift(calculationResult);
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "AND: R%d = %u & %u = %u", currentInstruction->r1, firstValue, secondValue, calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_OR:
            firstValue = registersFile[currentInstruction->r1];
            secondValue = registersFile[currentInstruction->r2];
            calculationResult = (uint8_t)(firstValue | secondValue);
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsLogicOrShift(calculationResult);
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "OR: R%d = %u | %u = %u", currentInstruction->r1, firstValue, secondValue, calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_JR:
            branchTarget = (uint16_t)(((uint16_t)registersFile[currentInstruction->r1] << 8) | registersFile[currentInstruction->r2]);
            PC = branchTarget;
            if (PC >= INSTRUCTION_MEMORY_SIZE) {
                printf("PC out of bounds after JR: %u\n", PC);
                exit(1);
            }
            branchOrJumpTaken = 1;
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "JR: PC = concat(R%d, R%d) = concat(%u, %u) = %u. Fetch/Decode flushed.",
                     currentInstruction->r1, currentInstruction->r2, registersFile[currentInstruction->r1], registersFile[currentInstruction->r2], PC);
            break;

        case OP_SAL:
            firstValue = registersFile[currentInstruction->r1];
            calculationResult = (uint8_t)((firstValue << maskedImmediate) & 0xFF);
            snprintf(cycleUpdate, sizeof(cycleUpdate),
                     "SAL: R%d = %u << %d = %u", currentInstruction->r1, firstValue, maskedImmediate, calculationResult);
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsLogicOrShift(calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_SAR:
            firstValue = registersFile[currentInstruction->r1];
            {
                int8_t signedValue = (int8_t)firstValue;
                calculationResult = (uint8_t)(signedValue >> maskedImmediate);
                snprintf(cycleUpdate, sizeof(cycleUpdate),
                         "SAR: R%d = arithmetic_right(%d, %d) = %d (unsigned %u)",
                         currentInstruction->r1, signedValue, maskedImmediate, (int8_t)calculationResult, calculationResult);
            }
            registersFile[currentInstruction->r1] = calculationResult;
            updateFlagsLogicOrShift(calculationResult);
            addRegisterChangeMessage(currentInstruction->r1, firstValue, calculationResult);
            break;

        case OP_LB:
            memoryAddress = maskedImmediate;
            if (memoryAddress < 0 || memoryAddress >= DATA_MEMORY_SIZE) {
                snprintf(cycleUpdate, sizeof(cycleUpdate), "LB error: address %d is out of range.", memoryAddress);
            } else {
                firstValue = registersFile[currentInstruction->r1];
                registersFile[currentInstruction->r1] = dataMemory[memoryAddress];
                snprintf(cycleUpdate, sizeof(cycleUpdate),
                         "LB: R%d = DataMemory[%d] = %u", currentInstruction->r1, memoryAddress, registersFile[currentInstruction->r1]);
                addRegisterChangeMessage(currentInstruction->r1, firstValue, registersFile[currentInstruction->r1]);
            }
            break;

        case OP_SB:
            memoryAddress = maskedImmediate;
            if (memoryAddress < 0 || memoryAddress >= DATA_MEMORY_SIZE) {
                snprintf(cycleUpdate, sizeof(cycleUpdate), "SB error: address %d is out of range.", memoryAddress);
            } else {
                uint8_t oldMemoryValue = dataMemory[memoryAddress];
                dataMemory[memoryAddress] = registersFile[currentInstruction->r1];
                snprintf(cycleUpdate, sizeof(cycleUpdate),
                         "SB: DataMemory[%d] = R%d = %u", memoryAddress, currentInstruction->r1, registersFile[currentInstruction->r1]);
                addMemoryChangeMessage(memoryAddress, oldMemoryValue, dataMemory[memoryAddress]);
            }
            break;

        default:
            snprintf(cycleUpdate, sizeof(cycleUpdate), "Invalid opcode. Nothing executed.");
            break;
    }

    SREG = (uint8_t)(SREG & 0x1F);
}

static int writesRegister(int opcode) {
    return opcode == OP_ADD || opcode == OP_SUB || opcode == OP_MUL ||
           opcode == OP_LDI || opcode == OP_AND || opcode == OP_OR ||
           opcode == OP_SAL || opcode == OP_SAR || opcode == OP_LB;
}

static int hasDataHazard(const Instruction *decodeInstruction, const Instruction *executeInstruction) {
    int destinationRegister;

    if (!decodeInstruction->valid || !executeInstruction->valid) return 0;
    if (!writesRegister(executeInstruction->opcode)) return 0;

    destinationRegister = executeInstruction->r1;

    if (decodeInstruction->isRType) {
        return decodeInstruction->r1 == destinationRegister ||
               decodeInstruction->r2 == destinationRegister;
    }

    /*
        LDI and LB write into r1, but they do not need the old value of r1.
        Other I-type instructions read r1, so they can have a RAW hazard.
    */
    if (decodeInstruction->opcode == OP_LDI || decodeInstruction->opcode == OP_LB) {
        return 0;
    }

    return decodeInstruction->r1 == destinationRegister;
}

static void advancePipelineOneCycle(void) {
    cycleNumber++;

    /* Step 14: if Decode needs a register still being written, insert one stall. */
    if (hasDataHazard(&decodeStage, &executeStage)) {
        clearInstruction(&executeStage);
        strcpy(cycleUpdate, "STALL: data hazard detected. Fetch and Decode stayed the same; Execute became empty.");
        return;
    }

    /* Step 15: move instructions forward through Fetch -> Decode -> Execute. */
    executeStage = decodeStage;
    decodeStage = fetchStage;
    fetchStage = fetchInstruction();

    /* Step 16: execute the instruction that just reached the Execute stage. */
    executeInstruction(&executeStage);

    /* Step 17: if branch/jump was taken, flush wrong-path instructions. */
    if (branchOrJumpTaken) {
        clearInstruction(&fetchStage);
        clearInstruction(&decodeStage);
    }
}

/* ----------------------------- Printing functions ----------------------------- */

static void printInstructionShort(const Instruction *inst) {
    if (!inst->valid) {
        printf("Empty");
        return;
    }
    printf("PC=%d | %-20s | Opcode=%-7s | ", inst->pc, inst->text, opcodeName(inst->opcode));
    printBinary16(inst->machineCode);
}

static void printRegisters(void) {
    printf("\nRegisters:\n");
    for (int i = 0; i < REGISTER_COUNT; i++) {
        printf("R%-2d=%3u  ", i, registersFile[i]);
        if ((i + 1) % 8 == 0) printf("\n");
    }
}

static void printSREG(void) {
    printf("\nSREG = %u  [C=%d V=%d N=%d S=%d Z=%d]\n",
           SREG, getFlag(4), getFlag(3), getFlag(2), getFlag(1), getFlag(0));
}

static void printInstructionMemory(void) {
    printf("\nInstruction Memory:\n");
    if (!PRINT_FULL_INSTRUCTION_MEMORY) {
        printf("Configured not to print full instruction memory.\n");
        return;
    }

    for (int i = 0; i < instructionCount; i++) {
        printf("[%03d] ", i);
        printBinary16(instructionMemory[i]);
        printf("   %s\n", originalInstructions[i].text);
    }
    if (instructionCount == 0) printf("Empty program.\n");
}

static void printDataMemory(void) {
    printf("\nData Memory:\n");

    if (PRINT_FULL_DATA_MEMORY || finalOutputMode) {
        for (int i = 0; i < DATA_MEMORY_SIZE; i++) {
            printf("M[%04d]=%3u  ", i, dataMemory[i]);
            if ((i + 1) % 8 == 0) printf("\n");
        }
        return;
    }

    int found = 0;
    for (int i = 0; i < DATA_MEMORY_SIZE; i++) {
        if (dataMemory[i] != 0) {
            printf("M[%04d]=%u  ", i, dataMemory[i]);
            found = 1;
        }
    }
    if (!found) printf("All data memory locations are zero.");
    printf("\n");
}

static void printCycleState(void) {
    printf("\n============================================================\n");
    printf("Clock Cycle %d\n", cycleNumber);
    printf("============================================================\n");

    printf("Fetch Stage : ");
    printInstructionShort(&fetchStage);
    printf("\n");

    printf("Decode Stage: ");
    printInstructionShort(&decodeStage);
    printf("\n");

    printf("Execute Stage: ");
    printInstructionShort(&executeStage);
    printf("\n");

    printf("\nExecute Update: %s\n", cycleUpdate);
    printf("PC = %u\n", PC);

    printRegisters();
    printSREG();
    printDataMemory();
}

static void printInitialProgram(void) {
    printf("============================================================\n");
    printf("Package 4 Processor Simulator\n");
    printf("Architecture: Harvard | Pipeline: Fetch, Decode, Execute\n");
    printf("Instruction Memory: 1024 x 16 | Data Memory: 2048 x 8\n");
    printf("Registers: R0-R63, 8 bits each | PC: 16 bits | SREG: 8 bits\n");
    printf("============================================================\n");
    printf("Loaded %d instruction(s).\n", instructionCount);
    printInstructionMemory();
}

static void printFinalState(void) {
    printf("\n============================================================\n");
    printf("Simulation Finished\n");
    printf("============================================================\n");
    printf("Total clock cycles = %d\n", cycleNumber);
    printf("Final PC = %u\n", PC);
    printRegisters();
    printSREG();
    finalOutputMode = 1;
    printInstructionMemory();
    printDataMemory();
    finalOutputMode = 0;
}

/* ----------------------------- Main ----------------------------- */

static int fileExists(const char *filename) {
    FILE *file = fopen(filename, "r");

    if (file) {
        fclose(file);
        return 1;
    }

    return 0;
}

int main(int argc, char *argv[]) {
    const char *programFile = "program.asm";

    if (argc >= 2) {
        programFile = argv[1];
    } else if (!fileExists(programFile) && fileExists("CA project\\program.asm")) {
        programFile = "CA project\\program.asm";
    }

    resetSimulator();
    loadProgram(programFile);
    printInitialProgram();

    while ((PC < instructionCount || fetchStage.valid || decodeStage.valid) && cycleNumber < MAX_CYCLES) {
        advancePipelineOneCycle();
        printCycleState();
    }

    if (cycleNumber >= MAX_CYCLES) {
        printf("\nStopped after %d cycles to avoid an infinite loop.\n", MAX_CYCLES);
    }

    printFinalState();
    return 0;
}
