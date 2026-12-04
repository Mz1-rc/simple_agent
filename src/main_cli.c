/* main_cli.c - console entry point: interactive REPL or --selftest. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <shellapi.h>

#include "cli.h"
#include "selftest.h"
#include "util.h"

static void enable_utf8_console(void)
{
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

int main(int argc, char **argv)
{
    enable_utf8_console();

    (void)argc;
    (void)argv;

    /* Re-read argv as UTF-8: the CRT hands us the ANSI code page. */
    int wargc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    char **uargv = xcalloc((size_t)(wargc > 0 ? wargc : 1) + 1, sizeof(char *));
    for (int i = 0; i < wargc; i++)
        uargv[i] = wide_to_u8(wargv[i]);
    if (wargv)
        LocalFree(wargv);

    int rc;
    if (wargc > 1 && strcmp(uargv[1], "--selftest") == 0)
        rc = selftest_run();
    else
        rc = cli_main(wargc, uargv);

    for (int i = 0; i < wargc; i++)
        free(uargv[i]);
    free(uargv);
    return rc;
}
