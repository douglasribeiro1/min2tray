/*
 * Min2Tray - minimiza qualquer janela do Windows para a bandeja (system tray).
 *
 *   Ctrl+Alt+Z  -> envia a janela ativa para a bandeja      (padrao, configuravel)
 *   Ctrl+Alt+X  -> restaura todas as janelas escondidas      (padrao, configuravel)
 *   Menu -> "Configurar atalhos..." permite trocar os atalhos (salvos no registro)
 *   1 clique no icone do Min2Tray -> envia para a bandeja a ultima janela ativa
 *   1 clique no icone de uma janela escondida -> restaura essa janela
 *   Botao direito no icone do Min2Tray -> menu (lista, iniciar com Windows, sair)
 *
 * Arquivo unico, sem dependencias, portatil. Compile:
 *   x86_64-w64-mingw32-gcc -Os -s -mwindows -municode min2tray.c -o Min2Tray.exe -lshell32 -luser32 -ladvapi32 -lcomctl32 -lgdi32
 */
#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>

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
#define CMD_HOTKEYS     105
#define ID_HK1          201
#define ID_HK2          202
#define CMD_WIN_BASE    1000

static const wchar_t *APP = L"Min2Tray";
static const wchar_t *RUNKEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t *CFGKEY = L"Software\\Min2Tray";

/* Atalho no formato do controle de hotkey: (HOTKEYF_* << 8) | tecla virtual */
#define HK_DEF_HIDE    ((WORD)(((HOTKEYF_CONTROL | HOTKEYF_ALT) << 8) | 'Z'))
#define HK_DEF_RESTORE ((WORD)(((HOTKEYF_CONTROL | HOTKEYF_ALT) << 8) | 'X'))
static WORD g_hkHide = HK_DEF_HIDE, g_hkRestore = HK_DEF_RESTORE;
static BOOL g_okHide, g_okRestore;
static HWND g_dlg;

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

static DWORD cfg_get(const wchar_t *name, DWORD def) {
    HKEY k; DWORD v = def, sz = sizeof(v), t;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, CFGKEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, name, NULL, &t, (BYTE *)&v, &sz) != ERROR_SUCCESS || t != REG_DWORD) v = def;
        RegCloseKey(k);
    }
    return v;
}
static void cfg_set(const wchar_t *name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, CFGKEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    RegSetValueExW(k, name, 0, REG_DWORD, (BYTE *)&v, sizeof(v));
    RegCloseKey(k);
}

static void hk_text(WORD hk, wchar_t *out, int n) {
    BYTE vk = LOBYTE(hk), f = HIBYTE(hk);
    out[0] = 0;
    if (!vk) { lstrcpynW(out, L"(nenhum)", n); return; }
    if (f & HOTKEYF_CONTROL) lstrcatW(out, L"Ctrl+");
    if (f & HOTKEYF_ALT) lstrcatW(out, L"Alt+");
    if (f & HOTKEYF_SHIFT) lstrcatW(out, L"Shift+");
    wchar_t key[48] = L"";
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (f & HOTKEYF_EXT) sc |= 0x100;
    if (!GetKeyNameTextW((LONG)(sc << 16), key, 48)) wsprintfW(key, L"VK%02X", vk);
    if (lstrlenW(out) + lstrlenW(key) < n) lstrcatW(out, key);
}

static BOOL hk_register(int id, WORD hk) {
    BYTE vk = LOBYTE(hk), f = HIBYTE(hk);
    if (!vk) return FALSE;
    UINT mods = MOD_NOREPEAT;
    if (f & HOTKEYF_CONTROL) mods |= MOD_CONTROL;
    if (f & HOTKEYF_ALT) mods |= MOD_ALT;
    if (f & HOTKEYF_SHIFT) mods |= MOD_SHIFT;
    return RegisterHotKey(g_main, id, mods, vk);
}
static void hk_apply(void) {
    UnregisterHotKey(g_main, HK_HIDE);
    UnregisterHotKey(g_main, HK_RESTORE);
    g_okHide = hk_register(HK_HIDE, g_hkHide);
    g_okRestore = hk_register(HK_RESTORE, g_hkRestore);
}

