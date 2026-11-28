#include "blueprint_edit.h"
#include <stdlib.h>

static void print_offset(size_t offset, void *context)
{
    bool *first = context;
    printf("%s%zu", *first ? "" : ",", offset);
    *first = false;
}

void bp_print_search_offsets(const struct bp_step *step, bool *first)
{
    brw_literal_scan(step->search_snapshot, step->from, print_offset, first);
}

const char *bp_search_text(const char *workspace, struct bp_step *step, size_t *remaining)
{
    if (!bp_safe_path(step->path)) return "unsafe-output-path";
    if (!step->from || !*step->from) return "invalid-text-step";
    if (!bp_valid_utf8(step->from, strlen(step->from))) return "invalid-utf8";
    char *text = NULL;
    size_t size = 0;
    const char *error = bp_read_workspace_text(workspace, step->path, &text, &size);
    if (!error && size > *remaining) error = "text-result-limit";
    if (!error && memchr(text, 0, size)) error = "binary-text";
    if (!error && !bp_valid_utf8(text, size)) error = "invalid-utf8";
    if (error) free(text);
    else {
        *remaining -= size;
        step->search_snapshot = text;
    }
    return error;
}

const char *bp_validate_file_operands(const struct bp_step *s)
{
    if (!bp_safe_path(s->path)) return "unsafe-output-path";
    if (s->op == BP_COPY)
        return s->payload && !s->payload->module && s->payload->data ? NULL : "invalid-payload";
    if (s->op != BP_REPLACE || !s->from || !*s->from || !s->to) return "invalid-text-step";
    return bp_valid_utf8(s->from, strlen(s->from)) && bp_valid_utf8(s->to, strlen(s->to)) ?
           NULL : "invalid-utf8";
}

static const char *replacement_size(const struct bp_step *s, const char *text,
                                    size_t size, size_t *out_size)
{
    if (size > BP_TEXT_LIMIT) return "text-limit";
    if (memchr(text, 0, size)) return "binary-text";
    if (!bp_valid_utf8(text, size)) return "invalid-utf8";
    size_t from = strlen(s->from), to = strlen(s->to);
    if (!from) return "invalid-text-step";
    size_t matches = brw_literal_scan(text, s->from, NULL, NULL);
    if (matches != s->count) return "text-match-count";
    if (to > from && matches > (BP_TEXT_LIMIT - size) / (to - from)) return "text-limit";
    *out_size = size - matches * from + matches * to;
    return NULL;
}

const char *bp_replace_text(FILE *stage, const struct bp_step *s, const char *text, size_t size)
{
    size_t result;
    const char *error = replacement_size(s, text, size, &result);
    if (error) return error;
    return brw_literal(stage, text, s->from, s->to, &s->count) ? "write-text" : NULL;
}

static unsigned fold_ascii(unsigned c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static const char *compare_outputs(const char *workspace, const char *a, const char *b,
                                   bool future_parent, enum bp_output_match *match)
{
    *match = BP_SAME_OUTPUT;
    if (!strcmp(a, b)) return NULL;
    *match = BP_DISTINCT_OUTPUTS;
    for (size_t i = 0; a[i] || b[i]; ++i)
        if (fold_ascii((unsigned char)a[i]) != fold_ascii((unsigned char)b[i])) return NULL;
    if (future_parent) {
        *match = BP_UNKNOWN_CASE;
        return NULL;
    }
    return bp_compare_output_case(workspace, a, b, match);
}

/* Build the validated result in memory to supply the next edit on this
   particular path. Retain at most one input and one output per target. */
static char *replace_memory(const struct bp_step *step, const char *input, size_t size)
{
    char *out = malloc(size + 1);
    if (!out) return NULL;
    char *p = out;
    size_t from = strlen(step->from), to = strlen(step->to);
    const char *match;
    while ((match = strstr(input, step->from)) != NULL) {
        size_t prefix = (size_t)(match - input);
        memcpy(p, input, prefix);
        memcpy(p + prefix, step->to, to);
        p += prefix + to;
        input = match + from;
    }
    strcpy(p, input);
    return out;
}

const char *bp_validate_text_plan(const char *workspace, const struct bp_plan *plan, size_t *failed_step)
{
    if (!plan) return "invalid-plan";
    return bp_validate_text_range(workspace, plan, 0, plan->count, NULL, failed_step);
}

const char *bp_validate_text_range(const char *workspace, const struct bp_plan *plan,
                                   size_t start, size_t end, const enum bp_edit_input *inputs, size_t *failed_step)
{
    if (!workspace || !plan || plan->count > BP_MAX_STEPS || !failed_step ||
        start > end || end > plan->count) return "invalid-plan";
    for (size_t i = start; i < end; ++i) {
        if (inputs && inputs[i] == BP_EDIT_SKIP) continue;
        const struct bp_step *step = &plan->steps[i];
        if (step->op == BP_COPY || step->op == BP_REPLACE) {
            const char *error = bp_validate_file_operands(step);
            if (error) { *failed_step = i; return error; }
        }
    }
    bool checked[BP_MAX_STEPS] = {false};
    const char *first_error = NULL;
    size_t stop = end;
    for (size_t i = start; i < stop; ++i) {
        const struct bp_step *first = &plan->steps[i];
        if ((inputs && inputs[i] == BP_EDIT_SKIP) || checked[i] || (first->op != BP_COPY && first->op != BP_REPLACE)) continue;
        char *owned = NULL;
        const char *input = NULL;
        size_t size = 0;
        for (size_t j = i; j < stop; ++j) {
            if (inputs && inputs[j] == BP_EDIT_SKIP) continue;
            const struct bp_step *s = &plan->steps[j];
            if (s->op != BP_REPLACE && s->op != BP_COPY) continue;
            enum bp_output_match match;
            bool future_parent = inputs && (inputs[i] == BP_EDIT_FUTURE || inputs[j] == BP_EDIT_FUTURE);
            const char *error = compare_outputs(workspace, first->path, s->path, future_parent, &match);
            if (!error && match == BP_UNKNOWN_CASE)
                error = "path-case-unknown";
            if (error) {
                first_error = error;
                stop = j;
                break;
            }
            if (match == BP_DISTINCT_OUTPUTS) continue;
            checked[j] = true;
            if (s->op == BP_COPY) {
                if (j != i) error = "destination-exists";
                else {
                    input = (const char *)s->payload->data;
                    size = s->payload->size;
                }
            } else if (input || !future_parent) {
                if (!input) {
                    error = bp_read_workspace_text(workspace, s->path, &owned, &size);
                    input = owned;
                }
                size_t next_size = 0;
                if (!error) error = replacement_size(s, input, size, &next_size);
                if (!error) {
                    char *next = replace_memory(s, input, next_size);
                    if (!next) error = "out-of-memory";
                    free(owned);
                    owned = next;
                    input = next;
                    size = next_size;
                }
            }
            if (error) {
                first_error = error;
                stop = j;
                break;
            }
        }
        free(owned);
    }
    *failed_step = stop;
    return first_error;
}
