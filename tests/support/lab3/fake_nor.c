#include "fake_nor.h"
#include <string.h>

uint8_t nor_memory[FLASH_CAPACITY_BYTES];
bool nor_offline, nor_force_busy, nor_protocol_error;
bool nor_torn_erase, nor_torn_program;
unsigned nor_mutations, nor_programs, nor_erases, nor_transfers, nor_cut_at;
uint32_t nor_min_address, nor_max_address, nor_time;
static bool selected, wel;
static uint8_t command;
static uint32_t address;
static size_t position;
static unsigned busy_reads;

void nor_power_on(void)
{
    nor_offline = nor_force_busy = nor_protocol_error = selected = wel = false;
    nor_torn_erase = nor_torn_program = false;
    nor_mutations = nor_programs = nor_erases = nor_transfers = nor_cut_at = 0U;
    nor_min_address = FLASH_CAPACITY_BYTES;
    nor_max_address = nor_time = 0U;
    command = 0U; address = 0U; position = 0U; busy_reads = 0U;
}
void nor_reset(void) { memset(nor_memory, 0xFF, sizeof(nor_memory)); nor_power_on(); }
static void touched(uint32_t start, size_t size)
{
    if (start < nor_min_address) { nor_min_address = start; }
    if (start + size - 1U > nor_max_address) { nor_max_address = start + (uint32_t)size - 1U; }
}
static void select_chip(bool state)
{
    if (state) {
        if (selected) { nor_protocol_error = true; }
        selected = true; command = 0U; address = 0U; position = 0U;
    } else if (selected) {
        if (!nor_offline) {
            if (command == 0x06U) { wel = true; }
            if (command == 0x20U && position == 4U) {
                if (!wel || address % FLASH_BLOCK_BYTES != 0U ||
                    address > FLASH_CAPACITY_BYTES - FLASH_BLOCK_BYTES) {
                    nor_protocol_error = true;
                } else {
                    ++nor_mutations; ++nor_erases;
                    bool cut = nor_cut_at != 0U && nor_mutations == nor_cut_at;
                    size_t size = cut ? FLASH_BLOCK_BYTES / 2U : FLASH_BLOCK_BYTES;
                    memset(nor_memory + address, 0xFF, size);
                    touched(address, size);
                    if (cut) { nor_offline = true; nor_torn_erase = true; }
                }
            }
            if (command == 0x20U || command == 0x02U) { wel = false; busy_reads = 2U; }
        }
        selected = false;
    }
}
static bool transfer(const uint8_t *tx, uint8_t *rx, size_t size)
{
    ++nor_transfers;
    if (!selected) { nor_protocol_error = true; return false; }
    if (nor_offline) { return false; }
    if (command == 0x02U && position >= 4U) {
        if (!wel || tx == NULL || size > FLASH_PAGE_BYTES - address % FLASH_PAGE_BYTES ||
            address >= FLASH_CAPACITY_BYTES || size > FLASH_CAPACITY_BYTES - address) {
            nor_protocol_error = true; return false;
        }
        ++nor_mutations; ++nor_programs;
        bool cut = nor_cut_at != 0U && nor_mutations == nor_cut_at;
        size_t count = cut ? size / 2U : size;
        for (size_t i = 0U; i < count; ++i) { nor_memory[address + i] &= tx[i]; }
        if (count > 0U) { touched(address, count); }
        position += size;
        if (cut) { nor_offline = true; nor_torn_program = true; return false; }
        return true;
    }
    for (size_t i = 0U; i < size; ++i) {
        uint8_t value = tx != NULL ? tx[i] : 0xFFU;
        uint8_t out = 0xFFU;
        if (position == 0U) { command = value; }
        else if (command == 0x05U) {
            out = (uint8_t)((wel ? 2U : 0U) | ((nor_force_busy || busy_reads > 0U) ? 1U : 0U));
            if (busy_reads > 0U) { --busy_reads; }
        } else if (command == 0x9FU && position <= 3U) {
            out = (uint8_t)(0xEF4017U >> ((3U - position) * 8U));
        } else if (command == 0x03U || command == 0x02U || command == 0x20U) {
            if (position <= 3U) { address = (address << 8U) | value; }
            else if (command == 0x03U) {
                uint32_t at = address + (uint32_t)(position - 4U);
                if (at >= FLASH_CAPACITY_BYTES) { nor_protocol_error = true; return false; }
                out = nor_memory[at]; touched(at, 1U);
            } else { nor_protocol_error = true; return false; }
        }
        if (rx != NULL) { rx[i] = out; }
        ++position;
    }
    return true;
}
static uint32_t time_now(void) { return nor_time; }
static void delay(uint32_t ms) { nor_time += ms; }
static const w25q64_ops_t ops = {transfer, select_chip, time_now, delay};
const w25q64_ops_t *nor_ops(void) { return &ops; }
