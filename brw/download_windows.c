#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "source_windows.h"

static const char *copy_local(const wchar_t *path, FILE *output, bool (*cancelled)(void))
{
    FILE *input = _wfopen(path, L"rb");
    if (!input)
        return "download-open";
    const char *error = NULL;
    char buffer[16384];
    size_t count;
    while (!cancelled() && (count = fread(buffer, 1, sizeof buffer, input)) != 0) {
        if (fwrite(buffer, 1, count, output) != count) {
            error = "download-stage";
            break;
        }
    }
    if (ferror(input))
        error = "download-read";
    fclose(input);
    return error;
}

static const char *write_to_file(void *context, const unsigned char *bytes, size_t size)
{
    return fwrite(bytes, 1, size, context) == size ? NULL : "download-stage";
}

bool brw_http_location(const wchar_t *location)
{
    return !_wcsnicmp(location, L"https://", 8) || !_wcsnicmp(location, L"http://", 7);
}

const char *brw_download_with_cancel(const wchar_t *location, FILE *destination, bool (*cancelled)(void))
{
    const char *error = brw_http_location(location)
        ? brw_download_http(location, write_to_file, destination, cancelled) : copy_local(location, destination, cancelled);
    if (cancelled())
        return "cancelled";
    if (!error && (fflush(destination) || fseek(destination, 0, SEEK_SET)))
        return "download-stage";
    return error;
}

const char *brw_download(const wchar_t *location, FILE *destination)
{
    return brw_download_with_cancel(location, destination, brw_cancelled);
}
