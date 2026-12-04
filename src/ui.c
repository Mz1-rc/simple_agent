/* ui.c - Win32 GUI: rich-edit transcript, input box, threaded agent run.
 *
 * Everything here runs on the UI thread except the worker that owns one
 * agent_run_turn(); the worker talks back through posted WM_APP_EVENT messages.
 */
#include "ui.h"

#include <windows.h>
#include <commctrl.h>
#include <richedit.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agent.h"
#include "config.h"
#include "util.h"

#ifdef _MSC_VER
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uxtheme.lib")
#endif

#define WM_APP_EVENT (WM_APP + 1)
#define WM_APP_OPEN_SETTINGS (WM_APP + 2)
#define TIMER_TICK 1

#define ID_SEND 1001
#define ID_STOP 1002
#define ID_SETTINGS 1003
#define ID_CLEAR 1004
#define ID_FOLDER 1005
#define ID_LANG 1006

#define SID_KEY 2001
#define SID_URL 2002
#define SID_MODEL 2003
#define SID_SAVE 2004
#define SID_CANCEL 2005

enum {
    T_APP_TITLE,
    T_SETTINGS,
    T_CLEAR,
    T_WORKSPACE_BTN,
    T_LANG_BTN,
    T_SEND,
    T_STOP,
    T_READY,
    T_THINKING,
    T_RUNNING,
    T_STOPPING,
    T_WORKSPACE,
    T_MODEL,
    T_NO_KEY,
    T_SAVED,
    T_API_KEY,
    T_BASE_URL,
    T_MODEL_LABEL,
    T_SAVED_TO,
    T_SAVE,
    T_CANCEL,
    T_PICK_TITLE,
    T_ERROR_PREFIX,
    T_TRUNCATED,
    T_SETTINGS_ERR,
    T_SETTINGS_TITLE,
    T_USAGE,
    T_COUNT
};

static const char *const ZH[T_COUNT] = {
    "极简 agent",
    "设置",
    "清空",
    "工作目录…",
    "English",
    "发送",
    "停止",
    "就绪",
    "思考中…",
    "正在执行 %s…",
    "正在停止…",
    "工作目录：%s",
    "模型：%s　·　接口：%s",
    "还没有 API key —— 点「设置」写入 .env",
    "设置已保存 · 模型 %s",
    "API key",
    "接口地址",
    "模型",
    "保存到 %s",
    "保存",
    "取消",
    "选择工作目录",
    "错误：",
    "[… 界面中已截断]",
    "无法写入 .env：%s",
    "设置",
    "用法：simple-agent.exe [--workspace DIR]",
};

static const char *const EN[T_COUNT] = {
    "simple agent",
    "Settings",
    "Clear",
    "Workspace…",
    "中文",
    "Send",
    "Stop",
    "ready",
    "thinking…",
    "running %s…",
    "stopping…",
    "workspace: %s",
    "model: %s  ·  api: %s",
    "no API key yet — click “Settings” to write .env",
    "settings saved · model %s",
    "API key",
    "Base URL",
    "Model",
    "saved to %s",
    "Save",
    "Cancel",
    "Choose workspace folder",
    "[error] ",
    "[… truncated in UI]",
    "cannot write .env: %s",
    "Settings",
    "usage: simple-agent.exe [--workspace DIR]",
};

enum { UEV_ASSISTANT = 1, UEV_TOOL, UEV_RESULT, UEV_ERROR, UEV_DONE };

typedef struct {
    int kind;
    char *a;
    char *b;
} UiEvent;

typedef struct {
    HINSTANCE inst;
    HWND main;
    HWND chat;
    HWND input;
    HWND pending;
    HWND status;
    HWND model_label;
    HWND btn_settings;
    HWND btn_clear;
    HWND btn_folder;
    HWND btn_lang;
    HWND btn_send;
    HWND btn_stop;
    HFONT font_ui;
    HFONT font_mono;
    WNDPROC old_input_proc;
    HICON icon_large;
    HICON icon_small;
    int dpi;

    Config cfg;
    char lang[8];
    char *workspace;
    char *dotenv;
    Agent *agent;

    volatile LONG stop;
    int busy;
    int phase; /* 0 = thinking, 1 = running a tool */
    char tool_name[128];
    double started;
    int frame;
    HANDLE worker;
} Ui;

static Ui g_ui;
static Ui *g = &g_ui;

/* ---------------------------------------------------------------- i18n --- */

