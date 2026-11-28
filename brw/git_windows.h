#ifndef BRW_GIT_WINDOWS_H
#define BRW_GIT_WINDOWS_H
#include <stdbool.h>
#include <wchar.h>
#include "git_worktree.h"
struct digby_cancel;
#define BRW_GIT_USAGE "brw git clone SOURCE DIRECTORY | brw git pull DIRECTORY [--ref refs/heads/BRANCH] [--dry-run] [--json]"
/* An absolute destination and optional clone source are borrowed for the call.
   A NULL source selects pull. The caller owns the commit buffer. */
const char *brw_git_worktree(const wchar_t *source, const wchar_t *destination,
                            bool preview, char commit[BRW_COMMIT_CAP], brw_git_scope scope, void *context,
                            const char *ref, struct digby_cancel *control);
int brw_git_command(size_t count, const wchar_t **args, bool json, bool preview);
const char *brw_git_validate_ref(const char *ref);
#endif
