#include "proxy.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

enum { EXIT_KEY = -1, UP_KEY = 256, DOWN_KEY, HOME_KEY, END_KEY, PGUP_KEY, PGDN_KEY };

typedef struct {
    bool visual;
    FILE *display;
#ifdef _WIN32
    HANDLE input, output;
    bool pipe_terminal;
    DWORD input_mode, output_mode;
#else
    int input;
    struct termios input_mode;
    struct sigaction previous[4];
    size_t installed_handlers;
#endif
} Terminal;

#ifdef _WIN32
static bool open_pipe_terminal(Terminal *term)
{
    const char *program = getenv("TERM_PROGRAM");
    if (GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_PIPE ||
        GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_PIPE ||
        (getenv("MSYSTEM") == NULL && (program == NULL || strcmp(program, "mintty") != 0))) {
        return false;
    }
    term->pipe_terminal = true;
    term->display = stderr;
    return true;
}

static bool terminal_open(Terminal *term)
{
    term->input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (term->input == INVALID_HANDLE_VALUE) {
        return open_pipe_terminal(term);
    }
    term->display = fopen("CONOUT$", "w");
    if (term->display == NULL) {
        CloseHandle(term->input);
        return open_pipe_terminal(term);
    }
    term->output = (HANDLE)_get_osfhandle(_fileno(term->display));
    if (!GetConsoleMode(term->input, &term->input_mode) ||
        !GetConsoleMode(term->output, &term->output_mode) ||
        !SetConsoleMode(term->input, term->input_mode & ~(ENABLE_PROCESSED_INPUT |
                        ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_VIRTUAL_TERMINAL_INPUT))) {
        fclose(term->display);
        CloseHandle(term->input);
        return open_pipe_terminal(term);
    }
    term->visual = SetConsoleMode(term->output, term->output_mode |
                                  ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    return true;
}

static void terminal_close(Terminal *term)
{
    if (term->pipe_terminal) {
        return;
    }
    SetConsoleMode(term->input, term->input_mode);
    SetConsoleMode(term->output, term->output_mode);
    fclose(term->display);
    CloseHandle(term->input);
}

static void terminal_size(Terminal *term, unsigned int *width, unsigned int *height)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(term->output, &info)) {
        *width = (unsigned int)(info.srWindow.Right - info.srWindow.Left + 1);
        *height = (unsigned int)(info.srWindow.Bottom - info.srWindow.Top + 1);
    }
}

static int key_read(Terminal *term)
{
    INPUT_RECORD record;
    DWORD count;
    while (ReadConsoleInputW(term->input, &record, 1, &count) && count != 0) {
        if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) {
            continue;
        }
        KEY_EVENT_RECORD key = record.Event.KeyEvent;
        switch (key.wVirtualKeyCode) {
            case VK_UP: return UP_KEY;
            case VK_DOWN: return DOWN_KEY;
            case VK_HOME: return HOME_KEY;
            case VK_END: return END_KEY;
            case VK_PRIOR: return PGUP_KEY;
            case VK_NEXT: return PGDN_KEY;
            default:
                if (key.uChar.UnicodeChar > 0 && key.uChar.UnicodeChar < 128) {
                    return key.uChar.UnicodeChar;
                }
                break;
        }
    }
    return EXIT_KEY;
}
#else
static volatile sig_atomic_t interrupted;
static const int signals[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT};

static void record_signal(int number)
{
    (void)number;
    interrupted = 1;
}

static void terminal_close(Terminal *term)
{
    tcsetattr(term->input, TCSANOW, &term->input_mode);
    for (size_t i = 0; i < term->installed_handlers; i++) {
        sigaction(signals[i], &term->previous[i], NULL);
    }
    close(term->input);
}

static bool terminal_open(Terminal *term)
{
    if (!isatty(STDERR_FILENO)) {
        return false;
    }
    term->display = stderr;
    term->input = open("/dev/tty", O_RDONLY | O_CLOEXEC);
    if (term->input < 0) {
        return false;
    }
    if (tcgetattr(term->input, &term->input_mode) != 0) {
        close(term->input);
        return false;
    }
    struct sigaction action = {0};
    action.sa_handler = record_signal;
    sigemptyset(&action.sa_mask);
    interrupted = 0;
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++) {
        if (sigaction(signals[i], &action, &term->previous[i]) == 0) {
            term->installed_handlers++;
        } else {
            terminal_close(term);
            return false;
        }
    }
    struct termios raw = term->input_mode;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL | INLCR | IGNCR);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 1;
    if (tcsetattr(term->input, TCSANOW, &raw) != 0) {
        terminal_close(term);
        return false;
    }
    const char *type = getenv("TERM");
    term->visual = type != NULL && strcmp(type, "dumb") != 0;
    return true;
}

