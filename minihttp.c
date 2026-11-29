/*
 * minihttp.c - tiny local HTTP server for Windows
 *
 * Serves the folder where minihttp.exe itself is located,
 * on http://127.0.0.1:5500/ (localhost only).
 *
 * Usage:
 *   minihttp.exe            -> port 5500, opens webcam.htm / webcam.html /
 *                              index.html in the browser if one exists in
 *                              the folder, else the folder top
 *   minihttp.exe 8080       -> use port 8080 instead
 *   minihttp.exe 5500 camera-viewer.html
 *                           -> port 5500, open that page in the browser
 *
 * Stop it by closing the window (or Ctrl+C).
 *
 * Build (MinGW):
 *   gcc -O2 -static -Wall -o minihttp.exe minihttp.c -lws2_32 -lshell32 -ladvapi32
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static wchar_t g_root[MAX_PATH];   /* folder containing the exe, no trailing '\\' */
static int     g_port = 5500;

/* ---------- small helpers ---------- */

static int send_all(SOCKET s, const char *buf, int len)
{
    int sent = 0;
    while (sent < len) {
        int n = send(s, buf + sent, len - sent, 0);
        if (n <= 0) return -1;
        sent += n;
    }
    return 0;
}

static void send_text(SOCKET s, int code, const char *reason,
                      const char *ctype, const char *body, int head_only)
{
    char header[512];
    int hlen = _snprintf(header, sizeof(header),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %d\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "\r\n",
        code, reason, ctype, (int)strlen(body));
    if (hlen < 0) hlen = (int)strlen(header);
    send_all(s, header, hlen);
    if (!head_only) send_all(s, body, (int)strlen(body));
}

static const char *mime_type(const wchar_t *path)
{
    const wchar_t *dot = wcsrchr(path, L'.');
    if (!dot) return "application/octet-stream";
    if (_wcsicmp(dot, L".htm") == 0 || _wcsicmp(dot, L".html") == 0) return "text/html; charset=utf-8";
    if (_wcsicmp(dot, L".css") == 0)  return "text/css";
    if (_wcsicmp(dot, L".js") == 0)   return "text/javascript";
    if (_wcsicmp(dot, L".json") == 0) return "application/json";
    if (_wcsicmp(dot, L".png") == 0)  return "image/png";
    if (_wcsicmp(dot, L".jpg") == 0 || _wcsicmp(dot, L".jpeg") == 0) return "image/jpeg";
    if (_wcsicmp(dot, L".gif") == 0)  return "image/gif";
    if (_wcsicmp(dot, L".svg") == 0)  return "image/svg+xml";
    if (_wcsicmp(dot, L".ico") == 0)  return "image/x-icon";
    if (_wcsicmp(dot, L".txt") == 0 || _wcsicmp(dot, L".bas") == 0 ||
        _wcsicmp(dot, L".md") == 0 || _wcsicmp(dot, L".c") == 0 ||
        _wcsicmp(dot, L".h") == 0)    return "text/plain; charset=utf-8";
    if (_wcsicmp(dot, L".mp4") == 0)  return "video/mp4";
    if (_wcsicmp(dot, L".mp3") == 0)  return "audio/mpeg";
    if (_wcsicmp(dot, L".wav") == 0)  return "audio/wav";
    if (_wcsicmp(dot, L".pdf") == 0)  return "application/pdf";
    if (_wcsicmp(dot, L".zip") == 0)  return "application/zip";
    return "application/octet-stream";
}

static int hex_val(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* percent-decode a URL path (UTF-8 bytes). Returns 0 on success. */
static int url_decode(const char *in, char *out, size_t out_size)
{
    size_t o = 0;
    for (size_t i = 0; in[i] != '\0'; i++) {
        if (o + 1 >= out_size) return -1;
        if (in[i] == '%' && hex_val(in[i + 1]) >= 0 && hex_val(in[i + 2]) >= 0) {
            out[o++] = (char)(hex_val(in[i + 1]) * 16 + hex_val(in[i + 2]));
            i += 2;
        } else {
            out[o++] = in[i];
        }
    }
    out[o] = '\0';
    return 0;
}

/* convert a UTF-8 byte string to wide chars (falls back to ANSI code page) */
static int utf8_to_wide(const char *in, wchar_t *out, int out_count)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in, -1, out, out_count);
    if (n == 0)
        n = MultiByteToWideChar(CP_ACP, 0, in, -1, out, out_count);
    return n;
}

static int wide_to_utf8(const wchar_t *in, char *out, int out_size)
{
    return WideCharToMultiByte(CP_UTF8, 0, in, -1, out, out_size, NULL, NULL);
}

