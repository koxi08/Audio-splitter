// EarSplit - send each app's sound to the left ear, right ear, or both.
// Native Win32, uses the Windows per-app audio session API (IChannelAudioVolume).
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <math.h>

// ---- GUIDs (defined here so we don't depend on import libs) ----
static const CLSID CLSID_MMDevEnum = {0xBCDE0395,0xE52F,0x467C,{0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E}};
static const IID IID_MMDevEnum     = {0xA95664D2,0x9614,0x4F35,{0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6}};
static const IID IID_SessMgr2      = {0x77AA99A0,0x1BD6,0x484F,{0x8B,0xC7,0x2C,0x65,0x4C,0x9A,0x9B,0x6F}};
static const IID IID_SessCtl2      = {0xBFB7FF88,0x7239,0x4FC9,{0x8F,0xA2,0x07,0xC9,0x50,0xBE,0x9C,0x6D}};
static const IID IID_ChanVol       = {0x1C158861,0xB533,0x4B30,{0xB1,0xCF,0xE8,0x53,0xE5,0x1C,0x59,0xB8}};

enum Ear { EAR_BOTH = 0, EAR_LEFT = 1, EAR_RIGHT = 2 };
static const wchar_t* EarName(int e) { return e == EAR_LEFT ? L"Left ear" : e == EAR_RIGHT ? L"Right ear" : L"Both ears"; }

#define IDC_LIST   101
#define IDC_LEFT   102
#define IDC_BOTH   103
#define IDC_RIGHT  104
#define IDC_SWAP   105
#define IDC_HINT   106
#define IDC_FORGET 107
#define IDM_OPEN   201
#define IDM_STARTUP 202
#define IDM_EXIT   203
#define WM_TRAY    (WM_APP + 1)
#define TIMER_ID   1

static HINSTANCE g_inst;
static HWND g_wnd, g_list, g_hint;
static HFONT g_font;
static NOTIFYICONDATAW g_nid = {};
static std::wstring g_ini;
static std::map<std::wstring, int> g_prefs;      // exe (lowercase) -> Ear
static std::map<std::wstring, std::wstring> g_display; // exe lowercase -> nice name
static std::vector<std::wstring> g_rows;         // exe keys shown in the list
static bool g_trayTipShown = false;

// ---------------- settings ----------------
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

static void LoadPrefs() {
    wchar_t buf[32768];
    DWORD n = GetPrivateProfileSectionW(L"Apps", buf, 32768, g_ini.c_str());
    for (wchar_t* p = buf; p < buf + n && *p; p += wcslen(p) + 1) {
        std::wstring line = p; size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = Lower(line.substr(0, eq)), v = line.substr(eq + 1);
        int e = v == L"L" ? EAR_LEFT : v == L"R" ? EAR_RIGHT : EAR_BOTH;
        if (e != EAR_BOTH) { g_prefs[k] = e; g_display[k] = line.substr(0, eq); }
    }
}
static void SavePrefs() {
    WritePrivateProfileSectionW(L"Apps", L"\0\0", g_ini.c_str());
    for (auto& kv : g_prefs) {
        if (kv.second == EAR_BOTH) continue;
        std::wstring name = g_display.count(kv.first) ? g_display[kv.first] : kv.first;
        WritePrivateProfileStringW(L"Apps", name.c_str(), kv.second == EAR_LEFT ? L"L" : L"R", g_ini.c_str());
    }
}

