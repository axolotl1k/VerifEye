#include "platform_storage.h"
#include "flash_block.h"

#include "lfs.h"
#include <stdatomic.h>
#include <string.h>

static flash_block_t device;
static lfs_t fs;
static lfs_file_t file;
static lfs_dir_t dir;
static struct lfs_config cfg;
static uint8_t read_cache[256], prog_cache[256], file_cache[256], lookahead[32];
static const struct lfs_file_config file_cfg = {.buffer = file_cache};
static bool configured, file_open, dir_open, writable;
static atomic_bool mounted, read_only;

static int bd_read(const struct lfs_config *c, lfs_block_t b, lfs_off_t off,
                   void *data, lfs_size_t size)
{
    return flash_block_read(c->context, b, off, data, size) ? 0 : LFS_ERR_IO;
}
static int bd_prog(const struct lfs_config *c, lfs_block_t b, lfs_off_t off,
                   const void *data, lfs_size_t size)
{
    return flash_block_prog(c->context, b, off, data, size) ? 0 : LFS_ERR_IO;
}
static int bd_erase(const struct lfs_config *c, lfs_block_t b)
{
    return flash_block_erase(c->context, b) ? 0 : LFS_ERR_IO;
}
static int bd_sync(const struct lfs_config *c)
{
    return flash_block_sync(c->context) ? 0 : LFS_ERR_IO;
}

static storage_result_t result(int r)
{
    switch (r) {
    case 0: return STORAGE_OK;
    case LFS_ERR_NOENT: return STORAGE_NOT_FOUND;
    case LFS_ERR_EXIST: return STORAGE_EXISTS;
    case LFS_ERR_NOSPC: return STORAGE_NO_SPACE;
    case LFS_ERR_INVAL: case LFS_ERR_NAMETOOLONG: case LFS_ERR_ISDIR:
    case LFS_ERR_NOTDIR: case LFS_ERR_NOTEMPTY: case LFS_ERR_FBIG:
        return STORAGE_INVALID;
    case LFS_ERR_CORRUPT: read_only = true; return STORAGE_CORRUPT;
    default: read_only = true; return STORAGE_IO;
    }
}

static bool path_valid(const char *path)
{
    if (path == NULL || path[0] != '/') { return false; }
    size_t length = 0U, component = 0U;
    for (; length < STORAGE_PATH_CAPACITY && path[length] != '\0'; ++length) {
        const char ch = path[length];
        if (length == 0U) { continue; }
        if (ch == '/') {
            if (component == 0U) { return false; }
            component = 0U;
        } else {
            if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                  (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.')) {
                return false;
            }
            if (++component >= STORAGE_NAME_CAPACITY) { return false; }
        }
    }
    if (length >= STORAGE_PATH_CAPACITY || (length > 1U && component == 0U)) { return false; }
    return strcmp(path, "/.") != 0 && strcmp(path, "/..") != 0 &&
           strstr(path, "/./") == NULL && strstr(path, "/../") == NULL &&
           !(length >= 2U && strcmp(path + length - 2U, "/.") == 0) &&
           !(length >= 3U && strcmp(path + length - 3U, "/..") == 0);
}

storage_result_t platform_storage_init(w25q64_t *flash, uint32_t offset, uint32_t count)
{
    if (mounted || file_open || dir_open) { return STORAGE_BUSY; }
    configured = false;
    if (!flash_block_init(&device, flash, offset, count)) { return STORAGE_INVALID; }
    cfg = (struct lfs_config){
        .context = &device, .read = bd_read, .prog = bd_prog,
        .erase = bd_erase, .sync = bd_sync,
        .read_size = 16U, .prog_size = 16U, .block_size = FLASH_BLOCK_BYTES,
        .block_count = count, .block_cycles = 500,
        .cache_size = sizeof(read_cache), .lookahead_size = sizeof(lookahead),
        .read_buffer = read_cache, .prog_buffer = prog_cache,
        .lookahead_buffer = lookahead, .name_max = STORAGE_NAME_CAPACITY - 1U,
    };
    configured = true;
    read_only = false;
    return STORAGE_OK;
}

storage_result_t platform_storage_mount(void)
{
    if (!configured) { return STORAGE_INVALID; }
    if (mounted) { return STORAGE_BUSY; }
    read_only = false;
    storage_result_t r = result(lfs_mount(&fs, &cfg));
    mounted = r == STORAGE_OK;
    return r;
}

storage_result_t platform_storage_unmount(void)
{
    if (!mounted) { return STORAGE_NOT_MOUNTED; }
    if (file_open || dir_open) { return STORAGE_BUSY; }
    storage_result_t r = result(lfs_unmount(&fs));
    if (r == STORAGE_OK) { mounted = false; }
    return r;
}

