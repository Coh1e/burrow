#include "blueprint_cli.h"
#include "blueprint_edit.h"
#include "json_utf8.h"
#include <stdint.h>
#include <stdlib.h>

static void text_report(const struct bp_step *step, bool json, bool preview, const char *error)
{
    if (!json) {
        if (error) fprintf(stderr, "brw: %s\n", error);
        else if (step->search_snapshot) {
            bool first = true;
            bp_print_search_offsets(step, &first);
            putchar('\n');
        } else puts(preview ? "planned" : "applied");
        return;
    }
    printf("{\"status\":\"%s\",\"completed\":%d,\"steps\":[{\"op\":\"%s\",\"path\":",
           error ? "failed" : preview ? "planned" : "applied", !error && !preview,
           step->op == BP_SEARCH ? "search" : "replace");
    quoted(step->path ? step->path : "");
    if (step->search_snapshot) {
        bool first = true;
        fputs(",\"offsets\":[", stdout);
        bp_print_search_offsets(step, &first);
        putchar(']');
    }
    fputs("}]", stdout);
    if (error) {
        fputs(",\"error\":", stdout);
        quoted(error);
    }
    puts("}");
}

int brw_text_command(int argc, const char *const *argv)
{
    bool replace = argc >= 4 && !strcmp(argv[0], "replace");
    if (!replace && !(argc >= 3 && !strcmp(argv[0], "search"))) goto usage;
    bool json = false, preview = false, counted = false;
    const char *workspace = NULL;
    struct bp_plan plan = {0};
    struct bp_step *step = &plan.steps[0];
    step->op = replace ? BP_REPLACE : BP_SEARCH;
    for (int i = replace ? 4 : 3; i < argc; ++i) {
        if (!strcmp(argv[i], "--json") && !json) json = true;
        else if (!strcmp(argv[i], "--dry-run") && !preview) preview = true;
        else if (!strcmp(argv[i], "--workspace") && !workspace && i + 1 < argc)
            workspace = argv[++i];
        else if (!strcmp(argv[i], "--count") && replace && !counted && i + 1 < argc) {
            const char *digits = argv[++i];
            if (!*digits) goto usage;
            for (; *digits; ++digits) {
                if (*digits < '0' || *digits > '9') goto usage;
                size_t digit = (size_t)(*digits - '0');
                if (step->count > (SIZE_MAX - digit) / 10) goto usage;
                step->count = step->count * 10 + digit;
            }
            counted = true;
        } else goto usage;
    }
    if (replace && !counted) goto usage;
    plan.count = 1;
    char **operands[] = {&step->path, &step->from, &step->to};
    const char *error = NULL;
    for (size_t i = 0; i < (replace ? 3u : 2u); ++i) {
        const char *arg = argv[i + 1];
        *operands[i] = malloc(strlen(arg) + 1);
        if (!*operands[i]) {
            error = "out-of-memory";
            break;
        }
        strcpy(*operands[i], arg);
    }
    size_t failed_step;
    if (!workspace) workspace = ".";
    if (!error && replace) error = bp_file_step(workspace, step, false);
    if (!error && replace) error = bp_validate_text_plan(workspace, &plan, &failed_step);
    if (!error && replace && !preview) error = bp_file_step(workspace, step, true);
    if (!error && !replace) {
        size_t remaining = BP_TEXT_LIMIT;
        error = bp_search_text(workspace, step, &remaining);
    }
    text_report(step, json, preview, error);
    free(step->path);
    free(step->from);
    free(step->to);
    free(step->search_snapshot);
    return error ? 1 : 0;
usage:
    fputs("usage: " BRW_TEXT_USAGE "\n", stderr);
    return 2;
}