static const char *tr(int key)
{
    const char *s = (strcmp(g->lang, "en") == 0 ? EN : ZH)[key];
    if (!s || !s[0])
        s = EN[key];
    return s;
}

static const char *trf(int key, ...)
{
    static char bufs[4][2048];
    static int slot;
    char *buf = bufs[slot++ & 3];
    va_list ap;
    va_start(ap, key);
    vsnprintf(buf, sizeof(bufs[0]), tr(key), ap);
    va_end(ap);
    return buf;
}

static int S(int v)
{
    return MulDiv(v, g->dpi, 96);
}

static int path_ieq(const char *a, const char *b)
{
    wchar_t *wa = u8_to_wide(a), *wb = u8_to_wide(b);
    int eq = _wcsicmp(wa, wb) == 0;
    free(wa);
    free(wb);
    return eq;
}

static void set_text_utf8(HWND h, const char *text)
{
    wchar_t *w = u8_to_wide(text ? text : "");
    SetWindowTextW(h, w);
    free(w);
}

static char *get_text_utf8(HWND h)
{
    int n = GetWindowTextLengthW(h);
    wchar_t *w = xmalloc(((size_t)n + 1) * sizeof(wchar_t));
    GetWindowTextW(h, w, n + 1);
    char *s = wide_to_u8(w);
    free(w);
    return s;
}

static HFONT make_font(int pt, const wchar_t *face, int bold)
{
    return CreateFontW(-MulDiv(pt, g->dpi, 72), 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, face);
}

/* --------------------------------------------------------------- chat ---- */

static void chat_append_ex(const char *text, COLORREF color, int bold, int italic,
                           int pt, int indent_twips)
{
    if (!text)
        text = "";
    wchar_t *w = u8_to_wide(text);
    size_t n = wcslen(w);
    wchar_t *norm = xmalloc((n * 2 + 2) * sizeof(wchar_t));
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        if (w[i] == L'\r') {
            if (i + 1 < n && w[i + 1] == L'\n')
                i++;
            norm[o++] = L'\r';
        } else if (w[i] == L'\n') {
            norm[o++] = L'\r';
        } else {
            norm[o++] = w[i];
        }
    }
    norm[o++] = L'\r'; /* finish the paragraph */
    norm[o] = L'\0';
    free(w);

    SendMessageW(g->chat, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);

    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_BOLD | CFM_ITALIC | CFM_SIZE | CFM_FACE | CFM_CHARSET;
    cf.dwEffects = (bold ? CFE_BOLD : 0) | (italic ? CFE_ITALIC : 0);
    cf.yHeight = (LONG)pt * 20;
    cf.bCharSet = DEFAULT_CHARSET;
    cf.bPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    wcsncpy(cf.szFaceName, L"Consolas", LF_FACESIZE - 1);
    cf.crTextColor = color;
    SendMessageW(g->chat, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);

    PARAFORMAT2 pf;
    ZeroMemory(&pf, sizeof(pf));
    pf.cbSize = sizeof(pf);
    pf.dwMask = PFM_STARTINDENT | PFM_OFFSET | PFM_SPACEAFTER;
    pf.dxStartIndent = indent_twips;
    pf.dxOffset = indent_twips;
    pf.dySpaceAfter = 60;
    SendMessageW(g->chat, EM_SETPARAFORMAT, 0, (LPARAM)&pf);

    SendMessageW(g->chat, EM_REPLACESEL, FALSE, (LPARAM)norm);
    free(norm);
    SendMessageW(g->chat, EM_SCROLLCARET, 0, 0);
}

static void chat_user(const char *text)
{
    chat_append_ex(text, RGB(0x00, 0x57, 0xB8), 1, 0, 10, 0);
}

static void chat_assistant(const char *text)
{
    chat_append_ex(text, RGB(0x1F, 0x1F, 0x1F), 0, 0, 10, 0);
}

static void chat_tool(const char *text)
{
    chat_append_ex(text, RGB(0x8A, 0x5A, 0x00), 1, 0, 10, 0);
}

static void chat_result(const char *text)
{
    chat_append_ex(text, RGB(0x66, 0x66, 0x66), 0, 0, 9, 240);
}

static void chat_error(const char *text)
{
    chat_append_ex(text, RGB(0xC0, 0x2B, 0x2B), 0, 0, 10, 0);
}

static void chat_sys(const char *text)
{
    chat_append_ex(text, RGB(0x2F, 0x7D, 0x32), 0, 1, 9, 0);
}

