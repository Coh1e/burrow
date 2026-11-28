#include "git_worktree.h"
#include <git2.h>
#include <string.h>

static const char *checked_commit(git_repository *repo, char commit[BRW_COMMIT_CAP])
{
    git_oid id;
    if (git_reference_name_to_id(&id, repo, "HEAD") < 0) return "missing-head";
    git_oid_tostr(commit, BRW_COMMIT_CAP, &id);
    return NULL;
}

static const char branch_prefix[] = "refs/heads/";

static bool cancelled(const struct brw_git_cancel *cancel)
{
    return cancel && cancel->requested(cancel->context);
}

static int transfer_progress(const git_indexer_progress *progress, void *context)
{
    (void)progress;
    return cancelled(context) ? GIT_EUSER : 0;
}

static void observe_transfer(git_fetch_options *options, const struct brw_git_cancel *cancel)
{
    options->callbacks.transfer_progress = transfer_progress;
    options->callbacks.payload = (void *)cancel;
}

bool brw_git_branch_ref(const char *ref)
{
    int valid = 0;
    return !ref || (!strncmp(ref, branch_prefix, sizeof branch_prefix - 1) &&
                    ref[sizeof branch_prefix - 1] && !strstr(ref, "//") &&
                    !git_reference_name_is_valid(&valid, ref) && valid);
}

/* The branch named HEAD must not alias the synthetic remote default ref. */
static const char *clone_branch(git_repository **repo, const char *source, const char *stage, const char *ref,
                                const struct brw_git_cancel *cancel)
{
    git_remote *remote = NULL;
    git_reference *head = NULL;
    const git_remote_head **refs;
    size_t count;
    const char *error = "clone-failed";
    char *spec = (char *)ref; /* libgit2 borrows the refspec string. */
    git_strarray specs = {&spec, 1};
    git_fetch_options fetch;
    git_fetch_options_init(&fetch, GIT_FETCH_OPTIONS_VERSION);
    observe_transfer(&fetch, cancel);
    if (git_repository_init(repo, stage, 0) < 0 ||
        git_remote_create(&remote, *repo, "origin", source) < 0 ||
        git_remote_fetch(remote, &specs, &fetch, "brw clone") < 0 ||
        git_remote_ls(&refs, &count, remote) < 0) goto done;
    if (cancelled(cancel)) goto done;
    error = "missing-git-ref";
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(ref, refs[i]->name)) continue;
        error = "clone-failed";
        if (!git_reference_create(&head, *repo, ref, &refs[i]->oid, 0, "brw clone") &&
            !git_repository_set_head(*repo, ref) &&
            !git_branch_set_upstream(head, "origin/HEAD")) {
            git_checkout_options checkout;
            git_checkout_options_init(&checkout, GIT_CHECKOUT_OPTIONS_VERSION);
            checkout.checkout_strategy = GIT_CHECKOUT_SAFE;
            if (!git_checkout_head(*repo, &checkout)) error = NULL;
        }
        break;
    }
done:
    git_reference_free(head);
    git_remote_free(remote);
    return error;
}

const char *brw_clone_staged_ref(const char *source, const char *stage, const char *ref,
                                 char commit[BRW_COMMIT_CAP], const struct brw_git_cancel *cancel)
{
    git_repository *repo = NULL;
    git_config *config = NULL;
    if (!source || !*source || !stage || !*stage || !commit) return "invalid-git-input";
    if (!brw_git_branch_ref(ref)) return "invalid-git-ref";
    if (cancelled(cancel)) return "cancelled";
    const char *error;
    if (ref && !strcmp(ref, "refs/heads/HEAD")) error = clone_branch(&repo, source, stage, ref, cancel);
    else {
        git_clone_options options;
        git_clone_options_init(&options, GIT_CLONE_OPTIONS_VERSION);
        options.local = GIT_CLONE_NO_LOCAL;
        observe_transfer(&options.fetch_opts, cancel);
        if (ref) options.checkout_branch = ref + sizeof branch_prefix - 1;
        error = git_clone(&repo, source, stage, &options) ? "clone-failed" : NULL;
    }
    if (cancelled(cancel)) error = "cancelled";
    if (!error) {
        error = checked_commit(repo, commit);
        if (!error && (git_repository_config(&config, repo) < 0 ||
                       git_config_set_bool(config, "brw.managed", 1) < 0))
            error = "mark-worktree-failed";
    }
    git_config_free(config);
    git_repository_free(repo);
    return error;
}

