#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "digby_cancel.h"

struct digby_cancel { volatile LONG interrupted; };
static struct digby_cancel foreground;

static BOOL WINAPI interrupt_transfer(DWORD event)
{
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    digby_foreground_request_cancel();
    return TRUE;
}

void digby_foreground_request_cancel(void)
{
    InterlockedExchange(&foreground.interrupted, 1);
}

const char *digby_cancel_begin(struct digby_cancel **out)
{
    *out = NULL;
    InterlockedExchange(&foreground.interrupted, 0);
    if (!SetConsoleCtrlHandler(interrupt_transfer, TRUE)) return "cancel-handler";
    *out = &foreground;
    return NULL;
}

bool digby_cancel_requested(const struct digby_cancel *control)
{
    /* The WinHTTP callback may omit the handle. The single foreground
       controller has process lifetime, including during console delivery. */
    (void)control;
    return InterlockedCompareExchange(&foreground.interrupted, 0, 0) != 0;
}

void digby_cancel_end(struct digby_cancel *control)
{
    (void)control;
    SetConsoleCtrlHandler(interrupt_transfer, FALSE);
}
