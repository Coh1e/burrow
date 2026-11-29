#define _POSIX_C_SOURCE 200809L
#include "digby_download_io.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static bool inject_after_reap;
static bool injected;
static bool blocking_on_entry;
static bool download_child_killed_and_reaped;

/* Only the two production objects call this wrapper. Inject the interrupt at
   the edges of waitpid so these regressions do not depend on scheduling. */
pid_t fixture_waitpid(pid_t child, int *status, int options)
{
    if (injected) {
        pid_t result = waitpid(child, status, options);
        if (!inject_after_reap && result == child)
            download_child_killed_and_reaped = WIFSIGNALED(*status) && WTERMSIG(*status) == SIGKILL;
        return result;
    }
    injected = true;
    if (inject_after_reap) {
        pid_t result = waitpid(child, status, 0);
        raise(SIGINT);
        return result;
    }
    blocking_on_entry = !(options & WNOHANG);
    raise(SIGINT);
    if (blocking_on_entry) kill(child, SIGKILL);
    return waitpid(child, status, options);
}

static const char *ignore_bytes(void *context, const unsigned char *data, size_t size)
{
    (void)context;
    (void)data;
    (void)size;
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[0], "curl")) {
        alarm(5);
        if (write(STDOUT_FILENO, "200", 3) != 3) return 1;
        close(STDOUT_FILENO);
        pause();
        return 1;
    }
    char directory[] = "/tmp/brw-cancel-race-XXXXXX";
    char executable[sizeof directory + sizeof "/curl"];
    if (!mkdtemp(directory)) return 1;
    snprintf(executable, sizeof executable, "%s/curl", directory);
    struct digby_cancel *control;
    int failed = 1;
    if (symlink(argv[0], executable) || setenv("PATH", directory, 1)
        || digby_cancel_begin(&control)) goto cleanup;
    const char *error = digby_download_transfer(control, "http://localhost/", ignore_bytes, NULL);
    digby_cancel_end(control);
    if (!injected || blocking_on_entry || !download_child_killed_and_reaped
        || !error || strcmp(error, "cancelled")) {
        fputs("EOF before child exit did not enter a cancellable wait\n", stderr);
        goto cleanup;
    }
    inject_after_reap = true;
    injected = false;
    if (digby_cancel_begin(&control)) goto cleanup;
    pid_t child = fork();
    if (!child) {
        signal(SIGINT, SIG_DFL);
        raise(SIGINT);
        _exit(1);
    }
    int status;
    int result = child < 0 ? -1 : digby_cancel_wait(child, &status, control);
    digby_cancel_end(control);
    if (result != 1 || !WIFSIGNALED(status) || WTERMSIG(status) != SIGINT) {
        fputs("Reaping an interrupted child hid the foreground cancellation\n", stderr);
        goto cleanup;
    }
    failed = 0;
cleanup:
    unlink(executable);
    rmdir(directory);
    return failed;
}