const char *brw_clone_staged(const char *source, const char *stage, char commit[BRW_COMMIT_CAP])
{
    return brw_clone_staged_ref(source, stage, NULL, commit, NULL);
}

static const char *clean_worktree(git_repository *repo)
{
    git_status_options opts;
    git_status_list *list = NULL;
    if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE) return "git-operation-in-progress";
    git_status_options_init(&opts, GIT_STATUS_OPTIONS_VERSION);
    opts.flags = GIT_STATUS_OPT_INCLUDE_UNTRACKED | GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS;
    if (git_status_list_new(&list, repo, &opts) < 0) return "status-failed";
    size_t count = git_status_list_entrycount(list);
    git_status_list_free(list);
    return count ? "dirty-worktree" : NULL;
}

static void checkout_progress(const char *path, size_t completed, size_t total, void *payload)
{
    (void)path;
    (void)total;
    *(size_t *)payload = completed;
}

static const char *advance(git_repository *repo, git_reference *head, const git_oid *target)
{
    const git_oid *previous = git_reference_target(head);
    if (git_oid_equal(previous, target)) return NULL;
    int descends = git_graph_descendant_of(repo, target, previous);
    if (descends < 0) return "check-ancestry-failed";
    if (!descends) return "non-fast-forward";

    git_object *next = NULL, *old = NULL, *baseline = NULL;
    size_t completed = 0;
    git_checkout_options checkout;
    git_checkout_options_init(&checkout, GIT_CHECKOUT_OPTIONS_VERSION);
    checkout.checkout_strategy = GIT_CHECKOUT_SAFE | GIT_CHECKOUT_DONT_OVERWRITE_IGNORED;
    checkout.progress_cb = checkout_progress;
    checkout.progress_payload = &completed;
    git_transaction *tx = NULL;
    git_oid current;
    const char *branch = git_reference_name(head);
    const char *error = "lock-worktree-failed";
    if (git_transaction_new(&tx, repo) < 0 || git_transaction_lock_ref(tx, "HEAD") < 0 ||
        git_transaction_lock_ref(tx, branch) < 0) goto done;
    error = "head-changed";
    if (git_branch_is_head(head) != 1 || git_reference_name_to_id(&current, repo, branch) < 0 ||
        !git_oid_equal(&current, previous)) goto done;
    error = clean_worktree(repo);
    if (error) goto done;
    error = "update-branch-failed";
    if (git_transaction_set_target(tx, branch, target, NULL, "brw fast-forward") < 0) goto done;
    error = "checkout-failed";
    if (git_object_lookup(&next, repo, target, GIT_OBJECT_COMMIT) < 0 ||
        git_object_lookup(&old, repo, previous, GIT_OBJECT_COMMIT) < 0 ||
        git_object_peel(&baseline, next, GIT_OBJECT_TREE) < 0) goto done;
    int rc = git_checkout_tree(repo, next, &checkout);
    if (rc == 0 && git_transaction_commit(tx) == 0) {
        error = NULL;
        goto done;
    }
    if (rc == GIT_ELOCKED) error = "index-locked";
    if (rc == 0) error = "update-branch-failed";
    if (completed || rc == 0) {
        /* Checkout writes the index last. If it failed, the on-disk index
           still describes the old tree. Undo file updates without touching it. */
        if (rc < 0) checkout.checkout_strategy |= GIT_CHECKOUT_DONT_UPDATE_INDEX;
        checkout.baseline = (git_tree *)baseline;
        if (git_checkout_tree(repo, old, &checkout) < 0) error = "checkout-recovery-failed";
    }
done:
    git_transaction_free(tx);
    git_object_free(baseline);
    git_object_free(old);
    git_object_free(next);
    return error;
}

