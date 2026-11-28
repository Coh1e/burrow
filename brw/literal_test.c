#include "literal.h"
#include <string.h>

int main(void)
{
    const size_t two = 2;
    const char text[] = "a\xe6\x97\xa7" "a\xe6\x97\xa7";
    FILE *out = tmpfile();
    if (!out)
        return 1;
    int failed = brw_literal(out, text, "\xe6\x97\xa7", NULL, &two);
    rewind(out);
    char bytes[8] = {0};
    failed |= fread(bytes, 1, sizeof(bytes), out) != 4 || strcmp(bytes, "1\n5\n");
    failed |= !brw_literal(out, text, "", NULL, NULL);
    failed |= !brw_literal(NULL, text, "a", NULL, NULL);
    failed |= fclose(out) != 0;

    /* Overlapping candidates are skipped and replacement bytes are not searched. */
    out = tmpfile();
    if (!out)
        return 1;
    failed |= brw_literal(out, "aaaaa", "aa", "aaa", &two);
    rewind(out);
    memset(bytes, 0, sizeof bytes);
    failed |= fread(bytes, 1, sizeof bytes, out) != 7 || strcmp(bytes, "aaaaaaa");
    failed |= fclose(out) != 0;

    out = tmpfile();
    if (!out)
        return 1;
    const size_t zero = 0;
    failed |= brw_literal(out, text, "missing", "unused", &zero);
    rewind(out);
    char unchanged[sizeof text] = {0};
    failed |= fread(unchanged, 1, sizeof unchanged, out) != sizeof text - 1 ||
              memcmp(unchanged, text, sizeof text) != 0;
    return fclose(out) != 0 || failed;
}
