#include "http.h"

#include <stdint.h>
#include <stdlib.h>
#include <windows.h>
#include <winhttp.h>

#include "util.h"

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

static char *http_error_text(const char *url, const char *stage, DWORD code)
{
    char *detail = win32_error_text(code);
    StrBuf b;
    sb_init(&b);
    sb_printf(&b, "%s %s failed: %s", stage, url, detail);
    free(detail);
    return sb_take(&b);
}

int http_post_json(const char *url, const char *api_key, const char *body,
                   size_t body_len, int timeout_sec, char **resp,
                   size_t *resp_len, int *status, char **err)
{
    *resp = NULL;
    *resp_len = 0;
    *status = 0;
    *err = NULL;

    wchar_t *wurl = u8_to_wide(url);
    URL_COMPONENTS uc;
    ZeroMemory(&uc, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;

    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "invalid URL: %s", url);
        *err = sb_take(&b);
        free(wurl);
        return -1;
    }

    int secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
    wchar_t *host = xmalloc(((size_t)uc.dwHostNameLength + 1) * sizeof(wchar_t));
    memcpy(host, uc.lpszHostName, (size_t)uc.dwHostNameLength * sizeof(wchar_t));
    host[uc.dwHostNameLength] = L'\0';

    StrBuf path;
    sb_init(&path);
    if (uc.dwUrlPathLength > 0)
        sb_add(&path, uc.lpszUrlPath, (size_t)uc.dwUrlPathLength * sizeof(wchar_t));
    else
        sb_add(&path, L"/", sizeof(wchar_t));
    if (uc.dwExtraInfoLength > 0)
        sb_add(&path, uc.lpszExtraInfo, (size_t)uc.dwExtraInfoLength * sizeof(wchar_t));
    sb_add(&path, L"", sizeof(wchar_t)); /* NUL terminator */

    HINTERNET session = NULL, connect = NULL, request = NULL;
    int rc = -1;
    DWORD code = 0;

    session = WinHttpOpen(L"simple-agent-c/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        code = GetLastError();
        *err = http_error_text(url, "open session for", code);
        goto done;
    }

    int t_ms = timeout_sec > 0 ? timeout_sec : 300;
    if (t_ms > 3600)
        t_ms = 3600;
    t_ms *= 1000;
    WinHttpSetTimeouts(session, t_ms, t_ms, t_ms, t_ms);

    connect = WinHttpConnect(session, host, uc.nPort, 0);
    if (!connect) {
        code = GetLastError();
        *err = http_error_text(url, "cannot reach", code);
        goto done;
    }

    request = WinHttpOpenRequest(connect, L"POST", (LPCWSTR)path.data, NULL,
                                 WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        code = GetLastError();
        *err = http_error_text(url, "cannot create request for", code);
        goto done;
    }

    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect,
                     sizeof(redirect));

    StrBuf headers;
    sb_init(&headers);
    sb_puts(&headers, "Content-Type: application/json\r\n");
    sb_puts(&headers, "Accept: application/json\r\n");
    sb_printf(&headers, "Authorization: Bearer %s\r\n", api_key ? api_key : "");

    wchar_t *wheaders = u8_to_wide(sb_cstr(&headers));
    BOOL ok = WinHttpSendRequest(request, wheaders, (DWORD)-1L,
                                 (LPVOID)(uintptr_t)body, (DWORD)body_len,
                                 (DWORD)body_len, 0);
    free(wheaders);
    sb_free(&headers);
    if (!ok) {
        code = GetLastError();
        *err = http_error_text(url, "cannot reach", code);
        goto done;
    }

    if (!WinHttpReceiveResponse(request, NULL)) {
        code = GetLastError();
        *err = http_error_text(url, "no response from", code);
        goto done;
    }

    DWORD status_code = 0, slen = sizeof(status_code);
    if (!WinHttpQueryHeaders(request,
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &slen,
                             WINHTTP_NO_HEADER_INDEX)) {
        code = GetLastError();
        *err = http_error_text(url, "cannot read status from", code);
        goto done;
    }
    *status = (int)status_code;

    StrBuf out;
    sb_init(&out);
    char chunk[16384];
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request, chunk, sizeof(chunk), &got)) {
            code = GetLastError();
            *err = http_error_text(url, "cannot read body from", code);
            sb_free(&out);
            goto done;
        }
        if (got == 0)
            break;
        sb_add(&out, chunk, got);
        if (out.len > 32u * 1024u * 1024u) { /* sanity cap */
            sb_puts(&out, "\n[response too large, truncated]");
            break;
        }
    }
    *resp_len = out.len;
    *resp = sb_take(&out);
    rc = 0;

done:
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    if (session)
        WinHttpCloseHandle(session);
    if (rc != 0 && !*err) {
        if (code == 0)
            code = GetLastError();
        *err = http_error_text(url, "request to", code);
    }
    sb_free(&path);
    free(host);
    free(wurl);
    return rc;
}
