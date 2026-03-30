/*
 * Türkçe C++ IDE - Win32 GUI
 * Derleme: g++ main.cpp -o ide.exe -mwindows -std=c++17
 *
 * MİMARİ:
 *  - Derleme  : g++ gizli çalışır, hata/uyarılar IDE paneline yazılır
 *  - Çalıştırma: CREATE_NEW_CONSOLE → siyah CMD penceresi açılır,
 *                kullanıcı oradan girdi girer / çıktıyı görür
 *  - UI donmaz: her şey ayrı std::thread içinde koşar
 */

#define UNICODE
#define _UNICODE

#include <windows.h>
#include <commctrl.h>
#include <string>
#include <fstream>
#include <sstream>
#include <vector>
#include <thread>
#include <atomic>

#pragma comment(lib, "comctl32.lib")

// ── Kontrol ID'leri ───────────────────────────────────────────────────────────
#define ID_EDITOR    101
#define ID_OUTPUT    102
#define ID_BTN_RUN   103
#define ID_BTN_CLEAR 104
#define ID_STATUSBAR 105
#define WM_OUT_LINE  (WM_USER + 1)   // thread → UI mesajı

// ── Renkler ───────────────────────────────────────────────────────────────────
#define CLR_BG_DARK   RGB(30, 30, 30)
#define CLR_BG_EDITOR RGB(20, 20, 20)
#define CLR_BG_OUTPUT RGB(15, 15, 15)
#define CLR_BTN       RGB(0, 122, 204)
#define CLR_BTN_HOV   RGB(28, 151, 234)
#define CLR_TEXT      RGB(220, 220, 220)
#define CLR_TEXT_OUT  RGB(180, 255, 180)

// ── Boyutlar ──────────────────────────────────────────────────────────────────
#define BTN_H     36
#define TOOLBAR_H 50
#define OUTPUT_H  220
#define PADDING   8

// ── Global değişkenler ────────────────────────────────────────────────────────
HWND g_hWnd=0, g_hEditor=0, g_hOutput=0,
     g_hBtnRun=0, g_hBtnClear=0, g_hStatus=0;
HBRUSH g_brDark=0, g_brEditor=0, g_brOutput=0;
HFONT  g_fontCode=0, g_fontUI=0;
bool   g_btnHover = false;
std::atomic<bool> g_running(false);

// ── Türkçe → C++ sözlüğü ─────────────────────────────────────────────────────
struct Tok { std::wstring tr, cpp; };
std::vector<Tok> g_dict = {
    {L"ana_fonksiyon", L"int main()"},
    {L"tamsayı",       L"int"},
    {L"ondalıklı",     L"double"},
    {L"karakter",      L"char"},
    {L"metin",         L"std::string"},
    {L"mantıksal",     L"bool"},
    {L"doğru",         L"true"},
    {L"yanlış",        L"false"},
    {L"satırsonu",     L"std::endl"},
    {L"yazdır",        L"std::cout <<"},
    {L"oku",           L"std::cin >>"},
    {L"değilse_eğer",  L"else if"},
    {L"değilse",       L"else"},
    {L"eğer",          L"if"},
    {L"döngü",         L"while"},
    {L"için",          L"for"},
    {L"yap",           L"do"},
    {L"kır",           L"break;"},
    {L"devam",         L"continue;"},
    {L"sonlandır",     L"return 0;"},
    {L"dön",           L"return"},
    {L"fonksiyon",     L"void"},
    {L"sınıf",         L"class"},
    {L"yapı",          L"struct"},
    {L"şablon",        L"template"},
    {L"ad_alanı",      L"namespace"},
    {L"yeni",          L"new"},
    {L"sil",           L"delete"},
    {L"sabit",         L"const"},
    {L"statik",        L"static"},
    {L"ve",            L"&&"},
    {L"veya",          L"||"},
};

// ── Encoding yardımcıları ─────────────────────────────────────────────────────
std::wstring toWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
std::string toUTF8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

