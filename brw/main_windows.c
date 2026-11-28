#include "install_windows.h"
#include "source_windows.h"
#include "paths_windows.h"
#include "settings_windows.h"
#include "git_windows.h"
#include "ssh_command_windows.h"
#include "blueprint_cli.h"
#include "archive_cli.h"
#include "download_cli.h"
#include <stdio.h>
#include <string.h>

void brw_print_plan_operations(const struct digby_plan *plan, bool json, bool preview)
{
    if (json) {
        fputs("\"operations\":[", stdout);
        for (size_t i = 0; i < plan->count; ++i)
            printf("%s\"%s\"", i ? "," : "", digby_operation_name(plan->steps[i]));
        putchar(']');
        if (preview && plan->steps[0] == DIGBY_DOWNLOAD)
            fputs(",\"pending\":[\"payload-availability\",\"sha256-verification\"]", stdout);
    } else {
        for (size_t i = 0; i < plan->count; ++i)
            puts(digby_operation_name(plan->steps[i]));
        if (preview && plan->steps[0] == DIGBY_DOWNLOAD)
            puts("Pending checks include payload availability and SHA-256 verification.");
    }
}

int brw_report_plan(bool json, bool preview, const char *status,
                    const struct digby_plan *plan, const char *error, size_t step)
{
    if (json) {
        printf("{\"status\":\"%s\",", error ? "failed" : preview ? "planned" : status);
        brw_print_plan_operations(plan, true, preview);
        if (error)
            printf(",\"error\":\"%s\",\"step\":%zu", error, step);
        puts("}");
    } else if (error) {
        fprintf(stderr, "brw: %s\n", error);
    } else {
        brw_print_plan_operations(plan, false, preview);
    }
    return error ? 1 : 0;
}

int wmain(int argc, wchar_t **argv)
{
    bool json = false;
    bool preview = false;
    const wchar_t *args[5];
    size_t count = 0;
    static const struct {
        const wchar_t *verb;
        enum digby_action action;
        size_t operands;
        const char *status;
    } commands[] = {
        {L"install", DIGBY_INSTALL, 5, "installed"},
        {L"update", DIGBY_UPDATE, 5, "updated"},
        {L"rollback", DIGBY_ROLLBACK, 2, "rolled-back"},
        {L"uninstall", DIGBY_UNINSTALL, 1, "uninstalled"}
    };
    if (argc < 2)
        goto usage;
    if (!wcscmp(argv[1], L"ssh"))
        return brw_ssh_command(argc - 2, argv + 2);
    if (!wcscmp(argv[1], L"unpack"))
        return brw_utf8_wcommand(argc - 2, argv + 2, brw_unpack_command);
    if (!wcscmp(argv[1], L"pack"))
        return brw_utf8_wcommand(argc - 2, argv + 2, brw_pack_command);
    if (!wcscmp(argv[1], L"download"))
        return brw_utf8_wcommand(argc - 2, argv + 2, brw_download_command);
    if (!wcscmp(argv[1], L"text"))
        return brw_utf8_wcommand(argc - 2, argv + 2, brw_text_command);
#ifdef BRW_BLUEPRINT
    if (!wcscmp(argv[1], L"blueprint"))
        return brw_utf8_wcommand(argc - 2, argv + 2, brw_blueprint_command);
#endif
    if (!wcscmp(argv[1], L"env") || !wcscmp(argv[1], L"registry"))
        return brw_settings_command(argc, argv);
    size_t command = 0;
    while (command < sizeof commands / sizeof *commands &&
           wcscmp(argv[1], commands[command].verb))
        ++command;
    for (int i = 2; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--json"))
            json = true;
        else if (!wcscmp(argv[i], L"--dry-run"))
            preview = true;
        else if (count < 5)
            args[count++] = argv[i];
        else
            goto usage;
    }
    if (!wcscmp(argv[1], L"git"))
        return brw_git_command(count, args, json, preview);
    if (!wcscmp(argv[1], L"recover") && !count)
        return brw_recover(json, preview);
    if (!wcscmp(argv[1], L"init") && !count)
        return brw_init(json, preview);
    if (!wcscmp(argv[1], L"source") || !wcscmp(argv[1], L"search") ||
        !wcscmp(argv[1], L"show") || !wcscmp(argv[1], L"list") ||
        (!wcscmp(argv[1], L"install") && count == 1))
        return brw_source_command(argv[1], count, args, json, preview);
    if (command == sizeof commands / sizeof *commands || count != commands[command].operands)
        goto usage;

    const enum digby_action action = commands[command].action;
    struct local_package package = {0};
    package.name = args[0];
    if (count >= 2)
        package.version = args[1];
    if (count == 5) {
        package.archive = args[2];
        package.digest = args[3];
        package.entry = args[4];
    }
    const struct digby_plan plan = digby_lifecycle_plan(action);
    const char *error = brw_validate_lifecycle(action, &package);
    bool invalid = error != NULL;
    size_t failed_step = 0;
    bool locked = false;
    if (!error && !preview) {
        error = brw_begin_package_changes();
        locked = !error;
    }
    wchar_t dependent[BRW_PACKAGE_NAME_CAP];
    if (!error && action == DIGBY_UNINSTALL)
        error = brw_check_uninstall(package.name, dependent);
    if (error && action == DIGBY_UNINSTALL && !strcmp(error, "package-required")) {
        if (json) {
            fputs("{\"status\":\"failed\",\"operations\":[\"remove\"],"
                  "\"error\":\"package-required\",\"step\":0,\"dependent\":", stdout);
            brw_json_string(dependent);
            puts("}");
        } else {
            fprintf(stderr, "brw: package-required (%ls)\n", dependent);
        }
        if (locked)
            brw_end_package_changes();
        return 1;
    }
    if (!error && !preview)
        error = brw_run_lifecycle(action, &package, &plan, &failed_step);
    if (locked)
        brw_end_package_changes();

    int result = brw_report_plan(json, preview, commands[command].status,
                                 &plan, error, invalid ? 0 : failed_step + 1);
    return invalid ? 2 : result;

usage:
    fputs("usage: brw install|update NAME VERSION ARCHIVE SHA256 ENTRY [--dry-run] [--json]\n"
          "       " BRW_GIT_USAGE "\n"
          "       " BRW_SSH_USAGE "\n"
          "       " BRW_UNPACK_USAGE "\n"
          "       " BRW_PACK_USAGE "\n"
          "       " BRW_DOWNLOAD_USAGE "\n"
          "       " BRW_TEXT_USAGE "\n"
#ifdef BRW_BLUEPRINT
          "       " BRW_BLUEPRINT_USAGE "\n"
#endif
          "       brw rollback NAME VERSION [--dry-run] [--json]\n"
          "       brw source add NAME CATALOG | source remove NAME | source list\n"
          "       brw search [QUERY] | show [SOURCE/]NAME | list\n"
          "       brw install [SOURCE/]NAME [--dry-run] [--json]\n"
          "       brw uninstall NAME [--dry-run] [--json]\n"
          "       brw registry get|remove KEY NAME TYPE | set KEY NAME TYPE VALUE\n"
          "         registry writes require --expect OLD or --expect-missing\n"
          "       brw env user|session set NAME VALUE | remove NAME | path-add DIR | path-remove DIR\n"
          "         session operations end with -- EXE [ARG ...]\n"
          "       brw recover [--dry-run] [--json]\n"
          "       brw init [--dry-run] [--json]\n", stderr);
    return 2;
}