static void html_escape(const char *in, char *out, size_t out_size)
{
    size_t o = 0;
    for (size_t i = 0; in[i] != '\0' && o + 7 < out_size; i++) {
        const char *rep = NULL;
        switch (in[i]) {
            case '&': rep = "&amp;";  break;
            case '<': rep = "&lt;";   break;
            case '>': rep = "&gt;";   break;
            case '"': rep = "&quot;"; break;
            default: break;
        }
        if (rep) {
            size_t l = strlen(rep);
            memcpy(out + o, rep, l);
            o += l;
        } else {
            out[o++] = in[i];
        }
    }
    out[o] = '\0';
}

static void url_encode(const char *in, char *out, size_t out_size)
{
    static const char hexd[] = "0123456789ABCDEF";
    size_t o = 0;
    for (size_t i = 0; in[i] != '\0' && o + 4 < out_size; i++) {
        unsigned char c = (unsigned char)in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out[o++] = (char)c;
        } else {
            out[o++] = '%';
            out[o++] = hexd[c >> 4];
            out[o++] = hexd[c & 15];
        }
    }
    out[o] = '\0';
}

/* ---------- responses ---------- */

static void serve_file(SOCKET s, const wchar_t *full_path, int head_only)
{
    FILE *fp = _wfopen(full_path, L"rb");
    if (!fp) {
        send_text(s, 404, "Not Found", "text/plain; charset=utf-8",
                  "404 Not Found\n", head_only);
        return;
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    char header[512];
    int hlen = _snprintf(header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %ld\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "\r\n",
        mime_type(full_path), size);
    if (hlen < 0) hlen = (int)strlen(header);
    send_all(s, header, hlen);

    if (!head_only) {
        char buf[16384];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
            if (send_all(s, buf, (int)n) < 0) break;
        }
    }
    fclose(fp);
}

static void serve_listing(SOCKET s, const wchar_t *dir_path,
                          const char *url_path, int head_only)
{
    wchar_t pattern[MAX_PATH];
    _snwprintf(pattern, MAX_PATH, L"%s\\*", dir_path);

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);

    /* build the page in memory (local folders are small) */
    size_t cap = 65536, len = 0;
    char *page = (char *)malloc(cap);
    if (!page) {
        send_text(s, 500, "Internal Server Error", "text/plain; charset=utf-8",
                  "500 Internal Server Error\n", head_only);
        return;
    }
    char esc_url[1024];
    html_escape(url_path, esc_url, sizeof(esc_url));
    len += _snprintf(page + len, cap - len,
        "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">"
        "<title>Index of %s</title></head><body>\n"
        "<h1>Index of %s</h1>\n<ul>\n",
        esc_url, esc_url);

    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0) continue;
            char name_utf8[MAX_PATH * 3];
            wide_to_utf8(fd.cFileName, name_utf8, sizeof(name_utf8));
            int is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (wcscmp(fd.cFileName, L"..") != 0 || strcmp(url_path, "/") != 0) {
                char enc[sizeof(name_utf8) * 3];
                char esc[sizeof(name_utf8) * 2];
                url_encode(name_utf8, enc, sizeof(enc));
                html_escape(name_utf8, esc, sizeof(esc));
                len += _snprintf(page + len, cap - len,
                    "<li><a href=\"%s%s\">%s%s</a></li>\n",
                    enc, is_dir ? "/" : "", esc, is_dir ? "/" : "");
            }
        } while (FindNextFileW(h, &fd) && len + 4096 < cap);
        FindClose(h);
    }
    len += _snprintf(page + len, cap - len, "</ul>\n</body></html>\n");

    char header[512];
    int hlen = _snprintf(header, sizeof(header),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html; charset=utf-8\r\n"
        "Content-Length: %d\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "\r\n",
        (int)len);
    if (hlen < 0) hlen = (int)strlen(header);
    send_all(s, header, hlen);
    if (!head_only) send_all(s, page, (int)len);
    free(page);
}

/* ---------- request handling ---------- */

