#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <unistd.h>
#endif

static bool set_proxy(const Profile *profile)
{
    for (size_t i = 0; i < PROXY_FIELDS; i++) {
        const char *value = profile->value[i];
        int status = *value == '\0' ? uv_os_unsetenv(proxy_names[i])
                                    : uv_os_setenv(proxy_names[i], value);
#ifndef _WIN32
        if (status == 0) {
            status = *value == '\0' ? uv_os_unsetenv(proxy_upper_names[i])
                                    : uv_os_setenv(proxy_upper_names[i], value);
        }
#endif
        if (status != 0) {
            fprintf(stderr, "Could not update %s: %s\n", proxy_names[i], uv_strerror(status));
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
static BOOL WINAPI wait_for_console_child(DWORD event)
{
    /* The child shares our console and receives the event independently. */
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}

static void command_exit(uv_process_t *process, int64_t status, int signal)
{
    int *result = process->data;
    *result = signal == 0 ? (int)status : 128 + signal;
    uv_close((uv_handle_t *)process, NULL);
}
#endif

int launch_command(char **command, const Profile *profile)
{
    if (!set_proxy(profile)) {
        return 1;
    }
#ifdef _WIN32
    uv_loop_t loop;
    int status = uv_loop_init(&loop);
    if (status != 0) {
        fprintf(stderr, "Could not initialize process launcher: %s\n", uv_strerror(status));
        return 1;
    }
    uv_stdio_container_t stdio[] = {
        {.flags = UV_INHERIT_FD, .data.fd = 0},
        {.flags = UV_INHERIT_FD, .data.fd = 1},
        {.flags = UV_INHERIT_FD, .data.fd = 2},
    };
    uv_process_options_t options = {
        .exit_cb = command_exit,
        .file = command[0],
        .args = command,
        .stdio_count = 3,
        .stdio = stdio,
    };
    uv_process_t process = {0};
    int result = 1;
    BOOL suppress_break = SetConsoleCtrlHandler(wait_for_console_child, TRUE);
    status = uv_spawn(&loop, &process, &options);
    if (status == 0) {
        process.data = &result;
        uv_run(&loop, UV_RUN_DEFAULT);
    } else {
        fprintf(stderr, "Could not launch %s: %s\n", command[0], uv_strerror(status));
        /* libuv initializes the handle even when spawning fails. */
        if (process.type == UV_PROCESS) {
            uv_close((uv_handle_t *)&process, NULL);
            uv_run(&loop, UV_RUN_DEFAULT);
        }
    }
    if (suppress_break) {
        SetConsoleCtrlHandler(wait_for_console_child, FALSE);
    }
    uv_loop_close(&loop);
    return result;
#else
    execvp(command[0], command);
    int status = errno;
    fprintf(stderr, "Could not launch %s: %s\n", command[0], strerror(status));
    return status == ENOENT ? 127 : 126;
#endif
}

int launch_shell(const char *requested, const Profile *profile)
{
#ifndef _WIN32
    if (!isatty(STDIN_FILENO)) {
        fputs("A terminal is required for a shell session. Use termproxy run ... -- PROGRAM to run a command.\n",
              stderr);
        return 1;
    }
#endif
    char detected[PATH_CAPACITY];
    char *shell = (char *)requested;
    if (shell == NULL) {
        if (parent_shell(detected)) {
            shell = detected;
        } else {
            size_t length = sizeof detected;
#ifdef _WIN32
            const char *variable = "ComSpec";
            const char *fallback = "cmd.exe";
#else
            const char *variable = "SHELL";
            const char *fallback = "/bin/sh";
#endif
            shell = uv_os_getenv(variable, detected, &length) == 0 && *detected != '\0'
                ? detected : (char *)fallback;
        }
    }
    const char *name = program_basename(shell);
    char *args[] = {shell, NULL, NULL};
    if (program_is(shell, "powershell") || program_is(shell, "pwsh")) {
        args[1] = "-NoLogo";
    } else if (program_is(shell, "cmd")) {
        args[1] = "/D";
    } else if (shell_name_is_known(shell) && !program_is(shell, "elvish")) {
        args[1] = "-i";
    }
    if (profile->source == NULL) {
        fprintf(stderr, "Starting %s with terminal proxy variables cleared. Type exit to return.\n", name);
    } else {
        char summary[VALUE_SIZE + 80];
        profile_summary(profile, summary, sizeof summary);
        fprintf(stderr, "Starting %s with %s. Type exit to return.\n", name, summary);
    }
    return launch_command(args, profile);
}