/* ---- janela "Configurar atalhos" ---- */
static LRESULT CALLBACK DlgProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            WORD a = (WORD)SendDlgItemMessageW(w, ID_HK1, HKM_GETHOTKEY, 0, 0);
            WORD b = (WORD)SendDlgItemMessageW(w, ID_HK2, HKM_GETHOTKEY, 0, 0);
            if (!LOBYTE(a) || !LOBYTE(b) || !HIBYTE(a) || !HIBYTE(b)) {
                MessageBoxW(w, L"Defina os dois atalhos usando pelo menos um modificador (Ctrl, Alt ou Shift).",
                            APP, MB_ICONWARNING);
                return 0;
            }
            if (a == b) { MessageBoxW(w, L"Os dois atalhos precisam ser diferentes.", APP, MB_ICONWARNING); return 0; }
            WORD oa = g_hkHide, ob = g_hkRestore;
            g_hkHide = a; g_hkRestore = b;
            hk_apply();
            if (!g_okHide || !g_okRestore) {
                wchar_t t[64], msgbuf[256];
                hk_text(!g_okHide ? a : b, t, 64);
                wsprintfW(msgbuf, L"O atalho %s ja esta em uso por outro programa.\nEscolha outra combinacao.", t);
                MessageBoxW(w, msgbuf, APP, MB_ICONWARNING);
                g_hkHide = oa; g_hkRestore = ob;
                hk_apply();
                return 0;
            }
            cfg_set(L"HotkeyHide", a);
            cfg_set(L"HotkeyRestore", b);
            DestroyWindow(w);
        } else if (LOWORD(wp) == IDCANCEL) DestroyWindow(w);
        else if (LOWORD(wp) == 3) { /* Padrao */
            SendDlgItemMessageW(w, ID_HK1, HKM_SETHOTKEY, HK_DEF_HIDE, 0);
            SendDlgItemMessageW(w, ID_HK2, HKM_SETHOTKEY, HK_DEF_RESTORE, 0);
        }
        return 0;
    case WM_CLOSE: DestroyWindow(w); return 0;
    case WM_DESTROY: g_dlg = NULL; return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static HWND mk(const wchar_t *cls, const wchar_t *txt, DWORD st, int x, int y, int cx, int cy, HWND p, int id, HFONT f) {
    HWND h = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | st, x, y, cx, cy, p, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(NULL), NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
    return h;
}

