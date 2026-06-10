// Sample Package 4 program
// Expected final state:
// R1 = 15, R2 = 10, R3 = 15, R4 = 0, DataMemory[20] = 15

LDI R1 5
LDI R2 10
ADD R1 R2
SB R1 20
LB R3 20
SUB R3 R1
BEQZ R3 1
LDI R4 99
LDI R4 7
