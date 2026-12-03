#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

static void help(FILE *stream)
{
    fputs("termproxy - start a shell or command with a terminal proxy\n\n"
          "  termproxy [--shell SHELL]              Choose a proxy and open a shell\n"
          "  termproxy [--shell SHELL] set URL      Open a shell with this proxy\n"
          "  termproxy [--shell SHELL] off          Open a shell with proxy variables cleared\n"
          "  termproxy list                        List detected proxies\n"
          "  termproxy run [set URL | off] -- PROGRAM [ARGS...]\n"
          "                                       Run a command with its own proxy environment\n"
          "  termproxy env [set URL | off]          Print proxy records for shell integration\n\n"
          "Shell sessions open in this terminal. Type exit to return to the parent shell.\n",
          stream);
}

static int emit(const Profile *profile)
{
    for (size_t i = 0; i < PROXY_FIELDS; i++) {
        if (printf("%s=%s\n", proxy_names[i], profile->value[i]) < 0) {
            return 1;
        }
    }
    return fflush(stdout) == 0 ? 0 : 1;
}

static int choose_proxy(bool list, Profile *selected)
{
    Discovery *found = calloc(1, sizeof *found);
    if (found == NULL) {
        fputs("Could not allocate the proxy list.\n", stderr);
        return 1;
    }
    discover(found);
    int status = 0;
    if (list) {
        if (found->count == 0) {
            puts("No proxy detected. Use termproxy set URL to enter one.");
        }
        for (size_t i = 0; i < found->count; i++) {
            char summary[VALUE_SIZE + 80];
            profile_summary(&found->items[i], summary, sizeof summary);
            printf("%zu. %s\n", i + 1, summary);
        }
    } else {
        switch (menu(found, selected)) {
            case MENU_APPLY: break;
            case MENU_OFF: *selected = (Profile){0}; break;
            case MENU_CANCEL: status = 2; break;
            case MENU_ERROR:
                fputs("An interactive terminal is required. Try termproxy list, set or off.\n", stderr);
                status = 1;
                break;
        }
    }
    free(found);
    return status;
}

static int cli(int argc, char **argv)
{
    if (argc == 2 && (strcmp(argv[1], "help") == 0 || strcmp(argv[1], "--help") == 0 ||
                      strcmp(argv[1], "-h") == 0)) {
        help(stdout);
        return 0;
    }
    Profile selected = {0};
    if (argc == 2 && strcmp(argv[1], "list") == 0) {
        return choose_proxy(true, &selected);
    }

    size_t pos = 1;
    const size_t end = (size_t)argc;
    const char *shell = NULL;
    bool run = false;
    bool records = false;
    if (pos < end && strcmp(argv[pos], "--shell") == 0 && pos + 1 < end && *argv[pos + 1] != '\0') {
        shell = argv[pos + 1];
        pos += 2;
    } else if (pos < end && strcmp(argv[pos], "run") == 0) {
        run = true;
        pos++;
    } else if (pos < end && strcmp(argv[pos], "env") == 0) {
        records = true;
        pos++;
    }

    bool pick = true;
    if (pos < end && strcmp(argv[pos], "off") == 0) {
        pick = false;
        pos++;
    } else if (pos + 1 < end && strcmp(argv[pos], "set") == 0) {
        if (!profile_from_url(&selected, argv[pos + 1], "Manual proxy")) {
            fputs("Invalid proxy URL. Include its scheme and host.\n", stderr);
            return 1;
        }
        pick = false;
        pos += 2;
    }

    if (run ? (pos + 1 >= end || strcmp(argv[pos], "--") != 0 || *argv[pos + 1] == '\0')
            : pos != end) {
        help(stderr);
        return 1;
    }
    if (pick) {
        int status = choose_proxy(false, &selected);
        if (status != 0) {
            return status == 2 && !records ? 0 : status;
        }
    }
    if (run) {
        return launch_command(argv + pos + 1, &selected);
    }
    return records ? emit(&selected) : launch_shell(shell, &selected);
}

#ifdef _WIN32
int wmain(int argc, wchar_t **wide_args)
{
    char **argv = calloc((size_t)argc + 1, sizeof *argv);
    if (argv == NULL) {
        return 1;
    }
    int count = 0;
    for (; count < argc; count++) {
        int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide_args[count],
                                         -1, NULL, 0, NULL, NULL);
        if (length <= 0 || (argv[count] = malloc((size_t)length)) == NULL ||
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide_args[count],
                                -1, argv[count], length, NULL, NULL) <= 0) {
            break;
        }
    }
    int status = 1;
    if (count == argc) {
        status = cli(argc, argv);
    } else {
        fputs("Could not decode command line arguments.\n", stderr);
    }
    for (int i = 0; i < argc; i++) {
        free(argv[i]);
    }
    free(argv);
    return status;
}
#else
int main(int argc, char **argv)
{
    return cli(argc, argv);
}
#endif