static void show_hotkey_dialog(void) {
    if (g_dlg) { SetForegroundWindow(g_dlg); return; }
    static BOOL reg;
    if (!reg) {
        INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_HOTKEY_CLASS };
        InitCommonControlsEx(&ic);
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = DlgProc; wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"Min2TrayHotkeys"; wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.hIcon = g_appIcon;
        RegisterClassW(&wc);
        reg = TRUE;
    }
    NONCLIENTMETRICSW nm = { sizeof(nm) };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(nm), &nm, 0);
    static HFONT font;
    if (!font) font = CreateFontIndirectW(&nm.lfMessageFont);

    RECT rc = { 0, 0, 380, 190 };
    DWORD st = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    AdjustWindowRectEx(&rc, st, FALSE, WS_EX_DLGMODALFRAME | WS_EX_TOPMOST);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - W) / 2, sy = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
    g_dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"Min2TrayHotkeys", L"Min2Tray - Configurar atalhos",
                            st, sx, sy, W, H, NULL, NULL, GetModuleHandleW(NULL), NULL);
    mk(L"STATIC", L"Clique na caixa e pressione a nova combinacao de teclas.", 0, 12, 10, 356, 20, g_dlg, -1, font);
    mk(L"STATIC", L"Enviar janela ativa para a bandeja:", 0, 12, 42, 200, 20, g_dlg, -1, font);
    HWND h1 = mk(HOTKEY_CLASSW, L"", WS_BORDER | WS_TABSTOP, 215, 40, 153, 22, g_dlg, ID_HK1, font);
    mk(L"STATIC", L"Restaurar todas as janelas:", 0, 12, 76, 200, 20, g_dlg, -1, font);
    HWND h2 = mk(HOTKEY_CLASSW, L"", WS_BORDER | WS_TABSTOP, 215, 74, 153, 22, g_dlg, ID_HK2, font);
    mk(L"STATIC", L"Dica: Ctrl+Shift+Z, Ctrl+Alt+M, Alt+Shift+F12...", 0, 12, 108, 356, 20, g_dlg, -1, font);
    mk(L"BUTTON", L"Padrao", WS_TABSTOP, 12, 150, 80, 28, g_dlg, 3, font);
    mk(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 196, 150, 80, 28, g_dlg, IDOK, font);
    mk(L"BUTTON", L"Cancelar", WS_TABSTOP, 288, 150, 80, 28, g_dlg, IDCANCEL, font);
    /* exige pelo menos um modificador; sem modificador vira Ctrl+Alt */
    SendMessageW(h1, HKM_SETRULES, HKCOMB_NONE, MAKELPARAM(HOTKEYF_CONTROL | HOTKEYF_ALT, 0));
    SendMessageW(h2, HKM_SETRULES, HKCOMB_NONE, MAKELPARAM(HOTKEYF_CONTROL | HOTKEYF_ALT, 0));
    SendMessageW(h1, HKM_SETHOTKEY, g_hkHide, 0);
    SendMessageW(h2, HKM_SETHOTKEY, g_hkRestore, 0);
    ShowWindow(g_dlg, SW_SHOW);
    SetForegroundWindow(g_dlg);
    SetFocus(h1);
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
    wchar_t hk[64];
    hk_text(g_hkRestore, hk, 64);
    wsprintfW(buf, L"Restaurar todas\t%s", g_okRestore ? hk : L"(atalho inativo)");
    AppendMenuW(m, MF_STRING | (g_count ? 0 : MF_GRAYED), CMD_RESTORE_ALL, buf);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_HOTKEYS, L"Configurar atalhos...");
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
        else if (c == CMD_HOTKEYS) show_hotkey_dialog();
        else if (c == CMD_ABOUT) {
            wchar_t a[64], b[64], t[640];
            hk_text(g_hkHide, a, 64); hk_text(g_hkRestore, b, 64);
            wsprintfW(t,
                L"Min2Tray - minimiza janelas para a bandeja\n\n"
                L"%s  - envia a janela ativa para a bandeja%s\n"
                L"%s  - restaura todas as janelas%s\n"
                L"Clique no icone do Min2Tray - envia a ultima janela ativa\n"
                L"Clique no icone de uma janela - restaura a janela\n\n"
                L"Para trocar os atalhos: botao direito > Configurar atalhos...\n"
                L"Ao sair, todas as janelas escondidas sao restauradas.",
                a, g_okHide ? L"" : L" (EM USO por outro programa)",
                b, g_okRestore ? L"" : L" (EM USO por outro programa)");
            MessageBoxW(NULL, t, APP, MB_ICONINFORMATION);
        }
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
    g_appIcon = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!g_appIcon) g_appIcon = LoadIconW(NULL, IDI_APPLICATION);

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.lpszClassName = L"Min2TrayWnd";
    RegisterClassW(&wc);
    g_main = CreateWindowW(wc.lpszClassName, APP, 0, 0, 0, 0, 0, NULL, NULL, hi, NULL);

    add_icon(MAIN_ID, g_appIcon, L"Min2Tray - clique: enviar janela para bandeja");
    g_hkHide = (WORD)cfg_get(L"HotkeyHide", HK_DEF_HIDE);
    g_hkRestore = (WORD)cfg_get(L"HotkeyRestore", HK_DEF_RESTORE);
    hk_apply();
    if (!g_okHide || !g_okRestore) {
        wchar_t t[64], msgbuf[320];
        hk_text(!g_okHide ? g_hkHide : g_hkRestore, t, 64);
        wsprintfW(msgbuf, L"O atalho %s ja esta em uso por outro programa.\n\n"
                          L"Deseja escolher outro atalho agora?\n"
                          L"(Depois tambem da pelo botao direito no icone > Configurar atalhos...)", t);
        if (MessageBoxW(NULL, msgbuf, APP, MB_ICONWARNING | MB_YESNO) == IDYES) show_hotkey_dialog();
    }
    HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                         on_foreground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetTimer(g_main, 1, 3000, NULL);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (g_dlg && IsDialogMessageW(g_dlg, &m)) continue;
        TranslateMessage(&m); DispatchMessageW(&m);
    }
    if (hook) UnhookWinEvent(hook);
    ReleaseMutex(mtx);
    return 0;
}