static void chat_rule(void)
{
    StrBuf b;
    sb_init(&b);
    for (int i = 0; i < 60; i++)
        sb_puts(&b, "\xE2\x94\x80");
    chat_append_ex(sb_cstr(&b), RGB(0xD8, 0xD8, 0xD8), 0, 0, 10, 0);
    sb_free(&b);
}

static void chat_clear(void)
{
    SendMessageW(g->chat, WM_SETTEXT, 0, (LPARAM)L"");
}

/* -------------------------------------------------------------- layout --- */

static void layout(void)
{
    RECT rc;
    GetClientRect(g->main, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(8), gap = S(6);
    int top = S(38), status_h = S(24), input_h = S(88), btn_w = S(92);
    int pending_h = g->busy ? S(22) : 0;
    int bw;

    int x = W - pad;
    bw = S(74);
    MoveWindow(g->btn_settings, x - bw, S(5), bw, S(28), TRUE);
    x -= bw + gap;
    bw = S(62);
    MoveWindow(g->btn_clear, x - bw, S(5), bw, S(28), TRUE);
    x -= bw + gap;
    bw = S(92);
    MoveWindow(g->btn_folder, x - bw, S(5), bw, S(28), TRUE);
    x -= bw + gap;
    bw = S(74);
    MoveWindow(g->btn_lang, x - bw, S(5), bw, S(28), TRUE);
    x -= bw + gap;

    int label_w = x - (pad + S(4));
    if (label_w < S(60))
        label_w = S(60);
    MoveWindow(g->model_label, pad + S(4), 0, label_w, top, TRUE);

    int status_y = H - status_h;
    int input_y = status_y - input_h - S(4);
    int chat_y = top;
    int chat_h = input_y - pending_h - chat_y;
    if (chat_h < S(60))
        chat_h = S(60);

    MoveWindow(g->chat, pad, chat_y, W - 2 * pad, chat_h, TRUE);
    MoveWindow(g->pending, pad + S(2), chat_y + chat_h + S(1), W - 2 * pad - S(4),
               pending_h, TRUE);
    MoveWindow(g->input, pad, input_y, W - 2 * pad - btn_w - gap, input_h, TRUE);

    int bh = (input_h - gap) / 2;
    MoveWindow(g->btn_send, W - pad - btn_w, input_y, btn_w, bh, TRUE);
    MoveWindow(g->btn_stop, W - pad - btn_w, input_y + bh + gap, btn_w, bh, TRUE);
    MoveWindow(g->status, pad, status_y, W - 2 * pad, status_h, TRUE);

    ShowWindow(g->pending, g->busy ? SW_SHOW : SW_HIDE);
}

/* ------------------------------------------------------------ busy text -- */

static const char *phase_text(void)
{
    if (g->stop)
        return tr(T_STOPPING);
    if (g->phase == 1 && g->tool_name[0])
        return trf(T_RUNNING, g->tool_name);
    return tr(T_THINKING);
}

static void update_busy_ui(void)
{
    static const char spin[] = "|/-\\";
    char buf[1024];
    const char *phase = phase_text();
    snprintf(buf, sizeof(buf), "%c %s", spin[g->frame & 3], phase);
    set_text_utf8(g->pending, buf);
    snprintf(buf, sizeof(buf), "%s  %.1fs", phase, now_seconds() - g->started);
    set_text_utf8(g->status, buf);
}

static void set_running(int running)
{
    EnableWindow(g->btn_send, !running);
    EnableWindow(g->btn_stop, running);
    EnableWindow(g->btn_folder, !running);
    EnableWindow(g->btn_lang, !running);
    EnableWindow(g->btn_clear, !running);
}

/* ------------------------------------------------------------- settings -- */

typedef struct {
    Ui *u;
    HWND dlg;
    HWND e_key;
    HWND e_url;
    HWND e_model;
    HWND lbl_path;
} SettingsDlg;

static SettingsDlg *g_sdlg;

static void settings_close(SettingsDlg *s)
{
    DestroyWindow(s->dlg);
}

static void settings_save(SettingsDlg *s)
{
    Ui *u = s->u;
    char *key = str_trim_dup(get_text_utf8(s->e_key));
    char *url = str_trim_dup(get_text_utf8(s->e_url));
    char *model = str_trim_dup(get_text_utf8(s->e_model));

    Config cfg = u->cfg;
    snprintf(cfg.api_key, sizeof(cfg.api_key), "%s", key);
    snprintf(cfg.base_url, sizeof(cfg.base_url), "%s",
             url[0] ? url : "https://api.openai.com/v1");
    snprintf(cfg.model, sizeof(cfg.model), "%s", model[0] ? model : "gpt-4o-mini");
    snprintf(cfg.lang, sizeof(cfg.lang), "%s", u->lang);
    free(key);
    free(url);
    free(model);

    char *err = NULL;
    if (config_save(&cfg, u->dotenv, &err)) {
        char *msg = xstrdup(trf(T_SETTINGS_ERR, err ? err : "?"));
        wchar_t *wmsg = u8_to_wide(msg);
        wchar_t *wtitle = u8_to_wide(tr(T_SETTINGS_TITLE));
        MessageBoxW(s->dlg, wmsg, wtitle, MB_OK | MB_ICONERROR);
        free(wmsg);
        free(wtitle);
        free(msg);
        free(err);
        return;
    }
    u->cfg = cfg;
    set_text_utf8(u->model_label, u->cfg.model);
    chat_sys(trf(T_SAVED, u->cfg.model));
    settings_close(s);
}

static LRESULT CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    SettingsDlg *s = (SettingsDlg *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        s = cs->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)s);
        s->dlg = hwnd;
        HINSTANCE hi = (HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE);

        int pad = S(16), row = S(30), lw = S(110);
        int ew = S(620) - pad - lw - S(112);
        int y = S(22);
        const int ids[] = {SID_KEY, SID_URL, SID_MODEL};
        const int labels[] = {T_API_KEY, T_BASE_URL, T_MODEL_LABEL};
        const char *values[] = {g->cfg.api_key, g->cfg.base_url, g->cfg.model};

        for (int i = 0; i < 3; i++) {
            HWND lbl = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                       pad, y + S(4), lw, S(20), hwnd, NULL, hi, NULL);
            SendMessageW(lbl, WM_SETFONT, (WPARAM)g->font_ui, TRUE);
            set_text_utf8(lbl, tr(labels[i]));

            HWND e = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                     pad + lw, y, ew, S(26), hwnd, (HMENU)(INT_PTR)ids[i],
                                     hi, NULL);
            SendMessageW(e, WM_SETFONT, (WPARAM)g->font_ui, TRUE);
            set_text_utf8(e, values[i]);
            if (ids[i] == SID_KEY)
                SendMessageW(e, EM_SETPASSWORDCHAR, (WPARAM)L'\u2022', 0);
            if (ids[i] == SID_KEY)
                s->e_key = e;
            else if (ids[i] == SID_URL)
                s->e_url = e;
            else
                s->e_model = e;
            y += row;
        }

        s->lbl_path = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                      pad, y + S(6), S(620) - 2 * pad, S(20), hwnd,
                                      NULL, hi, NULL);
        SendMessageW(s->lbl_path, WM_SETFONT, (WPARAM)g->font_ui, TRUE);
        set_text_utf8(s->lbl_path, trf(T_SAVED_TO, g->dotenv));

        int bw = S(84), bh = S(27);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      S(620) - pad - bw, y + S(36), bw, bh, hwnd,
                                      (HMENU)(INT_PTR)SID_CANCEL, hi, NULL);
        HWND save = CreateWindowExW(0, L"BUTTON", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                                        BS_DEFPUSHBUTTON,
                                    S(620) - pad - bw * 2 - S(8), y + S(36), bw, bh,
                                    hwnd, (HMENU)(INT_PTR)SID_SAVE, hi, NULL);
        SendMessageW(cancel, WM_SETFONT, (WPARAM)g->font_ui, TRUE);
        SendMessageW(save, WM_SETFONT, (WPARAM)g->font_ui, TRUE);
        set_text_utf8(cancel, tr(T_CANCEL));
        set_text_utf8(save, tr(T_SAVE));
        return 0;
    }
    case WM_COMMAND:
        if (!s)
            break;
        switch (LOWORD(wp)) {
        case SID_SAVE:
            settings_save(s);
            return 0;
        case SID_CANCEL:
        case IDCANCEL:
            settings_close(s);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (s)
            settings_close(s);
        return 0;
    case WM_CTLCOLORSTATIC:
        if (s && (HWND)lp == s->lbl_path) {
            SetTextColor((HDC)wp, RGB(0x66, 0x66, 0x66));
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void open_settings(void)
{
    if (g_sdlg) {
        SetForegroundWindow(g_sdlg->dlg);
        return;
    }
    SettingsDlg *s = xcalloc(1, sizeof(*s));
    s->u = g;
    g_sdlg = s;

    int w = S(620), h = S(272);
    RECT pr;
    GetWindowRect(g->main, &pr);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    wchar_t *title = u8_to_wide(tr(T_SETTINGS_TITLE));
    s->dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SimpleAgentSettings", title,
                             WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, x,
                             y, w, h, g->main, NULL, g->inst, s);
    free(title);
    if (!s->dlg) {
        free(s);
        g_sdlg = NULL;
        return;
    }

    ShowWindow(s->dlg, SW_SHOW);
    UpdateWindow(s->dlg);
    EnableWindow(g->main, FALSE);
    SetFocus(s->e_key);

    MSG msg;
    while (IsWindow(s->dlg) && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(s->dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(g->main, TRUE);
    SetActiveWindow(g->main);
    g_sdlg = NULL;
    free(s);
}

/* --------------------------------------------------------------- events -- */

static int stop_requested(void *ud)
{
    Ui *u = ud;
    return u->stop != 0;
}

static void post_event(Ui *u, int kind, const char *a, const char *b)
{
    UiEvent *e = xcalloc(1, sizeof(*e));
    e->kind = kind;
    e->a = xstrdup(a ? a : "");
    e->b = xstrdup(b ? b : "");
    if (!PostMessageW(u->main, WM_APP_EVENT, 0, (LPARAM)e)) {
        free(e->a);
        free(e->b);
        free(e);
    }
}

static void agent_event(void *ud, const AgentEvent *ev)
{
    Ui *u = ud;
    post_event(u, ev->kind, ev->a, ev->b);
}

static void handle_event(UiEvent *e)
{
    switch (e->kind) {
    case UEV_ASSISTANT: {
        char *t = str_trim_dup(e->a);
        if (t[0])
            chat_assistant(t);
        free(t);
        break;
    }
    case UEV_TOOL: {
        g->phase = 1;
        snprintf(g->tool_name, sizeof(g->tool_name), "%s", e->a);
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "-> %s  %s", e->a, e->b);
        chat_tool(sb_cstr(&b));
        sb_free(&b);
        update_busy_ui();
        break;
    }
    case UEV_RESULT: {
        char *body = str_trim_dup(e->b);
        if (utf8_len(body) > 2000) {
            char *prefix = utf8_prefix(body, 2000);
            StrBuf b;
            sb_init(&b);
            sb_printf(&b, "%s\n%s", prefix, tr(T_TRUNCATED));
            free(prefix);
            chat_result(sb_cstr(&b));
            sb_free(&b);
        } else {
            chat_result(body);
        }
        free(body);
        g->phase = 0;
        g->tool_name[0] = '\0';
        update_busy_ui();
        break;
    }
    case UEV_ERROR: {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "%s%s", tr(T_ERROR_PREFIX), e->a);
        chat_error(sb_cstr(&b));
        sb_free(&b);
        break;
    }
    case UEV_DONE: {
        g->busy = 0;
        g->stop = 0;
        g->phase = 0;
        g->tool_name[0] = '\0';
        ShowWindow(g->pending, SW_HIDE);
        set_running(0);
        set_text_utf8(g->status, tr(T_READY));
        layout();
        SetFocus(g->input);
        if (g->worker) {
            CloseHandle(g->worker);
            g->worker = NULL;
        }
        break;
    }
    default:
        break;
    }
}

typedef struct {
    Ui *u;
    char *text;
} WorkerArgs;

static DWORD WINAPI worker_thread(LPVOID param)
{
    WorkerArgs *wa = param;
    Ui *u = wa->u;
    char *final_text = NULL;
    char *err = NULL;

    agent_set_stop(u->agent, stop_requested, u);
    int rc = agent_run_turn(u->agent, wa->text, &final_text, &err);
    free(final_text);
    free(wa->text);
    free(wa);

    if (rc != 0)
        post_event(u, UEV_ERROR, err ? err : "unknown error", NULL);
    free(err);
    post_event(u, UEV_DONE, NULL, NULL);
    return 0;
}

/* ---------------------------------------------------------------- turns -- */

static void ensure_agent(void)
{
    if (g->agent && strcmp(agent_lang(g->agent), g->lang) == 0) {
        agent_set_config(g->agent, &g->cfg);
        return;
    }
    agent_free(g->agent);
    g->agent = NULL;
    char *err = NULL;
    g->agent = agent_new(&g->cfg, g->workspace, g->lang, agent_event, g, &err);
    if (!g->agent) {
        char *msg = err ? err : "cannot create agent";
        chat_error(msg);
        free(err);
    }
}

static void send_message(void)
{
    if (g->busy)
        return;

    char *raw = get_text_utf8(g->input);
    char *text = xstrdup(raw ? raw : "");
    /* normalize CRLF from the edit control */
    {
        size_t n = strlen(text), o = 0;
        for (size_t i = 0; i < n; i++) {
            if (text[i] == '\r') {
                if (i + 1 < n && text[i + 1] == '\n')
                    i++;
                text[o++] = '\n';
            } else {
                text[o++] = text[i];
            }
        }
        text[o] = '\0';
    }
    free(raw);

    char *trimmed = str_trim_dup(text);
    free(text);
    if (!trimmed[0]) {
        free(trimmed);
        return;
    }

    if (g->cfg.api_key[0] == '\0') {
        free(trimmed);
        open_settings();
        return;
    }

    SetWindowTextW(g->input, L"");

    {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "> %s", trimmed);
        chat_user(sb_cstr(&b));
        sb_free(&b);
    }
    chat_rule();

    ensure_agent();
    if (!g->agent) {
        free(trimmed);
        return;
    }

    InterlockedExchange(&g->stop, 0);
    g->busy = 1;
    g->phase = 0;
    g->tool_name[0] = '\0';
    g->frame = 0;
    g->started = now_seconds();
    set_running(1);
    layout();
    update_busy_ui();
    ShowWindow(g->pending, SW_SHOW);

    WorkerArgs *wa = xcalloc(1, sizeof(*wa));
    wa->u = g;
    wa->text = trimmed;
    g->worker = CreateThread(NULL, 0, worker_thread, wa, 0, NULL);
    if (!g->worker) {
        free(wa->text);
        free(wa);
        post_event(g, UEV_ERROR, "cannot start worker thread", NULL);
        post_event(g, UEV_DONE, NULL, NULL);
    }
}

