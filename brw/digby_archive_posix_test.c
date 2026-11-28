#define _POSIX_C_SOURCE 200809L
#include "digby_archive_io.h"
#include "digby_archive.h"
#include <errno.h>
#include <glob.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The workspace is private to this test. Its only child is the opened stage. */
static char *stage_name(const char *pattern)
{
    glob_t paths = {0};
    char *name = NULL;
    if (!glob(pattern, 0, NULL, &paths) && paths.gl_pathc == 1)
        name = strdup(paths.gl_pathv[0]);
    globfree(&paths);
    return name;
}

static bool rollback_preserves_unrecorded_file(const struct bp_directory *workspace)
{
    struct digby_archive_stage *stage;
    FILE *file;
    if (digby_archive_begin(workspace, "output", &stage) ||
        digby_archive_entry(stage, "nested/owned", false, false, &file) || fclose(file)) return false;
    char *name = stage_name(".brw-unpack-*");
    if (!name || chdir(name) || chdir("nested")) return false;
    FILE *note = fopen("note", "w");
    if (!note || fputs("keep", note) < 0 || fclose(note)) return false;
    const char *error = digby_archive_finish(stage, false, NULL, NULL);
    bool ok = error && !strcmp(error, "cleanup-stage") && access("owned", F_OK) != 0;
    note = fopen("note", "r");
    char text[8];
    if (!note || !fgets(text, sizeof text, note) || strcmp(text, "keep") || fclose(note)) return false;
    if (unlink("note") || chdir("..") || rmdir("nested") || chdir("..") || rmdir(name)) return false;
    free(name);
    return ok;
}

static bool pack_preserves_other_writer(const struct bp_directory *workspace)
{
    struct digby_file_stage *first, *second;
    FILE *one, *two;
    if (digby_file_begin(workspace, "archive.tar", &first, &one) ||
        digby_file_begin(workspace, "archive.tar", &second, &two) ||
        fputs("first", one) < 0 || fputs("second", two) < 0 ||
        digby_file_finish(second, true, NULL, NULL)) return false;
    const char *error = digby_file_finish(first, true, NULL, NULL);
    if (!error || strcmp(error, "destination-exists")) return false;
    FILE *result = fopen("archive.tar", "rb");
    char bytes[8];
    if (!result || fread(bytes, 1, sizeof bytes, result) != 6 || memcmp(bytes, "second", 6) ||
        fclose(result) || unlink("archive.tar")) return false;
    /* The final rmdir in main also checks both private stages were removed. */
    return true;
}

static bool renamed_stage_is_preserved(const struct bp_directory *workspace)
{
    struct digby_archive_stage *stage;
    if (digby_archive_begin(workspace, "output", &stage)) return false;
    char *name = stage_name(".brw-unpack-*");
    if (!name || rename(name, "retained")) return false;
    free(name);
    const char *error = digby_archive_finish(stage, false, NULL, NULL);
    return error && !strcmp(error, "stage-changed") && !rmdir("retained");
}

static bool pack_reports_moved_directory(const struct bp_directory *workspace)
{
    struct digby_file_stage *stage;
    FILE *stream;
    if (digby_file_begin(workspace, "output", &stage, &stream) || fputs("ready", stream) < 0) return false;
    char *name = stage_name(".brw-pack-*");
    struct stat info;
    bool moved = name && !lstat(name, &info) && S_ISDIR(info.st_mode) && !(info.st_mode & 0077) &&
                 !rename(name, "retained");
    free(name);
    const char *error = digby_file_finish(stage, true, NULL, NULL);
    return moved && error && !strcmp(error, "stage-changed") && access("output", F_OK) != 0 &&
           !unlink("retained/archive") && !rmdir("retained");
}

