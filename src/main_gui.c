/* main_gui.c - windowed entry point. */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"
#include "util.h"

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)inst;
    (void)prev;
    (void)cmdline;
    (void)show;

    char *workspace_arg = NULL;
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--workspace") == 0 && i + 1 < argc) {
            free(workspace_arg);
            workspace_arg = wide_to_u8(argv[++i]);
        } else if (wcsncmp(argv[i], L"--workspace=", 12) == 0) {
            free(workspace_arg);
            workspace_arg = wide_to_u8(argv[i] + 12);
        } else if (wcscmp(argv[i], L"--help") == 0 || wcscmp(argv[i], L"-h") == 0) {
            MessageBoxW(NULL,
                        L"usage: simple-agent.exe [--workspace DIR]\n\n"
                        L"The .env file is read from / written to the folder that\n"
                        L"contains simple-agent.exe.",
                        L"simple agent", MB_OK | MB_ICONINFORMATION);
            if (argv)
                LocalFree(argv);
            free(workspace_arg);
            return 0;
        }
    }
    if (argv)
        LocalFree(argv);

    char *dir = app_dir();
    StrBuf dotenv;
    sb_init(&dotenv);
    sb_printf(&dotenv, "%s\\.env", dir);

    char *workspace = workspace_arg ? path_absolute(workspace_arg) : xstrdup(dir);

    int rc = ui_run(workspace, sb_cstr(&dotenv));

    free(workspace_arg);
    free(workspace);
    sb_free(&dotenv);
    free(dir);
    return rc;
}