// ── Türkçe karakter sınırı kontrolü ──────────────────────────────────────────
static bool isTrChar(wchar_t c) {
    if (iswalnum(c) || c == L'_') return true;
    switch (c) {
        case L'ğ': case L'Ğ': case L'ü': case L'Ü':
        case L'ş': case L'Ş': case L'ı': case L'İ':
        case L'ö': case L'Ö': case L'ç': case L'Ç':
            return true;
    }
    return false;
}

// ── Transpiler ────────────────────────────────────────────────────────────────
std::wstring transpileLine(std::wstring line) {
    for (auto& t : g_dict) {
        std::wstring out;
        size_t i = 0;
        while (i < line.size()) {
            auto pos = line.find(t.tr, i);
            if (pos == std::wstring::npos) { out += line.substr(i); break; }
            bool prevOk = (pos == 0) || !isTrChar(line[pos - 1]);
            size_t after = pos + t.tr.size();
            bool nextOk = (after >= line.size()) || !isTrChar(line[after]);
            if (prevOk && nextOk) {
                out += line.substr(i, pos - i);
                out += t.cpp;
                i = after;
            } else {
                out += line.substr(i, pos - i + 1);
                i = pos + 1;
            }
        }
        line = out;
    }
    return line;
}

std::wstring transpile(const std::wstring& src) {
    std::wistringstream ss(src);
    std::wstring line, result;
    while (std::getline(ss, line))
        result += transpileLine(line) + L"\n";
    return L"#include <iostream>\n#include <string>\n#include <cmath>\n\n" + result;
}

// ── Geçici dosya yolları (%TEMP% → her zaman yazılabilir) ────────────────────
std::wstring tempPath(const wchar_t* name) {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    return std::wstring(tmp) + name;
}

// ── UI'ya thread-safe satır gönder ───────────────────────────────────────────
void uiLine(const std::wstring& t) {
    if (!g_hWnd) return;
    PostMessage(g_hWnd, WM_OUT_LINE, 0, (LPARAM)new std::wstring(t + L"\r\n"));
}
void uiStatus(const std::wstring& t) {
    if (g_hStatus) SetWindowText(g_hStatus, t.c_str());
}

// ────────────────────────────────────────────────────────────────────────────
//  DERLEME: gizli pencere + pipe → hataları IDE paneline yaz
// ────────────────────────────────────────────────────────────────────────────
bool compileHidden(const std::wstring& cmd, std::wstring& outTxt) {
    outTxt.clear();
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE hOR = 0, hOW = 0;
    if (!CreatePipe(&hOR, &hOW, &sa, 0)) return false;
    SetHandleInformation(hOR, HANDLE_FLAG_INHERIT, 0);

    // stdin için NUL dosyası aç (derleyici giriş beklemez ama yine de)
    HANDLE hNull = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ,
                               &sa, OPEN_EXISTING, 0, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput  = hNull;
    si.hStdOutput = hOW;
    si.hStdError  = hOW;

    PROCESS_INFORMATION pi{};
    std::wstring c = cmd;
    BOOL ok = CreateProcessW(nullptr, c.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hOW);
    if (hNull) CloseHandle(hNull);
    if (!ok) { CloseHandle(hOR); return false; }

    // Çıktıyı oku
    std::string buf; char tmp[4096]; DWORD rd = 0;
    while (ReadFile(hOR, tmp, sizeof(tmp) - 1, &rd, nullptr) && rd > 0) {
        tmp[rd] = 0; buf += tmp;
    }
    CloseHandle(hOR);
    WaitForSingleObject(pi.hProcess, 30000);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    outTxt = toWide(buf);
    return true;
}

