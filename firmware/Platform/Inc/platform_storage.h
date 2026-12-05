#ifndef PLATFORM_STORAGE_H
#define PLATFORM_STORAGE_H

#include "w25q64.h"

#define STORAGE_PATH_CAPACITY 96U
#define STORAGE_NAME_CAPACITY 64U
#define STORAGE_CHUNK_BYTES 256U

typedef enum {
    STORAGE_OK = 0, STORAGE_BUSY, STORAGE_NOT_MOUNTED, STORAGE_INVALID,
    STORAGE_IO, STORAGE_CORRUPT, STORAGE_NO_SPACE, STORAGE_NOT_FOUND,
    STORAGE_EXISTS, STORAGE_READ_ONLY
} storage_result_t;

typedef enum { STORAGE_READ, STORAGE_APPEND, STORAGE_CREATE_NEW } storage_open_mode_t;
typedef struct {
    char name[STORAGE_NAME_CAPACITY];
    uint32_t size;
    bool directory;
} storage_entry_t;

storage_result_t platform_storage_init(w25q64_t *, uint32_t offset, uint32_t block_count);
storage_result_t platform_storage_mount(void);
storage_result_t platform_storage_unmount(void);
storage_result_t platform_storage_format_unmounted(void);
bool platform_storage_mounted(void);
bool platform_storage_read_only(void);

storage_result_t platform_storage_probe_erased(uint32_t *cursor, bool *erased);
storage_result_t platform_storage_free_blocks(uint32_t *blocks);

storage_result_t platform_storage_mkdir(const char *path);
storage_result_t platform_storage_open(const char *path, storage_open_mode_t mode);
storage_result_t platform_storage_read(void *buffer, size_t capacity, size_t *read_count);
storage_result_t platform_storage_seek_read(uint32_t offset);
storage_result_t platform_storage_write(const void *buffer, size_t size);
storage_result_t platform_storage_sync(void);
storage_result_t platform_storage_close(void);
storage_result_t platform_storage_remove_file(const char *path);
storage_result_t platform_storage_remove_empty_dir(const char *path);
storage_result_t platform_storage_publish_file(const char *pending, const char *destination);
storage_result_t platform_storage_replace_file(const char *pending, const char *destination);
storage_result_t platform_storage_dir_open(const char *path);
storage_result_t platform_storage_dir_next(storage_entry_t *, bool *end);
storage_result_t platform_storage_dir_seek(uint32_t offset);
storage_result_t platform_storage_dir_close(void);

#endif
