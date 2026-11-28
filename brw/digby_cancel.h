#ifndef BRW_DIGBY_CANCEL_H
#define BRW_DIGBY_CANCEL_H

#include <stdbool.h>
#include <stddef.h>

/* The CLI owns one foreground operation at a time. End restores its handler. */
struct digby_cancel;
const char *digby_cancel_begin(struct digby_cancel **out);
bool digby_cancel_requested(const struct digby_cancel *control);
void digby_cancel_end(struct digby_cancel *control);

static inline const char *digby_cancel_checkpoint(void *context)
{
    return context && digby_cancel_requested(context) ? "cancelled" : NULL;
}

#ifdef _WIN32
/* Nested console handlers share their cancellation with the outer plan. */
void digby_foreground_request_cancel(void);
#else
#include <sys/types.h>
/* Waits for the caller's child. Zero means exited, one cancelled and reaped,
   and minus one a wait or termination error. */
int digby_cancel_wait(pid_t child, int *status, const struct digby_cancel *control);
#endif

#endif