static DWORD WINAPI handle_client(LPVOID param)
{
    SOCKET s = *(SOCKET *)param;
    free(param);

    char req[8192];
    int total = 0;
    /* read until the end of the request header */
    while (total < (int)sizeof(req) - 1) {
        int n = recv(s, req + total, (int)sizeof(req) - 1 - total, 0);
        if (n <= 0) { closesocket(s); return 0; }
        total += n;
        req[total] = '\0';
        if (strstr(req, "\r\n\r\n") != NULL) break;
    }

    char method[16] = {0};
    char raw_url[4096] = {0};
    if (sscanf(req, "%15s %4095s", method, raw_url) != 2) {
        closesocket(s);
        return 0;
    }
    int head_only = (strcmp(method, "HEAD") == 0);
    if (strcmp(method, "GET") != 0 && !head_only) {
        send_text(s, 405, "Method Not Allowed", "text/plain; charset=utf-8",
                  "405 Method Not Allowed\n", 0);
        closesocket(s);
        return 0;
    }

    /* strip query string */
    char *q = strchr(raw_url, '?');
    if (q) *q = '\0';

    char decoded[4096];
    if (url_decode(raw_url, decoded, sizeof(decoded)) != 0) {
        send_text(s, 400, "Bad Request", "text/plain; charset=utf-8",
                  "400 Bad Request\n", head_only);
        closesocket(s);
        return 0;
    }

    /* traversal check: reject any ".." path component */
    {
        char tmp[4096];
        strncpy(tmp, decoded, sizeof(tmp) - 1);
        tmp[sizeof(tmp) - 1] = '\0';
        for (char *p = tmp; *p; p++) if (*p == '\\') *p = '/';
        int bad = 0;
        char *tok = strtok(tmp, "/");
        while (tok) {
            if (strcmp(tok, "..") == 0) { bad = 1; break; }
            tok = strtok(NULL, "/");
        }
        if (bad) {
            send_text(s, 403, "Forbidden", "text/plain; charset=utf-8",
                      "403 Forbidden\n", head_only);
            closesocket(s);
            return 0;
        }
    }

    /* UTF-8 URL -> wide path under the root folder */
    wchar_t rel[MAX_PATH * 2];
    if (utf8_to_wide(decoded, rel, (int)(sizeof(rel) / sizeof(rel[0]))) == 0) {
        send_text(s, 400, "Bad Request", "text/plain; charset=utf-8",
                  "400 Bad Request\n", head_only);
        closesocket(s);
        return 0;
    }
    for (wchar_t *p = rel; *p; p++) if (*p == L'/') *p = L'\\';

    wchar_t full[MAX_PATH * 3];
    _snwprintf(full, sizeof(full) / sizeof(full[0]), L"%s%s", g_root, rel);

    printf("%s %s\n", method, decoded);
    fflush(stdout);

    DWORD attr = GetFileAttributesW(full);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        send_text(s, 404, "Not Found", "text/plain; charset=utf-8",
                  "404 Not Found\n", head_only);
    } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        /* directory: index file if present, otherwise a listing */
        static const wchar_t *indexes[] = { L"index.html", L"index.htm" };
        int served = 0;
        for (int i = 0; i < 2 && !served; i++) {
            wchar_t idx[MAX_PATH * 3];
            _snwprintf(idx, sizeof(idx) / sizeof(idx[0]), L"%s\\%s", full, indexes[i]);
            if (GetFileAttributesW(idx) != INVALID_FILE_ATTRIBUTES) {
                serve_file(s, idx, head_only);
                served = 1;
            }
        }
        if (!served) serve_listing(s, full, decoded, head_only);
    } else {
        serve_file(s, full, head_only);
    }

    closesocket(s);
    return 0;
}

/* ---------- browser launching (Chrome preferred) ---------- */

static int file_exists_w(const wchar_t *p)
{
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static int chrome_from_registry(HKEY root, REGSAM extra, wchar_t *out, int out_count)
{
    HKEY key;
    if (RegOpenKeyExW(root,
            L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe",
            0, KEY_READ | extra, &key) != ERROR_SUCCESS)
        return 0;
    DWORD type = 0;
    DWORD bytes = (DWORD)(out_count * (int)sizeof(wchar_t));
    LONG r = RegQueryValueExW(key, NULL, NULL, &type, (LPBYTE)out, &bytes);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return 0;
    out[out_count - 1] = L'\0';
    if (type == REG_EXPAND_SZ) {
        wchar_t exp[MAX_PATH * 2];
        if (ExpandEnvironmentStringsW(out, exp, MAX_PATH * 2) > 0) {
            wcsncpy(out, exp, out_count - 1);
            out[out_count - 1] = L'\0';
        }
    }
    return file_exists_w(out);
}

/* Find chrome.exe: registry App Paths first, then standard install folders. */
static int find_chrome(wchar_t *out, int out_count)
{
    if (chrome_from_registry(HKEY_CURRENT_USER, 0, out, out_count)) return 1;
    if (chrome_from_registry(HKEY_LOCAL_MACHINE, 0, out, out_count)) return 1;
    if (chrome_from_registry(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, out, out_count)) return 1;

    static const wchar_t *envs[] = { L"ProgramFiles", L"ProgramFiles(x86)", L"LocalAppData" };
    for (int i = 0; i < 3; i++) {
        wchar_t base[MAX_PATH];
        if (GetEnvironmentVariableW(envs[i], base, MAX_PATH) == 0) continue;
        _snwprintf(out, out_count, L"%s\\Google\\Chrome\\Application\\chrome.exe", base);
        out[out_count - 1] = L'\0';
        if (file_exists_w(out)) return 1;
    }
    return 0;
}

/* Open the URL in Chrome when installed, otherwise in the default browser. */
static void open_browser(const char *url)
{
    wchar_t chrome[MAX_PATH * 2];
    if (find_chrome(chrome, (int)(sizeof(chrome) / sizeof(chrome[0])))) {
        wchar_t url_w[600];
        if (MultiByteToWideChar(CP_ACP, 0, url, -1, url_w,
                                (int)(sizeof(url_w) / sizeof(url_w[0]))) > 0) {
            char chrome_utf8[MAX_PATH * 3];
            wide_to_utf8(chrome, chrome_utf8, sizeof(chrome_utf8));
            printf("Opening in Chrome:\n  %s\n  -> %s\n\n", chrome_utf8, url);
            fflush(stdout);
            ShellExecuteW(NULL, L"open", chrome, url_w, NULL, SW_SHOWNORMAL);
            return;
        }
    }
    printf("Opening in the default browser:\n  -> %s\n\n", url);
    fflush(stdout);
    ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL);
}

