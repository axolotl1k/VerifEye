#ifndef VERIFEYE_QP_IO_PRIVATE_H
#define VERIFEYE_QP_IO_PRIVATE_H

#include "qp_io.h"
#include "platform_uart.h"

enum {
    QP_IO_START_SIG = Q_USER_SIG + 96U,
    QP_IO_UART_SIG,
    QP_IO_TIMER_SIG,
    QP_IO_FS_REQUEST_SIG,
    QP_IO_FS_REPLY_SIG,
    QP_IO_WRITE_STEP_SIG,
    QP_IO_FLASH_RESUME_SIG
};

typedef enum {
    IO_FS_STATUS, IO_FS_CD, IO_FS_LIST, IO_FS_READ, IO_FS_MKDIR,
    IO_FS_WRITE, IO_FS_APPEND, IO_FS_RENAME, IO_FS_REMOVE, IO_FS_RMDIR,
    IO_FS_FORMAT, IO_FS_TEST
} qp_io_fs_op_t;

typedef struct {
    QEvt super;
    qp_request_id_t id;
    qp_io_fs_op_t op;
    uint32_t offset;
    char path[STORAGE_PATH_CAPACITY];
    char argument[PLATFORM_UART_LINE_CAPACITY];
} qp_io_fs_request_t;

typedef struct {
    QEvt super;
    qp_request_id_t id;
    qp_io_fs_op_t op;
    storage_result_t status;
    storage_result_t health;
    bool eof, mounted, read_only;
    unsigned size;
    uint32_t next_offset;
    uint32_t max_storage_cycles;
    union {
        storage_entry_t entry;
        uint8_t data[128];
    } body;
} qp_io_fs_reply_t;

void qp_io_console_start(QActive *controller);
void qp_io_storage_start(QActive *controller);
void qp_io_uart_start(void);
void qp_io_start_ao(QActive *ao, const char *name, uint8_t priority,
                    QEvtPtr *queue, uint16_t capacity, StackType_t *stack, size_t stack_bytes);

/* A private continuation on the same Cortex-M7 task stack. No RTOS task is created. */
StackType_t *qp_io_flash_context(StackType_t *top, void (*entry)(void));
void qp_io_flash_switch(StackType_t **suspended, StackType_t *resume);

#endif