// ────────────────────────────────────────────────────────────────────────────
//  ÇALIŞTIRMA: CREATE_NEW_CONSOLE → siyah CMD penceresi, kullanıcı girdi girer
// ────────────────────────────────────────────────────────────────────────────
bool runWithConsole(const std::wstring& exePath, DWORD timeoutMs = INFINITE) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    // Pipe YOK → konsol doğrudan kullanıcıya açık
    // Standart handle'ları miras alma (FALSE) → kendi konsolunu kullansın

    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exePath + L"\"";

    BOOL ok = CreateProcessW(
        nullptr,
        cmd.data(),
        nullptr, nullptr,
        FALSE,                  // bHandleInherit = FALSE (pipe yok)
        CREATE_NEW_CONSOLE,     // ← yeni siyah CMD penceresi
        nullptr, nullptr,
        &si, &pi);

    if (!ok) return false;

    // Thread'i bloklamadan bekle (UI thread değil, zaten worker thread)
    WaitForSingleObject(pi.hProcess, timeoutMs);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

// ── Ana iş parçacığı (thread) ─────────────────────────────────────────────────
void buildThread(std::wstring kaynak) {
    std::wstring cppFile = tempPath(L"turk_ide.cpp");
    std::wstring exeFile  = tempPath(L"turk_ide.exe");

    // Eski exe'yi sil
    DeleteFileW(exeFile.c_str());
    Sleep(80);

    // ── 1. Transpile ──────────────────────────────────────────────────────────
    uiLine(L"▶  Transpile ediliyor...");
    std::wstring cpp = transpile(kaynak);

    // CPP yaz
    {
        std::ofstream f(toUTF8(cppFile), std::ios::binary);
        if (!f) {
            uiLine(L"✗  Kaynak dosya yazılamadı: " + cppFile);
            g_running = false; return;
        }
        std::string u = toUTF8(cpp);
        f.write(u.c_str(), (std::streamsize)u.size());
    }

    // Üretilen kodu göster (ilk 30 satır)
    uiLine(L"─── Üretilen C++ kodu ───────────────────────");
    {
        std::wistringstream ss(cpp); std::wstring l; int n = 0;
        while (std::getline(ss, l) && n++ < 30) uiLine(l);
        if (n >= 30) uiLine(L"  ... (kısaltıldı)");
        uiLine(L"─────────────────────────────────────────────");
    }

    // ── 2. Derle (gizli, pipe ile hataları yakala) ────────────────────────────
    uiLine(L"⚙  g++ derleniyor...");
    std::wstring compOut;
    compileHidden(L"g++ \"" + cppFile + L"\" -o \"" + exeFile + L"\" -std=c++17",
                  compOut);

    if (!compOut.empty()) uiLine(compOut);   // uyarı/hata varsa göster

    if (GetFileAttributesW(exeFile.c_str()) == INVALID_FILE_ATTRIBUTES) {
        uiLine(L"✗  Derleme başarısız. Yukarıdaki hataları inceleyin.");
        uiStatus(L"  ✗ Derleme hatası");
        g_running = false; return;
    }

    uiLine(L"✓  Derleme başarılı → " + exeFile);

    // ── 3. Çalıştır: yeni konsol penceresi aç ────────────────────────────────
    uiLine(L"");
    uiLine(L"══════════════════════════════════════════════");
    uiLine(L"  Program çalışıyor — açılan siyah konsol penceresini kullanın.");
    uiLine(L"  Girdinizi oraya yazıp Enter'a basın.");
    uiLine(L"  Konsol penceresi kapanınca IDE hazır mesajı görünür.");
    uiLine(L"══════════════════════════════════════════════");
    uiStatus(L"  ⏳ Program çalışıyor...");

    runWithConsole(exeFile, INFINITE);   // konsol kapanana kadar bekle

    uiLine(L"✓  Program tamamlandı.");
    uiStatus(L"  ✓ Hazır");
    g_running = false;
}

// ── Derle & Çalıştır tetikleyicisi ───────────────────────────────────────────
void onRun() {
    if (g_running.exchange(true)) return;
    SetWindowText(g_hOutput, L"");

    int len = GetWindowTextLength(g_hEditor);
    if (len == 0) {
        SetWindowText(g_hOutput, L"✗  Editörde kod yok.\r\n");
        g_running = false; return;
    }
    std::wstring src(len + 1, 0);
    GetWindowText(g_hEditor, src.data(), len + 1);
    std::thread(buildThread, src).detach();
}