storage_result_t platform_storage_format_unmounted(void)
{
    if (!configured) { return STORAGE_INVALID; }
    if (mounted || file_open || dir_open) { return STORAGE_BUSY; }
    storage_result_t r = result(lfs_format(&fs, &cfg));
    if (r == STORAGE_OK) { read_only = false; }
    return r;
}

bool platform_storage_mounted(void) { return mounted; }
bool platform_storage_read_only(void) { return read_only; }

storage_result_t platform_storage_free_blocks(uint32_t *blocks)
{
    if (blocks == NULL) { return STORAGE_INVALID; }
    *blocks = 0U;
    if (!mounted) { return STORAGE_NOT_MOUNTED; }
    if (file_open || dir_open) { return STORAGE_BUSY; }
    if (read_only) { return STORAGE_READ_ONLY; }
    const lfs_ssize_t used = lfs_fs_size(&fs);
    if (used < 0) { return result((int)used); }
    if ((uint32_t)used < device.block_count) { *blocks = device.block_count - (uint32_t)used; }
    return STORAGE_OK;
}

storage_result_t platform_storage_probe_erased(uint32_t *cursor, bool *erased)
{
    if (!configured || cursor == NULL || erased == NULL ||
        *cursor > device.block_count * FLASH_BLOCK_BYTES ||
        *cursor % STORAGE_CHUNK_BYTES != 0U) { return STORAGE_INVALID; }
    if (mounted) { return STORAGE_BUSY; }
    const uint32_t total = device.block_count * FLASH_BLOCK_BYTES;
    if (*cursor == 0U) { *erased = true; }
    if (*cursor == total) { return STORAGE_OK; }
    uint8_t buffer[STORAGE_CHUNK_BYTES];
    if (!flash_block_read(&device, *cursor / FLASH_BLOCK_BYTES,
                          *cursor % FLASH_BLOCK_BYTES, buffer, sizeof(buffer))) {
        return STORAGE_IO;
    }
    *cursor += sizeof(buffer);
    for (size_t i = 0U; i < sizeof(buffer); ++i) {
        if (buffer[i] != 0xFFU) { *erased = false; *cursor = total; return STORAGE_OK; }
    }
    return *cursor == total ? STORAGE_OK : STORAGE_BUSY;
}

storage_result_t platform_storage_mkdir(const char *path)
{
    if (!mounted) { return STORAGE_NOT_MOUNTED; }
    if (file_open || dir_open) { return STORAGE_BUSY; }
    if (!path_valid(path)) { return STORAGE_INVALID; }
    if (read_only) { return STORAGE_READ_ONLY; }
    return result(lfs_mkdir(&fs, path));
}

storage_result_t platform_storage_open(const char *path, storage_open_mode_t mode)
{
    if (!mounted) { return STORAGE_NOT_MOUNTED; }
    if (file_open || dir_open) { return STORAGE_BUSY; }
    if (!path_valid(path)) { return STORAGE_INVALID; }
    int flags;
    switch (mode) {
    case STORAGE_READ: flags = LFS_O_RDONLY; break;
    case STORAGE_APPEND: flags = LFS_O_WRONLY | LFS_O_CREAT | LFS_O_APPEND; break;
    case STORAGE_CREATE_NEW: flags = LFS_O_WRONLY | LFS_O_CREAT | LFS_O_EXCL; break;
    default: return STORAGE_INVALID;
    }
    if (mode != STORAGE_READ && read_only) { return STORAGE_READ_ONLY; }
    storage_result_t r = result(lfs_file_opencfg(&fs, &file, path, flags, &file_cfg));
    file_open = r == STORAGE_OK;
    writable = mode != STORAGE_READ;
    return r;
}

storage_result_t platform_storage_read(void *buffer, size_t cap, size_t *count)
{
    if (count != NULL) { *count = 0U; }
    if (!file_open) { return STORAGE_NOT_MOUNTED; }
    if (buffer == NULL || count == NULL || cap == 0U || cap > STORAGE_CHUNK_BYTES || writable) {
        return STORAGE_INVALID;
    }
    lfs_ssize_t r = lfs_file_read(&fs, &file, buffer, (lfs_size_t)cap);
    if (r < 0) { return result((int)r); }
    *count = (size_t)r;
    return STORAGE_OK;
}

storage_result_t platform_storage_seek_read(uint32_t offset)
{
    if (!file_open || writable || offset > LFS_FILE_MAX) { return STORAGE_INVALID; }
    const lfs_soff_t position = lfs_file_seek(&fs, &file, (lfs_soff_t)offset, LFS_SEEK_SET);
    return position < 0 ? result((int)position) :
           (uint32_t)position == offset ? STORAGE_OK : STORAGE_INVALID;
}

