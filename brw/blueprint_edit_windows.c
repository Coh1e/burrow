#include "blueprint_edit.h"
#include "blueprint_files_windows.h"
#include <fcntl.h>
#include <io.h>
#include <stdint.h>

const char *bp_compare_output_case(const char *workspace, const char *a,
                                   const char *b, enum bp_output_match *match)
{
    wchar_t *pa = wide(a), *pb = wide(b), *la = NULL, *lb = NULL;
    HANDLE da = pa ? open_parent(workspace, pa, &la) : INVALID_HANDLE_VALUE;
    HANDLE db = pb ? open_parent(workspace, pb, &lb) : INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION ia, ib;
    const char *error = "inspect-output";
    if (da != INVALID_HANDLE_VALUE && db != INVALID_HANDLE_VALUE &&
        GetFileInformationByHandle(da, &ia) && GetFileInformationByHandle(db, &ib)) {
        error = NULL;
        bool same_dir = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
                        ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
        *match = same_dir ? BP_SAME_OUTPUT : BP_DISTINCT_OUTPUTS;
        if (same_dir && wcscmp(la, lb)) {
            FILE_CASE_SENSITIVE_INFO info;
            /* FileCaseSensitiveInfo is omitted by SDKs targeting older Windows. */
            if (GetFileInformationByHandleEx(da, (FILE_INFO_BY_HANDLE_CLASS)23, &info, sizeof info))
                *match = (info.Flags & FILE_CS_FLAG_CASE_SENSITIVE_DIR) ? BP_DISTINCT_OUTPUTS : BP_SAME_OUTPUT;
            else {
                DWORD flags;
                if (!GetVolumeInformationByHandleW(da, NULL, 0, NULL, NULL, &flags, NULL, 0) ||
                    (flags & FILE_CASE_SENSITIVE_SEARCH)) *match = BP_UNKNOWN_CASE;
            }
        }
    }
    if (da != INVALID_HANDLE_VALUE) CloseHandle(da);
    if (db != INVALID_HANDLE_VALUE) CloseHandle(db);
    free(pa);
    free(pb);
    return error;
}

static HANDLE new_stage(HANDLE parent, bool temporary, const wchar_t *target)
{
    for (unsigned i = 0; i < 64; ++i) {
        wchar_t name[64];
        swprintf(name, 64, L".brw-bp-%lu-%llu-%u", GetCurrentProcessId(), GetTickCount64(), i);
        if (target && !_wcsicmp(name, target)) continue;
        HANDLE file = open_child(parent, name, GENERIC_READ | GENERIC_WRITE | DELETE, 0,
            FILE_CREATE, FILE_NON_DIRECTORY_FILE | (temporary ? FILE_DELETE_ON_CLOSE : 0));
        if (file != INVALID_HANDLE_VALUE || (GetLastError() != ERROR_FILE_EXISTS &&
            GetLastError() != ERROR_ALREADY_EXISTS)) return file;
    }
    return INVALID_HANDLE_VALUE;
}

/* The returned stream owns h, including when fdopen fails. */
static FILE *stream(HANDLE h)
{
    int fd = _open_osfhandle((intptr_t)h, _O_RDWR | _O_BINARY);
    if (fd < 0) { CloseHandle(h); return NULL; }
    FILE *f = _fdopen(fd, "r+b");
    if (!f) _close(fd);
    return f;
}

static const char *read_text(HANDLE original, char **out, size_t *length)
{
    LARGE_INTEGER size;
    if (!GetFileSizeEx(original, &size) || size.QuadPart < 0 || size.QuadPart > BP_TEXT_LIMIT)
        return "text-limit";
    DWORD n = size.LowPart, got;
    char *text = malloc((size_t)n + 1);
    if (!text) return "out-of-memory";
    text[n] = 0;
    if (!ReadFile(original, text, n, &got, NULL) || got != n) {
        free(text);
        return "read-text";
    }
    *out = text;
    *length = n;
    return NULL;
}

