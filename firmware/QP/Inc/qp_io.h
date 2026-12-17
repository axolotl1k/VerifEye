#ifndef VERIFEYE_QP_IO_H
#define VERIFEYE_QP_IO_H

#include "qp_events.h"

extern QActive * const qp_console_ao;
extern QActive * const qp_storage_ao;

/* Call after QF_init and the shared pool, before QF_run. */
void qp_io_start(QActive *controller);

#endif