int main(int argc, char *argv[])
{
    /* root folder = the folder containing this exe */
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    wchar_t *slash = wcsrchr(exe_path, L'\\');
    if (slash) *slash = L'\0';
    wcsncpy(g_root, exe_path, MAX_PATH - 1);
    g_root[MAX_PATH - 1] = L'\0';

    char open_page[256] = "";
    if (argc >= 2) g_port = atoi(argv[1]);
    if (g_port <= 0 || g_port > 65535) g_port = 5500;
    if (argc >= 3) {
        strncpy(open_page, argv[2], sizeof(open_page) - 1);
        open_page[sizeof(open_page) - 1] = '\0';
    }

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        printf("WSAStartup failed\n");
        return 1;
    }

    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) {
        printf("socket() failed\n");
        return 1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)g_port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   /* 127.0.0.1 only */

    if (bind(listener, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR) {
        printf("ERROR: port %d is already in use.\n", g_port);
        printf("Another server (or another minihttp) may be running.\n");
        printf("Close it, or start with a different port, e.g. minihttp.exe 5501\n");
        closesocket(listener);
        WSACleanup();
        printf("\nPress Enter to exit...");
        getchar();
        return 1;
    }
    if (listen(listener, 16) == SOCKET_ERROR) {
        printf("listen() failed\n");
        closesocket(listener);
        WSACleanup();
        return 1;
    }

    char root_utf8[MAX_PATH * 3];
    wide_to_utf8(g_root, root_utf8, sizeof(root_utf8));
    printf("minihttp - serving folder:\n  %s\n", root_utf8);
    printf("Open in your browser:\n  http://127.0.0.1:%d/\n", g_port);
    printf("Close this window to stop the server.\n\n");
    fflush(stdout);

    /* open the browser: the requested page, else webcam.htm, else the top */
    {
        char url[600];
        if (open_page[0] != '\0') {
            _snprintf(url, sizeof(url), "http://127.0.0.1:%d/%s", g_port, open_page);
        } else {
            /* open the first page that exists in the folder */
            static const wchar_t *cand_w[] = { L"webcam.htm", L"webcam.html",
                                               L"index.html", L"index.htm" };
            static const char *cand_a[] = { "webcam.htm", "webcam.html",
                                            "index.html", "index.htm" };
            int found = -1;
            for (int i = 0; i < 4; i++) {
                wchar_t wc[MAX_PATH * 3];
                _snwprintf(wc, sizeof(wc) / sizeof(wc[0]), L"%s\\%s", g_root, cand_w[i]);
                if (GetFileAttributesW(wc) != INVALID_FILE_ATTRIBUTES) { found = i; break; }
            }
            if (found >= 0) {
                _snprintf(url, sizeof(url), "http://127.0.0.1:%d/%s", g_port, cand_a[found]);
            } else {
                _snprintf(url, sizeof(url), "http://127.0.0.1:%d/", g_port);
            }
        }
        url[sizeof(url) - 1] = '\0';
        open_browser(url);
    }

    for (;;) {
        SOCKET client = accept(listener, NULL, NULL);
        if (client == INVALID_SOCKET) continue;
        SOCKET *slot = (SOCKET *)malloc(sizeof(SOCKET));
        if (!slot) { closesocket(client); continue; }
        *slot = client;
        HANDLE th = CreateThread(NULL, 0, handle_client, slot, 0, NULL);
        if (th) CloseHandle(th);
        else { closesocket(client); free(slot); }
    }
    /* not reached */
    closesocket(listener);
    WSACleanup();
    return 0;
}
