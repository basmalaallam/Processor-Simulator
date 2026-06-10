// Sample processor program
// Expected final state:
// R1 = 15, R2 = 10, R3 = 0, R4 = 7, DataMemory[20] = 15

LDI R1 5
LDI R2 10
ADD R1 R2
SB R1 20
LB R3 20
SUB R3 R1
BEQZ R3 1
LDI R4 99
LDI R4 7