const char *bp_read_workspace_text(const char *workspace, const char *relative, char **out, size_t *size)
{
    wchar_t *path = wide(relative), *leaf = NULL;
    HANDLE dir = path ? open_parent(workspace, path, &leaf) : INVALID_HANDLE_VALUE;
    const char *error = "unsafe-parent";
    if (dir != INVALID_HANDLE_VALUE) {
        HANDLE file = open_child(dir, leaf, GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, FILE_NON_DIRECTORY_FILE);
        error = "open-text";
        if (file != INVALID_HANDLE_VALUE) {
            error = ordinary(file, false) ? read_text(file, out, size) : "unsafe-output-path";
            CloseHandle(file);
        }
        CloseHandle(dir);
    }
    free(path);
    return error;
}

const char *bp_file_step(const char *workspace, const struct bp_step *s, bool apply)
{
    const char *error = bp_validate_file_operands(s);
    if (error) return error;
    wchar_t *path = wide(s->path), *name = NULL;
    HANDLE dir = path ? open_parent(workspace, path, &name) : INVALID_HANDLE_VALUE;
    HANDLE old = INVALID_HANDLE_VALUE, stage = INVALID_HANDLE_VALUE;
    error = "unsafe-parent";
    if (dir == INVALID_HANDLE_VALUE) goto done;
    old = open_child(dir, name, GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, FILE_NON_DIRECTORY_FILE);
    if (old != INVALID_HANDLE_VALUE) {
        error = "unsafe-output-path";
        if (!ordinary(old, false)) goto done;
        error = "destination-exists";
        if (s->op == BP_COPY) goto done;
    } else {
        error = "inspect-output";
        if (GetLastError() != ERROR_FILE_NOT_FOUND) goto done;
        if (s->op == BP_REPLACE && apply) { error = "open-text"; goto done; }
    }
    error = NULL;
    if (!apply) goto done;
    stage = new_stage(dir, false, name);
    if (stage == INVALID_HANDLE_VALUE) { error = "create-stage"; goto done; }
    HANDLE dup;
    error = "open-stage";
    if (!DuplicateHandle(GetCurrentProcess(), stage, GetCurrentProcess(), &dup, 0, FALSE,
                         DUPLICATE_SAME_ACCESS)) goto done;
    FILE *out = stream(dup);
    if (!out) goto done;
    if (s->op == BP_REPLACE) {
        char *text = NULL;
        size_t size = 0;
        error = read_text(old, &text, &size);
        if (!error) error = bp_replace_text(out, s, text, size);
        free(text);
    } else error = fwrite(s->payload->data, 1, s->payload->size, out) == s->payload->size ?
                 NULL : "write-stage";
    if (fclose(out) && !error) error = "close-stage";
    if (old != INVALID_HANDLE_VALUE) { CloseHandle(old); old = INVALID_HANDLE_VALUE; }
    if (!error) {
        DWORD status = rename_sibling(stage, name, s->op == BP_REPLACE);
        if (status) error = status == ERROR_NOT_ENOUGH_MEMORY ? "out-of-memory" : "publish-file";
    }
done:
    if (stage != INVALID_HANDLE_VALUE) {
        if (error) {
            FILE_DISPOSITION_INFO remove = {TRUE};
            if (!SetFileInformationByHandle(stage, FileDispositionInfo, &remove, sizeof remove))
                error = "cleanup-stage";
        }
        CloseHandle(stage);
    }
    if (old != INVALID_HANDLE_VALUE) CloseHandle(old);
    if (dir != INVALID_HANDLE_VALUE) CloseHandle(dir);
    free(path);
    return error;
}

FILE *bp_temp_stream(void)
{
    wchar_t temp[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    if (!n || n > MAX_PATH) return NULL;
    HANDLE dir = open_directory(temp);
    if (dir == INVALID_HANDLE_VALUE) return NULL;
    HANDLE file = new_stage(dir, true, NULL);
    CloseHandle(dir);
    return file == INVALID_HANDLE_VALUE ? NULL : stream(file);
}