static void stop_turn(void)
{
    if (!g->busy)
        return;
    InterlockedExchange(&g->stop, 1);
    update_busy_ui();
}

static void retranslate(void);

static void clear_chat(void)
{
    if (g->busy)
        return;
    chat_clear();
    if (g->agent)
        agent_reset(g->agent);
    chat_sys(trf(T_WORKSPACE, g->workspace));
}

static void toggle_lang(void)
{
    if (g->busy)
        return;
    snprintf(g->lang, sizeof(g->lang), "%s",
             strcmp(g->lang, "zh") == 0 ? "en" : "zh");
    snprintf(g->cfg.lang, sizeof(g->cfg.lang), "%s",
             strcmp(g->lang, "en") == 0 ? "en" : "zh");
    char *err = NULL;
    if (config_save(&g->cfg, g->dotenv, &err))
        free(err); /* remembered best-effort */
    agent_free(g->agent);
    g->agent = NULL;

    retranslate();
    clear_chat();
}

static void pick_workspace(void)
{
    if (g->busy)
        return;
    wchar_t *wtitle = u8_to_wide(tr(T_PICK_TITLE));
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = g->main;
    bi.lpszTitle = wtitle;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    free(wtitle);
    if (!pidl)
        return;

    wchar_t path[MAX_PATH];
    path[0] = L'\0';
    if (!SHGetPathFromIDListW(pidl, path)) {
        CoTaskMemFree(pidl);
        return;
    }
    CoTaskMemFree(pidl);

    char *chosen = wide_to_u8(path);
    char *abs = path_absolute(chosen);
    free(chosen);
    if (path_ieq(abs, g->workspace)) {
        free(abs);
        return;
    }
    free(g->workspace);
    g->workspace = abs;
    agent_free(g->agent);
    g->agent = NULL;

    size_t cap = strlen(tr(T_APP_TITLE)) + strlen(g->workspace) + 8;
    char *title = xmalloc(cap);
    snprintf(title, cap, "%s — %s", tr(T_APP_TITLE), g->workspace);
    set_text_utf8(g->main, title);
    free(title);
    clear_chat();
}

