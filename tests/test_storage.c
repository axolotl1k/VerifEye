#include "platform_storage.h"
#include "storage.h"
#include "flash_block.h"
#include "fake_nor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define OFFSET (3U * FLASH_BLOCK_BYTES)
#define BLOCKS 16U
static w25q64_t flash;
static uint8_t data[1024], baseline[BLOCKS * FLASH_BLOCK_BYTES];
static void init(void)
{
    CHECK(w25q64_init(&flash, nor_ops()));
    CHECK(platform_storage_init(&flash, OFFSET, BLOCKS) == STORAGE_OK);
}
static void blank(void) { nor_reset(); init(); }
static void formatted(void)
{
    blank();
    CHECK(platform_storage_format_unmounted() == STORAGE_OK);
    CHECK(platform_storage_mount() == STORAGE_OK);
}
static void stopped(void)
{
    CHECK(platform_storage_unmount() == STORAGE_OK);
    CHECK(!nor_protocol_error);
    CHECK(nor_min_address >= OFFSET);
    CHECK(nor_max_address < OFFSET + BLOCKS * FLASH_BLOCK_BYTES);
}
static void append(const char *path, const void *bytes, size_t size)
{
    CHECK(platform_storage_open(path, STORAGE_APPEND) == STORAGE_OK);
    for (size_t at = 0U; at < size;) {
        size_t count = size - at;
        if (count > STORAGE_CHUNK_BYTES) { count = STORAGE_CHUNK_BYTES; }
        CHECK(platform_storage_write((const uint8_t *)bytes + at, count) == STORAGE_OK);
        at += count;
    }
    CHECK(platform_storage_sync() == STORAGE_OK);
    CHECK(platform_storage_close() == STORAGE_OK);
}
static size_t read_file(const char *path, uint8_t *out, size_t cap)
{
    CHECK(platform_storage_open(path, STORAGE_READ) == STORAGE_OK);
    size_t at = 0U, count;
    do {
        size_t chunk = cap - at;
        if (chunk > STORAGE_CHUNK_BYTES) { chunk = STORAGE_CHUNK_BYTES; }
        CHECK(chunk > 0U);
        CHECK(platform_storage_read(out + at, chunk, &count) == STORAGE_OK);
        at += count;
    } while (count > 0U);
    CHECK(platform_storage_close() == STORAGE_OK);
    return at;
}
static void test_block_boundaries(void)
{
    nor_reset(); CHECK(w25q64_init(&flash, nor_ops()));
    flash_block_t block = {0};
    CHECK(!flash_block_init(NULL, &flash, 0U, BLOCKS));
    CHECK(!flash_block_init(&block, NULL, 0U, BLOCKS));
    CHECK(!flash_block_init(&block, &flash, 1U, BLOCKS));
    CHECK(!flash_block_init(&block, &flash, OFFSET, UINT32_MAX));
    CHECK(!flash_block_init(&block, &flash, FLASH_CAPACITY_BYTES, 2U));
    CHECK(!flash_block_init(&block, &flash, OFFSET, 1U));
    CHECK(flash_block_init(&block, &flash, OFFSET, BLOCKS));
    memset(data, 0xA5, sizeof(data));
    CHECK(flash_block_prog(&block, 0U, 255U, data, 600U));
    CHECK(nor_programs == 4U);
    uint8_t out[600];
    CHECK(flash_block_read(&block, 0U, 255U, out, sizeof(out)));
    CHECK(memcmp(out, data, sizeof(out)) == 0);
    CHECK(flash_block_prog(&block, BLOCKS - 1U, 4095U, data, 1U));
    unsigned before = nor_transfers;
    CHECK(!flash_block_read(&block, BLOCKS, 0U, out, 1U));
    CHECK(!flash_block_prog(&block, 0U, 4095U, data, 2U));
    CHECK(!flash_block_prog(&block, 0U, 0U, data, SIZE_MAX));
    CHECK(!flash_block_prog(&block, 0U, 0U, NULL, 1U));
    CHECK(!flash_block_read(&block, 0U, 0U, out, 0U));
    CHECK(!flash_block_erase(&block, BLOCKS));
    CHECK(nor_transfers == before);
    CHECK(flash_block_erase(&block, BLOCKS - 1U));
    CHECK(flash_block_sync(&block));
    nor_force_busy = true; nor_time = UINT32_MAX - 10U;
    CHECK(!flash_block_sync(&block));
    CHECK(nor_time == 1989U);
    nor_force_busy = false; nor_offline = true;
    CHECK(!flash_block_read(&block, 0U, 0U, out, 1U));
    CHECK(!flash_block_prog(&block, 0U, 0U, data, 1U));
    CHECK(!flash_block_erase(&block, 0U));
    CHECK(!flash_block_sync(&block));
    CHECK(!w25q64_sync(NULL));
    CHECK(!nor_protocol_error);
    CHECK(nor_min_address >= OFFSET && nor_max_address < OFFSET + BLOCKS * FLASH_BLOCK_BYTES);
    nor_power_on();
    CHECK(flash_block_init(&block, &flash, FLASH_CAPACITY_BYTES - 2U * FLASH_BLOCK_BYTES, 2U));
    CHECK(flash_block_prog(&block, 1U, 4095U, data, 1U));
    CHECK(nor_max_address == FLASH_CAPACITY_BYTES - 1U);
}
static void test_mount_diagnosis(void)
{
    CHECK(platform_storage_mount() == STORAGE_INVALID);
    CHECK(platform_storage_format_unmounted() == STORAGE_INVALID);
    CHECK(platform_storage_init(NULL, OFFSET, BLOCKS) == STORAGE_INVALID);
    blank();
    CHECK(platform_storage_mount() == STORAGE_CORRUPT);
    CHECK(nor_erases == 0U && nor_programs == 0U);
    uint32_t cursor = 0U; bool erased = false;
    storage_result_t r;
    do { r = platform_storage_probe_erased(&cursor, &erased); } while (r == STORAGE_BUSY);
    CHECK(r == STORAGE_OK && erased);
    nor_memory[OFFSET + 10U] = 0U;
    cursor = 0U;
    CHECK(platform_storage_probe_erased(&cursor, &erased) == STORAGE_OK && !erased);
    CHECK(platform_storage_probe_erased(NULL, &erased) == STORAGE_INVALID);
    cursor = 1U; CHECK(platform_storage_probe_erased(&cursor, &erased) == STORAGE_INVALID);
    cursor = 0U; nor_offline = true;
    CHECK(platform_storage_probe_erased(&cursor, &erased) == STORAGE_IO);
    CHECK(platform_storage_mount() == STORAGE_IO);
    CHECK(nor_erases == 0U && nor_programs == 0U);
    nor_power_on();
}
static void test_files_and_remount(void)
{
    formatted();
    CHECK(platform_storage_mounted());
    CHECK(platform_storage_mount() == STORAGE_BUSY);
    CHECK(platform_storage_init(&flash, OFFSET, BLOCKS) == STORAGE_BUSY);
    CHECK(platform_storage_format_unmounted() == STORAGE_BUSY);
    CHECK(platform_storage_mkdir("/logs") == STORAGE_OK);
    CHECK(platform_storage_mkdir("/logs") == STORAGE_EXISTS);
    CHECK(platform_storage_mkdir("/defects") == STORAGE_OK);
    for (size_t i = 0U; i < sizeof(data); ++i) { data[i] = (uint8_t)i; }
    append("/logs/sort.csv", data, sizeof(data));
    append("/logs/sort.csv", "end", 3U);
    stopped(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    uint8_t out[1100];
    CHECK(read_file("/logs/sort.csv", out, sizeof(out)) == sizeof(data) + 3U);
    CHECK(memcmp(out, data, sizeof(data)) == 0 && memcmp(out + sizeof(data), "end", 3U) == 0);
    CHECK(platform_storage_open("/logs/sort.csv", STORAGE_CREATE_NEW) == STORAGE_EXISTS);
    CHECK(platform_storage_open("/missing", STORAGE_READ) == STORAGE_NOT_FOUND);
    CHECK(platform_storage_dir_open("/logs") == STORAGE_OK);
    CHECK(platform_storage_unmount() == STORAGE_BUSY);
    CHECK(platform_storage_open("/logs/sort.csv", STORAGE_READ) == STORAGE_BUSY);
    bool end = false, found = false; storage_entry_t entry;
    while (!end) {
        CHECK(platform_storage_dir_next(&entry, &end) == STORAGE_OK);
        if (!end && strcmp(entry.name, "sort.csv") == 0) {
            found = true; CHECK(!entry.directory && entry.size == sizeof(data) + 3U);
        }
    }
    CHECK(found);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    CHECK(platform_storage_dir_next(&entry, &end) == STORAGE_NOT_MOUNTED);
    stopped();
}
static void test_paths_and_resources(void)
{
    formatted();
    const char *bad[] = {NULL, "", "relative", "/../data", "/.", "/..", "/x/..", "/x/.",
                         "/x/./y", "/x//y", "/x/", "/bad name", "/bad\rname"};
    for (size_t i = 0U; i < sizeof(bad)/sizeof(bad[0]); ++i) {
        CHECK(platform_storage_open(bad[i], STORAGE_READ) == STORAGE_INVALID);
        CHECK(platform_storage_mkdir(bad[i]) == STORAGE_INVALID);
    }
    char long_path[STORAGE_PATH_CAPACITY + 1U];
    memset(long_path, 'x', sizeof(long_path)); long_path[0] = '/';
    long_path[sizeof(long_path) - 1U] = '\0';
    CHECK(platform_storage_open(long_path, STORAGE_READ) == STORAGE_INVALID);
    CHECK(platform_storage_open("/x", (storage_open_mode_t)99) == STORAGE_INVALID);
    CHECK(platform_storage_open("/x", STORAGE_CREATE_NEW) == STORAGE_OK);
    CHECK(platform_storage_unmount() == STORAGE_BUSY);
    CHECK(platform_storage_dir_open("/") == STORAGE_BUSY);
    CHECK(platform_storage_write(data, 257U) == STORAGE_INVALID);
    CHECK(platform_storage_write(NULL, 1U) == STORAGE_INVALID);
    CHECK(platform_storage_close() == STORAGE_OK);
    CHECK(platform_storage_close() == STORAGE_NOT_MOUNTED);
    CHECK(platform_storage_open("/", STORAGE_READ) == STORAGE_INVALID);
    CHECK(!platform_storage_read_only());
    CHECK(platform_storage_open("/x", STORAGE_READ) == STORAGE_OK);
    size_t count = 99U;
    CHECK(platform_storage_read(data, 257U, &count) == STORAGE_INVALID && count == 0U);
    CHECK(platform_storage_write(data, 1U) == STORAGE_INVALID);
    CHECK(platform_storage_close() == STORAGE_OK);
    stopped();
    CHECK(platform_storage_mkdir("/x") == STORAGE_NOT_MOUNTED);
    CHECK(platform_storage_open("/x", STORAGE_READ) == STORAGE_NOT_MOUNTED);
}
static void test_full_and_backend_errors(void)
{
    blank();
    CHECK(platform_storage_init(&flash, OFFSET, 8U) == STORAGE_OK);
    CHECK(platform_storage_format_unmounted() == STORAGE_OK);
    CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(platform_storage_open("/full", STORAGE_CREATE_NEW) == STORAGE_OK);
    memset(data, 0x3C, sizeof(data));
    storage_result_t r = STORAGE_OK;
    for (unsigned i = 0U; i < 512U && r == STORAGE_OK; ++i) {
        r = platform_storage_write(data, STORAGE_CHUNK_BYTES);
    }
    CHECK(r == STORAGE_NO_SPACE);
    (void)platform_storage_close();
    stopped();
    formatted();
    CHECK(platform_storage_open("/failed", STORAGE_CREATE_NEW) == STORAGE_OK);
    CHECK(platform_storage_write(data, STORAGE_CHUNK_BYTES) == STORAGE_OK);
    nor_offline = true;
    CHECK(platform_storage_sync() == STORAGE_IO);
    CHECK(platform_storage_read_only());
    CHECK(platform_storage_write(data, 1U) == STORAGE_READ_ONLY);
    (void)platform_storage_close();
    CHECK(platform_storage_mkdir("/no") == STORAGE_READ_ONLY);
    CHECK(platform_storage_open("/no", STORAGE_APPEND) == STORAGE_READ_ONLY);
    stopped();
    nor_power_on(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(!platform_storage_read_only());
    stopped();
}
static void test_torn_mutations(void)
{
    formatted(); append("/sort.csv", "committed\n", 10U); stopped();
    memcpy(baseline, nor_memory + OFFSET, sizeof(baseline));
    unsigned cuts = 0U, erase_cuts = 0U, program_cuts = 0U;
    for (unsigned cut = 1U; cut <= 64U; ++cut) {
        memcpy(nor_memory + OFFSET, baseline, sizeof(baseline));
        nor_power_on(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
        nor_mutations = 0U; nor_cut_at = cut;
        storage_result_t r = platform_storage_open("/sort.csv", STORAGE_APPEND);
        memset(data, 0x57, sizeof(data));
        for (unsigned part = 0U; part < 4U && r == STORAGE_OK; ++part) {
            r = platform_storage_write(data + part * 256U, 256U);
        }
        if (r == STORAGE_OK) { r = platform_storage_sync(); }
        bool interrupted = nor_offline;
        if (nor_torn_erase) { ++erase_cuts; }
        if (nor_torn_program) { ++program_cuts; }
        if (interrupted) { ++cuts; CHECK(r != STORAGE_OK); }
        (void)platform_storage_close();
        CHECK(platform_storage_unmount() == STORAGE_OK);
        nor_power_on(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
        uint8_t out[1200];
        size_t length = read_file("/sort.csv", out, sizeof(out));
        CHECK(length >= 10U && length <= 10U + sizeof(data));
        CHECK(memcmp(out, "committed\n", 10U) == 0);
        for (size_t i = 10U; i < length; ++i) { CHECK(out[i] == 0x57U); }
        if (!interrupted) { CHECK(length == 10U + sizeof(data)); }
        stopped();
        if (!interrupted) { break; }
    }
    CHECK(cuts > 0U && cuts < 64U);
    CHECK(erase_cuts > 0U && program_cuts > 0U);
    printf("PASS: %u simulated interruptions (%u program, %u erase); committed prefix preserved\n",
           cuts, program_cuts, erase_cuts);
}

static void test_storage_startup_policy(void)
{
    nor_reset(); CHECK(w25q64_init(&flash, nor_ops()));
    CHECK(storage_init(&flash) == STORAGE_CORRUPT);
    CHECK(nor_erases == 0U && nor_programs == 0U);
    nor_offline = true;
    CHECK(storage_provision() == STORAGE_IO);
    nor_power_on();
    CHECK(storage_provision() == STORAGE_OK);
    CHECK(storage_provision() == STORAGE_BUSY);
    CHECK(platform_storage_dir_open("/logs") == STORAGE_OK);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    CHECK(platform_storage_dir_open("/defects") == STORAGE_OK);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    CHECK(storage_write_check() == STORAGE_OK);
    CHECK(storage_write_check() == STORAGE_EXISTS);
    CHECK(storage_write_text("/logs/console.txt", NULL) == STORAGE_INVALID);
    CHECK(storage_write_text("/logs/console.txt", "") == STORAGE_INVALID);
    CHECK(storage_write_text("/logs/console.txt", "VerifEye USART3 OK") == STORAGE_OK);
    CHECK(storage_write_text("/logs/console.txt", "second attempt") == STORAGE_EXISTS);
    CHECK(platform_storage_unmount() == STORAGE_OK);
    CHECK(storage_init(&flash) == STORAGE_OK);
    uint8_t out[64];
    const char message[] = "VerifEye LittleFS persistence check\r\n";
    CHECK(read_file("/logs/check.txt", out, sizeof(out)) == sizeof(message) - 1U);
    CHECK(memcmp(out, message, sizeof(message) - 1U) == 0);
    const char console_message[] = "VerifEye USART3 OK\r\n";
    CHECK(read_file("/logs/console.txt", out, sizeof(out)) == sizeof(console_message) - 1U);
    CHECK(memcmp(out, console_message, sizeof(console_message) - 1U) == 0);
    CHECK(storage_init(&flash) == STORAGE_BUSY);
    CHECK(platform_storage_unmount() == STORAGE_OK);
    CHECK(storage_init(NULL) == STORAGE_INVALID);
    CHECK(storage_init(&flash) == STORAGE_OK);
    CHECK(platform_storage_unmount() == STORAGE_OK);
    CHECK(platform_storage_format_unmounted() == STORAGE_OK);
    CHECK(platform_storage_mount() == STORAGE_OK);
    append("/logs", "keep", 4U);
    CHECK(platform_storage_unmount() == STORAGE_OK);
    CHECK(storage_init(&flash) == STORAGE_INVALID);
    CHECK(platform_storage_mounted());
    CHECK(read_file("/logs", out, sizeof(out)) == 4U);
    CHECK(memcmp(out, "keep", 4U) == 0);
    CHECK(platform_storage_unmount() == STORAGE_OK);
    for (int r = STORAGE_OK; r <= STORAGE_READ_ONLY; ++r) {
        CHECK(storage_result_text((storage_result_t)r) != NULL);
    }
    CHECK(strcmp(storage_result_text((storage_result_t)99), "UNKNOWN_ERROR") == 0);
}
static void test_inspection_records_and_frames(void)
{
    storage_rgb565_frame_t frame = {
        .pixels = data, .bytes = 560U, .sequence = 3U, .captured_ms = 12U,
        .width = 10U, .height = 20U, .stride = 28U
    };
    storage_sort_record_t record = {
        .sequence = 3U, .trigger_ms = 10U, .completed_ms = 20U, .marker_class_id = 4U,
        .outcome = STORAGE_SORT_PASS, .peak_score = 912, .score_scale = 1000U
    };
    CHECK(storage_append_sort(&record) == STORAGE_NOT_MOUNTED);
    CHECK(storage_save_defect(&frame) == STORAGE_NOT_MOUNTED);
    CHECK(storage_append_sort(NULL) == STORAGE_INVALID);
    CHECK(storage_save_defect(NULL) == STORAGE_INVALID);

    formatted();
    CHECK(platform_storage_mkdir("/logs") == STORAGE_OK);
    CHECK(platform_storage_mkdir("/defects") == STORAGE_OK);
    CHECK(storage_append_sort(&record) == STORAGE_OK);
    record.outcome = STORAGE_SORT_REJECT;
    CHECK(storage_append_sort(&record) == STORAGE_OK);
    record.marker_class_id = STORAGE_MARKER_UNKNOWN;
    record.outcome = STORAGE_SORT_ERROR;
    record.peak_score = 0;
    record.score_scale = 0U;
    record.error_code = 8U;
    CHECK(storage_append_sort(&record) == STORAGE_OK);
    record.error_name = "ERR_CONVEYOR_JAM";
    CHECK(storage_append_sort(&record) == STORAGE_OK);
    record.error_name = "ERR,INVALID";
    CHECK(storage_append_sort(&record) == STORAGE_INVALID);
    record.error_name = NULL;
    record.marker_class_id = 16U;
    CHECK(storage_append_sort(&record) == STORAGE_INVALID);
    record.marker_class_id = 0U;
    record.outcome = (storage_sort_outcome_t)99;
    CHECK(storage_append_sort(&record) == STORAGE_INVALID);

    frame.stride = 19U;
    CHECK(storage_save_defect(&frame) == STORAGE_INVALID);
    frame.stride = 28U;
    CHECK(platform_storage_dir_open("/defects") == STORAGE_OK);
    CHECK(storage_save_defect(&frame) == STORAGE_BUSY);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    memset(data, 0xAB, frame.bytes);
    CHECK(storage_save_defect(&frame) == STORAGE_OK);
    data[0] = 0xCD;
    CHECK(storage_save_defect(&frame) == STORAGE_EXISTS);
    CHECK(platform_storage_open("/defects/.pending", STORAGE_READ) == STORAGE_NOT_FOUND);

    stopped(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    uint8_t out[700];
    const char rows[] = "3,10,20,4,PASS,912,1000,0\n3,10,20,4,REJECT,912,1000,0\n"
                        "3,10,20,255,ERROR,0,0,8\n"
                        "3,10,20,255,ERROR,0,0,ERR_CONVEYOR_JAM\n";
    CHECK(read_file("/logs/sort.csv", out, sizeof(out)) == sizeof(rows) - 1U);
    CHECK(memcmp(out, rows, sizeof(rows) - 1U) == 0);
    const char metadata[] = "VERIFEYE_RGB565_LE,1,3,12,10,20,28,560\n";
    CHECK(read_file("/defects/00000003-0000000c.rgb565", out, sizeof(out)) ==
          sizeof(metadata) - 1U + frame.bytes);
    CHECK(memcmp(out, metadata, sizeof(metadata) - 1U) == 0);
    for (size_t i = sizeof(metadata) - 1U; i < sizeof(metadata) - 1U + frame.bytes; ++i) {
        CHECK(out[i] == 0xABU);
    }

    frame.sequence = 4U;
    nor_mutations = 0U;
    nor_cut_at = 3U;
    CHECK(storage_save_defect(&frame) != STORAGE_OK);
    CHECK(nor_offline);
    stopped(); nor_power_on(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(platform_storage_open("/defects/00000004-0000000c.rgb565", STORAGE_READ) ==
          STORAGE_NOT_FOUND);
    CHECK(storage_save_defect(&frame) == STORAGE_OK);
    stopped();
}

static void test_littlefs_console_mutations(void)
{
    formatted();
    CHECK(platform_storage_mkdir("/notes") == STORAGE_OK);
    CHECK(storage_write_text("/notes/a.txt", "first") == STORAGE_OK);
    CHECK(storage_append_text("/notes/a.txt", "second") == STORAGE_OK);
    CHECK(platform_storage_remove_empty_dir("/notes") == STORAGE_INVALID);
    CHECK(platform_storage_remove_file("/notes") == STORAGE_INVALID);
    CHECK(platform_storage_publish_file("/notes/a.txt", "/notes/b.txt") == STORAGE_OK);

    stopped(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(platform_storage_open("/notes/a.txt", STORAGE_READ) == STORAGE_NOT_FOUND);
    uint8_t out[40];
    const char expected[] = "first\r\nsecond\r\n";
    CHECK(read_file("/notes/b.txt", out, sizeof(out)) == sizeof(expected) - 1U);
    CHECK(memcmp(out, expected, sizeof(expected) - 1U) == 0);

    CHECK(platform_storage_dir_open("/notes") == STORAGE_OK);
    CHECK(platform_storage_mkdir("/busy") == STORAGE_BUSY);
    CHECK(storage_reformat() == STORAGE_BUSY);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    CHECK(platform_storage_remove_file("/notes/b.txt") == STORAGE_OK);
    CHECK(platform_storage_remove_empty_dir("/notes") == STORAGE_OK);
    CHECK(platform_storage_dir_open("/notes") == STORAGE_NOT_FOUND);
    CHECK(storage_write_text("/old.txt", "remove on format") == STORAGE_OK);
    CHECK(storage_reformat() == STORAGE_OK);
    CHECK(platform_storage_open("/old.txt", STORAGE_READ) == STORAGE_NOT_FOUND);
    CHECK(platform_storage_dir_open("/logs") == STORAGE_OK);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    stopped();
}

static void test_incremental_defect_and_stream_cursors(void)
{
    formatted();
    CHECK(platform_storage_mkdir("/defects") == STORAGE_OK);
    for (size_t i = 0U; i < 560U; ++i) { data[i] = (uint8_t)i; }
    storage_rgb565_frame_t frame = {
        .pixels = data, .bytes = 560U, .sequence = 9U, .captured_ms = 14U,
        .width = 10U, .height = 20U, .stride = 28U,
    };
    storage_defect_write_t job = {0};
    CHECK(storage_defect_begin(&job, &frame) == STORAGE_OK);
    CHECK(storage_defect_step(&job) == STORAGE_BUSY && job.offset == STORAGE_CHUNK_BYTES);
    storage_defect_cancel(&job);
    CHECK(!job.open);
    CHECK(platform_storage_open("/defects/.pending", STORAGE_READ) == STORAGE_NOT_FOUND);
    const char path[] = "/defects/00000009-0000000e.rgb565";
    CHECK(platform_storage_open(path, STORAGE_READ) == STORAGE_NOT_FOUND);

    CHECK(storage_defect_begin(&job, &frame) == STORAGE_OK);
    for (unsigned i = 0U; i < 3U; ++i) { CHECK(storage_defect_step(&job) == STORAGE_BUSY); }
    CHECK(storage_defect_step(&job) == STORAGE_OK && !job.open);

    const char header[] = "VERIFEYE_RGB565_LE,1,9,14,10,20,28,560\n";
    uint8_t bytes[32];
    size_t count = 0U;
    CHECK(platform_storage_open(path, STORAGE_READ) == STORAGE_OK);
    CHECK(platform_storage_seek_read(sizeof(header) - 1U + 250U) == STORAGE_OK);
    CHECK(platform_storage_read(bytes, sizeof(bytes), &count) == STORAGE_OK);
    CHECK(count == sizeof(bytes) && memcmp(bytes, data + 250U, count) == 0);
    CHECK(platform_storage_close() == STORAGE_OK);

    storage_entry_t entry;
    bool end = false;
    CHECK(platform_storage_dir_open("/defects") == STORAGE_OK);
    CHECK(platform_storage_dir_seek(2U) == STORAGE_OK);
    CHECK(platform_storage_dir_next(&entry, &end) == STORAGE_OK && !end);
    CHECK(strcmp(entry.name, "00000009-0000000e.rgb565") == 0);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    CHECK(platform_storage_dir_open("/defects") == STORAGE_OK);
    CHECK(platform_storage_dir_seek(3U) == STORAGE_OK);
    CHECK(platform_storage_dir_next(&entry, &end) == STORAGE_OK && end);
    CHECK(platform_storage_dir_close() == STORAGE_OK);
    stopped();
}

static void test_defect_writer_preserves_the_current_job_and_rejects_bad_frames(void)
{
    formatted();
    CHECK(platform_storage_mkdir("/defects") == STORAGE_OK);
    const storage_rgb565_frame_t frame = {
        .pixels = data, .bytes = 8U, .sequence = 7U, .captured_ms = 20U,
        .width = 2U, .height = 2U, .stride = 4U,
    };
    storage_defect_write_t job = {0};
    CHECK(storage_defect_step(&job) == STORAGE_INVALID);
    storage_defect_cancel(&job);
    storage_rgb565_frame_t bad = frame;
    bad.pixels = NULL;
    CHECK(storage_defect_begin(&job, &bad) == STORAGE_INVALID);
    bad = frame;
    bad.width = 0U;
    CHECK(storage_defect_begin(&job, &bad) == STORAGE_INVALID);
    bad = frame;
    bad.height = 0U;
    CHECK(storage_defect_begin(&job, &bad) == STORAGE_INVALID);
    bad = frame;
    bad.bytes = 7U;
    CHECK(storage_defect_begin(&job, &bad) == STORAGE_INVALID);
    CHECK(platform_storage_open("/defects/.pending", STORAGE_READ) == STORAGE_NOT_FOUND);

    CHECK(storage_defect_begin(&job, &frame) == STORAGE_OK);
    storage_rgb565_frame_t next = frame;
    next.sequence = 8U;
    CHECK(storage_defect_begin(&job, &next) == STORAGE_INVALID);
    CHECK(storage_defect_step(&job) == STORAGE_BUSY);
    CHECK(storage_defect_step(&job) == STORAGE_OK);
    CHECK(platform_storage_open("/defects/00000007-00000014.rgb565", STORAGE_READ) == STORAGE_OK);
    CHECK(platform_storage_close() == STORAGE_OK);
    CHECK(platform_storage_open("/defects/00000008-00000014.rgb565", STORAGE_READ) == STORAGE_NOT_FOUND);
    stopped();
}

static void test_inspection_space_recovers_after_removing_large_file(void)
{
    nor_reset();
    CHECK(w25q64_init(&flash, nor_ops()));
    CHECK(platform_storage_init(&flash, OFFSET, 48U) == STORAGE_OK);
    CHECK(storage_inspection_space() == STORAGE_NOT_MOUNTED);
    CHECK(platform_storage_format_unmounted() == STORAGE_OK);
    CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(storage_inspection_space() == STORAGE_OK);
    CHECK(storage_write_text("/tiny", "one small directory entry") == STORAGE_OK);
    for (size_t i = 0U; i < 48U; ++i) { append("/previous-frame", data, sizeof(data)); }
    CHECK(storage_inspection_space() == STORAGE_NO_SPACE);
    CHECK(platform_storage_remove_file("/tiny") == STORAGE_OK);
    CHECK(storage_inspection_space() == STORAGE_NO_SPACE);
    CHECK(platform_storage_remove_file("/previous-frame") == STORAGE_OK);
    CHECK(storage_inspection_space() == STORAGE_OK);
    CHECK(platform_storage_unmount() == STORAGE_OK);
    CHECK(!nor_protocol_error);
}

static void test_recovery_remount_preserves_files_and_never_provisions(void)
{
    blank();
    CHECK(storage_provision() == STORAGE_OK);
    CHECK(storage_write_text("/logs/before.txt", "keep this") == STORAGE_OK);
    CHECK(platform_storage_dir_open("/logs") == STORAGE_OK);
    CHECK(storage_remount() == STORAGE_BUSY);
    CHECK(platform_storage_dir_close() == STORAGE_OK);

    unsigned writes = nor_mutations;
    CHECK(storage_remount() == STORAGE_OK);
    CHECK(nor_mutations == writes);
    uint8_t out[40];
    const char expected[] = "keep this\r\n";
    CHECK(read_file("/logs/before.txt", out, sizeof(out)) == sizeof(expected) - 1U);
    CHECK(memcmp(out, expected, sizeof(expected) - 1U) == 0);

    CHECK(platform_storage_remove_empty_dir("/defects") == STORAGE_OK);
    writes = nor_mutations;
    CHECK(storage_remount() == STORAGE_NOT_FOUND);
    CHECK(platform_storage_mounted());
    CHECK(nor_mutations == writes);
    CHECK(read_file("/logs/before.txt", out, sizeof(out)) == sizeof(expected) - 1U);
    stopped();
}

static void test_settings_upgrade_keeps_other_calibration(void)
{
    formatted();
    const uint16_t legacy[] = {
        0x5645U, 1U, 2400U, 2000U, 0U, 1U << 3U,
        135U, 45U, 90U, 500U, 100U, 700U, 120U, 4000U, 80U, 1U,
    };
    CHECK(platform_storage_open(STORAGE_SETTINGS_PATH, STORAGE_CREATE_NEW) == STORAGE_OK);
    CHECK(platform_storage_write(legacy, sizeof(legacy)) == STORAGE_OK);
    CHECK(platform_storage_close() == STORAGE_OK);
    inspection_config_t loaded = {0};
    CHECK(storage_load_settings(&loaded) == STORAGE_OK);
    CHECK(loaded.pass_angle == 80U && loaded.reject_angle == 20U && loaded.neutral_angle == 80U);
    CHECK(loaded.block_threshold == 2400U && loaded.clear_threshold == 2000U);
    CHECK(loaded.allowed_markers == (1U << 3U));
    CHECK(loaded.gate_hold_ms == 500U && loaded.motor_release_ms == 700U);
    CHECK(loaded.jam_timeout_ms == 4000U && loaded.jam_retry_enabled);
    stopped();
}

static void test_settings_replace_survives_power_loss(void)
{
    formatted();
    const inspection_config_t initial = {
        .block_threshold = 2400U, .clear_threshold = 2000U, .allowed_markers = 1U << 3U,
        .jam_retry_enabled = true, .pass_angle = 90U, .reject_angle = 45U, .neutral_angle = 95U,
        .gate_hold_ms = 500U, .motor_settle_ms = 100U, .motor_release_ms = 700U,
        .settle_ms = 120U, .jam_timeout_ms = 4000U, .beam_confirm_ms = 80U,
    };
    inspection_config_t loaded = {.capture_timeout_ms = 250U};
    CHECK(storage_load_settings(&loaded) == STORAGE_NOT_FOUND);
    CHECK(storage_save_settings(&initial) == STORAGE_OK);
    stopped(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(storage_load_settings(&loaded) == STORAGE_OK);
    CHECK(loaded.block_threshold == 2400U && loaded.clear_threshold == 2000U);
    CHECK(loaded.allowed_markers == (1U << 3U) && loaded.neutral_angle == 95U);
    CHECK(loaded.jam_timeout_ms == 4000U && loaded.capture_timeout_ms == 250U);

    inspection_config_t changed = initial;
    changed.jam_timeout_ms = 5000U;
    nor_mutations = 0U;
    nor_cut_at = 2U;
    CHECK(storage_save_settings(&changed) != STORAGE_OK);
    CHECK(nor_offline);
    stopped(); nor_power_on(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(storage_load_settings(&loaded) == STORAGE_OK);
    CHECK(loaded.jam_timeout_ms == 4000U);
    CHECK(storage_save_settings(&changed) == STORAGE_OK);
    stopped(); init(); CHECK(platform_storage_mount() == STORAGE_OK);
    CHECK(storage_load_settings(&loaded) == STORAGE_OK);
    CHECK(loaded.jam_timeout_ms == 5000U);
    stopped();
}

int main(void)
{
    test_block_boundaries(); test_mount_diagnosis(); test_files_and_remount();
    test_paths_and_resources(); test_full_and_backend_errors(); test_torn_mutations();
    test_storage_startup_policy();
    test_inspection_records_and_frames();
    test_littlefs_console_mutations();
    test_incremental_defect_and_stream_cursors();
    test_defect_writer_preserves_the_current_job_and_rejects_bad_frames();
    test_inspection_space_recovers_after_removing_large_file();
    test_recovery_remount_preserves_files_and_never_provisions();
    test_settings_upgrade_keeps_other_calibration();
    test_settings_replace_survives_power_loss();
    puts("PASS: 15 storage test groups using real LittleFS and test-only SPI NOR");
    return 0;
}
