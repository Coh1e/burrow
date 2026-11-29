#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <errno.h>
#include <stddef.h>
#include <sys/wait.h>
#include <time.h>
#include "digby_cancel.h"

struct digby_cancel {
    struct sigaction previous_int, previous_term;
    volatile sig_atomic_t interrupted;
};

static struct digby_cancel foreground;

static void interrupt_transfer(int signal_number)
{
    (void)signal_number;
    foreground.interrupted = 1;
}

const char *digby_cancel_begin(struct digby_cancel **out)
{
    *out = NULL;
    struct sigaction action = {0};
    action.sa_handler = interrupt_transfer;
    sigemptyset(&action.sa_mask);
    foreground.interrupted = 0;
    if (sigaction(SIGINT, &action, &foreground.previous_int)) return "cancel-handler";
    if (sigaction(SIGTERM, &action, &foreground.previous_term)) {
        sigaction(SIGINT, &foreground.previous_int, NULL);
        return "cancel-handler";
    }
    *out = &foreground;
    return NULL;
}

bool digby_cancel_requested(const struct digby_cancel *control)
{
    return control->interrupted != 0;
}

void digby_cancel_end(struct digby_cancel *control)
{
    sigaction(SIGTERM, &control->previous_term, NULL);
    sigaction(SIGINT, &control->previous_int, NULL);
}

int digby_cancel_wait(pid_t child, int *status, const struct digby_cancel *control)
{
    bool interrupted = false;
    for (;;) {
        pid_t waited = waitpid(child, status, control && !interrupted ? WNOHANG : 0);
        if (waited == child)
            return interrupted || (control && digby_cancel_requested(control)) ? 1 : 0;
        if (waited < 0 && errno != EINTR) return -1;
        if (control && !interrupted && digby_cancel_requested(control)) {
            if (kill(child, SIGKILL) && errno != ESRCH) return -1;
            interrupted = true;
        } else if (!waited) {
            const struct timespec interval = {0, 20000000L};
            nanosleep(&interval, NULL);
        }
    }
}