/* --------------------------------------------------------------- window -- */

static void retranslate(void)
{
    size_t cap = strlen(tr(T_APP_TITLE)) + strlen(g->workspace) + 8;
    char *title = xmalloc(cap);
    snprintf(title, cap, "%s — %s", tr(T_APP_TITLE), g->workspace);
    set_text_utf8(g->main, title);
    free(title);
    set_text_utf8(g->model_label, g->cfg.model);
    set_text_utf8(g->btn_settings, tr(T_SETTINGS));
    set_text_utf8(g->btn_clear, tr(T_CLEAR));
    set_text_utf8(g->btn_folder, tr(T_WORKSPACE_BTN));
    set_text_utf8(g->btn_lang, tr(T_LANG_BTN));
    set_text_utf8(g->btn_send, tr(T_SEND));
    set_text_utf8(g->btn_stop, tr(T_STOP));
    set_text_utf8(g->status, tr(T_READY));
}

static LRESULT CALLBACK InputProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_CHAR && wp == L'\r') {
        if (!(GetKeyState(VK_SHIFT) & 0x8000)) {
            PostMessageW(g->main, WM_COMMAND, MAKEWPARAM(ID_SEND, BN_CLICKED), 0);
            return 0;
        }
    }
    return CallWindowProcW(g->old_input_proc, hwnd, msg, wp, lp);
}