// ── Özel buton çizimi ─────────────────────────────────────────────────────────
LRESULT CALLBACK BtnProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEMOVE && !g_btnHover) {
        g_btnHover = true; InvalidateRect(h, 0, TRUE);
        TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t);
    }
    if (m == WM_MOUSELEAVE) { g_btnHover = false; InvalidateRect(h, 0, TRUE); }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(g_btnHover ? CLR_BTN_HOV : CLR_BTN);
        FillRect(dc, &r, b); DeleteObject(b);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255,255,255));
        SelectObject(dc, g_fontUI);
        DrawText(dc, L"▶  DERLE VE ÇALIŞTIR", -1, &r,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(h, &ps); return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

// ── Output panel yardımcıları ─────────────────────────────────────────────────
void outAppend(const std::wstring& t) {
    int n = GetWindowTextLength(g_hOutput);
    SendMessage(g_hOutput, EM_SETSEL, n, n);
    SendMessage(g_hOutput, EM_REPLACESEL, FALSE, (LPARAM)t.c_str());
    SendMessage(g_hOutput, EM_SCROLLCARET, 0, 0);
}

// ── WndProc ───────────────────────────────────────────────────────────────────
LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {

    case WM_OUT_LINE: {
        auto* p = reinterpret_cast<std::wstring*>(l);
        outAppend(*p); delete p; return 0;
    }

    case WM_CREATE: {
        g_brDark   = CreateSolidBrush(CLR_BG_DARK);
        g_brEditor = CreateSolidBrush(CLR_BG_EDITOR);
        g_brOutput = CreateSolidBrush(CLR_BG_OUTPUT);
        g_fontCode = CreateFont(16,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,
                     OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
                     FIXED_PITCH|FF_MODERN, L"Consolas");
        g_fontUI   = CreateFont(14,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,
                     OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
                     VARIABLE_PITCH|FF_SWISS, L"Segoe UI");

        RECT rc; GetClientRect(h, &rc);
        int W = rc.right, H = rc.bottom;

        // Editör
        g_hEditor = CreateWindowEx(WS_EX_CLIENTEDGE, L"EDIT", 0,
            WS_CHILD|WS_VISIBLE|WS_VSCROLL|WS_HSCROLL|
            ES_MULTILINE|ES_AUTOVSCROLL|ES_AUTOHSCROLL|ES_WANTRETURN,
            0, TOOLBAR_H, W, H - TOOLBAR_H - OUTPUT_H,
            h, (HMENU)ID_EDITOR, GetModuleHandle(0), 0);
        SendMessage(g_hEditor, WM_SETFONT, (WPARAM)g_fontCode, TRUE);

        // ── Başlangıç: faktöriyel + girdi örneği ──────────────────────────
        SetWindowText(g_hEditor,
            L"tamsayı faktoriyel(tamsayı n) {\r\n"
            L"    eğer (n <= 1) {\r\n"
            L"        dön 1;\r\n"
            L"    }\r\n"
            L"    dön n * faktoriyel(n - 1);\r\n"
            L"}\r\n"
            L"\r\n"
            L"ana_fonksiyon {\r\n"
            L"    tamsayı sayi;\r\n"
            L"    yazdır \"Faktöriyeli alinacak sayi: \";\r\n"
            L"    oku sayi;\r\n"
            L"    yazdır \"Sonuc: \" << faktoriyel(sayi) << satırsonu;\r\n"
            L"    sonlandır\r\n"
            L"}\r\n"
        );

        // Butonlar
        g_hBtnRun = CreateWindow(L"BUTTON", L"",
            WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,
            PADDING, (TOOLBAR_H-BTN_H)/2, 220, BTN_H,
            h, (HMENU)ID_BTN_RUN, GetModuleHandle(0), 0);
        SetWindowSubclass(g_hBtnRun, BtnProc, 0, 0);

        g_hBtnClear = CreateWindow(L"BUTTON", L"TEMİZLE",
            WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
            PADDING+228, (TOOLBAR_H-BTN_H)/2, 100, BTN_H,
            h, (HMENU)ID_BTN_CLEAR, GetModuleHandle(0), 0);
        SendMessage(g_hBtnClear, WM_SETFONT, (WPARAM)g_fontUI, TRUE);

        // Output paneli
        g_hOutput = CreateWindowEx(WS_EX_CLIENTEDGE, L"EDIT", 0,
            WS_CHILD|WS_VISIBLE|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,
            0, H-OUTPUT_H, W, OUTPUT_H,
            h, (HMENU)ID_OUTPUT, GetModuleHandle(0), 0);
        SendMessage(g_hOutput, WM_SETFONT, (WPARAM)g_fontCode, TRUE);

        // Status bar
        g_hStatus = CreateWindowEx(0, STATUSCLASSNAME, L"  ✓ Hazır",
            WS_CHILD|WS_VISIBLE|SBARS_SIZEGRIP,
            0,0,0,0, h, (HMENU)ID_STATUSBAR, GetModuleHandle(0), 0);

        outAppend(L"Türkçe C++ IDE hazır.\r\n");
        outAppend(L"'Derle ve Çalıştır' → derleme bu panelde, program ayrı siyah konsolda açılır.\r\n\r\n");
        break;
    }

    case WM_SIZE: {
        int W = LOWORD(l), H = HIWORD(l);
        SendMessage(g_hStatus, WM_SIZE, 0, 0);
        RECT sr; GetWindowRect(g_hStatus, &sr);
        int sb = sr.bottom - sr.top;
        int edH = H - TOOLBAR_H - OUTPUT_H - sb;
        MoveWindow(g_hEditor, 0, TOOLBAR_H,      W, edH,     TRUE);
        MoveWindow(g_hOutput, 0, TOOLBAR_H + edH, W, OUTPUT_H, TRUE);
        break;
    }

    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w; HWND hw = (HWND)l;
        if (hw == g_hEditor) { SetTextColor(dc,CLR_TEXT);    SetBkColor(dc,CLR_BG_EDITOR); return (LRESULT)g_brEditor; }
        if (hw == g_hOutput) { SetTextColor(dc,CLR_TEXT_OUT); SetBkColor(dc,CLR_BG_OUTPUT); return (LRESULT)g_brOutput; }
        break;
    }
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)w, CLR_BG_DARK); SetTextColor((HDC)w, CLR_TEXT);
        return (LRESULT)g_brDark;

    case WM_ERASEBKGND: {
        RECT r; GetClientRect(h, &r); FillRect((HDC)w, &r, g_brDark); return 1;
    }

    case WM_COMMAND:
        if (LOWORD(w) == ID_BTN_RUN)   onRun();
        if (LOWORD(w) == ID_BTN_CLEAR) SetWindowText(g_hOutput, L"");
        break;

    case WM_DESTROY:
        DeleteObject(g_brDark); DeleteObject(g_brEditor); DeleteObject(g_brOutput);
        DeleteObject(g_fontCode); DeleteObject(g_fontUI);
        PostQuitMessage(0); break;
    }
    return DefWindowProc(h, m, w, l);
}

// ── WinMain ───────────────────────────────────────────────────────────────────
int WINAPI WinMain(HINSTANCE hi, HINSTANCE, LPSTR, int ncs) {
    INITCOMMONCONTROLSEX ic{ sizeof(ic), ICC_BAR_CLASSES };
    InitCommonControlsEx(&ic);

    WNDCLASSEX wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hi;
    wc.hCursor       = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(CLR_BG_DARK);
    wc.lpszClassName = L"TurkceCppIDE";
    wc.hIcon         = LoadIcon(0, IDI_APPLICATION);
    wc.hIconSm       = LoadIcon(0, IDI_APPLICATION);
    RegisterClassEx(&wc);

    g_hWnd = CreateWindowEx(WS_EX_APPWINDOW, L"TurkceCppIDE",
        L"Türkçe C++ IDE  —  Win32",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1100, 750,
        0, 0, hi, 0);
    ShowWindow(g_hWnd, ncs);
    UpdateWindow(g_hWnd);

    MSG msg{};
    while (GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return (int)msg.wParam;
}