static void terminal_size(Terminal *term, unsigned int *width, unsigned int *height)
{
    (void)term;
    struct winsize size;
    if (ioctl(STDERR_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col > 0 && size.ws_row > 0) {
        *width = size.ws_col;
        *height = size.ws_row;
    }
}

static int read_byte(Terminal *term, bool wait)
{
    do {
        unsigned char byte;
        ssize_t count = read(term->input, &byte, 1);
        if (count == 1) {
            return byte;
        }
        if (count < 0 && errno != EINTR) {
            return EXIT_KEY;
        }
    } while (!interrupted && wait);
    return EXIT_KEY;
}

static int key_read(Terminal *term)
{
    int first = read_byte(term, true);
    if (first != 27) {
        return first;
    }
    int prefix = read_byte(term, false);
    if (prefix != '[' && prefix != 'O') {
        return 27;
    }
    int suffix = read_byte(term, false);
    switch (suffix) {
        case 'A': return UP_KEY;
        case 'B': return DOWN_KEY;
        case 'H': return HOME_KEY;
        case 'F': return END_KEY;
        case '5': return read_byte(term, false) == '~' ? PGUP_KEY : EXIT_KEY;
        case '6': return read_byte(term, false) == '~' ? PGDN_KEY : EXIT_KEY;
        default: return 0;
    }
}
#endif

static bool cancelled(int key)
{
    return key == EXIT_KEY || key == 27 || key == 3 || key == 4 || key == 26;
}

static bool line_read(Terminal *term, char out[], size_t capacity)
{
#ifdef _WIN32
    if (term->pipe_terminal) {
        if (fgets(out, (int)capacity, stdin) == NULL) {
            return false;
        }
        size_t length = strcspn(out, "\r\n");
        if (out[length] == '\0' && !feof(stdin)) {
            int byte;
            while ((byte = fgetc(stdin)) != EOF && byte != '\n') {
            }
            out[0] = '\0';
        } else {
            out[length] = '\0';
        }
        return !cancelled((unsigned char)*out);
    }
#endif
    size_t count = 0;
    for (;;) {
        int key = key_read(term);
        if (cancelled(key)) {
            if (!term->visual) {
                fputc('\n', term->display);
            }
            return false;
        }
        if (key == '\n' || key == '\r') {
            out[count] = '\0';
            fputc('\n', term->display);
            return true;
        }
        if ((key == '\b' || key == 127) && count > 0) {
            count--;
            fputs("\b \b", term->display);
        } else if (key >= 32 && key < 127 && count + 1 < capacity) {
            out[count++] = (char)key;
            fputc(key, term->display);
        }
        fflush(term->display);
    }
}

static void row_text(const Discovery *found, size_t row, char *out, size_t capacity)
{
    if (row < found->count) {
        profile_summary(&found->items[row], out, capacity);
    } else {
        snprintf(out, capacity, "%s",
                 row == found->count ? "Enter a proxy URL" : "Disable terminal proxy");
    }
}

static size_t draw(Terminal *term, const Discovery *found, size_t selected,
                   size_t *top, const char *message)
{
    const size_t choices = found->count + 2;
    unsigned int width = 80, height = 24;
    terminal_size(term, &width, &height);
    const size_t visible = height > 8 ? height - 7 : 1;
    if (selected < *top) {
        *top = selected;
    } else if (selected - *top >= visible) {
        *top = selected - visible + 1;
    }
    const size_t last = *top + visible < choices ? *top + visible : choices;
    const int columns = width > INT_MAX ? INT_MAX : (int)width;
    fputs("\033[H\033[2J", term->display);
    fprintf(term->display, "\033[1;36m%.*s\033[0m\n", columns - 1, "Terminal proxy");
    const char *subtitle = found->count == 0
        ? "No proxy detected. Enter a URL or disable the proxy."
        : "Select the proxy environment to use.";
    fprintf(term->display, "%.*s\n\n", columns - 1, subtitle);
    for (size_t i = *top; i < last; i++) {
        char label[VALUE_SIZE + 80];
        row_text(found, i, label, sizeof label);
        if (i == selected) {
            fputs("\033[7m", term->display);
        }
        fprintf(term->display, " %c %.*s\033[0m\n", i == selected ? '>' : ' ',
                columns > 4 ? columns - 4 : 0, label);
    }
    char footer[120];
    snprintf(footer, sizeof footer, "%zu/%zu   Up/Down  Enter  Esc/Q", selected + 1, choices);
    fprintf(term->display, "\n\033[2m%.*s\033[0m\n", columns - 1, footer);
    if (*message != '\0') {
        fprintf(term->display, "\033[33m%.*s\033[0m\n", columns - 1, message);
    }
    fflush(term->display);
    return visible;
}

static bool prompt_url(Terminal *term, Profile *selection, const char **message)
{
    char input[VALUE_SIZE];
    if (term->visual) {
        fputs("\033[?25h", term->display);
    }
    fputs("Proxy URL (e.g. http://127.0.0.1:7890, Esc cancels): ", term->display);
    fflush(term->display);
    const bool entered = line_read(term, input, sizeof input);
    if (term->visual) {
        fputs("\033[?25l", term->display);
    }
    if (entered && profile_from_url(selection, input, "Manual proxy")) {
        return true;
    }
    *message = entered ? "Invalid URL. Use http://, https:// or socks5h:// with a host."
                       : "";
    return false;
}

static MenuResult choose(Terminal *term, const Discovery *found, Profile *selection)
{
    const size_t choices = found->count + 2;
    size_t selected = 0, top = 0;
    const char *message = "";
    for (;;) {
        if (term->visual) {
            size_t visible = draw(term, found, selected, &top, message);
            int key = key_read(term);
            if (cancelled(key) || key == 'q' || key == 'Q') {
                return MENU_CANCEL;
            }
            message = "";
            switch (key) {
                case UP_KEY: case 'k': selected = selected == 0 ? choices - 1 : selected - 1; break;
                case DOWN_KEY: case 'j': selected = (selected + 1) % choices; break;
                case HOME_KEY: selected = 0; break;
                case END_KEY: selected = choices - 1; break;
                case PGUP_KEY: selected = selected >= visible ? selected - visible : 0; break;
                case PGDN_KEY: selected = selected + visible < choices ? selected + visible : choices - 1; break;
                default: break;
            }
            if (key != '\r' && key != '\n') {
                continue;
            }
        } else {
            if (*message != '\0') {
                fprintf(term->display, "%s\n", message);
            }
            for (size_t i = 0; i < choices; i++) {
                char label[VALUE_SIZE + 80];
                row_text(found, i, label, sizeof label);
                fprintf(term->display, "%3zu  %s\n", i + 1, label);
            }
            fputs("Select an entry (Esc or q to cancel): ", term->display);
            fflush(term->display);
            char input[32];
            if (!line_read(term, input, sizeof input) || strcmp(input, "q") == 0) {
                return MENU_CANCEL;
            }
            char *end;
            unsigned long number = strtoul(input, &end, 10);
            if (*end != '\0' || number == 0 || number > choices) {
                message = "Invalid selection.";
                continue;
            }
            selected = number - 1;
        }
        if (selected < found->count) {
            *selection = found->items[selected];
            return MENU_APPLY;
        }
        if (selected == choices - 1) {
            return MENU_OFF;
        }
        if (prompt_url(term, selection, &message)) {
            return MENU_APPLY;
        }
    }
}

MenuResult menu(const Discovery *discovery, Profile *selection)
{
    Terminal terminal = {0};
    if (!terminal_open(&terminal)) {
        return MENU_ERROR;
    }
    if (terminal.visual) {
        fputs("\033[?1049h\033[?25l", terminal.display);
    }
    MenuResult result = choose(&terminal, discovery, selection);
    if (terminal.visual) {
        fputs("\033[0m\033[?25h\033[?1049l", terminal.display);
        fflush(terminal.display);
    }
    terminal_close(&terminal);
    return result;
}