storage_result_t platform_storage_write(const void *buffer, size_t size)
{
    if (!file_open) { return STORAGE_NOT_MOUNTED; }
    if (!writable || buffer == NULL || size == 0U || size > STORAGE_CHUNK_BYTES) {
        return STORAGE_INVALID;
    }
    if (read_only) { return STORAGE_READ_ONLY; }
    lfs_ssize_t r = lfs_file_write(&fs, &file, buffer, (lfs_size_t)size);
    if (r < 0) { return result((int)r); }
    return r == (lfs_ssize_t)size ? STORAGE_OK : STORAGE_IO;
}

storage_result_t platform_storage_sync(void)
{
    if (!file_open) { return STORAGE_NOT_MOUNTED; }
    if (read_only && writable) { return STORAGE_READ_ONLY; }
    return result(lfs_file_sync(&fs, &file));
}

storage_result_t platform_storage_close(void)
{
    if (!file_open) { return STORAGE_NOT_MOUNTED; }
    storage_result_t r = result(lfs_file_close(&fs, &file));
    file_open = false;
    return r;
}

static storage_result_t file_path_change_allowed(const char *path)
{
    if (!mounted) { return STORAGE_NOT_MOUNTED; }
    if (file_open || dir_open) { return STORAGE_BUSY; }
    if (!path_valid(path)) { return STORAGE_INVALID; }
    if (read_only) { return STORAGE_READ_ONLY; }
    return STORAGE_OK;
}

static storage_result_t remove_entry(const char *path, uint8_t type)
{
    storage_result_t status = file_path_change_allowed(path);
    if (status != STORAGE_OK) { return status; }
    struct lfs_info info;
    int found = lfs_stat(&fs, path, &info);
    if (found < 0) { return result(found); }
    if (info.type != type) { return STORAGE_INVALID; }
    return result(lfs_remove(&fs, path));
}

storage_result_t platform_storage_remove_file(const char *path)
{
    return remove_entry(path, LFS_TYPE_REG);
}

storage_result_t platform_storage_remove_empty_dir(const char *path)
{
    return remove_entry(path, LFS_TYPE_DIR);
}

static storage_result_t publish_file(const char *pending, const char *destination, bool replace)
{
    storage_result_t status = file_path_change_allowed(pending);
    if (status != STORAGE_OK) { return status; }
    if (!path_valid(destination)) { return STORAGE_INVALID; }

    struct lfs_info info;
    int found = lfs_stat(&fs, destination, &info);
    if (found == 0)
    {
        if (!replace) { return STORAGE_EXISTS; }
        if (info.type != LFS_TYPE_REG) { return STORAGE_INVALID; }
    }
    else if (found != LFS_ERR_NOENT) { return result(found); }
    found = lfs_stat(&fs, pending, &info);
    if (found < 0) { return result(found); }
    if (info.type != LFS_TYPE_REG) { return STORAGE_INVALID; }
    return result(lfs_rename(&fs, pending, destination));
}

storage_result_t platform_storage_publish_file(const char *pending, const char *destination)
{
    return publish_file(pending, destination, false);
}

storage_result_t platform_storage_replace_file(const char *pending, const char *destination)
{
    return publish_file(pending, destination, true);
}

storage_result_t platform_storage_dir_open(const char *path)
{
    if (!mounted) { return STORAGE_NOT_MOUNTED; }
    if (file_open || dir_open) { return STORAGE_BUSY; }
    if (!path_valid(path)) { return STORAGE_INVALID; }
    storage_result_t r = result(lfs_dir_open(&fs, &dir, path));
    dir_open = r == STORAGE_OK;
    return r;
}

storage_result_t platform_storage_dir_next(storage_entry_t *out, bool *end)
{
    if (!dir_open) { return STORAGE_NOT_MOUNTED; }
    if (out == NULL || end == NULL) { return STORAGE_INVALID; }
    struct lfs_info info;
    int r = lfs_dir_read(&fs, &dir, &info);
    if (r < 0) { return result(r); }
    *end = r == 0;
    memset(out, 0, sizeof(*out));
    if (r > 0) {
        memcpy(out->name, info.name, sizeof(out->name) - 1U);
        out->size = info.size;
        out->directory = info.type == LFS_TYPE_DIR;
    }
    return STORAGE_OK;
}

storage_result_t platform_storage_dir_seek(uint32_t offset)
{
    if (!dir_open) { return STORAGE_INVALID; }
    return result(lfs_dir_seek(&fs, &dir, offset));
}

storage_result_t platform_storage_dir_close(void)
{
    if (!dir_open) { return STORAGE_NOT_MOUNTED; }
    storage_result_t r = result(lfs_dir_close(&fs, &dir));
    dir_open = false;
    return r;
}
