#ifndef BRW_DIGBY_DOWNLOAD_IO_H
#define BRW_DIGBY_DOWNLOAD_IO_H

#include <stdbool.h>
#include <stddef.h>
#include "digby_cancel.h"
struct digby_download_plan;
/* Reuse the caller's foreground control through publication. */
const char *digby_download_controlled(const struct digby_download_plan *plan, bool preview,
                                      struct digby_cancel *control);

/* Bytes are borrowed for this call. A non-NULL static error stops the transfer. */
typedef const char *(*digby_download_write)(void *context, const unsigned char *bytes, size_t length);
const char *digby_download_transfer(struct digby_cancel *control, const char *url,
                                    digby_download_write write, void *context);

#endif
