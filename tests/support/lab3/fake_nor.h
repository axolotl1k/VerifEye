#ifndef FAKE_NOR_H
#define FAKE_NOR_H
#include "w25q64.h"
#include "flash_block.h"

extern uint8_t nor_memory[FLASH_CAPACITY_BYTES];
extern bool nor_offline, nor_force_busy, nor_protocol_error;
extern bool nor_torn_erase, nor_torn_program;
extern unsigned nor_mutations, nor_programs, nor_erases, nor_transfers;
extern unsigned nor_cut_at;
extern uint32_t nor_min_address, nor_max_address, nor_time;
void nor_reset(void);
void nor_power_on(void);
const w25q64_ops_t *nor_ops(void);
#endif