static void apply_icon(void)
{
    char *dir = app_dir();
    StrBuf b;
    sb_init(&b);
    sb_printf(&b, "%s\\icon.ico", dir);
    wchar_t *wpath = u8_to_wide(sb_cstr(&b));
    HICON icon_big = (HICON)LoadImageW(NULL, wpath, IMAGE_ICON,
                                       GetSystemMetrics(SM_CXICON),
                                       GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE);
    HICON icon_small = (HICON)LoadImageW(NULL, wpath, IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON),
                                         GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE);
    free(wpath);
    sb_free(&b);
    free(dir);
    if (icon_big) {
        g->icon_large = icon_big;
        SendMessageW(g->main, WM_SETICON, ICON_BIG, (LPARAM)icon_big);
    }
    if (icon_small) {
        g->icon_small = icon_small;
        SendMessageW(g->main, WM_SETICON, ICON_SMALL, (LPARAM)icon_small);
    }
}

static void create_ui_controls(void)
{
    HINSTANCE hi = g->inst;
    g->font_ui = make_font(9, L"Segoe UI", 0);
    g->font_mono = make_font(10, L"Consolas", 0);

    g->model_label = CreateWindowExW(0, L"STATIC", L"",
                                     WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0,
                                     0, 10, 10, g->main, NULL, hi, NULL);

    g->btn_settings = CreateWindowExW(0, L"BUTTON", L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                      g->main, (HMENU)(INT_PTR)ID_SETTINGS, hi, NULL);
    g->btn_clear = CreateWindowExW(0, L"BUTTON", L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                   g->main, (HMENU)(INT_PTR)ID_CLEAR, hi, NULL);
    g->btn_folder = CreateWindowExW(0, L"BUTTON", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                    g->main, (HMENU)(INT_PTR)ID_FOLDER, hi, NULL);
    g->btn_lang = CreateWindowExW(0, L"BUTTON", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                  g->main, (HMENU)(INT_PTR)ID_LANG, hi, NULL);

    g->chat = CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                                  ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL,
                              0, 0, 10, 10, g->main, NULL, hi, NULL);
    SendMessageW(g->chat, EM_SETBKGNDCOLOR, 0, (LPARAM)RGB(0xFF, 0xFF, 0xFF));
    SendMessageW(g->chat, EM_EXLIMITTEXT, 0, (LPARAM)(8 * 1024 * 1024));

    g->pending = CreateWindowExW(0, L"STATIC", L"",
                                 WS_CHILD | SS_LEFT | SS_ENDELLIPSIS, 0, 0, 10, 10,
                                 g->main, NULL, hi, NULL);

    g->input = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                                   ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN |
                                   ES_NOHIDESEL,
                               0, 0, 10, 10, g->main, NULL, hi, NULL);
    SendMessageW(g->input, EM_SETLIMITTEXT, 0, (LPARAM)(1024 * 1024));

    g->btn_send = CreateWindowExW(0, L"BUTTON", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                  g->main, (HMENU)(INT_PTR)ID_SEND, hi, NULL);
    g->btn_stop = CreateWindowExW(0, L"BUTTON", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10,
                                  g->main, (HMENU)(INT_PTR)ID_STOP, hi, NULL);
    EnableWindow(g->btn_stop, FALSE);

    g->status = CreateWindowExW(0, L"STATIC", L"",
                                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0, 0,
                                10, 10, g->main, NULL, hi, NULL);

    HWND all[] = {g->model_label, g->btn_settings, g->btn_clear,
                  g->btn_folder,  g->btn_lang,     g->btn_send,
                  g->btn_stop,    g->status};
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++)
        SendMessageW(all[i], WM_SETFONT, (WPARAM)g->font_ui, TRUE);
    SendMessageW(g->pending, WM_SETFONT, (WPARAM)g->font_ui, TRUE);
    SendMessageW(g->chat, WM_SETFONT, (WPARAM)g->font_mono, TRUE);
    SendMessageW(g->input, WM_SETFONT, (WPARAM)g->font_mono, TRUE);

    g->old_input_proc = (WNDPROC)SetWindowLongPtrW(g->input, GWLP_WNDPROC,
                                                   (LONG_PTR)InputProc);

}