static bool pack_root_is_pinned(void)
{
    if (mkdir("work", 0700) || mkdir("work/products", 0700)) return false;
    struct bp_directory *workspace = bp_directory_open("work");
    if (!workspace) return false;
    /* Rotate the workspace before checking and opening the archive destination. */
    const char *relative = "products/result";
    struct digby_file_stage *stage;
    FILE *stream;
    bool opened = !rename("work", "held") && !mkdir("work", 0700) &&
                  !digby_check_destination(workspace, relative) &&
                  !digby_file_begin(workspace, relative, &stage, &stream);
    bp_directory_close(workspace);
    if (!opened) return false;
    bool written = fputs("held", stream) >= 0;
    if (digby_file_finish(stage, written, NULL, NULL) || !written) return false;
    return !unlink("held/products/result") && !rmdir("held/products") &&
           !rmdir("held") && !rmdir("work");
}

struct stage_probe { int writer, observer; };

static const char *cancel_after_close(void *context)
{
    const struct stage_probe *probe = context;
    struct stat info;
    if (!fstat(probe->writer, &info) || errno != EBADF) return "writer-still-open";
    if (fstat(probe->observer, &info) || info.st_size != 5) return "writer-not-flushed";
    return "cancelled";
}

static bool cancellation_discards_flushed_stage(const struct bp_directory *workspace)
{
    struct digby_file_stage *stage;
    FILE *stream;
    if (digby_file_begin(workspace, "verified", &stage, &stream)) return false;
    struct stage_probe probe = {.writer = fileno(stream)};
    probe.observer = dup(probe.writer);
    bool written = probe.observer >= 0 && fputs("ready", stream) >= 0;
    const char *error = digby_file_finish(stage, written, cancel_after_close, &probe);
    if (probe.observer >= 0) close(probe.observer);
    /* The final rmdir in main also checks that the veto left no private stage. */
    return written && error && !strcmp(error, "cancelled") && access("verified", F_OK) != 0;
}

static const char *cancel_second_checkpoint(void *context)
{
    unsigned *calls = context;
    return ++*calls >= 2 ? "cancelled" : NULL;
}

static bool cancellation_discards_archives(const struct bp_directory *workspace)
{
    FILE *input = fopen("source", "wb");
    if (!input) return false;
    bool written = fputs("keep", input) >= 0;
    if (fclose(input) || !written) return false;
    const char *inputs[] = {"source"};
    struct digby_pack_plan pack = {".", "fixture.tar", "tar", inputs, 1};
    unsigned calls = 0;
    const char *error = digby_archive_pack_controlled(&pack, false, cancel_second_checkpoint, &calls);
    if (!error || strcmp(error, "cancelled") || !access("fixture.tar", F_OK) ||
        digby_archive_pack(&pack, false)) return false;
    unsigned char *bytes = NULL;
    size_t size = 0;
    if (bp_directory_read(workspace, "fixture.tar", 65536, &bytes, &size)) return false;
    struct digby_archive_plan unpack = {.workspace = ".", .destination = "unpacked",
                                        .data = bytes, .size = size};
    calls = 0;
    error = digby_archive_extract_controlled(&unpack, false, cancel_second_checkpoint, &calls);
    free(bytes);
    if (!error || strcmp(error, "cancelled") || !access("unpacked", F_OK)) return false;
    char content[5] = {0};
    input = fopen("source", "rb");
    if (!input) return false;
    size_t n = fread(content, 1, sizeof content, input);
    return !fclose(input) && n == 4 && !strcmp(content, "keep") &&
           !unlink("source") && !unlink("fixture.tar");
}

int main(void)
{
    char root[] = "/tmp/brw-archive-rollback-XXXXXX";
    if (!mkdtemp(root) || chdir(root)) return 1;
    struct bp_directory *workspace = bp_directory_open(".");
    if (!workspace) return 1;
    bool ok = rollback_preserves_unrecorded_file(workspace) && renamed_stage_is_preserved(workspace) &&
              pack_root_is_pinned() && pack_preserves_other_writer(workspace) &&
              pack_reports_moved_directory(workspace) && cancellation_discards_flushed_stage(workspace) &&
              cancellation_discards_archives(workspace);
    bp_directory_close(workspace);
    if (!ok) {
        fprintf(stderr, "Archive staging contract failed in %s\n", root);
        return 1;
    }
    return chdir("/") || rmdir(root);
}