// ---------------- startup (Run key) ----------------
static const wchar_t* RUNKEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool IsStartup() {
    HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_READ, &k)) return false;
    bool ok = RegQueryValueExW(k, L"EarSplit", 0, 0, 0, 0) == ERROR_SUCCESS; RegCloseKey(k); return ok;
}
static void SetStartup(bool on) {
    HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNKEY, 0, KEY_SET_VALUE, &k)) return;
    if (on) {
        wchar_t path[MAX_PATH]; GetModuleFileNameW(0, path, MAX_PATH);
        std::wstring v = L"\""; v += path; v += L"\" /tray";
        RegSetValueExW(k, L"EarSplit", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteValueW(k, L"EarSplit");
    RegCloseKey(k);
}

// ---------------- audio ----------------
struct SessionInfo { IChannelAudioVolume* vol; bool active; };

static std::wstring ExeForPid(DWORD pid) {
    if (pid == 0) return L"";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t path[MAX_PATH]; DWORD sz = MAX_PATH; std::wstring r;
    if (QueryFullProcessImageNameW(h, 0, path, &sz)) { r = path; size_t s = r.find_last_of(L"\\/"); if (s != std::wstring::npos) r = r.substr(s + 1); }
    CloseHandle(h); return r;
}

// Gather sessions on every active output device, grouped by exe.
static void CollectSessions(std::map<std::wstring, std::vector<SessionInfo>>& out) {
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(CLSID_MMDevEnum, nullptr, CLSCTX_ALL, IID_MMDevEnum, (void**)&en))) return;
    IMMDeviceCollection* devs = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devs))) {
        UINT dc = 0; devs->GetCount(&dc);
        for (UINT d = 0; d < dc; d++) {
            IMMDevice* dev = nullptr; if (FAILED(devs->Item(d, &dev))) continue;
            IAudioSessionManager2* mgr = nullptr;
            if (SUCCEEDED(dev->Activate(IID_SessMgr2, CLSCTX_ALL, nullptr, (void**)&mgr))) {
                IAudioSessionEnumerator* se = nullptr;
                if (SUCCEEDED(mgr->GetSessionEnumerator(&se))) {
                    int n = 0; se->GetCount(&n);
                    for (int i = 0; i < n; i++) {
                        IAudioSessionControl* c = nullptr; if (FAILED(se->GetSession(i, &c))) continue;
                        IAudioSessionControl2* c2 = nullptr;
                        if (SUCCEEDED(c->QueryInterface(IID_SessCtl2, (void**)&c2))) {
                            AudioSessionState st = AudioSessionStateExpired; c2->GetState(&st);
                            DWORD pid = 0; c2->GetProcessId(&pid);
                            std::wstring exe = (c2->IsSystemSoundsSession() == S_OK) ? L"" : ExeForPid(pid);
                            if (st != AudioSessionStateExpired && !exe.empty()) {
                                IChannelAudioVolume* v = nullptr;
                                if (SUCCEEDED(c2->QueryInterface(IID_ChanVol, (void**)&v))) {
                                    std::wstring key = Lower(exe);
                                    if (!g_display.count(key)) g_display[key] = exe;
                                    out[key].push_back({v, st == AudioSessionStateActive});
                                }
                            }
                            c2->Release();
                        }
                        c->Release();
                    }
                    se->Release();
                }
                mgr->Release();
            }
            dev->Release();
        }
        devs->Release();
    }
    en->Release();
}

// Channel order: FL FR FC LFE BL BR SL SR ...
static float TargetFor(int ear, UINT ch) {
    if (ear == EAR_BOTH) return 1.0f;
    if (ch == 2 || ch == 3) return 0.0f;           // centre / subwoofer would leak into both ears
    bool isLeft = (ch % 2) == 0;
    return (ear == EAR_LEFT) == isLeft ? 1.0f : 0.0f;
}
static void ApplyEar(IChannelAudioVolume* v, int ear) {
    UINT n = 0; if (FAILED(v->GetChannelCount(&n)) || n < 2 || n > 32) return;
    float cur[32], want[32]; bool diff = false;
    if (FAILED(v->GetAllVolumes(n, cur))) return;
    for (UINT i = 0; i < n; i++) { want[i] = TargetFor(ear, i); if (fabsf(cur[i] - want[i]) > 0.001f) diff = true; }
    if (diff) v->SetAllVolumes(n, want, nullptr);
}