static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        g->main = hwnd;
        create_ui_controls();
        retranslate();
        layout();
        return 0;

    case WM_SIZE:
        layout();
        return 0;

    case WM_TIMER:
        if (wp == TIMER_TICK && g->busy) {
            g->frame++;
            update_busy_ui();
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_SEND:
            send_message();
            return 0;
        case ID_STOP:
            stop_turn();
            return 0;
        case ID_SETTINGS:
            open_settings();
            return 0;
        case ID_CLEAR:
            clear_chat();
            return 0;
        case ID_FOLDER:
            pick_workspace();
            return 0;
        case ID_LANG:
            toggle_lang();
            return 0;
        }
        return 0;

    case WM_APP_EVENT:
        handle_event((UiEvent *)lp);
        return 0;

    case WM_APP_OPEN_SETTINGS:
        open_settings();
        return 0;

    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g->model_label || (HWND)lp == g->status ||
            (HWND)lp == g->pending) {
            SetTextColor((HDC)wp, RGB(0x66, 0x66, 0x66));
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
        }
        break;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        mmi->ptMinTrackSize.x = S(620);
        mmi->ptMinTrackSize.y = S(420);
        return 0;
    }

    case WM_SETFOCUS:
        SetFocus(g->input);
        return 0;

    case WM_CLOSE:
        InterlockedExchange(&g->stop, 1);
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, TIMER_TICK);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int ui_run(const char *workspace, const char *dotenv)
{
    memset(g, 0, sizeof(*g));
    g->workspace = path_absolute(workspace);
    g->dotenv = xstrdup(dotenv);
    config_load(&g->cfg, g->dotenv);
    snprintf(g->lang, sizeof(g->lang), "%s",
             strcmp(g->cfg.lang, "en") == 0 ? "en" : "zh");
    g->inst = GetModuleHandleW(NULL);

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    if (!LoadLibraryW(L"Msftedit.dll"))
        return 1;

    HDC screen = GetDC(NULL);
    g->dpi = GetDeviceCaps(screen, LOGPIXELSY);
    ReleaseDC(NULL, screen);
    if (g->dpi <= 0)
        g->dpi = 96;

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainProc;
    wc.hInstance = g->inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"SimpleAgentMain";
    wc.hIcon = LoadIconW(g->inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc))
        return 1;

    WNDCLASSEXW sc;
    ZeroMemory(&sc, sizeof(sc));
    sc.cbSize = sizeof(sc);
    sc.lpfnWndProc = SettingsProc;
    sc.hInstance = g->inst;
    sc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    sc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    sc.lpszClassName = L"SimpleAgentSettings";
    RegisterClassExW(&sc);

    int w = S(980), h = S(720);
    wchar_t *title = u8_to_wide(tr(T_APP_TITLE));
    HWND hwnd = CreateWindowExW(0, L"SimpleAgentMain", title, WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, w, h, NULL, NULL, g->inst,
                                NULL);
    free(title);
    if (!hwnd)
        return 1;
    g->main = hwnd;
    apply_icon();

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetTimer(hwnd, TIMER_TICK, 100, NULL);
    SetFocus(g->input);

    chat_sys(trf(T_WORKSPACE, g->workspace));
    if (g->cfg.api_key[0])
        chat_sys(trf(T_MODEL, g->cfg.model, g->cfg.base_url));
    else
        chat_sys(tr(T_NO_KEY));

    if (!g->cfg.api_key[0])
        PostMessageW(hwnd, WM_APP_OPEN_SETTINGS, 0, 0);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
