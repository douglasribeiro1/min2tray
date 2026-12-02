/*
 * Min2Tray - minimiza qualquer janela do Windows para a bandeja (system tray).
 *
 *   Ctrl+Alt+Z  -> envia a janela ativa para a bandeja
 *   Ctrl+Alt+X  -> restaura todas as janelas escondidas
 *   1 clique no icone do Min2Tray -> envia para a bandeja a ultima janela ativa
 *   1 clique no icone de uma janela escondida -> restaura essa janela
 *   Botao direito no icone do Min2Tray -> menu (lista, iniciar com Windows, sair)
 *
 * Arquivo unico, sem dependencias, portatil. Compile:
 *   x86_64-w64-mingw32-gcc -Os -s -mwindows -municode min2tray.c -o Min2Tray.exe -lshell32 -luser32 -ladvapi32
 */
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#define WM_TRAY       (WM_APP + 1)
#define MAIN_ID       1
#define HK_HIDE       1
#define HK_RESTORE    2
#define MAX_HIDDEN    64
#define CMD_RESTORE_ALL 100
#define CMD_AUTOSTART   101
#define CMD_ABOUT       102
#define CMD_EXIT        103
#define CMD_HIDE_LAST   104
#define CMD_WIN_BASE    1000

static const wchar_t *APP = L"Min2Tray";
static const wchar_t *RUNKEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

typedef struct { HWND hwnd; HICON icon; UINT id; } Hidden;
static Hidden g_hidden[MAX_HIDDEN];
static int g_count;
static UINT g_nextId = 100;
static HWND g_main, g_last;
static HICON g_appIcon;
static UINT WM_TASKBARCREATED;

static void add_icon(UINT id, HICON icon, const wchar_t *tip) {
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = g_main; n.uID = id;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = icon;
    lstrcpynW(n.szTip, tip, ARRAYSIZE(n.szTip));
    Shell_NotifyIconW(NIM_ADD, &n);
}
static void del_icon(UINT id) {
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = g_main; n.uID = id;
    Shell_NotifyIconW(NIM_DELETE, &n);
}

static HICON window_icon(HWND w) {
    DWORD_PTR r = 0;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 200, &r) && r) return (HICON)r;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG, 200, &r) && r) return (HICON)r;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 200, &r) && r) return (HICON)r;
    HICON h = (HICON)GetClassLongPtrW(w, GCLP_HICONSM);
    if (!h) h = (HICON)GetClassLongPtrW(w, GCLP_HICON);
    return h ? h : g_appIcon;
}

static BOOL is_eligible(HWND w) {
    if (!w || !IsWindow(w) || w == g_main) return FALSE;
    w = GetAncestor(w, GA_ROOTOWNER);
    if (!IsWindowVisible(w)) return FALSE;
    wchar_t cls[64];
    GetClassNameW(w, cls, 64);
    if (!lstrcmpW(cls, L"Shell_TrayWnd") || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd") ||
        !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW") ||
        !lstrcmpW(cls, L"NotifyIconOverflowWindow") || !lstrcmpW(cls, L"TopLevelWindowForOverflowXamlIsland") ||
        !lstrcmpW(cls, L"Windows.UI.Core.CoreWindow") || !lstrcmpW(cls, L"XamlExplorerHostIslandWindow"))
        return FALSE;
    return TRUE;
}

static void hide_window(HWND w) {
    if (!is_eligible(w)) return;
    w = GetAncestor(w, GA_ROOTOWNER);
    for (int i = 0; i < g_count; i++) if (g_hidden[i].hwnd == w) return;
    if (g_count >= MAX_HIDDEN) return;
    wchar_t title[128];
    if (!GetWindowTextW(w, title, 128)) lstrcpyW(title, L"(sem titulo)");
    Hidden *h = &g_hidden[g_count++];
    h->hwnd = w; h->icon = window_icon(w); h->id = g_nextId++;
    ShowWindow(w, SW_HIDE);
    add_icon(h->id, h->icon, title);
    if (g_last == w) g_last = NULL;
}

static void restore_index(int i) {
    HWND w = g_hidden[i].hwnd;
    del_icon(g_hidden[i].id);
    g_hidden[i] = g_hidden[--g_count];
    if (IsWindow(w)) {
        ShowWindow(w, SW_SHOW);
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
    }
}
static void restore_all(void) { while (g_count) restore_index(g_count - 1); }

static BOOL autostart_enabled(void) {
    HKEY k; BOOL on = FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        on = RegQueryValueExW(k, APP, NULL, NULL, NULL, NULL) == ERROR_SUCCESS;
        RegCloseKey(k);
    }
    return on;
}
static void set_autostart(BOOL on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t path[MAX_PATH], val[MAX_PATH + 4];
        GetModuleFileNameW(NULL, path, MAX_PATH);
        wsprintfW(val, L"\"%s\"", path);
        RegSetValueExW(k, APP, 0, REG_SZ, (BYTE *)val, (lstrlenW(val) + 1) * sizeof(wchar_t));
    } else RegDeleteValueW(k, APP);
    RegCloseKey(k);
}