static bool g_resetNeeded = false; // exes switched to Both that still need restoring
static std::map<std::wstring, bool> g_restore; // exe -> needs restore to both

static void Refresh(bool applyAll = true) {
    std::map<std::wstring, std::vector<SessionInfo>> sess;
    CollectSessions(sess);
    if (applyAll) {
        for (auto& kv : sess) {
            auto p = g_prefs.find(kv.first);
            int ear = p != g_prefs.end() ? p->second : EAR_BOTH;
            if (ear != EAR_BOTH || g_restore.count(kv.first))
                for (auto& s : kv.second) ApplyEar(s.vol, ear);
        }
        g_restore.clear();
    }
    // Build rows: running apps + saved apps not running
    std::vector<std::wstring> rows;
    for (auto& kv : sess) rows.push_back(kv.first);
    for (auto& kv : g_prefs) if (kv.second != EAR_BOTH && !sess.count(kv.first)) rows.push_back(kv.first);
    std::sort(rows.begin(), rows.end(), [&](const std::wstring& a, const std::wstring& b) {
        bool ra = sess.count(a), rb = sess.count(b);
        if (ra != rb) return ra;
        return a < b;
    });

    // Preserve selection
    std::wstring selKey; int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    if (sel >= 0 && sel < (int)g_rows.size()) selKey = g_rows[sel];

    if (rows != g_rows) {
        SendMessage(g_list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(g_list);
        for (size_t i = 0; i < rows.size(); i++) {
            LVITEMW it = {}; it.mask = LVIF_TEXT; it.iItem = (int)i;
            it.pszText = (LPWSTR)g_display[rows[i]].c_str();
            ListView_InsertItem(g_list, &it);
        }
        g_rows = rows;
        SendMessage(g_list, WM_SETREDRAW, TRUE, 0);
    }
    for (size_t i = 0; i < rows.size(); i++) {
        auto p = g_prefs.find(rows[i]);
        int ear = p != g_prefs.end() ? p->second : EAR_BOTH;
        std::wstring earTxt = ear == EAR_LEFT ? L"◀  Left ear" : ear == EAR_RIGHT ? L"Right ear  ▶" : L"Both ears";
        const wchar_t* status = L"Not running";
        if (sess.count(rows[i])) {
            status = L"Idle";
            for (auto& s : sess[rows[i]]) if (s.active) status = L"Playing";
        }
        ListView_SetItemText(g_list, (int)i, 1, (LPWSTR)earTxt.c_str());
        ListView_SetItemText(g_list, (int)i, 2, (LPWSTR)status);
        if (rows[i] == selKey) ListView_SetItemState(g_list, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    for (auto& kv : sess) for (auto& s : kv.second) s.vol->Release();
}

static void ResetAllToBoth() {
    std::map<std::wstring, std::vector<SessionInfo>> sess;
    CollectSessions(sess);
    for (auto& kv : sess) for (auto& s : kv.second) { if (g_prefs.count(kv.first)) ApplyEar(s.vol, EAR_BOTH); s.vol->Release(); }
}

static void SetSelected(int ear) {
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= (int)g_rows.size()) {
        MessageBoxW(g_wnd, L"First click an app in the list (start playing something in it if it isn't shown).", L"EarSplit", MB_ICONINFORMATION);
        return;
    }
    const std::wstring& k = g_rows[sel];
    if (ear == EAR_BOTH) { g_prefs.erase(k); g_restore[k] = true; } else g_prefs[k] = ear;
    SavePrefs(); Refresh();
}
static void SwapAll() {
    for (auto& kv : g_prefs) kv.second = kv.second == EAR_LEFT ? EAR_RIGHT : kv.second == EAR_RIGHT ? EAR_LEFT : EAR_BOTH;
    SavePrefs(); Refresh();
}
static void ForgetSelected() {
    int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= (int)g_rows.size()) return;
    g_prefs.erase(g_rows[sel]); g_restore[g_rows[sel]] = true; SavePrefs(); Refresh();
}

// ---------------- UI ----------------
static HWND MakeBtn(HWND p, const wchar_t* t, int id) {
    HWND b = CreateWindowW(L"BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 10, 10, p, (HMENU)(INT_PTR)id, g_inst, 0);
    SendMessage(b, WM_SETFONT, (WPARAM)g_font, TRUE); return b;
}
static int Dpi(int v) { HDC dc = GetDC(0); int r = MulDiv(v, GetDeviceCaps(dc, LOGPIXELSX), 96); ReleaseDC(0, dc); return r; }

static void Layout(HWND w) {
    RECT rc; GetClientRect(w, &rc);
    int m = Dpi(10), bh = Dpi(32), hintH = Dpi(36), W = rc.right - 2 * m;
    int listBottom = rc.bottom - m - bh - Dpi(8) - bh - Dpi(8) - hintH;
    MoveWindow(g_hint, m, m, W, hintH, TRUE);
    MoveWindow(g_list, m, m + hintH, W, listBottom - (m + hintH), TRUE);
    int y = listBottom + Dpi(8), bw = (W - 2 * Dpi(8)) / 3;
    MoveWindow(GetDlgItem(w, IDC_LEFT), m, y, bw, bh, TRUE);
    MoveWindow(GetDlgItem(w, IDC_BOTH), m + bw + Dpi(8), y, bw, bh, TRUE);
    MoveWindow(GetDlgItem(w, IDC_RIGHT), m + 2 * (bw + Dpi(8)), y, W - 2 * (bw + Dpi(8)), bh, TRUE);
    y += bh + Dpi(8); int hw = (W - Dpi(8)) / 2;
    MoveWindow(GetDlgItem(w, IDC_SWAP), m, y, hw, bh, TRUE);
    MoveWindow(GetDlgItem(w, IDC_FORGET), m + hw + Dpi(8), y, W - hw - Dpi(8), bh, TRUE);
    int lw = W - GetSystemMetrics(SM_CXVSCROLL) - 4;
    ListView_SetColumnWidth(g_list, 0, lw * 50 / 100);
    ListView_SetColumnWidth(g_list, 1, lw * 28 / 100);
    ListView_SetColumnWidth(g_list, 2, lw - lw * 50 / 100 - lw * 28 / 100);
}

static void ShowMain() { ShowWindow(g_wnd, SW_SHOW); ShowWindow(g_wnd, SW_RESTORE); SetForegroundWindow(g_wnd); Refresh(); }
static void HideToTray() {
    ShowWindow(g_wnd, SW_HIDE);
    if (!g_trayTipShown) {
        g_trayTipShown = true;
        g_nid.uFlags = NIF_INFO; wcscpy(g_nid.szInfoTitle, L"EarSplit is still running");
        wcscpy(g_nid.szInfo, L"Your left/right ear settings stay active. Right-click the tray icon to exit.");
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

static LRESULT CALLBACK WndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hint = CreateWindowW(L"STATIC", L"Select an app, then choose which ear it plays in. Apps appear here once they make a sound. Settings are remembered.",
                               WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, w, (HMENU)IDC_HINT, g_inst, 0);
        SendMessage(g_hint, WM_SETFONT, (WPARAM)g_font, TRUE);
        g_list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                                 0, 0, 10, 10, w, (HMENU)IDC_LIST, g_inst, 0);
        SendMessage(g_list, WM_SETFONT, (WPARAM)g_font, TRUE);
        ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        const wchar_t* cols[] = {L"App", L"Plays in", L"Status"};
        for (int i = 0; i < 3; i++) { LVCOLUMNW c = {}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = (LPWSTR)cols[i]; c.cx = 100; ListView_InsertColumn(g_list, i, &c); }
        MakeBtn(w, L"◀  Left ear", IDC_LEFT);
        MakeBtn(w, L"Both ears", IDC_BOTH);
        MakeBtn(w, L"Right ear  ▶", IDC_RIGHT);
        MakeBtn(w, L"⇄  Swap left / right", IDC_SWAP);
        MakeBtn(w, L"Forget this app", IDC_FORGET);
        SetTimer(w, TIMER_ID, 1500, nullptr);
        return 0;
    }
    case WM_SIZE: if (wp == SIZE_MINIMIZED) { HideToTray(); return 0; } Layout(w); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize = {Dpi(380), Dpi(330)}; return 0;
    case WM_TIMER: Refresh(); return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_LEFT: SetSelected(EAR_LEFT); break;
        case IDC_BOTH: SetSelected(EAR_BOTH); break;
        case IDC_RIGHT: SetSelected(EAR_RIGHT); break;
        case IDC_SWAP: SwapAll(); break;
        case IDC_FORGET: ForgetSelected(); break;
        case IDM_OPEN: ShowMain(); break;
        case IDM_STARTUP: SetStartup(!IsStartup()); break;
        case IDM_EXIT: DestroyWindow(w); break;
        }
        return 0;
    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) ShowMain();
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, IDM_OPEN, L"Open EarSplit");
            AppendMenuW(m, MF_STRING | (IsStartup() ? MF_CHECKED : 0), IDM_STARTUP, L"Start with Windows");
            AppendMenuW(m, MF_SEPARATOR, 0, 0);
            AppendMenuW(m, MF_STRING, IDM_EXIT, L"Exit (back to normal sound)");
            POINT pt; GetCursorPos(&pt); SetForegroundWindow(w);
            TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, w, 0); DestroyMenu(m);
        }
        return 0;
    case WM_CLOSE: HideToTray(); return 0;
    case WM_DESTROY:
        KillTimer(w, TIMER_ID); ResetAllToBoth();
        Shell_NotifyIconW(NIM_DELETE, &g_nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int) {
    HANDLE mtx = CreateMutexW(0, TRUE, L"EarSplit_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"EarSplitWnd", 0);
        if (other) { ShowWindow(other, SW_SHOW); ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
        return 0;
    }
    g_inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES}; InitCommonControlsEx(&icc);

    wchar_t appdata[MAX_PATH];
    SHGetFolderPathW(0, CSIDL_APPDATA, 0, 0, appdata);
    std::wstring dir = std::wstring(appdata) + L"\\EarSplit"; CreateDirectoryW(dir.c_str(), 0);
    g_ini = dir + L"\\settings.ini";
    LoadPrefs();

    NONCLIENTMETRICSW ncm = {sizeof(ncm)}; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    ncm.lfMessageFont.lfHeight = -Dpi(15); g_font = CreateFontIndirectW(&ncm.lfMessageFont);

    HICON icon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    HICON iconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    WNDCLASSEXW wc = {sizeof(wc)}; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.hIcon = icon; wc.hIconSm = iconSm;
    wc.hCursor = LoadCursor(0, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.lpszClassName = L"EarSplitWnd";
    RegisterClassExW(&wc);
    g_wnd = CreateWindowExW(0, L"EarSplitWnd", L"EarSplit — Left / Right ear audio", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, Dpi(520), Dpi(460), 0, 0, inst, 0);

    g_nid.cbSize = sizeof(g_nid); g_nid.hWnd = g_wnd; g_nid.uID = 1; g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY; g_nid.hIcon = iconSm; wcscpy(g_nid.szTip, L"EarSplit");
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    Refresh();
    bool tray = cmd && wcsstr(cmd, L"/tray");
    if (tray) g_trayTipShown = true; else { ShowWindow(g_wnd, SW_SHOW); UpdateWindow(g_wnd); }

    MSG m; while (GetMessageW(&m, 0, 0, 0) > 0) { if (!IsDialogMessageW(g_wnd, &m)) { TranslateMessage(&m); DispatchMessageW(&m); } }
    CoUninitialize(); ReleaseMutex(mtx); CloseHandle(mtx);
    return 0;
}
