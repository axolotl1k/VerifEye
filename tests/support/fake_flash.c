#include "fake_flash.h"
#include <string.h>
fake_flash_frame_t fake_frames[128];
unsigned fake_frame_count, fake_transfer_count, fake_fail_on_transfer;
unsigned fake_busy_reads;
uint32_t fake_time, fake_jedec_id;
bool fake_selected, fake_selection_error, fake_force_busy, fake_allow_wren;
bool fake_corrupt_reads;
static uint8_t memory[256], command;
static uint32_t address;
static size_t position;
static bool wel;
static fake_flash_frame_t current;

void fake_flash_reset(void)
{
    memset(memory, 0xFF, sizeof(memory));
    memset(fake_frames, 0, sizeof(fake_frames));
    fake_frame_count = 0;
    fake_transfer_count = 0;
    fake_fail_on_transfer = 0;
    fake_busy_reads = 0;
    fake_time = 0;
    fake_jedec_id = 0xEF4017U;
    fake_selected = false;
    fake_selection_error = false;
    fake_force_busy = false;
    fake_allow_wren = true;
    fake_corrupt_reads = false;
    wel = false;
    command = 0;
    address = 0;
    position = 0;
    memset(&current, 0, sizeof(current));
}

static void select_fake(bool selected)
{
    if (selected)
    {
        if (fake_selected) fake_selection_error = true;
        fake_selected = true;
        command = 0;
        address = 0;
        position = 0;
        memset(&current, 0, sizeof(current));
    }
    else if (fake_selected)
    {
        if (fake_frame_count < 128U) fake_frames[fake_frame_count] = current;
        fake_frame_count++;
        if (command == 0x06U && fake_allow_wren) wel = true;
        if ((command == 0x20U || command == 0x02U) && wel && position >= 4U)
        {
            if (command == 0x20U) memset(memory, 0xFF, sizeof(memory));
            wel = false;
            fake_busy_reads = 2U;
        }
        fake_selected = false;
    }
}

static bool transfer_fake(const uint8_t* tx, uint8_t* rx, size_t length)
{
    fake_transfer_count++;
    if (!fake_selected)
    {
        fake_selection_error = true;
        return false;
    }
    if (fake_fail_on_transfer == fake_transfer_count) return false;
    for (size_t i = 0; i < length; i++)
    {
        uint8_t v = tx ? tx[i] : 0xFFU, result = 0xFFU;
        if (current.length < sizeof(current.bytes)) current.bytes[current.length] = v;
        current.length++;
        if (position == 0U) command = v;
        else if (command == 0x9FU && position <= 3U)
            result = (uint8_t)(fake_jedec_id >> ((3U - position) * 8U));
        else if (command == 0x05U)
        {
            result = (uint8_t)((wel ? 2U : 0U) |
                ((fake_force_busy || fake_busy_reads > 0U) ? 1U : 0U));
            if (fake_busy_reads > 0U) fake_busy_reads--;
        }
        else if (command == 0x03U || command == 0x02U || command == 0x20U)
        {
            if (position <= 3U) address = (address << 8) | v;
            else
            {
                size_t offset = (address + (uint32_t)(position - 4U)) % sizeof(memory);
                if (command == 0x03U)
                    result = (uint8_t)(memory[offset] ^ (fake_corrupt_reads ? 1U : 0U));
                if (command == 0x02U && wel) memory[offset] &= v;
            }
        }
        if (rx) rx[i] = result;
        position++;
    }
    return true;
}

static uint32_t time_fake(void) { return fake_time; }
static void delay_fake(uint32_t ms) { fake_time += ms; }
static const w25q64_ops_t io = {transfer_fake, select_fake, time_fake, delay_fake};
const w25q64_ops_t* fake_flash_ops(void) { return &io; }