static void show_menu(void) {
    HMENU m = CreatePopupMenu();
    wchar_t buf[160], title[128];
    if (g_last && IsWindow(g_last) && GetWindowTextW(g_last, title, 60)) {
        wsprintfW(buf, L"Enviar para bandeja: %s", title);
        AppendMenuW(m, MF_STRING, CMD_HIDE_LAST, buf);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    for (int i = 0; i < g_count; i++) {
        if (!GetWindowTextW(g_hidden[i].hwnd, title, 60)) lstrcpyW(title, L"(sem titulo)");
        wsprintfW(buf, L"Restaurar: %s", title);
        AppendMenuW(m, MF_STRING, CMD_WIN_BASE + i, buf);
    }
    AppendMenuW(m, MF_STRING | (g_count ? 0 : MF_GRAYED), CMD_RESTORE_ALL, L"Restaurar todas\tCtrl+Alt+X");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (autostart_enabled() ? MF_CHECKED : 0), CMD_AUTOSTART, L"Iniciar com o Windows");
    AppendMenuW(m, MF_STRING, CMD_ABOUT, L"Atalhos / Sobre");
    AppendMenuW(m, MF_STRING, CMD_EXIT, L"Sair");
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_main);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, g_main, NULL);
    PostMessageW(g_main, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static void CALLBACK on_foreground(HWINEVENTHOOK h, DWORD ev, HWND w, LONG o, LONG c, DWORD t, DWORD ms) {
    (void)h; (void)ev; (void)o; (void)c; (void)t; (void)ms;
    if (is_eligible(w)) g_last = GetAncestor(w, GA_ROOTOWNER);
}

static void cleanup_dead(void) {
    for (int i = g_count - 1; i >= 0; i--)
        if (!IsWindow(g_hidden[i].hwnd)) { del_icon(g_hidden[i].id); g_hidden[i] = g_hidden[--g_count]; }
}

static LRESULT CALLBACK WndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TASKBARCREATED) {
        add_icon(MAIN_ID, g_appIcon, L"Min2Tray - clique: enviar janela para bandeja");
        for (int i = 0; i < g_count; i++) add_icon(g_hidden[i].id, g_hidden[i].icon, L"Min2Tray");
        return 0;
    }
    switch (msg) {
    case WM_HOTKEY:
        if (wp == HK_HIDE) hide_window(GetForegroundWindow());
        else if (wp == HK_RESTORE) restore_all();
        return 0;
    case WM_TIMER: cleanup_dead(); return 0;
    case WM_TRAY: {
        UINT id = (UINT)wp, ev = LOWORD(lp);
        if (id == MAIN_ID) {
            if (ev == WM_LBUTTONUP) { if (g_last && IsWindow(g_last)) hide_window(g_last); }
            else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) show_menu();
        } else if (ev == WM_LBUTTONUP || ev == WM_RBUTTONUP) {
            for (int i = 0; i < g_count; i++) if (g_hidden[i].id == id) { restore_index(i); break; }
        }
        return 0;
    }
    case WM_COMMAND: {
        UINT c = LOWORD(wp);
        if (c == CMD_RESTORE_ALL) restore_all();
        else if (c == CMD_HIDE_LAST) hide_window(g_last);
        else if (c == CMD_AUTOSTART) set_autostart(!autostart_enabled());
        else if (c == CMD_ABOUT)
            MessageBoxW(NULL,
                L"Min2Tray - minimiza janelas para a bandeja\n\n"
                L"Ctrl+Alt+Z  - envia a janela ativa para a bandeja\n"
                L"Ctrl+Alt+X  - restaura todas as janelas\n"
                L"Clique no icone do Min2Tray - envia a ultima janela ativa\n"
                L"Clique no icone de uma janela - restaura a janela\n\n"
                L"Ao sair, todas as janelas escondidas sao restauradas.",
                APP, MB_ICONINFORMATION);
        else if (c == CMD_EXIT) DestroyWindow(w);
        else if (c >= CMD_WIN_BASE && c < CMD_WIN_BASE + (UINT)g_count) restore_index(c - CMD_WIN_BASE);
        return 0;
    }
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION: if (wp) restore_all(); return 0;
    case WM_DESTROY:
        restore_all();
        del_icon(MAIN_ID);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show) {
    (void)hp; (void)cmd; (void)show;
    HANDLE mtx = CreateMutexW(NULL, TRUE, L"Local\\Min2Tray_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(NULL, L"Min2Tray ja esta em execucao (veja a bandeja).", APP, MB_ICONINFORMATION);
        return 0;
    }
    WM_TASKBARCREATED = RegisterWindowMessageW(L"TaskbarCreated");
    g_appIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    if (!g_appIcon) g_appIcon = LoadIconW(NULL, IDI_APPLICATION);

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.lpszClassName = L"Min2TrayWnd";
    RegisterClassW(&wc);
    g_main = CreateWindowW(wc.lpszClassName, APP, 0, 0, 0, 0, 0, NULL, NULL, hi, NULL);

    add_icon(MAIN_ID, g_appIcon, L"Min2Tray - clique: enviar janela para bandeja");
    BOOL ok1 = RegisterHotKey(g_main, HK_HIDE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'Z');
    BOOL ok2 = RegisterHotKey(g_main, HK_RESTORE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'X');
    if (!ok1 || !ok2)
        MessageBoxW(NULL, L"Algum atalho (Ctrl+Alt+Z / Ctrl+Alt+X) ja esta em uso por outro programa.\n"
                          L"O clique no icone da bandeja continua funcionando.", APP, MB_ICONWARNING);
    HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                         on_foreground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetTimer(g_main, 1, 3000, NULL);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    if (hook) UnhookWinEvent(hook);
    ReleaseMutex(mtx);
    return 0;
}