const char *brw_pull_worktree_scoped(const char *path, bool preview, char commit[BRW_COMMIT_CAP],
                                    brw_git_scope scope, void *context, const char *ref,
                                    const struct brw_git_cancel *cancel)
{
    git_repository *repo = NULL;
    git_config *config = NULL;
    git_config *local = NULL;
    git_reference *head = NULL;
    git_remote *remote = NULL;
    git_buf remote_name = GIT_BUF_INIT, merge = GIT_BUF_INIT;
    const git_remote_head **refs;
    size_t count;
    int managed = 0;
    if (!path || !*path || !commit) return "invalid-git-input";
    if (!brw_git_branch_ref(ref)) return "invalid-git-ref";
    if (cancelled(cancel)) return "cancelled";
    const char *error = "unmanaged-worktree";
    if (git_repository_open_ext(&repo, path, GIT_REPOSITORY_OPEN_NO_SEARCH, NULL) < 0 ||
        git_repository_is_bare(repo)) goto done;
    if (scope && !scope(context, git_repository_workdir(repo), git_repository_path(repo),
                        git_repository_commondir(repo))) {
        error = "unsafe-worktree";
        goto done;
    }
    if (git_repository_config(&config, repo) < 0 ||
        git_config_open_level(&local, config, GIT_CONFIG_LEVEL_LOCAL) < 0 ||
        git_config_get_bool(&managed, local, "brw.managed") < 0 || !managed) goto done;
    error = "missing-upstream";
    if (git_repository_head(&head, repo) < 0 || !git_reference_is_branch(head) ||
        git_branch_upstream_remote(&remote_name, repo, git_reference_name(head)) < 0 ||
        (!ref && git_branch_upstream_merge(&merge, repo, git_reference_name(head)) < 0) ||
        git_remote_lookup(&remote, repo, remote_name.ptr) < 0) goto done;
    error = clean_worktree(repo);
    if (error) goto done;
    if (!preview) {
        /* Use the advertised branch tip from this fetch, even if a stale
           tracking reference survived deletion of the upstream branch. */
        const char *target = ref ? ref : merge.ptr;
        char *spec = (char *)target; /* libgit2 borrows the refspec strings. */
        git_strarray specs = {&spec, 1};
        git_fetch_options fetch;
        git_fetch_options_init(&fetch, GIT_FETCH_OPTIONS_VERSION);
        observe_transfer(&fetch, cancel);
        error = "fetch-failed";
        int fetched = git_remote_fetch(remote, &specs, &fetch, "brw pull");
        if (cancelled(cancel)) { error = "cancelled"; goto done; }
        if (fetched < 0 || git_remote_ls(&refs, &count, remote) < 0) goto done;
        error = "missing-upstream";
        for (size_t i = 0; i < count; ++i) {
            if (strcmp(target, refs[i]->name)) continue;
            error = cancelled(cancel) ? "cancelled" : advance(repo, head, &refs[i]->oid);
            break;
        }
        if (error) goto done;
    }
    error = checked_commit(repo, commit);
done:
    git_remote_free(remote);
    git_reference_free(head);
    git_buf_dispose(&merge);
    git_buf_dispose(&remote_name);
    git_config_free(local);
    git_config_free(config);
    git_repository_free(repo);
    return error;
}

const char *brw_pull_worktree(const char *path, bool preview, char commit[BRW_COMMIT_CAP])
{
    return brw_pull_worktree_scoped(path, preview, commit, NULL, NULL, NULL, NULL);
}
