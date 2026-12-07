#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "gfx.h"
#include "engine.h"
#include "json.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <thread>
#include <deque>
#include <fstream>
#include <sstream>
#include <cstdio>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#define WM_APP_WAKE (WM_APP + 1)
static const wchar_t* APP_VERSION = L"3.1";

namespace K {
const Col bg = Hex(0x1E1F22), panel = Hex(0x2B2D31), main = Hex(0x313338), field = Hex(0x1E1F22), line = Hex(0x3F4147), line2 = Hex(0x4E5058);
const Col card = Hex(0x232428), hoverRow = Hex(0x2E3035), sel = Hex(0x404249), composer = Hex(0x383A40);
const Col ink = Hex(0xF2F3F5), ink2 = Hex(0xB5BAC1), ink3 = Hex(0x949BA4), ink4 = Hex(0x6D6F78);
const Col sim = Hex(0x5865F2), live = Hex(0xDA373C);
const Col red = Hex(0xF23F43), amber = Hex(0xF0B232), green = Hex(0x23A55A), blue = sim, orange = amber, t2 = ink2, t4 = ink4;
}
static Col LvlCol(Lvl l) {
    switch (l) {
    case Lvl::Ok: case Lvl::Done: return K::green;
    case Lvl::Warn: return K::amber;
    case Lvl::Rate: return K::orange;
    case Lvl::Error: return K::red;
    case Lvl::Sim: return K::blue;
    case Lvl::Muted: return K::t4;
    default: return K::t2;
    }
}

static double g_fakeTime = -1;
static double Now() {
    if (g_fakeTime >= 0) return g_fakeTime;
    static LARGE_INTEGER f, t0; static bool init = false;
    if (!init) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); init = true; }
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)(c.QuadPart - t0.QuadPart) / f.QuadPart;
}
static std::wstring ClockStr() {
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t b[16]; swprintf(b, 16, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    return b;
}
static std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t b[512]; va_list ap; va_start(ap, f); vswprintf(b, 512, f, ap); va_end(ap); return b;
}

struct Key { UINT vk; bool ctrl, shift; };
struct Input {
    float mx = -9999, my = -9999;
    bool down = false, pressed = false, released = false, dbl = false;
    float wheel = 0;
    std::wstring chars;
    std::vector<Key> keys;
};
struct WState { Spring hover{ 0, 420, 40 }, press{ 0, 700, 42 }, s1{ 0 }, s2{ 0 }; bool init = false; };

static uint32_t Hash(const char* s, int salt = 0) {
    uint32_t h = 2166136261u;
    for (; *s; ++s) { h ^= (uint8_t)*s; h *= 16777619u; }
    h ^= (uint32_t)salt * 2654435761u;
    return h ? h : 1;
}

struct Ctx {
    Gfx g;
    Input in;
    float dt = 0.016f;
    double now = 0;
    uint32_t active = 0, focus = 0;
    int layer = 0, inputLayer = 0;
    LPCWSTR cursor = IDC_ARROW;
    bool anim = false;
    double wakeAt = 1e30;
    bool focusClaimed = false;
    std::unordered_map<uint32_t, WState> ws;
    std::vector<uint32_t> focusOrder;
    uint32_t tipCand = 0, tipId = 0; double tipSince = 0; std::wstring tipText, tipCandText; R tipRect, tipCandRect;
    Spring tipA{ 0, 300, 34 };

    WState& W(uint32_t id) { return ws[id]; }
    bool Step(Spring& s) { bool a = s.Step(dt); if (a) anim = true; return a; }
    void Wake(double t) { if (t < wakeAt) wakeAt = t; }
    bool CanHover(uint32_t id) const { return layer == inputLayer && (active == 0 || active == id); }
    bool Hover(uint32_t id, const R& r) const { return CanHover(id) && r.Has(in.mx, in.my); }
} X;
static Gfx& G = X.g;

struct TF {
    std::wstring s;
    int caret = 0, anchor = 0;
    float scroll = 0;
    bool password = false, reveal = false;
    int maxLen = 200;
    Spring caretX{ 0, 900, 55 }, shake{ 0, 900, 16 };
    double blinkT = 0;
    std::wstring Shown() const { return (password && !reveal) ? std::wstring(s.size(), L'•') : s; }
};

static std::wstring ClipboardGet(HWND h) {
    std::wstring out;
    if (!OpenClipboard(h)) return out;
    HANDLE d = GetClipboardData(CF_UNICODETEXT);
    if (d) { if (auto p = (const wchar_t*)GlobalLock(d)) { out = p; GlobalUnlock(d); } }
    CloseClipboard();
    return out;
}
static void ClipboardSet(HWND h, const std::wstring& s) {
    if (!OpenClipboard(h)) return;
    EmptyClipboard();
    HGLOBAL m = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (m) {
        memcpy(GlobalLock(m), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(m);
        if (!SetClipboardData(CF_UNICODETEXT, m)) GlobalFree(m);
    }
    CloseClipboard();
}

struct LogLine { std::wstring time, text; Lvl lvl; };
struct FeedItem { Item it; double t; std::wstring time; Spring y{ 0, 320, 32 }, a{ 0, 200, 26 }; };
struct Toast { std::wstring text; Col col; Icon icon; double t; Spring y{ 0, 300, 30 }, a{ 0, 260, 30 }; bool dying = false; };
enum Phase { P_IDLE, P_STARTING, P_RUNNING, P_DONE, P_STOPPED };
enum Modal { M_NONE, M_CONFIRM, M_CLOSE };

struct App {
    HWND hwnd = nullptr;
    std::shared_ptr<Bus> bus = std::make_shared<Bus>();
    std::shared_ptr<Ctl> ctl = std::make_shared<Ctl>();
    std::thread worker;

    TF token, channel, contains, after, before;
    float delay = 1.0f;
    bool dry = true, filtersOpen = false;
    bool allDMs = false, backup = true;
    std::wstring lastBackup;

    UserInfo user; std::string userToken; bool verifying = false;
    ComPtr<IWICBitmapSource> avatarSrc, logoSrc;
    ComPtr<ID2D1Bitmap> avatarBmp, logoBmp;
    ChannelInfo chan; std::string chanId; bool chanVerifying = false; int chanError = 0;

    Phase phase = P_IDLE; bool paused = false; bool runDry = true; double finishT = -10;
    Stats stats;
    std::deque<FeedItem> feed;
    std::vector<LogLine> log;
    std::vector<float> samples; double lastSample = 0; int lastDeleted = 0;
    std::vector<Toast> toasts;
    Modal modal = M_NONE; Spring modalA{ 0, 340, 34 }, liveA{ 0, 120, 22 };
    std::wstring tickText; Col tickCol; double tickT = -100;
    int tab = 0; Spring tabX{ 0, 420, 40 }, tabW{ 0, 420, 40 };
    Spring logScroll{ 0, 260, 34 }; bool logStick = true;
    Spring feedScroll{ 0, 260, 34 };
    Spring leftScroll{ 0, 260, 34 }; float leftContentH = 0;
    Spring progress{ 0, 90, 20 }, number{ 0, 150, 25 }, ymax{ 1, 120, 24 }, accountOpen{ 0, 260, 30 }, filtersA{ 0, 300, 34 };
    Spring stepDone[3] = { Spring(0, 160, 26), Spring(0, 160, 26), Spring(0, 160, 26) };
    Spring indet{ 0, 160, 26 }, runA{ 0, 300, 32 }, doneA{ 0, 120, 22 }, glow{ 0, 60, 16 };
    double introT0 = 0; bool introDone = false;
    float introSkip = 0;
    bool maxHover = false, maxDown = false;
    R capRect, minBtn, maxBtn, closeBtn;
    bool closing = false;
} A;

static void Toast_(const std::wstring& t, Col c, Icon ic) {
    (void)ic;
    A.tickText = t; A.tickCol = c; A.tickT = X.now;
}
static void LogLine_(const std::wstring& t, Lvl l) {
    A.log.push_back({ ClockStr(), t, l });
    if (A.log.size() > 2500) A.log.erase(A.log.begin(), A.log.begin() + 500);
}

static std::wstring SettingsPath() {
    wchar_t* p = nullptr; std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { dir = p; CoTaskMemFree(p); }
    else dir = L".";
    dir += L"\\ZerkoCleaner";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\settings.json";
}
struct WinPlace { bool has = false; RECT rc{}; bool max = false; };
static WinPlace LoadSettings() {
    WinPlace wp;
    g_langEN = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_FRENCH;
    std::ifstream f(SettingsPath(), std::ios::binary);
    if (!f) return wp;
    std::stringstream ss; ss << f.rdbuf();
    JVal j; if (!JParse(ss.str(), j) || j.t != JVal::Obj) return wp;
    if (j["lang"].t == JVal::Str) g_langEN = j["lang"].str() == "en";
    A.allDMs = j["all_dms"].boolean(false);
    A.backup = j["backup"].boolean(true);
    auto setTF = [](TF& t, const JVal& v, size_t lim) { std::wstring w = Utf8ToW(v.str()); if (w.size() > lim) w.resize(lim); t.s = w; t.caret = t.anchor = (int)w.size(); };
    float d = (float)j["delay"].num(1.0);
    A.delay = std::min(3.0f, std::max(0.5f, roundf(d * 10) / 10));
    A.dry = j["dry_run"].boolean(true);
    A.filtersOpen = j["filters_open"].boolean(false);
    setTF(A.contains, j["contains"], 200); setTF(A.after, j["after"], 10); setTF(A.before, j["before"], 10); setTF(A.channel, j["channel"], 300);
    const JVal& w = j["window"];
    if (w.t == JVal::Obj) {
        wp.has = true;
        wp.rc = { (LONG)w["x"].num(), (LONG)w["y"].num(), (LONG)(w["x"].num() + w["w"].num()), (LONG)(w["y"].num() + w["h"].num()) };
        wp.max = w["max"].boolean(false);
        if (w["w"].num() < 200 || w["h"].num() < 200 || !MonitorFromRect(&wp.rc, MONITOR_DEFAULTTONULL)) wp.has = false;
    }
    return wp;
}
static void SaveSettings() {
    std::string o = "{\n";
    char b[64];
    snprintf(b, sizeof b, "  \"delay\": %.1f,\n", A.delay); o += b;
    o += std::string("  \"dry_run\": ") + (A.dry ? "true" : "false") + ",\n";
    o += std::string("  \"filters_open\": ") + (A.filtersOpen ? "true" : "false") + ",\n";
    o += std::string("  \"lang\": ") + (g_langEN ? "\"en\"" : "\"fr\"") + ",\n";
    o += std::string("  \"all_dms\": ") + (A.allDMs ? "true" : "false") + ",\n";
    o += std::string("  \"backup\": ") + (A.backup ? "true" : "false") + ",\n";
    o += "  \"contains\": " + JEscape(WToUtf8(A.contains.s)) + ",\n";
    o += "  \"after\": " + JEscape(WToUtf8(A.after.s)) + ",\n";
    o += "  \"before\": " + JEscape(WToUtf8(A.before.s)) + ",\n";
    o += "  \"channel\": " + JEscape(WToUtf8(A.channel.s));
    if (A.hwnd) {
        WINDOWPLACEMENT wp{ sizeof wp };
        if (GetWindowPlacement(A.hwnd, &wp)) {
            RECT r = wp.rcNormalPosition;
            char wb[200];
            snprintf(wb, sizeof wb, ",\n  \"window\": {\"x\": %ld, \"y\": %ld, \"w\": %ld, \"h\": %ld, \"max\": %s}",
                     r.left, r.top, r.right - r.left, r.bottom - r.top, wp.showCmd == SW_SHOWMAXIMIZED ? "true" : "false");
            o += wb;
        }
    }
    o += "\n}\n";
    std::wstring path = SettingsPath(), tmp = path + L".tmp";
    { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); if (!f) return; f << o; }
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

static std::string ChannelParsed() { return ParseChannelId(WToUtf8(A.channel.s)); }
static bool DateOk(const TF& t, bool eod) { long long sf; bool has; return SnowflakeFromDate(WToUtf8(t.s), eod, sf, has); }
static bool DatesOrderOk() {
    long long a, b; bool ha, hb;
    if (!SnowflakeFromDate(WToUtf8(A.after.s), false, a, ha) || !SnowflakeFromDate(WToUtf8(A.before.s), true, b, hb)) return true;
    return !(ha && hb && a > b);
}
static bool Running() { return A.phase == P_RUNNING || A.phase == P_STARTING; }
static int ActiveFilters() { return (!A.contains.s.empty()) + (!A.after.s.empty()) + (!A.before.s.empty()); }

static bool HasToken() { return WToUtf8(A.token.s).find_first_not_of(" \t") != std::string::npos; }
static void StartAvatar(const UserInfo& u) {
    if (u.avatar.empty()) return;
    auto bus = A.bus; std::string id = u.id, av = u.avatar;
    std::thread([bus, id, av]() {
        auto bytes = HttpGetBytes(L"cdn.discordapp.com", Utf8ToW("/avatars/" + id + "/" + av + ".png?size=128"));
        if (bytes.empty()) return;
        Event e; e.type = Event::Avatar; e.bytes = std::move(bytes); e.user.id = id; bus->Push(std::move(e));
    }).detach();
}
static void VerifyToken() {
    if (A.verifying || Running()) return;
    if (!HasToken()) { A.token.shake.v = 420; Toast_(TR(L"Colle ton token d'abord", L"Paste your token first"), K::amber, I_ALERT); return; }
    std::string tok = WToUtf8(A.token.s);
    A.verifying = true;
    auto bus = A.bus;
    std::thread([bus, tok]() {
        Engine e(tok, nullptr, nullptr);
        UserInfo u; e.ValidateToken(u);
        Event ev; ev.type = Event::VerifyResult; ev.user = u; ev.token = tok; bus->Push(std::move(ev));
    }).detach();
}
static void VerifyChannel() {
    if (A.chanVerifying || Running()) return;
    std::string id = ChannelParsed();
    if (id.empty()) { A.channel.shake.v = 420; A.chanError = 1; return; }
    if (!HasToken()) { A.token.shake.v = 420; Toast_(TR(L"Il faut d'abord ton token", L"Your token is needed first"), K::amber, I_ALERT); return; }
    std::string tok = WToUtf8(A.token.s);
    A.chanVerifying = true; A.chanError = 0;
    auto bus = A.bus;
    std::thread([bus, tok, id]() {
        Engine e(tok, nullptr, nullptr);
        UserInfo u; ChannelInfo c;
        bool ok = e.ValidateToken(u);
        if (ok) e.GetChannelInfo(id, c);
        Event ev; ev.type = Event::VerifyResult; ev.user = u; ev.token = tok; ev.tag = 1; bus->Push(ev);
        Event ce; ce.type = Event::ChannelResult; ce.chan = c; ce.channelId = id; ce.tag = ok ? 0 : 2; bus->Push(std::move(ce));
    }).detach();
}
static std::wstring NewBackupPath() {
    wchar_t* p = nullptr; std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p))) { dir = p; CoTaskMemFree(p); } else dir = L".";
    dir += L"\\ZerkoCleaner";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME st; GetLocalTime(&st);
    return dir + Fmt(L"\\backup-%04d%02d%02d-%02d%02d%02d.txt", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}
static void LaunchRun() {
    A.modal = M_NONE;
    std::string tok = WToUtf8(A.token.s);
    RunParams p;
    p.channel = ChannelParsed(); p.delay = A.delay; p.dry = A.dry; p.allDMs = A.allDMs;
    p.contains = A.contains.s; p.after = WToUtf8(A.after.s); p.before = WToUtf8(A.before.s);
    A.lastBackup.clear();
    if (!A.dry && A.backup) { p.backupPath = NewBackupPath(); A.lastBackup = p.backupPath; }
    if (A.worker.joinable()) A.worker.join();
    A.ctl->stop = false; A.ctl->pause = false;
    A.paused = false; A.runDry = A.dry;
    A.phase = P_STARTING;
    A.stats = Stats(); A.stats.delay = A.delay;
    A.feed.clear(); A.samples.clear(); A.lastDeleted = 0; A.lastSample = X.now;
    A.number.Snap(0); A.progress.Snap(0); A.doneA.Snap(0); A.feedScroll.Snap(0);
    SaveSettings();
    LogLine_(A.dry ? TR(L"mode simulation : aucune suppression ne sera envoyée", L"simulation mode: no deletion will be sent")
                   : TR(L"opération lancée : seuls les messages de ton compte sont ciblés", L"started: only your own messages are targeted"),
             A.dry ? Lvl::Warn : Lvl::Info);
    auto bus = A.bus; auto ctl = A.ctl;
    A.worker = std::thread([bus, ctl, tok, p]() {
        Engine e(tok, bus, ctl);
        UserInfo u;
        if (!e.ValidateToken(u)) {
            Event l; l.type = Event::Log; l.lvl = Lvl::Error; l.text = TR(L"vérification impossible : token invalide ou API inaccessible", L"cannot verify: invalid token or API unreachable"); bus->Push(l);
            Event v; v.type = Event::VerifyResult; v.user = u; v.token = tok; v.tag = 1; bus->Push(v);
            Event f; f.type = Event::Finished; f.tag = 1; bus->Push(f); return;
        }
        Event v; v.type = Event::VerifyResult; v.user = u; v.token = tok; v.tag = 1; bus->Push(v);
        if (!p.allDMs) {
            ChannelInfo c;
            if (!e.GetChannelInfo(p.channel, c)) {
                Event l; l.type = Event::Log; l.lvl = Lvl::Error; l.text = TR(L"salon inaccessible : vérifie l'ID et les permissions", L"channel unreachable: check the ID and permissions"); bus->Push(l);
                Event ce; ce.type = Event::ChannelResult; ce.chan = c; ce.channelId = p.channel; bus->Push(ce);
                Event f; f.type = Event::Finished; f.tag = 1; bus->Push(f); return;
            }
            Event ce; ce.type = Event::ChannelResult; ce.chan = c; ce.channelId = p.channel; ce.tag = 3; bus->Push(ce);
        }
        e.Run(p);
        Event f; f.type = Event::Finished; bus->Push(f);
    });
}
static void StartClicked() {
    if (Running()) return;
    if (!HasToken()) { A.token.shake.v = 420; Toast_(TR(L"Token manquant", L"Token missing"), K::red, I_ALERT); return; }
    if (!A.allDMs && ChannelParsed().empty()) { A.channel.shake.v = 420; A.chanError = 1; Toast_(TR(L"Lien ou ID de salon invalide", L"Invalid channel link or ID"), K::red, I_ALERT); return; }
    if (!DateOk(A.after, false)) { A.after.shake.v = 420; A.filtersOpen = true; return; }
    if (!DateOk(A.before, true)) { A.before.shake.v = 420; A.filtersOpen = true; return; }
    if (!DatesOrderOk()) { A.after.shake.v = 420; A.before.shake.v = 420; A.filtersOpen = true; Toast_(TR(L"« Après » doit venir avant « Avant »", L"\"After\" must come before \"Before\""), K::red, I_ALERT); return; }
    if (!A.dry) { A.modal = M_CONFIRM; return; }
    LaunchRun();
}
static void TogglePause() {
    if (A.phase != P_RUNNING) return;
    A.paused = !A.paused; A.ctl->pause = A.paused;
    LogLine_(A.paused ? TR(L"en pause.", L"paused.") : TR(L"reprise.", L"resumed."), A.paused ? Lvl::Warn : Lvl::Info);
}
static void StopRun() {
    if (!Running()) return;
    A.ctl->stop = true; A.ctl->pause = false; A.paused = false;
    LogLine_(TR(L"arrêt demandé…", L"stopping…"), Lvl::Warn);
}
static std::wstring LogText() {
    std::wstring s;
    for (auto& l : A.log) s += L"[" + l.time + L"] " + l.text + L"\r\n";
    return s;
}
static bool SaveDialog(std::wstring& path, const wchar_t* title, const wchar_t* prefix) {
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t file[MAX_PATH];
    swprintf(file, MAX_PATH, L"%s-%04d%02d%02d-%02d%02d%02d.txt", prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    OPENFILENAMEW of{ sizeof of };
    of.hwndOwner = A.hwnd; of.lpstrFilter = TR(L"Fichier texte (*.txt)\0*.txt\0\0", L"Text file (*.txt)\0*.txt\0\0"); of.lpstrFile = file; of.nMaxFile = MAX_PATH;
    of.lpstrTitle = title; of.lpstrDefExt = L"txt"; of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&of)) return false;
    path = file; return true;
}
static bool WriteUtf8(const std::wstring& path, const std::wstring& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << "\xEF\xBB\xBF" << WToUtf8(text);
    return (bool)f;
}
static std::wstring BaseName(const std::wstring& p) { size_t i = p.find_last_of(L"\\/"); return i == std::wstring::npos ? p : p.substr(i + 1); }
static void CopyLog() { ClipboardSet(A.hwnd, LogText()); Toast_(TR(L"Journal copié", L"Log copied"), K::green, I_COPY); }
static void ExportLog() {
    std::wstring p;
    if (!SaveDialog(p, TR(L"Exporter le journal", L"Export log"), L"zerko-cleaner")) return;
    if (WriteUtf8(p, LogText())) Toast_(std::wstring(TR(L"Journal exporté : ", L"Log exported: ")) + BaseName(p), K::green, I_DOWNLOAD);
    else Toast_(TR(L"Export impossible", L"Export failed"), K::red, I_ALERT);
}
static void ExportReport() {
    std::wstring p;
    if (!SaveDialog(p, TR(L"Exporter le rapport", L"Export report"), L"zerko-report")) return;
    SYSTEMTIME st; GetLocalTime(&st);
    std::wstring r = TR(L"ZERKOCLEANER — RAPPORT\r\n", L"ZERKOCLEANER — REPORT\r\n");
    r += Fmt(L"Date : %04d-%02d-%02d %02d:%02d:%02d\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    r += std::wstring(TR(L"Compte : ", L"Account: ")) + (A.user.valid ? A.user.Display() : std::wstring(TR(L"non vérifié", L"not verified"))) + L"\r\n";
    std::string cid = ChannelParsed();
    r += std::wstring(TR(L"Cible : ", L"Target: ")) + (A.allDMs ? std::wstring(TR(L"toutes les conversations privées", L"all DMs")) : (cid.empty() ? std::wstring(L"-") : Utf8ToW(cid))) + L"\r\n";
    r += std::wstring(TR(L"Simulation : ", L"Simulation: ")) + (A.runDry ? TR(L"oui", L"yes") : TR(L"non", L"no")) + L"\r\n";
    r += Fmt(TR(L"Traités : %d\r\nÉchecs : %d\r\nIgnorés : %d\r\n", L"Processed: %d\r\nFailed: %d\r\nSkipped: %d\r\n"), A.stats.deleted, A.stats.failed, A.stats.skipped);
    r += TR(L"\r\nAucun token Discord n'est inclus dans ce rapport.\r\n\r\n--- JOURNAL ---\r\n", L"\r\nNo Discord token is included in this report.\r\n\r\n--- LOG ---\r\n");
    r += LogText();
    if (WriteUtf8(p, r)) Toast_(std::wstring(TR(L"Rapport exporté : ", L"Report exported: ")) + BaseName(p), K::green, I_FILE);
    else Toast_(TR(L"Export impossible", L"Export failed"), K::red, I_ALERT);
}
static void OpenBackup() {
    if (A.lastBackup.empty() || GetFileAttributesW(A.lastBackup.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::wstring args = L"/select,\"" + A.lastBackup + L"\"";
    ShellExecuteW(A.hwnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

static void ProcessEvents() {
    for (auto& e : A.bus->Drain()) {
        switch (e.type) {
        case Event::Log: LogLine_(e.text, e.lvl); break;
        case Event::StatsEv: A.stats = e.stats; break;
        case Event::ItemEv: {
            FeedItem f; f.it = e.item; f.t = X.now; f.time = ClockStr(); f.y.Snap(-26); f.a.Snap(0);
            A.feed.push_front(f);
            if (A.feed.size() > 300) A.feed.pop_back();
            break;
        }
        case Event::VerifyResult:
            if (e.tag == 0) A.verifying = false;
            if (e.user.valid) {
                bool fresh = !A.user.valid || A.user.id != e.user.id;
                A.user = e.user; A.userToken = e.token;
                if (fresh) {
                    A.avatarSrc.Reset(); A.avatarBmp.Reset();
                    LogLine_(std::wstring(TR(L"connecté en tant que ", L"logged in as ")) + A.user.Display(), Lvl::Ok);
                    if (e.tag == 0) Toast_(std::wstring(TR(L"Connecté : ", L"Logged in: ")) + A.user.Display(), K::green, I_CHECK);
                    StartAvatar(A.user);
                }
            } else {
                A.user = UserInfo(); A.userToken.clear(); A.avatarSrc.Reset(); A.avatarBmp.Reset();
                A.token.shake.v = 420;
                LogLine_(TR(L"token invalide ou API inaccessible.", L"invalid token or API unreachable."), Lvl::Error);
                Toast_(TR(L"Token invalide", L"Invalid token"), K::red, I_ALERT);
            }
            break;
        case Event::ChannelResult:
            if (e.tag != 3) A.chanVerifying = false;
            if (e.tag == 2) break;
            if (e.chan.ok) {
                bool fresh = A.chanId != e.channelId || !A.chan.ok;
                A.chan = e.chan; A.chanId = e.channelId; A.chanError = 0;
                if (fresh && e.tag != 3) { LogLine_(std::wstring(TR(L"salon vérifié : ", L"channel verified: ")) + A.chan.Display() + L" (" + Utf8ToW(e.channelId) + L")", Lvl::Ok); }
            } else {
                A.chan = ChannelInfo(); A.chanId.clear(); A.chanError = 2; A.channel.shake.v = 420;
                LogLine_(TR(L"salon introuvable ou inaccessible (permissions, ID ou API)", L"channel not found or unreachable (permissions, ID or API)"), Lvl::Error);
                Toast_(TR(L"Salon inaccessible", L"Channel unreachable"), K::red, I_ALERT);
            }
            break;
        case Event::Avatar:
            if (A.user.valid && e.user.id == A.user.id) { A.avatarSrc = G.DecodeImage(e.bytes.data(), e.bytes.size()); A.avatarBmp.Reset(); }
            break;
        case Event::Finished:
            if (A.worker.joinable()) A.worker.join();
            if (e.tag == 1) { A.phase = P_IDLE; Toast_(TR(L"Lancement impossible", L"Could not start"), K::red, I_ALERT); break; }
            A.phase = A.ctl->stop ? P_STOPPED : P_DONE;
            A.paused = false; A.finishT = X.now;
            if (A.phase == P_DONE) Toast_(A.runDry ? Fmt(TR(L"Terminé — %d message(s) trouvés", L"Done — %d message(s) found"), A.stats.deleted) : Fmt(TR(L"Terminé — %d message(s) supprimés", L"Done — %d message(s) deleted"), A.stats.deleted), K::green, I_CHECK);
            else Toast_(TR(L"Nettoyage interrompu", L"Cleaning stopped"), K::amber, I_STOP);
            if (A.closing) PostMessageW(A.hwnd, WM_CLOSE, 0, 0);
            break;
        }
    }
}

static Col ACC;
static const Col WHITE = Col(1, 1, 1, 1);

static std::wstring Dec(double v, int digits) {
    std::wstring s = Fmt(digits == 1 ? L"%.1f" : L"%.2f", v);
    for (auto& c : s) if (c == L'.') c = L',';
    return s;
}
static void Spinner(float cx, float cy, float rad, Col c, float w = 2) {
    float a = (float)fmod(X.now * 5.5, 2 * PI);
    G.Arc(cx, cy, rad, a, a + 4.2f, c, w);
    X.anim = true;
}

enum BKind { B_PRIMARY, B_SECONDARY, B_DANGER, B_GHOST, B_INLINE };
static bool Btn(uint32_t id, R r, const std::wstring& label, BKind k, bool enabled = true, bool loading = false, Icon icon = I_COUNT, Col fill = Col(-1, 0, 0, 0)) {
    WState& w = X.W(id);
    if (!w.init) { w.s1.Snap(enabled ? 1.f : 0.4f); w.init = true; }
    bool hov = enabled && !loading && X.Hover(id, r);
    bool click = false;
    if (hov) X.cursor = IDC_HAND;
    if (hov && X.in.pressed) X.active = id;
    if (X.active == id && X.in.released && hov) click = true;
    w.hover.k = 380; w.hover.d = 36;
    w.hover.To(hov ? 1.f : 0.f); w.press.To(X.active == id && X.in.down && hov ? 1.f : 0.f); w.s1.To(enabled ? 1.f : 0.4f);
    X.Step(w.hover); X.Step(w.press); X.Step(w.s1);
    float h = Clamp01(w.hover.x), p = Clamp01(w.press.x);
    float sc = 1 - 0.025f * p;
    G.PushXf(D2D1::Matrix3x2F::Scale(sc, sc, { r.cx(), r.cy() }));
    G.PushAlpha(w.s1.x);
    Col tc = K::ink; float ts = 14; int tw = 600; float rad = 8;
    switch (k) {
    case B_PRIMARY: {
        Col c = fill.r < 0 ? ACC : fill;
        G.FillRR(r, rad, Mix(c, Col(0, 0, 0, 1), 0.14f * h));
        tc = WHITE; ts = 14.5f;
        break; }
    case B_SECONDARY:
        G.FillRR(r, rad, Mix(K::line2, K::ink4, h));
        break;
    case B_DANGER:
        G.FillRR(r, rad, Mix(K::live, Col(0, 0, 0, 1), 0.14f * h));
        tc = WHITE;
        break;
    case B_GHOST:
        rad = 6;
        if (h > 0.01f) G.FillRR(r, rad, K::sel.A(0.6f * h));
        tc = Mix(K::ink3, K::ink, h); ts = 13; tw = 500;
        break;
    case B_INLINE:
        rad = 6;
        G.FillRR(r, rad, Mix(K::line2, K::ink4, h));
        ts = 12.5f;
        break;
    }
    if (loading) Spinner(r.cx(), r.cy(), 7, tc);
    else {
        float lw = label.empty() ? 0 : G.Measure(label, F_UI, ts, tw);
        float iw = icon != I_COUNT ? 16.f + (label.empty() ? 0 : 8.f) : 0.f;
        float x0 = r.cx() - (lw + iw) / 2;
        if (icon != I_COUNT) G.DrawIcon(icon, x0 + 8, r.cy(), 16, tc, 1.8f);
        if (!label.empty()) G.Text(label, R(x0 + iw, r.y, lw + 2, r.h), F_UI, ts, tw, tc);
    }
    G.PopAlpha();
    G.PopXf();
    return click;
}

static int WordLeft(const std::wstring& s, int i) { while (i > 0 && iswspace(s[i - 1])) --i; while (i > 0 && !iswspace(s[i - 1])) --i; return i; }
static int WordRight(const std::wstring& s, int i) { int n = (int)s.size(); while (i < n && !iswspace(s[i])) ++i; while (i < n && iswspace(s[i])) ++i; return i; }
struct TFResult { bool enter = false, changed = false; };

static TFResult Field(uint32_t id, R r, TF& f, const std::wstring& placeholder, bool error = false, float rightPad = 0, bool enabled = true) {
    TFResult res;
    WState& w = X.W(id);
    if (enabled) X.focusOrder.push_back(id);
    X.Step(f.shake);
    r = r.Off(f.shake.x * 0.02f, 0);
    R in = r;
    bool hov = enabled && X.Hover(id, R(in.x, in.y, in.w - rightPad, in.h));
    bool focused = X.focus == id && enabled;
    if (hov) X.cursor = IDC_IBEAM;
    w.s1.k = 300; w.s1.d = 32;
    w.hover.To(hov ? 1.f : 0.f); w.s1.To(focused ? 1.f : 0.f); w.s2.To(error ? 1.f : 0.f);
    X.Step(w.hover); X.Step(w.s1); X.Step(w.s2);
    float fo = Clamp01(w.s1.x), er = Clamp01(w.s2.x);

    G.PushAlpha(enabled ? 1.f : 0.55f);
    G.FillRR(in, 8, K::field);
    Col border = Mix(K::field.A(0), K::sim, fo);
    border = Mix(border, K::red, er * (1 - fo * 0.5f));
    if (border.a > 0.01f) G.StrokeRR(in.In(0.75f), 8, border, 1.5f);

    R ta(in.x + 14, in.y, in.w - 28 - rightPad, in.h);
    std::wstring shown = f.Shown();
    bool masked = f.password && !f.reveal;
    Gfx::Fmt& fm = G.GetFmt(F_UI, masked ? 13.f : 14.5f, 400);
    ComPtr<IDWriteTextLayout> L;
    auto build = [&]() {
        L.Reset();
        G.dw->CreateTextLayout(shown.c_str(), (UINT32)shown.size(), fm.f.Get(), 100000, ta.h, L.GetAddressOf());
        L->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };
    build();
    auto caretPos = [&](int i) { float x, y; DWRITE_HIT_TEST_METRICS m; L->HitTestTextPosition((UINT32)i, FALSE, &x, &y, &m); return x; };
    auto hitIdx = [&](float px) {
        BOOL trailing, inside; DWRITE_HIT_TEST_METRICS m;
        L->HitTestPoint(px - ta.x + f.scroll, ta.h / 2, &trailing, &inside, &m);
        return (int)std::min<UINT32>((UINT32)shown.size(), m.textPosition + (trailing ? m.length : 0));
    };
    if (enabled && X.in.pressed && hov) {
        X.focus = id; X.active = id; X.focusClaimed = true;
        int i = hitIdx(X.in.mx);
        f.caret = i;
        if (GetKeyState(VK_SHIFT) >= 0) f.anchor = i;
        if (X.in.dbl) { f.anchor = 0; f.caret = (int)f.s.size(); }
        f.blinkT = X.now; focused = true;
    } else if (X.active == id && X.in.down) { f.caret = hitIdx(X.in.mx); f.blinkT = X.now; }

    if (focused) {
        if (!X.in.chars.empty() || !X.in.keys.empty()) f.blinkT = X.now;
        auto selA = [&]() { return std::min(f.caret, f.anchor); };
        auto selB = [&]() { return std::max(f.caret, f.anchor); };
        auto eraseSel = [&]() { int a = selA(), b = selB(); if (a != b) { f.s.erase(a, b - a); f.caret = f.anchor = a; res.changed = true; return true; } return false; };
        auto insert = [&](std::wstring t) {
            std::wstring c;
            for (wchar_t ch : t) if (ch >= 32 && ch != 127) c += ch; else if (ch == L'\t' || ch == L'\n') c += L' ';
            eraseSel();
            int room = f.maxLen - (int)f.s.size();
            if (room <= 0) return;
            if ((int)c.size() > room) c.resize(room);
            f.s.insert(f.caret, c); f.caret += (int)c.size(); f.anchor = f.caret; res.changed = true;
        };
        for (auto& k : X.in.keys) {
            int n = (int)f.s.size();
            switch (k.vk) {
            case VK_LEFT:
                if (!k.shift && f.caret != f.anchor) f.caret = f.anchor = selA();
                else { f.caret = k.ctrl ? WordLeft(f.s, f.caret) : std::max(0, f.caret - 1); if (!k.shift) f.anchor = f.caret; }
                break;
            case VK_RIGHT:
                if (!k.shift && f.caret != f.anchor) f.caret = f.anchor = selB();
                else { f.caret = k.ctrl ? WordRight(f.s, f.caret) : std::min(n, f.caret + 1); if (!k.shift) f.anchor = f.caret; }
                break;
            case VK_HOME: f.caret = 0; if (!k.shift) f.anchor = 0; break;
            case VK_END: f.caret = n; if (!k.shift) f.anchor = n; break;
            case VK_BACK:
                if (!eraseSel() && f.caret > 0) { int a = k.ctrl ? WordLeft(f.s, f.caret) : f.caret - 1; f.s.erase(a, f.caret - a); f.caret = f.anchor = a; res.changed = true; }
                break;
            case VK_DELETE:
                if (!eraseSel() && f.caret < n) { int b = k.ctrl ? WordRight(f.s, f.caret) : f.caret + 1; f.s.erase(f.caret, b - f.caret); res.changed = true; }
                break;
            case VK_RETURN: res.enter = true; break;
            case 'A': if (k.ctrl) { f.anchor = 0; f.caret = n; } break;
            case 'C': if (k.ctrl && !masked && selA() != selB()) ClipboardSet(A.hwnd, f.s.substr(selA(), selB() - selA())); break;
            case 'X': if (k.ctrl && !masked && selA() != selB()) { ClipboardSet(A.hwnd, f.s.substr(selA(), selB() - selA())); eraseSel(); } break;
            case 'V': if (k.ctrl) { std::wstring c = ClipboardGet(A.hwnd); size_t a = c.find_first_not_of(L" \t\r\n"), b = c.find_last_not_of(L" \t\r\n"); if (a != std::wstring::npos) insert(c.substr(a, b - a + 1)); } break;
            }
        }
        if (!X.in.chars.empty()) insert(X.in.chars);
        if (res.changed) { shown = f.Shown(); build(); }
    }
    f.caret = std::min(f.caret, (int)f.s.size()); f.anchor = std::min(f.anchor, (int)f.s.size());
    float cx = caretPos(f.caret);
    if (cx - f.scroll > ta.w - 2) f.scroll = cx - ta.w + 2;
    if (cx - f.scroll < 0) f.scroll = cx;
    DWRITE_TEXT_METRICS tm; L->GetMetrics(&tm);
    f.scroll = std::max(0.f, std::min(f.scroll, std::max(0.f, tm.widthIncludingTrailingWhitespace - ta.w + 2)));
    if (!focused) f.scroll = 0;
    bool overflow = !focused && tm.widthIncludingTrailingWhitespace > ta.w;
    f.caretX.To(cx); if (!focused) f.caretX.Snap(cx);
    X.Step(f.caretX);

    G.PushClip(R(ta.x - 1, ta.y, ta.w + 2, ta.h));
    if (focused && f.caret != f.anchor) {
        int a = std::min(f.caret, f.anchor), b = std::max(f.caret, f.anchor);
        UINT32 cnt = 0; L->HitTestTextRange(a, b - a, 0, 0, nullptr, 0, &cnt);
        std::vector<DWRITE_HIT_TEST_METRICS> ms(cnt);
        if (cnt) L->HitTestTextRange(a, b - a, 0, 0, ms.data(), cnt, &cnt);
        for (auto& m : ms) G.FillRR(R(ta.x + m.left - f.scroll, in.cy() - 10, m.width, 20), 3, ACC.A(0.35f));
    }
    if (f.s.empty()) G.Text(placeholder, ta, F_UI, 14.5f, 400, K::ink4);
    else G.rt->DrawTextLayout({ ta.x - f.scroll, ta.y }, L.Get(), G.B(K::ink), D2D1_DRAW_TEXT_OPTIONS_NONE);
    if (focused) {
        double ph = fmod(X.now - f.blinkT, 1.06);
        bool vis = ph < 0.6;
        X.Wake(X.now + (vis ? 0.6 - ph : 1.06 - ph) + 0.001);
        if (vis) G.FillRR(R(ta.x + f.caretX.x - f.scroll, in.cy() - 9, 1.6f, 18), 0.8f, ACC);
    }
    if (overflow) G.Gradient(R(ta.r() - 30, ta.y, 31, ta.h), K::field.A(0), K::field, false);
    G.PopClip();
    G.PopAlpha();
    return res;
}

static bool Toggle(uint32_t id, R hit, R sw, bool& v, bool enabled) {
    WState& w = X.W(id);
    if (!w.init) { w.s1.Snap(v ? 1.f : 0.f); w.init = true; }
    bool hov = enabled && X.Hover(id, hit);
    bool changed = false;
    if (hov) X.cursor = IDC_HAND;
    if (hov && X.in.pressed) X.active = id;
    if (X.active == id && X.in.released && hov) { v = !v; changed = true; }
    w.s1.k = 420; w.s1.d = 30;
    w.s1.To(v ? 1.f : 0.f); w.hover.To(hov ? 1.f : 0.f);
    X.Step(w.s1); X.Step(w.hover);
    float s = w.s1.x, sc = Clamp01(s);
    G.PushAlpha(enabled ? 1.f : 0.45f);
    Col on = Mix(K::green, Hex(0x1A8B4B), 0.6f * w.hover.x), off = Mix(Hex(0x80848E), Hex(0x6D6F78), w.hover.x);
    Col bc = Mix(off, on, sc);
    G.FillRR(sw, sw.h / 2, bc);
    float kr = sw.h / 2 - 3, kx = Lerp(sw.x + sw.h / 2, sw.r() - sw.h / 2, s);
    G.Circle(kx, sw.cy(), kr, WHITE);
    if (sc > 0.5f) G.DrawIcon(I_CHECK, kx, sw.cy(), kr * 1.15f, bc.A((sc - 0.5f) * 2), 2.4f);
    else G.DrawIcon(I_X, kx, sw.cy(), kr * 0.95f, bc.A((0.5f - sc) * 2), 2.4f);
    G.PopAlpha();
    return changed;
}

static bool Slider(uint32_t id, R r, float& v, float lo, float hi, float step, bool enabled) {
    WState& w = X.W(id);
    bool hov = enabled && X.Hover(id, r);
    if (hov) X.cursor = IDC_HAND;
    if (hov && X.in.pressed) X.active = id;
    bool changed = false, drag = enabled && X.active == id && X.in.down;
    if (drag) {
        float t = Clamp01((X.in.mx - r.x) / r.w);
        float nv = lo + roundf(t * (hi - lo) / step) * step;
        if (fabsf(nv - v) > 1e-4f) { v = nv; changed = true; }
    }
    float t = (v - lo) / (hi - lo);
    if (!w.init) { w.s1.Snap(t); w.init = true; }
    w.s1.k = 520; w.s1.d = 40;
    w.s1.To(t); w.hover.To(hov || drag ? 1.f : 0.f);
    X.Step(w.s1); X.Step(w.hover);
    float cy = r.cy(), hx = r.x + r.w * w.s1.x;
    G.PushAlpha(enabled ? 1.f : 0.45f);
    G.FillRR(R(r.x, cy - 4, r.w, 8), 4, K::line2);
    G.FillRR(R(r.x, cy - 4, hx - r.x, 8), 4, K::sim);
    float kh = 22 + 2 * w.hover.x;
    G.FillRR(R(hx - 6, cy - kh / 2 + 1, 12, kh), 4, Col(0, 0, 0, 0.3f));
    G.FillRR(R(hx - 5, cy - kh / 2, 10, kh), 3.5f, WHITE);
    G.PopAlpha();
    return changed;
}

static bool Tabs2(uint32_t id, R r, int& sel, const wchar_t* a, const wchar_t* b) {
    WState& w = X.W(id);
    if (!w.init) { w.s1.Snap((float)sel); w.init = true; }
    bool hov = X.Hover(id, r);
    bool click = false;
    if (hov) X.cursor = IDC_HAND;
    if (hov && X.in.pressed) X.active = id;
    if (X.active == id && X.in.released && hov) { int ns = X.in.mx < r.cx() ? 0 : 1; if (ns != sel) { sel = ns; click = true; } }
    w.s1.k = 420; w.s1.d = 36;
    w.s1.To((float)sel); X.Step(w.s1);
    G.FillRR(r, 8, K::field);
    float hw = (r.w - 6) / 2;
    G.FillRR(R(r.x + 3 + hw * w.s1.x, r.y + 3, hw, r.h - 6), 6, K::sel);
    G.Text(a, R(r.x + 3, r.y, hw, r.h), F_UI, 13, 600, Mix(K::ink, K::ink3, Clamp01(w.s1.x)), AC);
    G.Text(b, R(r.x + 3 + hw, r.y, hw, r.h), F_UI, 13, 600, Mix(K::ink3, K::ink, Clamp01(w.s1.x)), AC);
    return click;
}

static float Reveal(int i) {
    if (A.introDone) return 1;
    float t = (float)(X.now - A.introT0) - 0.62f - i * 0.06f;
    return EaseOutCubic(t / 0.5f);
}
struct RevealScope {
    RevealScope(int i) { float f = Reveal(i); G.PushAlpha(f); G.PushXf(D2D1::Matrix3x2F::Translation(0, (1 - f) * 10)); }
    ~RevealScope() { G.PopXf(); G.PopAlpha(); }
};

static void RoundImage(ID2D1Bitmap* bmp, R r) {
    ComPtr<ID2D1BitmapBrush> bb;
    if (FAILED(G.rt->CreateBitmapBrush(bmp, bb.GetAddressOf()))) return;
    D2D1_SIZE_F s = bmp->GetSize();
    bb->SetTransform(D2D1::Matrix3x2F::Scale(r.w / s.width, r.h / s.height) * D2D1::Matrix3x2F::Translation(r.x, r.y));
    bb->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    bb->SetOpacity(G.alpha);
    G.rt->FillEllipse(D2D1::Ellipse({ r.cx(), r.cy() }, r.w / 2, r.h / 2), bb.Get());
}
static void Avatar(R r) {
    if (A.avatarSrc && !A.avatarBmp) G.rt->CreateBitmapFromWicBitmap(A.avatarSrc.Get(), nullptr, A.avatarBmp.GetAddressOf());
    if (A.avatarBmp) RoundImage(A.avatarBmp.Get(), r);
    else {
        G.Circle(r.cx(), r.cy(), r.w / 2, K::sim);
        std::wstring n = A.user.Display();
        G.Text(n.empty() ? L"?" : n.substr(0, 1), r, F_UI, r.w * 0.5f, 600, K::ink, AC);
    }
}

static void DrawTitleBar(float W) {
    const float H = 44;
    A.capRect = R(0, 0, W, H);
    if (A.logoSrc && !A.logoBmp) G.rt->CreateBitmapFromWicBitmap(A.logoSrc.Get(), nullptr, A.logoBmp.GetAddressOf());
    R lg(18, H / 2 - 10, 20, 20);
    if (A.logoBmp) G.rt->DrawBitmap(A.logoBmp.Get(), lg.D(), G.alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    else G.FillRR(lg, 5, ACC);
    G.Text(L"ZerkoCleaner", R(46, 0, 200, H), F_UI, 13, 700, K::ink3);

    float bw = 46;
    A.closeBtn = R(W - bw, 0, bw, H); A.maxBtn = R(W - 2 * bw, 0, bw, H); A.minBtn = R(W - 3 * bw, 0, bw, H);
    auto wbtn = [&](uint32_t id, R r, int kind, bool forceHover) {
        WState& w = X.W(id);
        bool hov = forceHover || X.Hover(id, r);
        bool click = false;
        if (hov && X.in.pressed) X.active = id;
        if (X.active == id && X.in.released && hov) click = true;
        w.hover.To(hov ? 1.f : 0.f); X.Step(w.hover);
        float hx = Clamp01(w.hover.x);
        if (hx > 0.01f) G.Fill(r, (kind == 2 ? Hex(0xDA373C) : Hex(0x2B2D31)).A(hx));
        Col c = Mix(K::ink2, K::ink, hx);
        float cx = r.cx(), cy = r.cy();
        if (kind == 0) G.Fill(R(cx - 5, G.Snap(cy), 10, 1), c);
        else if (kind == 1) {
            if (A.hwnd && IsZoomed(A.hwnd)) { G.StrokeRR(R(cx - 3, cy - 5, 8, 8), 1.5f, c); G.FillRR(R(cx - 5, cy - 3, 8, 8), 1.5f, hx > 0.5f ? Hex(0x2B2D31) : K::bg); G.StrokeRR(R(cx - 5, cy - 3, 8, 8), 1.5f, c); }
            else G.StrokeRR(R(cx - 5, cy - 5, 10, 10), 1.5f, c);
        } else { G.Line(cx - 5, cy - 5, cx + 5, cy + 5, c, 1); G.Line(cx + 5, cy - 5, cx - 5, cy + 5, c, 1); }
        return click;
    };
    int lang = g_langEN ? 1 : 0;
    if (Tabs2(Hash("lang"), R(A.minBtn.x - 16 - 92, H / 2 - 14, 92, 28), lang, L"FR", L"EN")) { g_langEN = lang == 1; SaveSettings(); }
    if (wbtn(Hash("wmin"), A.minBtn, 0, false)) ShowWindow(A.hwnd, SW_MINIMIZE);
    wbtn(Hash("wmax"), A.maxBtn, 1, A.maxHover);
    if (wbtn(Hash("wclose"), A.closeBtn, 2, false)) PostMessageW(A.hwnd, WM_CLOSE, 0, 0);
}

static void FieldLabel(const std::wstring& s, float x, float y, float w) {
    std::wstring u = s;
    if (!u.empty()) CharUpperBuffW(&u[0], (DWORD)u.size());
    G.Text(u, R(x, y, w, 18), F_UI, 12, 700, K::ink2, AL, 0.2f);
}
static void Hint(const std::wstring& s, R r, Col c, Icon ic = I_COUNT, bool spin = false) {
    float x = r.x;
    if (spin) { Spinner(x + 6, r.cy(), 5, c, 1.6f); x += 18; }
    else if (ic != I_COUNT) { G.DrawIcon(ic, x + 7, r.cy(), 14, c, 2); x += 20; }
    G.Text(s, R(x, r.y, r.r() - x, r.h), F_UI, 12.5f, 400, c);
}

static const wchar_t* ChanSub(int type) {
    switch (type) {
    case 0: return TR(L"Salon textuel", L"Text channel");
    case 1: return TR(L"Message privé", L"Direct message");
    case 2: return TR(L"Salon vocal", L"Voice channel");
    case 3: return TR(L"Groupe privé", L"Group DM");
    case 5: return TR(L"Salon d'annonces", L"Announcement channel");
    case 10: case 11: case 12: return TR(L"Fil de discussion", L"Thread");
    case 15: return TR(L"Forum", L"Forum");
    default: return TR(L"Salon", L"Channel");
    }
}
static bool IsDM(int type) { return type == 1 || type == 3; }
static std::wstring Initials(const std::wstring& n) {
    std::wstring r;
    bool start = true;
    for (wchar_t c : n) {
        if (iswalnum(c)) { if (start && r.size() < 2) r += (wchar_t)towupper(c); start = false; }
        else start = true;
    }
    return r.empty() ? L"#" : r;
}

static bool TargetCard(uint32_t id, R r, const wchar_t* glyph, const wchar_t* title, const wchar_t* sub, bool selected, bool enabled) {
    WState& w = X.W(id);
    if (!w.init) { w.s1.Snap(selected ? 1.f : 0.f); w.init = true; }
    bool hov = enabled && X.Hover(id, r);
    bool click = false;
    if (hov) X.cursor = IDC_HAND;
    if (hov && X.in.pressed) X.active = id;
    if (X.active == id && X.in.released && hov) click = true;
    w.s1.k = 380; w.s1.d = 34;
    w.s1.To(selected ? 1.f : 0.f); w.hover.To(hov ? 1.f : 0.f); w.press.To(X.active == id && X.in.down && hov ? 1.f : 0.f);
    X.Step(w.s1); X.Step(w.hover); X.Step(w.press);
    float s = Clamp01(w.s1.x), h = Clamp01(w.hover.x);
    float sc = 1 - 0.02f * Clamp01(w.press.x);
    G.PushXf(D2D1::Matrix3x2F::Scale(sc, sc, { r.cx(), r.cy() }));
    G.PushAlpha(enabled ? 1.f : 0.55f);
    G.FillRR(r, 8, Mix(Mix(K::field, Hex(0x26282C), h), K::sel, s));
    if (s > 0.01f) G.StrokeRR(r.In(1), 7, K::sim.A(s), 2);
    G.Text(glyph, R(r.x + 14, r.y + 10, 30, 26), F_DISPLAY, 21, 700, Mix(K::ink4, K::ink2, s));
    G.Text(title, R(r.x + 14, r.y + 38, r.w - 20, 20), F_UI, 14, 700, Mix(K::ink2, K::ink, std::max(s, h)));
    G.Text(sub, R(r.x + 14, r.y + 57, r.w - 20, 18), F_UI, 12, 400, K::ink3);
    G.PopAlpha();
    G.PopXf();
    return click;
}

static void DrawLeft(R C) {
    const float pad = 16, bottomH = 108;
    float x = C.x + pad, w = C.w - pad * 2;
    R sc(C.x, C.y, C.w, C.h - bottomH);
    bool hovLeft = X.layer == X.inputLayer && sc.Has(X.in.mx, X.in.my);
    float maxScroll = std::max(0.f, A.leftContentH - sc.h);
    if (hovLeft && X.in.wheel != 0) A.leftScroll.To(std::max(0.f, std::min(maxScroll, A.leftScroll.t - X.in.wheel * 60)));
    A.leftScroll.t = std::max(0.f, std::min(maxScroll, A.leftScroll.t));
    X.Step(A.leftScroll);
    G.PushClip(sc);
    float y0 = C.y + 20 - A.leftScroll.x, y = y0;
    bool locked = Running();
    bool s1 = A.user.valid, s2 = A.chan.ok && A.chanId == ChannelParsed() && !A.chanId.empty();

    G.Text(TR(L"Nettoyer mes messages", L"Clean my messages"), R(x, y, w, 28), F_DISPLAY, 20, 700, K::ink);
    G.TextWrap(TR(L"Supprime tes propres messages dans un salon ou dans tes MP.", L"Delete your own messages in a channel or in your DMs."), R(x, y + 29, w, 36), F_UI, 13, 400, K::ink3);
    y += 76;

    if (s1) {
        R cd(x, y, w, 64);
        G.FillRR(cd, 8, K::card);
        R av(cd.x + 12, cd.y + 12, 40, 40);
        Avatar(av);
        G.Circle(av.r() - 5, av.b() - 5, 8, K::card);
        G.Circle(av.r() - 5, av.b() - 5, 5.5f, K::green);
        float bw = 84;
        G.Text(A.user.Display(), R(cd.x + 64, cd.y + 12, w - 64 - bw - 8, 22), F_UI, 15, 700, K::ink);
        std::wstring un = A.user.username.empty() ? std::wstring() : L"  ·  @" + Utf8ToW(A.user.username);
        G.Text(std::wstring(TR(L"Connecté", L"Connected")) + un, R(cd.x + 64, cd.y + 34, w - 64 - bw - 8, 18), F_UI, 12.5f, 400, K::ink3);
        if (Btn(Hash("chgacc"), R(cd.r() - 10 - bw, cd.cy() - 15, bw, 30), TR(L"Changer", L"Change"), B_GHOST, !locked)) {
            A.user = UserInfo(); A.userToken.clear(); A.avatarSrc.Reset(); A.avatarBmp.Reset();
            A.token.caret = A.token.anchor = (int)A.token.s.size();
            X.focus = Hash("tok"); X.focusClaimed = true;
        }
        y += 64 + 24;
    } else {
        FieldLabel(TR(L"Token Discord", L"Discord token"), x, y, w);
        y += 24;
        A.token.password = true; A.token.maxLen = 200;
        R box(x, y, w, 44);
        TFResult r = Field(Hash("tok"), box, A.token, TR(L"Colle ton token ici", L"Paste your token here"), false, 116.f, !locked);
        if (r.enter) VerifyToken();
        float bx = box.r() - 8;
        if (Btn(Hash("vtok"), R(bx - 76, box.y + 7, 76, 30), TR(L"Vérifier", L"Verify"), B_INLINE, !locked && !A.token.s.empty(), A.verifying)) VerifyToken();
        bx -= 82;
        if (Btn(Hash("eye"), R(bx - 32, box.y + 7, 32, 30), L"", B_GHOST, true, false, A.token.reveal ? I_EYEOFF : I_EYE)) A.token.reveal = !A.token.reveal;
        y += 52;
        R hr(x, y, w, 22);
        if (A.verifying) Hint(TR(L"Vérification…", L"Checking…"), hr, K::ink3, I_COUNT, true);
        else Hint(TR(L"Ton token reste sur ce PC, il n'est jamais enregistré.", L"Your token stays on this PC and is never saved."), hr, K::ink3, I_LOCK);
        y += 40;
    }

    FieldLabel(TR(L"Que veux-tu nettoyer ?", L"What do you want to clean?"), x, y, w);
    y += 26;
    {
        float cw = (w - 10) / 2;
        if (TargetCard(Hash("tg0"), R(x, y, cw, 80), L"#", TR(L"Un salon", L"One channel"), TR(L"Serveur ou MP", L"Server or DM"), !A.allDMs, !locked) && A.allDMs) { A.allDMs = false; SaveSettings(); }
        if (TargetCard(Hash("tg1"), R(x + cw + 10, y, cw, 80), L"@", TR(L"Tous mes MP", L"All my DMs"), TR(L"D'un seul coup", L"All at once"), A.allDMs, !locked) && !A.allDMs) { A.allDMs = true; SaveSettings(); }
        y += 80 + 14;
    }
    std::string parsed = ChannelParsed();
    if (A.allDMs) {
        R info(x, y, w, 62);
        G.FillRR(info, 8, K::card);
        G.Circle(info.x + 30, info.cy(), 18, K::sim);
        G.Text(L"@", R(info.x + 12, info.y, 36, info.h), F_DISPLAY, 17, 700, WHITE, AC);
        G.TextWrap(TR(L"Toutes tes conversations privées, une par une, des plus récentes aux plus anciennes.",
                      L"All your private conversations, one by one, newest first."),
                   R(info.x + 60, info.y + 12, w - 72, 40), F_UI, 12.5f, 500, K::ink2);
        y += 62 + 22;
    } else if (s2) {
        R cd(x, y, w, 62);
        G.FillRR(cd, 8, K::card);
        R ic(cd.x + 12, cd.y + 12, 38, 38);
        bool dm = IsDM(A.chan.type);
        std::wstring nm = A.chan.Display();
        if (dm) { G.Circle(ic.cx(), ic.cy(), 19, K::sim); G.Text(L"@", ic, F_DISPLAY, 17, 700, WHITE, AC); }
        else { G.FillRR(ic, 13, K::sim); G.Text(Initials(nm), ic, F_UI, 13, 700, WHITE, AC); }
        float bw = 84;
        G.Text((dm ? L"" : L"# ") + nm, R(cd.x + 62, cd.y + 12, w - 62 - bw - 8, 22), F_UI, 14.5f, 700, K::ink);
        G.Text(ChanSub(A.chan.type), R(cd.x + 62, cd.y + 33, w - 62 - bw - 8, 18), F_UI, 12.5f, 400, K::ink3);
        if (Btn(Hash("chgchan"), R(cd.r() - 10 - bw, cd.cy() - 15, bw, 30), TR(L"Changer", L"Change"), B_GHOST, !locked)) {
            A.chan = ChannelInfo(); A.chanId.clear();
            X.focus = Hash("chan"); X.focusClaimed = true;
        }
        y += 62 + 22;
    } else {
        FieldLabel(TR(L"Lien ou ID du salon", L"Channel link or ID"), x, y, w);
        y += 24;
        bool err = (A.chanError != 0 && !A.channel.s.empty()) || (!A.channel.s.empty() && parsed.empty() && X.focus != Hash("chan"));
        A.channel.maxLen = 300;
        R box(x, y, w, 44);
        TFResult r = Field(Hash("chan"), box, A.channel, L"discord.com/channels/…", err, 88.f, !locked);
        if (r.changed) A.chanError = 0;
        if (r.enter) VerifyChannel();
        if (Btn(Hash("vchan"), R(box.r() - 84, box.y + 7, 76, 30), TR(L"Vérifier", L"Verify"), B_INLINE, !locked && !parsed.empty(), A.chanVerifying)) VerifyChannel();
        y += 52;
        R hr(x, y, w, 22);
        if (A.chanVerifying) Hint(TR(L"Vérification…", L"Checking…"), hr, K::ink3, I_COUNT, true);
        else if (A.channel.s.empty()) Hint(TR(L"Clic droit sur le salon, puis « Copier l'identifiant ».", L"Right-click the channel, then \"Copy Channel ID\"."), hr, K::ink3, I_INFO);
        else if (parsed.empty()) Hint(TR(L"Ce n'est pas un lien ou un ID valide.", L"This is not a valid link or ID."), hr, K::red, I_ALERT);
        else if (A.chanError == 2) Hint(TR(L"Salon introuvable ou inaccessible.", L"Channel not found or unreachable."), hr, K::red, I_ALERT);
        else Hint(TR(L"ID détecté. Clique sur Vérifier pour voir le salon.", L"ID detected. Click Verify to see the channel."), hr, K::ink3, I_INFO);
        y += 40;
    }

    G.Fill(R(x, y, w, 1), K::line);
    y += 20;

    {
        R row(x, y, w, 46);
        G.Text(TR(L"Mode simulation", L"Simulation mode"), R(x, y, w - 60, 22), F_UI, 14.5f, 600, K::ink);
        G.Text(A.dry ? TR(L"Compte tes messages sans rien supprimer.", L"Counts your messages without deleting anything.")
                     : TR(L"Désactivé : les messages seront vraiment supprimés.", L"Off: messages will really be deleted."),
               R(x, y + 22, w - 60, 20), F_UI, 12.5f, 400, A.dry ? K::ink3 : K::red);
        if (Toggle(Hash("dry"), row, R(x + w - 42, y + 9, 42, 26), A.dry, !locked)) SaveSettings();
        y += 60;
    }
    {
        R row(x, y, w, 46);
        G.Text(TR(L"Sauvegarder avant de supprimer", L"Back up before deleting"), R(x, y, w - 60, 22), F_UI, 14.5f, 600, K::ink);
        G.Text(!A.backup ? TR(L"Aucune copie ne sera gardée.", L"No copy will be kept.")
                         : TR(L"Copie texte dans Documents\\ZerkoCleaner.", L"Text copy in Documents\\ZerkoCleaner."),
               R(x, y + 22, w - 60, 20), F_UI, 12.5f, 400, A.backup ? K::ink3 : K::amber);
        if (Toggle(Hash("backup"), row, R(x + w - 42, y + 9, 42, 26), A.backup, !locked)) SaveSettings();
        y += 60;
    }
    {
        G.Text(TR(L"Délai entre suppressions", L"Delay between deletions"), R(x, y, w - 80, 22), F_UI, 14.5f, 600, K::ink);
        G.Text((g_langEN ? Fmt(L"%.1f", A.delay) : Dec(A.delay, 1)) + L" s", R(x + w - 80, y, 80, 22), F_UI, 14.5f, 600, K::ink, AR);
        y += 32;
        Slider(Hash("delay"), R(x + 6, y, w - 12, 24), A.delay, 0.5f, 3.0f, 0.1f, !locked);
        y += 30;
        G.Text(TR(L"S'ajuste tout seul si Discord ralentit.", L"Adjusts itself if Discord slows down."), R(x, y, w, 20), F_UI, 12.5f, 400, K::ink3);
        y += 34;
    }

    {
        uint32_t fid = Hash("filters");
        R fh(x - 8, y, w + 16, 36);
        WState& fw = X.W(fid);
        bool fhov = X.Hover(fid, fh);
        if (fhov) X.cursor = IDC_HAND;
        if (fhov && X.in.pressed) X.active = fid;
        if (X.active == fid && X.in.released && fhov) A.filtersOpen = !A.filtersOpen;
        fw.hover.To(fhov ? 1.f : 0.f); X.Step(fw.hover);
        A.filtersA.k = 320; A.filtersA.d = 36;
        A.filtersA.To(A.filtersOpen ? 1.f : 0.f); X.Step(A.filtersA);
        if (fw.hover.x > 0.01f) G.FillRR(fh, 6, K::sel.A(0.5f * fw.hover.x));
        G.Text(TR(L"Plus d'options", L"More options"), R(x, y, 200, 36), F_UI, 14, 600, Mix(K::ink2, K::ink, fw.hover.x));
        int nf = ActiveFilters();
        if (nf) {
            std::wstring bt = (g_langEN ? Fmt(L"%d active", nf) : Fmt(L"%d actif%s", nf, nf > 1 ? L"s" : L""));
            float bw = G.Measure(bt, F_UI, 11.5f, 700) + 14;
            R b(x + G.Measure(TR(L"Plus d'options", L"More options"), F_UI, 14, 600) + 10, y + 9, bw, 18);
            G.FillRR(b, 9, K::red); G.Text(bt, b, F_UI, 11.5f, 700, WHITE, AC);
        }
        float fo = A.filtersA.x;
        G.PushXf(D2D1::Matrix3x2F::Rotation(-90 * (1 - Clamp01(fo)), { x + w - 8, y + 18 }));
        G.DrawIcon(I_CHEVRON, x + w - 8, y + 18, 14, K::ink2, 2);
        G.PopXf();
        y += 44;

        const float FH = 190;
        if (fo > 0.005f) {
            G.PushClip(R(C.x, y, C.w, FH * Clamp01(fo)));
            G.PushAlpha(Clamp01(fo));
            float yy = y + 4 - (1 - Clamp01(fo)) * 12;
            bool en = !locked && fo > 0.9f;
            A.contains.maxLen = 200;
            FieldLabel(TR(L"Seulement les messages qui contiennent", L"Only messages containing"), x, yy, w);
            Field(Hash("contains"), R(x, yy + 24, w, 42), A.contains, TR(L"Tous les messages", L"All messages"), false, 0, en);
            yy += 78;
            bool aOk = DateOk(A.after, false), bOk = DateOk(A.before, true), ord = DatesOrderOk();
            A.after.maxLen = 10; A.before.maxLen = 10;
            float hw = (w - 12) / 2;
            FieldLabel(TR(L"Après le", L"After"), x, yy, hw);
            FieldLabel(TR(L"Avant le", L"Before"), x + hw + 12, yy, hw);
            Field(Hash("after"), R(x, yy + 24, hw, 42), A.after, TR(L"AAAA-MM-JJ", L"YYYY-MM-DD"), !aOk || !ord, 0, en);
            Field(Hash("before"), R(x + hw + 12, yy + 24, hw, 42), A.before, TR(L"AAAA-MM-JJ", L"YYYY-MM-DD"), !bOk || !ord, 0, en);
            yy += 72;
            if (!aOk || !bOk) Hint(TR(L"Date invalide : écris-la comme 2024-01-31.", L"Invalid date: write it like 2024-01-31."), R(x, yy, w, 20), K::red, I_ALERT);
            else if (!ord) Hint(TR(L"La date « après » doit venir avant la date « avant ».", L"The \"after\" date must come before the \"before\" date."), R(x, yy, w, 20), K::red, I_ALERT);
            else Hint(TR(L"Laisse vide pour ne pas filtrer.", L"Leave empty to not filter."), R(x, yy, w, 20), K::ink3);
            G.PopAlpha();
            G.PopClip();
        }
        y += FH * Clamp01(fo) + 8;
    }
    A.leftContentH = y - y0 + 20;
    G.PopClip();
    if (A.leftScroll.x > 1) G.Gradient(R(sc.x, sc.y, sc.w, 20), K::panel, K::panel.A(0), true);
    if (A.leftScroll.x < maxScroll - 1) G.Gradient(R(sc.x, sc.b() - 20, sc.w, 20), K::panel.A(0), K::panel, true);
    if (maxScroll > 1) {
        float th = std::max(28.f, sc.h * sc.h / A.leftContentH);
        float ty = sc.y + 6 + (sc.h - 12 - th) * Clamp01(A.leftScroll.x / maxScroll);
        G.FillRR(R(sc.r() - 6, ty, 4, th), 2, hovLeft ? K::bg : K::bg.A(0.6f));
    }

    R bt(C.x, C.b() - bottomH, C.w, bottomH);
    G.Fill(bt, K::card);
    R br(x, bt.y + 16, w, 46);
    A.runA.To(Running() ? 1.f : 0.f); X.Step(A.runA);
    float ra = Clamp01(A.runA.x);
    bool ready = !A.token.s.empty() && (A.allDMs || !ChannelParsed().empty());
    if (ra < 0.999f) {
        G.PushAlpha(1 - ra); G.PushXf(D2D1::Matrix3x2F::Translation(0, -8 * ra));
        X.layer += ra > 0.5f ? 50 : 0;
        std::wstring lbl = A.dry ? TR(L"Lancer la simulation", L"Start simulation") : TR(L"Supprimer mes messages", L"Delete my messages");
        if (A.phase == P_DONE || A.phase == P_STOPPED) lbl = A.dry ? TR(L"Relancer la simulation", L"Run simulation again") : TR(L"Relancer la suppression", L"Delete again");
        if (Btn(Hash("start"), br, lbl, B_PRIMARY, ready, false, A.dry ? I_PLAY : I_TRASH)) StartClicked();
        X.layer -= ra > 0.5f ? 50 : 0;
        G.PopXf(); G.PopAlpha();
    }
    if (ra > 0.001f) {
        G.PushAlpha(ra); G.PushXf(D2D1::Matrix3x2F::Translation(0, 8 * (1 - ra)));
        X.layer += ra < 0.5f ? 50 : 0;
        float hw = (br.w - 10) / 2;
        bool starting = A.phase == P_STARTING;
        if (Btn(Hash("pause"), R(br.x, br.y, hw, br.h), A.paused ? TR(L"Reprendre", L"Resume") : TR(L"Pause", L"Pause"), B_SECONDARY, !starting, starting, A.paused ? I_PLAY : I_PAUSE)) TogglePause();
        if (Btn(Hash("stop"), R(br.x + hw + 10, br.y, hw, br.h), A.ctl->stop ? TR(L"Arrêt…", L"Stopping…") : TR(L"Arrêter", L"Stop"), B_DANGER, !A.ctl->stop, false, I_STOP)) StopRun();
        X.layer -= ra < 0.5f ? 50 : 0;
        G.PopXf(); G.PopAlpha();
    }
    G.Text(TR(L"Outil non officiel, contraire aux règles de Discord.", L"Unofficial tool, against Discord's rules."), R(x, br.b() + 12, w, 18), F_UI, 11.5f, 400, K::ink4, AC);
}

static void ItemLook(ItemKind k, Col& c, Icon& ic, std::wstring& tag) {
    switch (k) {
    case ItemKind::Deleted: c = K::red; ic = I_CHECK; tag = TR(L"Supprimé", L"Deleted"); break;
    case ItemKind::Sim: c = Mix(K::sim, WHITE, 0.25f); ic = I_CHECK; tag = TR(L"Trouvé", L"Found"); break;
    case ItemKind::Gone: c = K::ink3; ic = I_MIN; tag = TR(L"Déjà supprimé", L"Already gone"); break;
    case ItemKind::Forbidden: c = K::amber; ic = I_BAN; tag = TR(L"Impossible", L"Not allowed"); break;
    default: c = K::red; ic = I_X; tag = TR(L"Échec", L"Failed"); break;
    }
}

static long long NowMs() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    return (long long)(u.QuadPart / 10000) - 11644473600000LL;
}
static long long MsgMs(const std::string& id) {
    long long v = _strtoi64(id.c_str(), nullptr, 10);
    return v > 0 ? (v >> 22) + 1420070400000LL : 0;
}
static SYSTEMTIME LocalFromMs(long long ms) {
    ULARGE_INTEGER u; u.QuadPart = (ULONGLONG)(ms + 11644473600000LL) * 10000ULL;
    FILETIME ft; ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
    SYSTEMTIME s{}, l{};
    FileTimeToSystemTime(&ft, &s);
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &s, &l)) l = s;
    return l;
}
static int DayKey(const SYSTEMTIME& s) { return s.wYear * 400 + s.wMonth * 32 + s.wDay; }
static std::wstring DayText(const SYSTEMTIME& s) {
    static const wchar_t* fr[] = { L"janvier", L"février", L"mars", L"avril", L"mai", L"juin", L"juillet", L"août", L"septembre", L"octobre", L"novembre", L"décembre" };
    static const wchar_t* en[] = { L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December" };
    int m = std::max(1, std::min(12, (int)s.wMonth)) - 1;
    return g_langEN ? Fmt(L"%s %d, %d", en[m], s.wDay, s.wYear) : Fmt(L"%d %s %d", s.wDay, fr[m], s.wYear);
}
static std::wstring MsgStamp(long long ms) {
    if (!ms) return L"";
    SYSTEMTIME l = LocalFromMs(ms), today = LocalFromMs(NowMs()), yest = LocalFromMs(NowMs() - 86400000LL);
    if (DayKey(l) == DayKey(today)) return Fmt(TR(L"aujourd'hui à %02d:%02d", L"Today at %02d:%02d"), l.wHour, l.wMinute);
    if (DayKey(l) == DayKey(yest)) return Fmt(TR(L"hier à %02d:%02d", L"Yesterday at %02d:%02d"), l.wHour, l.wMinute);
    return g_langEN ? Fmt(L"%02d/%02d/%d %02d:%02d", l.wMonth, l.wDay, l.wYear, l.wHour, l.wMinute)
                    : Fmt(L"%02d/%02d/%d %02d:%02d", l.wDay, l.wMonth, l.wYear, l.wHour, l.wMinute);
}

static void StatusPill(float x, float cy) {
    std::wstring s; Col c = K::ink3; bool pulse = false;
    switch (A.phase) {
    case P_IDLE: if (A.user.valid && (A.chan.ok || A.allDMs)) { s = TR(L"Prêt", L"Ready"); c = K::green; } else { s = TR(L"À configurer", L"Not set up"); c = K::ink3; } break;
    case P_STARTING: s = TR(L"Démarrage…", L"Starting…"); c = ACC; pulse = true; break;
    case P_RUNNING: if (A.paused) { s = TR(L"En pause", L"Paused"); c = K::amber; } else { s = A.stats.pass > 1 ? Fmt(TR(L"En cours · passe %d", L"Running · pass %d"), A.stats.pass) : (A.runDry ? TR(L"Simulation en cours", L"Simulation running") : TR(L"Suppression en cours", L"Deleting")); c = ACC; pulse = true; } break;
    case P_DONE: s = TR(L"Terminé", L"Done"); c = K::green; break;
    case P_STOPPED: s = TR(L"Interrompu", L"Stopped"); c = K::amber; break;
    }
    float tw = G.Measure(s, F_UI, 12, 700);
    R p(x, cy - 12, tw + 32, 24);
    G.FillRR(p, 12, c.A(0.18f));
    float dx = p.x + 13;
    if (pulse) {
        float ph = (float)fmod(X.now, 1.4) / 1.4f;
        G.Circle(dx, cy, 3.5f + 5 * ph, c.A(0.45f * (1 - ph)));
        X.anim = true;
    }
    G.Circle(dx, cy, 3.5f, c);
    G.Text(s, R(p.x + 23, p.y, tw + 4, p.h), F_UI, 12, 700, Mix(c, WHITE, 0.45f));
}

static void Welcome(R body) {
    bool s1 = A.user.valid, s2 = A.chan.ok && A.chanId == ChannelParsed() && !A.chanId.empty();
    float x = body.x + 16, w = std::min(560.f, body.w - 32);
    float bh = 68 + 16 + 40 + 44 + 18 + 3 * 40;
    float y = std::max(body.y + 20, body.b() - bh - 20);
    bool dm = A.allDMs || (s2 && IsDM(A.chan.type));
    G.Circle(x + 34, y + 34, 34, Hex(0x41434A));
    G.Text(dm ? L"@" : L"#", R(x, y, 68, 68), F_DISPLAY, 38, 600, WHITE, AC);
    y += 68 + 16;
    std::wstring ttl = A.allDMs ? std::wstring(TR(L"Prêt à nettoyer tous tes MP", L"Ready to clean all your DMs"))
                     : s2 ? std::wstring(TR(L"Prêt à nettoyer ", L"Ready to clean ")) + (dm ? L"" : L"#") + A.chan.Display()
                     : std::wstring(TR(L"Bienvenue dans ZerkoCleaner", L"Welcome to ZerkoCleaner"));
    G.Text(ttl, R(x, y, body.w - 32, 40), F_DISPLAY, 28, 700, K::ink);
    y += 40;
    G.TextWrap(TR(L"C'est ici que tes messages vont disparaître, un par un. Commence par une simulation : rien n'est supprimé.",
                  L"This is where your messages will vanish, one by one. Start with a simulation: nothing gets deleted."),
               R(x, y, w, 44), F_UI, 14.5f, 400, K::ink3);
    y += 44 + 18;
    const wchar_t* steps[3] = { TR(L"Colle ton token Discord", L"Paste your Discord token"),
                                A.allDMs ? TR(L"Choisis « Tous mes MP »", L"Pick \"All my DMs\"") : TR(L"Colle le lien du salon", L"Paste the channel link"),
                                TR(L"Lance une simulation pour vérifier", L"Run a simulation to check") };
    bool done[3] = { s1, s2 || A.allDMs, false };
    for (int i = 0; i < 3; ++i) {
        float cy = y + i * 40 + 16;
        WState& ws = X.W(Hash("step", i));
        ws.s1.To(done[i] ? 1.f : 0.f); X.Step(ws.s1);
        float d = Clamp01(ws.s1.x);
        G.Circle(x + 16, cy, 16, Mix(K::sel, K::green, d));
        if (d < 0.5f) G.Text(std::to_wstring(i + 1), R(x, cy - 16, 32, 32), F_UI, 13, 700, K::ink2, AC);
        else G.DrawCheckProgress(x + 16, cy, 13, WHITE, (d - 0.5f) * 2, 2.4f);
        G.Text(steps[i], R(x + 46, cy - 14, w - 50, 28), F_UI, 15, 600, Mix(K::ink, K::ink3, d));
    }
}

struct FeedLay { float y = 0, h = 0; bool head = false, div = false; long long ms = 0; std::wstring divText; };

static void DrawFeedList(R list) {
    bool hovBody = X.layer == X.inputLayer && list.Has(X.in.mx, X.in.my);
    const float gx = list.x + 16, tx = list.x + 72;
    static std::vector<FeedLay> lay;
    lay.clear(); lay.reserve(A.feed.size());
    float yy = 6; long long prevMs = 0; int prevDay = -1; std::wstring prevWhere; bool first = true;
    for (auto& f : A.feed) {
        FeedLay l; l.ms = MsgMs(f.it.id);
        SYSTEMTIME st{}; int dk = 0;
        if (l.ms) { st = LocalFromMs(l.ms); dk = DayKey(st); }
        l.div = (first && (!f.it.where.empty() || l.ms)) || (!first && (dk != prevDay || f.it.where != prevWhere));
        l.head = first || l.div || (l.ms && prevMs && llabs(l.ms - prevMs) > 7 * 60000LL);
        if (l.div) {
            std::wstring d = l.ms ? DayText(st) : L"";
            l.divText = f.it.where.empty() ? d : (d.empty() ? f.it.where : f.it.where + L"  ·  " + d);
            yy += first ? 34 : 44;
        } else if (l.head) yy += 16;
        l.y = yy; l.h = l.head ? 48.f : 24.f;
        yy += l.h;
        lay.push_back(l);
        first = false; prevMs = l.ms; prevDay = dk; prevWhere = f.it.where;
    }
    float contentH = yy + 10;
    float maxS = std::max(0.f, contentH - list.h);
    if (hovBody && X.in.wheel != 0) A.feedScroll.To(A.feedScroll.t - X.in.wheel * 72);
    A.feedScroll.t = std::max(0.f, std::min(maxS, A.feedScroll.t));
    X.Step(A.feedScroll);
    G.PushClip(list);
    if (A.feed.empty()) {
        G.Circle(list.cx(), list.cy() - 18, 26, K::sel);
        Spinner(list.cx(), list.cy() - 18, 11, K::ink2, 2.2f);
        G.Text(Running() ? TR(L"Recherche de tes messages…", L"Looking for your messages…") : TR(L"Aucun message traité.", L"No message processed."),
               R(list.x, list.cy() + 16, list.w, 24), F_UI, 14, 500, K::ink3, AC);
    }
    std::wstring name = A.user.Display();
    float nameW = G.Measure(name, F_UI, 15, 600);
    size_t idx = 0;
    for (auto& f : A.feed) {
        const FeedLay& l = lay[idx++];
        f.y.To(l.y); f.a.To(1);
        X.Step(f.y); X.Step(f.a);
        float ry = list.y + f.y.x - A.feedScroll.x;
        if (ry > list.b() || ry + l.h < list.y - 44) continue;
        float age = (float)(X.now - f.t);
        float rev = EaseOutCubic(age / 0.35f);
        float fl = 1 - Clamp01((age - 0.6f) / 1.1f);
        if (rev < 1 || fl > 0) X.anim = true;
        G.PushAlpha(rev);
        float dy = (1 - rev) * -6;
        Col c; Icon ic; std::wstring tag; ItemLook(f.it.kind, c, ic, tag);
        if (l.div) {
            float cy = ry - (idx > 1 ? 22 : 17);
            float tw = G.Measure(l.divText, F_UI, 12, 600);
            G.Fill(R(gx, cy, list.w - 32, 1), K::line);
            G.Fill(R(list.cx() - tw / 2 - 8, cy - 8, tw + 16, 16), K::main);
            G.Text(l.divText, R(list.cx() - tw / 2 - 4, cy - 9, tw + 8, 18), F_UI, 12, 600, K::ink3, AC);
        }
        R row(list.x, ry - (l.head ? 2 : 0), list.w, l.h + (l.head ? 2 : 0));
        bool hov = hovBody && row.Has(X.in.mx, X.in.my);
        if (hov) G.Fill(row, K::hoverRow);
        if (fl > 0.01f) {
            G.Fill(row, c.A(0.10f * fl));
            G.Fill(R(row.x, row.y, 2, row.h), c.A(fl));
        }
        float tagW = G.Measure(tag, F_UI, 12, 600) + 4;
        float cy0 = l.head ? ry + 23 : ry + 1;
        if (l.head) {
            Avatar(R(gx, ry + 4 + dy, 40, 40));
            G.Text(name, R(tx, ry + dy, nameW + 4, 22), F_UI, 15, 600, K::ink);
            G.Text(MsgStamp(l.ms), R(tx + nameW + 10, ry + 3 + dy, 260, 18), F_UI, 11.5f, 400, K::ink4);
        } else if (hov && l.ms) {
            SYSTEMTIME st = LocalFromMs(l.ms);
            G.Text(Fmt(L"%02d:%02d", st.wHour, st.wMinute), R(list.x, cy0 + dy, 68, 22), F_UI, 11, 400, K::ink4, AC);
        }
        std::wstring pv = f.it.preview.empty() ? TR(L"(pièce jointe ou message vide)", L"(attachment or empty message)") : f.it.preview;
        R pr(tx, cy0 + dy, list.r() - tx - 24 - tagW - 12, 22);
        bool strike = f.it.kind == ItemKind::Deleted;
        float st = strike ? EaseInOutCubic((age - 0.25f) / 0.35f) : 0;
        Col base = f.it.preview.empty() ? K::ink3 : (f.it.kind == ItemKind::Gone ? K::ink4 : Hex(0xDBDEE1));
        G.Text(pv, pr, F_UI, 15, 400, Mix(base, K::ink4, st));
        if (st > 0) {
            float pw = std::min(pr.w, G.Measure(pv, F_UI, 15, 400));
            G.Fill(R(pr.x, pr.cy() + 0.5f, pw * st, 1.4f), K::ink4);
        }
        bool plain = f.it.kind == ItemKind::Deleted || f.it.kind == ItemKind::Sim;
        G.Text(tag, R(list.r() - 24 - tagW, cy0 + dy, tagW, 22), F_UI, 12, 600, plain ? Mix(K::ink4, c, std::max(fl, hov ? 1.f : 0.f)) : c, AR);
        G.PopAlpha();
    }
    G.PopClip();
    if (maxS > 0) {
        float th = std::max(30.f, list.h * list.h / contentH);
        float ty = list.y + 4 + (list.h - 8 - th) * (A.feedScroll.x / maxS);
        G.FillRR(R(list.r() - 10, ty, 6, th), 3, hovBody ? K::bg : K::bg.A(0.6f));
    }
}

static void DrawJournal(R body) {
    bool hovBody = X.layer == X.inputLayer && body.Has(X.in.mx, X.in.my);
    const float lh = 30;
    float contentH = A.log.size() * lh + 10;
    float maxS = std::max(0.f, contentH - body.h);
    if (hovBody && X.in.wheel != 0) { A.logScroll.To(A.logScroll.t - X.in.wheel * 72); A.logStick = false; }
    A.logScroll.t = std::max(0.f, std::min(maxS, A.logScroll.t));
    if (A.logScroll.t >= maxS - 1) A.logStick = true;
    if (A.logStick) A.logScroll.To(maxS);
    X.Step(A.logScroll);
    G.PushClip(body);
    if (A.log.empty()) G.Text(TR(L"Le journal est vide.", L"The log is empty."), body, F_UI, 13.5f, 400, K::ink3, AC);
    int first = std::max(0, (int)(A.logScroll.x / lh) - 1);
    for (int i = first; i < (int)A.log.size(); ++i) {
        float yy = body.y + 4 + i * lh - A.logScroll.x;
        if (yy > body.b()) break;
        auto& l = A.log[i];
        Col lc = l.lvl == Lvl::Ok || l.lvl == Lvl::Done || l.lvl == Lvl::Sim ? K::green : LvlCol(l.lvl);
        if (l.lvl == Lvl::Info || l.lvl == Lvl::Muted) lc = K::ink4;
        G.Text(l.time, R(body.x, yy, 70, lh), F_MONO, 11.5f, 400, K::ink4);
        G.Circle(body.x + 80, yy + lh / 2, 3.5f, lc);
        G.Text(l.text, R(body.x + 94, yy, body.w - 94, lh), F_UI, 13.5f, 400, l.lvl == Lvl::Muted ? K::ink3 : (l.lvl == Lvl::Error ? K::red : K::ink2));
    }
    G.PopClip();
    if (maxS > 0) {
        float th = std::max(30.f, body.h * body.h / contentH);
        float ty = body.y + (body.h - th) * (A.logScroll.x / maxS);
        G.FillRR(R(body.r() + 6, ty, 3, th), 1.5f, hovBody ? K::ink3 : K::line2);
    }
}

static void Composer(R comp, R typing) {
    bool run = A.phase == P_RUNNING, starting = A.phase == P_STARTING;
    G.FillRR(comp, 8, K::composer);
    float icx = comp.x + 26, icy = comp.cy();
    std::wstring r1, r2;
    Col ic = K::ink3;
    if (A.phase == P_IDLE) {
        G.Circle(icx, icy, 12, K::ink3);
        G.DrawIcon(I_PLAY, icx + 0.5f, icy, 11, K::composer, 2.2f);
        r1 = A.user.valid && (A.allDMs || A.chan.ok) ? TR(L"Tout est prêt : lance une simulation à gauche.", L"All set: start a simulation on the left.")
                                                      : TR(L"Colle ton token et ton salon pour commencer.", L"Paste your token and channel to begin.");
    } else {
        bool known = A.stats.total > 0;
        bool byChan = !known && A.stats.chanCount > 0;
        if (run && A.paused) { G.Circle(icx, icy, 12, K::amber); G.DrawIcon(I_PAUSE, icx, icy, 11, K::composer, 2.4f); r1 = TR(L"En pause", L"Paused"); }
        else if (run || starting) { Spinner(icx, icy, 9, K::ink2, 2.4f); r1 = starting ? TR(L"Connexion à Discord…", L"Connecting to Discord…") : A.stats.eta >= 0 ? TR(L"Reste environ ", L"About ") + HumanEta(A.stats.eta) + TR(L"", L" left") : TR(L"Calcul du temps restant…", L"Estimating time left…"); }
        else if (A.phase == P_DONE) { G.Circle(icx, icy, 12, K::green); G.DrawIcon(I_CHECK, icx, icy, 12, WHITE, 2.6f); r1 = TR(L"Terminé en ", L"Done in ") + HumanEta(A.stats.elapsed); }
        else { G.Circle(icx, icy, 12, K::amber); G.DrawIcon(I_STOP, icx, icy, 10, K::composer, 2.4f); r1 = TR(L"Arrêté après ", L"Stopped after ") + HumanEta(A.stats.elapsed); }
        if (run && byChan && !A.paused) r1 = Fmt(TR(L"Conversation %d sur %d", L"Conversation %d of %d"), A.stats.chanIdx, A.stats.chanCount) + (A.stats.chanName.empty() ? L"" : L"  ·  " + A.stats.chanName);
        else if (run && A.stats.rate > 0 && !A.paused) r2 = (g_langEN ? Fmt(L"%.2f", A.stats.rate) : Dec(A.stats.rate, 2)) + L" message/s";
        ic = K::ink2;
    }
    std::wstring line = r2.empty() ? r1 : r1 + L"  ·  " + r2;
    float right = comp.r() - 14;
    if (!Running() && A.stats.backedUp > 0 && !A.lastBackup.empty()) {
        if (Btn(Hash("openbk"), R(right - 196, comp.y + 7, 196, 30), TR(L"Ouvrir la sauvegarde", L"Open backup"), B_GHOST, true, false, I_FILE)) OpenBackup();
        right -= 204;
    }
    G.Text(line, R(comp.x + 50, comp.y, right - comp.x - 50, comp.h), F_UI, 14.5f, 400, ic);

    if (run && !A.paused) {
        float t = (float)X.now;
        for (int i = 0; i < 3; ++i) {
            float ph = sinf(t * 7.f - i * 0.9f) * 0.5f + 0.5f;
            G.Circle(typing.x + 8 + i * 8, typing.cy() - 2 * ph, 2.6f, K::ink2.A(0.5f + 0.5f * ph));
        }
        X.anim = true;
        std::wstring who = L"ZerkoCleaner";
        float ww = G.Measure(who, F_UI, 12.5f, 700);
        G.Text(who, R(typing.x + 34, typing.y, ww + 4, typing.h), F_UI, 12.5f, 700, K::ink2);
        G.Text(A.runDry ? TR(L" compte tes messages…", L" is counting your messages…") : TR(L" supprime tes messages…", L" is deleting your messages…"),
               R(typing.x + 34 + ww, typing.y, typing.w - 40 - ww, typing.h), F_UI, 12.5f, 400, K::ink3);
    }
}

static void DrawRight(R C) {
    const float hh = 50;
    float x = C.x + 16, w = C.w - 32;
    bool s2 = A.chan.ok && A.chanId == ChannelParsed() && !A.chanId.empty();
    bool dm = A.allDMs || (A.chan.ok && IsDM(A.chan.type));
    G.Text(dm ? L"@" : L"#", R(x, C.y, 26, hh), F_DISPLAY, 22, 500, K::ink4);
    std::wstring ttl = A.allDMs ? std::wstring(TR(L"Tous mes MP", L"All my DMs")) : A.chan.ok ? A.chan.Display() : std::wstring(TR(L"aucun-salon", L"no-channel"));
    float tw = std::min(w * 0.4f, G.Measure(ttl, F_UI, 16, 700) + 2);
    G.Text(ttl, R(x + 28, C.y, tw, hh), F_UI, 16, 700, A.chan.ok || A.allDMs ? K::ink : K::ink3);
    float px = x + 28 + tw + 14;
    if (s2 && !A.allDMs) {
        std::wstring sub = ChanSub(A.chan.type);
        float sw = std::min(w * 0.2f, G.Measure(sub, F_UI, 13.5f, 400) + 2);
        G.Fill(R(px, C.y + hh / 2 - 12, 1, 24), K::line);
        G.Text(sub, R(px + 14, C.y, sw, hh), F_UI, 13.5f, 400, K::ink3);
        px += 14 + sw + 14;
    }
    StatusPill(px, C.y + hh / 2);
    R tabs(x + w - 190, C.y + 10, 190, 30);
    Tabs2(Hash("tabs"), tabs, A.tab, TR(L"Messages", L"Messages"), TR(L"Journal", L"Log"));
    if (Btn(Hash("export"), R(tabs.x - 112, C.y + 10, 104, 30), TR(L"Exporter", L"Export"), B_GHOST, !A.log.empty(), false, I_DOWNLOAD)) ExportReport();
    G.Fill(R(C.x, C.y + hh, C.w, 1), Hex(0x26272B));
    G.Gradient(R(C.x, C.y + hh + 1, C.w, 5), Col(0, 0, 0, 0.16f), Col(0, 0, 0, 0), true);
    float y = C.y + hh + 1;

    if (A.tab == 1) { DrawJournal(R(x, y + 14, w - 12, C.b() - y - 28)); return; }
    R typing(x, C.b() - 26, w, 26);
    R comp(x, typing.y - 46, w, 46);
    bool ran = A.phase != P_IDLE || !A.feed.empty();
    if (!ran) { Welcome(R(C.x, y, C.w, comp.y - 6 - y)); Composer(comp, typing); return; }

    bool run = A.phase == P_RUNNING, starting = A.phase == P_STARTING;
    bool known = A.stats.total > 0;
    A.indet.To((run || starting) && !known && A.stats.chanCount == 0 ? 1.f : 0.f); X.Step(A.indet);
    bool byChan = !known && A.stats.chanCount > 0;
    float target = A.phase == P_DONE ? 1.f : known ? std::min(1.f, A.stats.deleted / (float)A.stats.total) : byChan ? std::max(0, A.stats.chanIdx - 1) / (float)A.stats.chanCount : 0.f;
    A.progress.To(target); X.Step(A.progress);
    A.doneA.To(A.phase == P_DONE ? 1.f : 0.f); X.Step(A.doneA);
    A.number.To((float)A.stats.deleted); X.Step(A.number);
    float hy0 = y + 16;
    std::wstring num = std::to_wstring((long long)roundf(A.number.x));
    float nw = G.Measure(num, F_DISPLAY, 44, 700);
    G.Text(num, R(x, hy0 - 4, nw + 4, 56), F_DISPLAY, 44, 700, K::ink);
    if (known) G.Text(Fmt(L"/ %lld", A.stats.total), R(x + nw + 10, hy0 + 14, 200, 34), F_DISPLAY, 20, 600, K::ink4);
    G.Text(A.runDry ? TR(L"messages trouvés · simulation, rien n'est supprimé", L"messages found · simulation, nothing is deleted") : TR(L"messages supprimés", L"messages deleted"),
           R(x, hy0 + 50, w * 0.6f, 20), F_UI, 13.5f, 500, K::ink2);
    if (known || byChan || A.phase == P_DONE) G.Text(Fmt(L"%d %%", (int)roundf(A.progress.x * 100)), R(x + w - 120, hy0 + 2, 120, 40), F_DISPLAY, 24, 700, Mix(K::ink2, K::green, Clamp01(A.doneA.x)), AR);

    float py = hy0 + 80;
    R track(x, py, w, 8);
    G.FillRR(track, 4, K::field);
    Col pc = Mix(ACC, K::green, Clamp01(A.doneA.x));
    float ind = Clamp01(A.indet.x);
    if (ind > 0.01f) {
        float t = (float)fmod(X.now * 0.7, 1.0);
        float sw = w * 0.28f, sx = x - sw + (w + sw) * EaseInOutCubic(t);
        G.PushClip(track);
        G.FillRR(R(sx, py, sw, 8), 4, pc.A(ind));
        G.PopClip();
        X.anim = true;
    }
    float fw = w * Clamp01(A.progress.x) * (1 - ind);
    if (fw > 1) {
        R fill(x, py, std::max(8.f, fw), 8);
        G.FillRR(fill, 4, pc);
        if (run && !A.paused) {
            float t = (float)fmod(X.now * 0.6, 1.0);
            float gx = x - 80 + (fw + 160) * t;
            G.PushClip(fill);
            G.Gradient(R(gx - 60, py, 60, 8), WHITE.A(0), WHITE.A(0.35f), false);
            G.Gradient(R(gx, py, 60, 8), WHITE.A(0.35f), WHITE.A(0), false);
            G.PopClip();
            X.anim = true;
        }
    }
    std::wstring extra;
    auto add = [&](const std::wstring& s) { if (!extra.empty()) extra += L"  ·  "; extra += s; };
    if (A.stats.failed) add(Fmt(TR(L"%d échec(s)", L"%d failed"), A.stats.failed));
    if (A.stats.skipped) add(Fmt(TR(L"%d ignoré(s)", L"%d skipped"), A.stats.skipped));
    if (A.stats.rlHits) add(Fmt(TR(L"Discord a ralenti %d fois", L"Discord slowed down %d×"), A.stats.rlHits));
    if (A.stats.backedUp) add(Fmt(TR(L"%d sauvegardé(s)", L"%d backed up"), A.stats.backedUp));
    G.Text(extra, R(x, py + 14, w, 20), F_UI, 12.5f, 400, K::ink3);

    float ly = py + 44;
    G.Fill(R(C.x, ly, C.w, 1), K::line.A(0.6f));
    DrawFeedList(R(C.x, ly + 1, C.w, comp.y - 8 - ly - 1));
    Composer(comp, typing);
}

static void DrawToast(float W, float Hh) {
    double age = X.now - A.tickT;
    if (A.tickText.empty() || age > 3.4) return;
    float in = EaseOutBack((float)age / 0.35f), out = EaseInOutCubic((float)(age - 3.0) / 0.4f);
    float a = Clamp01((float)age / 0.2f) * (1 - out);
    X.anim = true;
    float tw = G.Measure(A.tickText, F_UI, 13.5f, 500);
    R p(W / 2 - (tw + 56) / 2, Hh - 32 - 44 + (1 - in) * 24 + out * 10, tw + 56, 44);
    G.PushAlpha(a);
    G.Shadow(p, 22, 16, 0.5f, 6);
    G.FillRR(p, 22, Hex(0x111214));
    G.StrokeRR(p, 22, K::line.A(0.6f));
    bool bad = A.tickCol.r > 0.9f && A.tickCol.g < 0.6f;
    Icon ic = A.tickCol.g > 0.7f && A.tickCol.r < 0.5f ? I_CHECK : (bad ? I_ALERT : I_INFO);
    G.DrawIcon(ic, p.x + 26, p.cy(), 15, A.tickCol, 2);
    G.Text(A.tickText, R(p.x + 42, p.y, tw + 4, p.h), F_UI, 13.5f, 500, K::ink);
    G.PopAlpha();
}

static void DrawModal(float W, float Hh) {
    A.modalA.k = 380; A.modalA.d = 34;
    A.modalA.To(A.modal != M_NONE ? 1.f : 0.f); X.Step(A.modalA);
    float m = Clamp01(A.modalA.x);
    static Modal shown = M_NONE;
    if (A.modal != M_NONE) shown = A.modal;
    if (m < 0.003f) { shown = M_NONE; return; }
    G.Fill(R(0, 0, W, Hh), Col(0, 0, 0, 0.55f * m));
    X.layer = 1;
    float cw = std::min(460.f, W - 80), ch = shown == M_CONFIRM ? 280.f : 214.f;
    R c(W / 2 - cw / 2, Hh / 2 - ch / 2, cw, ch);
    float sc = 0.94f + 0.06f * EaseOutCubic(m);
    G.PushXf(D2D1::Matrix3x2F::Scale(sc, sc, { c.cx(), c.cy() }));
    G.PushAlpha(m);
    G.Shadow(c, 8, 30, 0.6f, 12);
    G.FillRR(c, 8, K::main);
    G.PushClip(R(c.x, c.b() - 74, c.w, 74));
    G.FillRR(c, 8, K::panel);
    G.PopClip();
    float x = c.x + 24, w = cw - 48, y = c.y + 24;
    bool cancel = false;
    if (shown == M_CONFIRM) {
        G.Circle(x + 20, y + 20, 20, K::red.A(0.16f));
        G.DrawIcon(I_TRASH, x + 20, y + 20, 18, K::red, 1.8f);
        G.Text(TR(L"Supprimer pour de vrai ?", L"Delete for real?"), R(x + 54, y + 4, w - 54, 32), F_DISPLAY, 20, 700, K::ink);
        y += 58;
        std::wstring where = A.allDMs ? std::wstring(TR(L"toutes tes conversations privées", L"all your private conversations"))
                           : A.chan.ok && A.chanId == ChannelParsed() ? ((A.chan.type == 1 || A.chan.type == 3) ? A.chan.Display() : L"#" + A.chan.Display())
                           : std::wstring(TR(L"ce salon", L"this channel"));
        G.TextWrap(std::wstring(TR(L"Tes messages dans ", L"Your messages in ")) + where +
                   TR(L" vont être supprimés définitivement. Impossible de revenir en arrière.", L" will be permanently deleted. This cannot be undone."),
                   R(x, y, w, 44), F_UI, 14, 400, K::ink2);
        y += 50;
        std::wstring f;
        if (!A.contains.s.empty()) f += TR(L"contient « ", L"contains \"") + A.contains.s + TR(L" »", L"\"");
        if (!A.after.s.empty()) f += (f.empty() ? L"" : L", ") + std::wstring(TR(L"après le ", L"after ")) + A.after.s;
        if (!A.before.s.empty()) f += (f.empty() ? L"" : L", ") + std::wstring(TR(L"avant le ", L"before ")) + A.before.s;
        G.Text(f.empty() ? std::wstring(TR(L"Aucun filtre : tous tes messages.", L"No filter: all your messages.")) : TR(L"Filtres : ", L"Filters: ") + f, R(x, y, w, 20), F_UI, 12.5f, 400, K::ink3);
        y += 22;
        Hint(A.backup ? TR(L"Une copie sera sauvegardée avant.", L"A copy will be saved first.") : TR(L"Aucune sauvegarde ne sera faite.", L"No backup will be made."),
             R(x, y, w, 20), A.backup ? K::green : K::amber, A.backup ? I_CHECK : I_ALERT);
        float by = c.b() - 16 - 42;
        cancel = Btn(Hash("m_cancel"), R(c.r() - 16 - 140 - 8 - 100, by, 100, 42), TR(L"Annuler", L"Cancel"), B_GHOST);
        if (Btn(Hash("m_ok"), R(c.r() - 16 - 140, by, 140, 42), TR(L"Supprimer", L"Delete"), B_PRIMARY, true, false, I_COUNT, K::red)) LaunchRun();
    } else {
        G.Circle(x + 20, y + 20, 20, K::amber.A(0.16f));
        G.DrawIcon(I_ALERT, x + 20, y + 20, 18, K::amber, 1.8f);
        G.Text(TR(L"Quitter maintenant ?", L"Quit now?"), R(x + 54, y + 4, w - 54, 32), F_DISPLAY, 20, 700, K::ink);
        y += 58;
        G.TextWrap(TR(L"Un nettoyage est en cours. Il sera arrêté proprement avant de fermer.", L"A cleanup is running. It will be stopped cleanly before closing."), R(x, y, w, 44), F_UI, 14, 400, K::ink2);
        float by = c.b() - 16 - 42;
        cancel = Btn(Hash("c_cancel"), R(c.r() - 16 - 170 - 8 - 110, by, 110, 42), TR(L"Continuer", L"Keep going"), B_GHOST);
        if (Btn(Hash("c_ok"), R(c.r() - 16 - 170, by, 170, 42), TR(L"Arrêter et quitter", L"Stop and quit"), B_PRIMARY, true, false, I_COUNT, K::red)) { A.modal = M_NONE; A.closing = true; StopRun(); }
    }
    G.PopAlpha();
    G.PopXf();
    for (auto& k : X.in.keys) if (k.vk == VK_ESCAPE) cancel = true;
    if (X.in.pressed && !c.Has(X.in.mx, X.in.my) && m > 0.9f) cancel = true;
    if (cancel && A.modal != M_NONE) { if (A.modal == M_CONFIRM) LogLine_(TR(L"opération annulée avant toute suppression", L"cancelled before any deletion"), Lvl::Muted); A.modal = M_NONE; }
    X.layer = 0;
}

static void DrawIntro(float W, float Hh) {
    float t = (float)(X.now - A.introT0);
    if (t > 1.05f) { A.introDone = true; return; }
    X.anim = true;
    float in = EaseOutCubic(t / 0.4f), out = EaseInOutCubic((t - 0.6f) / 0.4f);
    G.Fill(R(0, 0, W, Hh), K::bg.A(1 - out));
    G.PushAlpha(in * (1 - out));
    float s = 0.92f + 0.08f * in + 0.04f * out;
    G.PushXf(D2D1::Matrix3x2F::Scale(s, s, { W / 2, Hh / 2 }));
    R lg(W / 2 - 28, Hh / 2 - 58, 56, 56);
    if (A.logoSrc && !A.logoBmp) G.rt->CreateBitmapFromWicBitmap(A.logoSrc.Get(), nullptr, A.logoBmp.GetAddressOf());
    if (A.logoBmp) G.rt->DrawBitmap(A.logoBmp.Get(), lg.D(), G.alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    else G.FillRR(lg, 14, ACC);
    G.Text(L"ZerkoCleaner", R(0, Hh / 2 + 10, W, 36), F_DISPLAY, 26, 600, K::ink, AC);
    G.PopXf();
    G.PopAlpha();
}

static ComPtr<IWICBitmapSource> LoadPngResource(int id) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return nullptr;
    HGLOBAL h = LoadResource(nullptr, r);
    void* p = LockResource(h);
    DWORD sz = SizeofResource(nullptr, r);
    return p ? G.DecodeImage(p, sz) : nullptr;
}

static void DrawFrame(float W, float Hh) {
    X.cursor = IDC_ARROW;
    X.anim = false; X.wakeAt = 1e30;
    X.focusClaimed = false;
    X.focusOrder.clear();
    X.layer = 0;
    bool introActive = !A.introDone && X.now - A.introT0 < 0.6;
    X.inputLayer = introActive ? 99 : (A.modal != M_NONE ? 1 : 0);
    if (introActive && (X.in.pressed || !X.in.keys.empty())) A.introT0 = std::min(A.introT0, X.now - 0.6);

    A.liveA.k = 160; A.liveA.d = 26;
    A.liveA.To(A.dry ? 0.f : 1.f); X.Step(A.liveA);
    ACC = Mix(K::sim, K::live, Clamp01(A.liveA.x));

    G.rt->Clear(D2D1::ColorF(K::bg.r, K::bg.g, K::bg.b));
    const float TB = 44, M = 8;
    float colW = std::max(350.f, std::min(400.f, W * 0.32f));
    R left(M, TB, colW, Hh - TB);
    R right(left.r(), TB, W - left.r(), Hh - TB);

    { RevealScope rs(0); DrawTitleBar(W); }
    { RevealScope rs(1); G.FillRR(R(left.x, left.y, W, Hh), 10, K::panel); DrawLeft(left); }
    { RevealScope rs(2); G.Fill(right, K::main); DrawRight(right); }
    DrawToast(W, Hh);
    DrawModal(W, Hh);
    if (!A.introDone) DrawIntro(W, Hh);

    for (auto& k : X.in.keys) {
        if (k.ctrl && k.shift && k.vk == 'C') CopyLog();
        if (k.ctrl && k.shift && k.vk == 'S') ExportLog();
        if (k.vk == VK_ESCAPE && A.modal == M_NONE) X.focus = 0;
        if (k.vk == VK_TAB && !X.focusOrder.empty() && A.modal == M_NONE) {
            auto it = std::find(X.focusOrder.begin(), X.focusOrder.end(), X.focus);
            int i = it == X.focusOrder.end() ? -1 : (int)(it - X.focusOrder.begin());
            int n = (int)X.focusOrder.size();
            i = k.shift ? (i <= 0 ? n - 1 : i - 1) : (i + 1) % n;
            X.focus = X.focusOrder[i];
        }
    }
    if (X.in.pressed && !X.focusClaimed) X.focus = 0;
    if (std::find(X.focusOrder.begin(), X.focusOrder.end(), X.focus) == X.focusOrder.end()) X.focus = 0;
    if (X.in.released || !X.in.down) X.active = 0;
}
static ComPtr<ID2D1HwndRenderTarget> g_rt;
static UINT g_dpi = 96;
static double g_last = 0;
static UINT (WINAPI* pGetDpiForWindow)(HWND) = nullptr;
static int (WINAPI* pGetSystemMetricsForDpi)(int, UINT) = nullptr;

static UINT DpiOf(HWND h) { return pGetDpiForWindow ? pGetDpiForWindow(h) : 96; }
static int Metric(int m) { return pGetSystemMetricsForDpi ? pGetSystemMetricsForDpi(m, g_dpi) : GetSystemMetrics(m); }

static void CreateRT() {
    RECT rc; GetClientRect(A.hwnd, &rc);
    D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), (float)g_dpi, (float)g_dpi);
    G.fac->CreateHwndRenderTarget(p, D2D1::HwndRenderTargetProperties(A.hwnd, D2D1::SizeU(std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom))),
                                  g_rt.ReleaseAndGetAddressOf());
    G.Bind(g_rt.Get(), g_dpi / 96.f);
    A.logoBmp.Reset(); A.avatarBmp.Reset();
}

static void Frame() {
    if (!A.hwnd || IsIconic(A.hwnd)) return;
    if (!g_rt) CreateRT();
    if (!g_rt) return;
    double now = Now();
    X.dt = (float)std::min(0.05, std::max(0.0, now - g_last));
    g_last = now; X.now = now;
    ProcessEvents();
    D2D1_SIZE_F sz = g_rt->GetSize();
    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    G.xf = D2D1::Matrix3x2F::Identity(); G.alpha = 1; G.xfStack.clear(); G.alphaStack.clear();
    DrawFrame(sz.width, sz.height);
    HRESULT hr = g_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) { g_rt.Reset(); X.anim = true; }
    X.in.pressed = X.in.released = X.in.dbl = false; X.in.wheel = 0; X.in.chars.clear(); X.in.keys.clear();
    if (X.in.mx > -9000 && GetForegroundWindow() == A.hwnd) SetCursor(LoadCursorW(nullptr, X.cursor));
}

static LRESULT HitTest(HWND h, int sx, int sy) {
    POINT p{ sx, sy }; ScreenToClient(h, &p);
    RECT rc; GetClientRect(h, &rc);
    float s = g_dpi / 96.f;
    float x = p.x / s, y = p.y / s;
    if (!IsZoomed(h)) {
        int b = (int)(6 * s);
        bool l = p.x < b, r = p.x >= rc.right - b, t = p.y < b, bo = p.y >= rc.bottom - b;
        if (t && l) return HTTOPLEFT; if (t && r) return HTTOPRIGHT; if (bo && l) return HTBOTTOMLEFT; if (bo && r) return HTBOTTOMRIGHT;
        if (l) return HTLEFT; if (r) return HTRIGHT; if (t) return HTTOP; if (bo) return HTBOTTOM;
    }
    if (A.modal == M_NONE && A.introDone) {
        if (A.maxBtn.Has(x, y)) return HTMAXBUTTON;
        if (A.minBtn.Has(x, y) || A.closeBtn.Has(x, y)) return HTCLIENT;
        if (A.capRect.Has(x, y)) return HTCAPTION;
    }
    return HTCLIENT;
}

static void SetMouse(LPARAM lp) { float s = g_dpi / 96.f; X.in.mx = GET_X_LPARAM(lp) / s; X.in.my = GET_Y_LPARAM(lp) / s; }
static bool g_tracking = false;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_NCCALCSIZE:
        if (wp) {
            if (IsZoomed(h)) {
                auto& r = ((NCCALCSIZE_PARAMS*)lp)->rgrc[0];
                int fx = Metric(SM_CXFRAME) + Metric(SM_CXPADDEDBORDER), fy = Metric(SM_CYFRAME) + Metric(SM_CXPADDEDBORDER);
                r.left += fx; r.right -= fx; r.top += fy; r.bottom -= fy;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        LRESULT r = HitTest(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        bool mh = r == HTMAXBUTTON;
        if (mh != A.maxHover) { A.maxHover = mh; InvalidateRect(h, nullptr, FALSE); }
        return r;
    }
    case WM_NCMOUSEMOVE:
        if (!g_tracking) { TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE | TME_NONCLIENT, h, 0 }; TrackMouseEvent(&t); }
        X.in.mx = X.in.my = -9999;
        break;
    case WM_NCMOUSELEAVE: A.maxHover = false; A.maxDown = false; break;
    case WM_NCLBUTTONDOWN: if (wp == HTMAXBUTTON) { A.maxDown = true; return 0; } break;
    case WM_NCLBUTTONUP:
        if (wp == HTMAXBUTTON) { if (A.maxDown) ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE); A.maxDown = false; return 0; }
        break;
    case WM_MOUSEMOVE:
        SetMouse(lp);
        if (!g_tracking) { TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t); g_tracking = true; }
        break;
    case WM_MOUSELEAVE: g_tracking = false; if (!X.in.down) { X.in.mx = X.in.my = -9999; } break;
    case WM_LBUTTONDOWN: SetMouse(lp); X.in.down = true; X.in.pressed = true; SetCapture(h); break;
    case WM_LBUTTONDBLCLK: SetMouse(lp); X.in.down = true; X.in.pressed = true; X.in.dbl = true; SetCapture(h); break;
    case WM_LBUTTONUP: SetMouse(lp); X.in.down = false; X.in.released = true; ReleaseCapture(); break;
    case WM_MOUSEWHEEL: X.in.wheel += GET_WHEEL_DELTA_WPARAM(wp) / 120.f; break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (wp != VK_MENU) X.in.keys.push_back({ (UINT)wp, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0 });
        if (m == WM_SYSKEYDOWN) break;
        return 0;
    case WM_CHAR:
        if (wp >= 32 && wp != 127 && GetKeyState(VK_CONTROL) >= 0) X.in.chars += (wchar_t)wp;
        else if (wp >= 32 && wp != 127 && GetKeyState(VK_MENU) < 0) X.in.chars += (wchar_t)wp;
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, X.cursor)); return TRUE; }
        break;
    case WM_SIZE:
        if (g_rt) { g_rt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp))); }
        Frame();
        return 0;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); Frame(); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_ENTERSIZEMOVE: SetTimer(h, 1, 15, nullptr); break;
    case WM_EXITSIZEMOVE: KillTimer(h, 1); break;
    case WM_TIMER: if (wp == 1) Frame(); return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(wp);
        RECT* r = (RECT*)lp;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        if (g_rt) { g_rt->SetDpi((float)g_dpi, (float)g_dpi); G.Bind(g_rt.Get(), g_dpi / 96.f); A.logoBmp.Reset(); A.avatarBmp.Reset(); }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        UINT d = DpiOf(h); if (!d) d = 96;
        mm->ptMinTrackSize.x = MulDiv(980, d, 96); mm->ptMinTrackSize.y = MulDiv(700, d, 96);
        return 0;
    }
    case WM_ACTIVATE: InvalidateRect(h, nullptr, FALSE); break;
    case WM_CLOSE:
        if (Running()) {
            if (A.closing) return 0;
            A.modal = M_CLOSE; InvalidateRect(h, nullptr, FALSE); return 0;
        }
        SaveSettings();
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static int SelfTest(const wchar_t* outPath) {
    std::wstring rep; int fails = 0;
    auto check = [&](bool c, const wchar_t* name) { rep += (c ? L"OK   " : L"FAIL "); rep += name; rep += L"\r\n"; if (!c) ++fails; };
    check(ParseChannelId("123456789012345678") == "123456789012345678", L"id brut");
    check(ParseChannelId("https://discord.com/channels/123456789012345678/234567890123456789") == "234567890123456789", L"lien serveur");
    check(ParseChannelId("salon abc") == "", L"refuse texte");
    check(ParseChannelId("123") == "", L"refuse id court");
    check(ParseChannelId("https://evil.example/channels/123456789012345678/234567890123456789") == "", L"refuse faux domaine");
    check(ParseChannelId("https://discord.com.evil.io/channels/@me/234567890123456789") == "", L"refuse sous-domaine piege");
    check(ParseChannelId("https://discord.com/channels/@me/234567890123456789") == "234567890123456789", L"lien DM");
    check(ParseChannelId("  https://canary.discord.com/channels/@me/234567890123456789/345678901234567890?x=1 ") == "234567890123456789", L"lien message canary");
    long long sf; bool has;
    check(SnowflakeFromDate("", false, sf, has) && !has, L"date vide optionnelle");
    check(!SnowflakeFromDate("2026-99-99", false, sf, has), L"date invalide refusee");
    check(!SnowflakeFromDate("2025-02-29", false, sf, has), L"29 fevrier non bissextile refuse");
    check(SnowflakeFromDate("2024-02-29", false, sf, has) && has, L"29 fevrier bissextile accepte");
    check(SnowflakeFromDate("2026-10-27", false, sf, has) && sf == (1793059200000LL - 1420070400000LL) * (1LL << 22), L"snowflake UTC exact");
    check(SnowflakeFromDate("2026-10-27", true, sf, has) && sf == (1793059200000LL + 86399999LL - 1420070400000LL) * (1LL << 22), L"fin de journee");
    check(SnowflakeFromDate("2010-01-01", true, sf, has) && sf < 0, L"date avant 2015 reste exclusive");
    check(HumanEta(65) == L"1m05s" && HumanEta(-1) == L"--" && HumanEta(3725) == L"1h02m" && HumanEta(9) == L"9s", L"human eta");
    JVal j;
    check(JParse("{\"a\":[1,2,{\"b\":\"x\\u00e9\\ud83d\\ude00\"}],\"n\":null,\"t\":true,\"id\":\"123\"}", j) &&
          j["a"][2]["b"].str() == "x\xC3\xA9\xF0\x9F\x98\x80" && j["t"].boolean() && j["id"].str() == "123" && j["a"].size() == 3, L"json parse");
    check(!JParse("{\"a\":", j) && !JParse("[1,]x", j), L"json invalide refuse");
    check(JEscape("a\"b\n") == "\"a\\\"b\\n\"", L"json escape");
    check(LowerW(L"ÉCOLE Test") == L"école test", L"minuscules unicode");
    { Engine e("", nullptr, nullptr); UserInfo u; check(!e.ValidateToken(u), L"token vide refuse"); }
    { Engine e("faux.token.test", nullptr, nullptr); UserInfo u; bool r = e.ValidateToken(u); check(!r, L"faux token refuse par Discord (reseau)"); }
    rep += fails ? L"\r\nECHECS: " + std::to_wstring(fails) + L"\r\n" : L"\r\nTOUT OK\r\n";
    WriteUtf8(outPath, rep);
    return fails ? 1 : 0;
}

static const wchar_t* DemoMsg(int i) {
    static const wchar_t* fr[] = { L"mdr t'as vu le match hier", L"lol non je dormais", L"on se capte ce soir ?", L"ok", L"jsp frr",
                                   L"", L"regarde ce clip c'est ouf", L"lol", L"bon j'y vais", L"wsh", L"tkt je gère", L"askip il pleut demain",
                                   L"envoie la photo", L"jpp 😂", L"t'es où ?", L"gg bien joué" };
    static const wchar_t* en[] = { L"did you watch the game last night", L"lol no i was asleep", L"wanna hop on tonight?", L"ok", L"idk bro",
                                   L"", L"look at this clip it's insane", L"lol", L"ok i'm heading out", L"yo", L"don't worry i got it", L"heard it rains tomorrow",
                                   L"send the pic", L"i can't 😂", L"where are you?", L"gg well played" };
    return (g_langEN ? en : fr)[i % 16];
}
static void DemoFeed(int i, double t) {
    static const int off[16] = { 0, 2, 3, 5, 31, 33, 34, 960, 962, 965, 1500, 1502, 1503, 1505, 2900, 2903 };
    long long ms = NowMs() - 2 * 3600000LL - (off[i % 16] + (i / 16) * 3000LL) * 60000LL - (i * 7919LL) % 50000;
    FeedItem f; f.it.id = std::to_string((ms - 1420070400000LL) << 22); f.it.preview = DemoMsg(i);
    f.it.kind = i == 3 ? ItemKind::Gone : (i == 6 ? ItemKind::Forbidden : ItemKind::Deleted);
    f.t = t; f.time = Fmt(L"14:%02d:%02d", 32 - i / 6, 50 - (i * 3) % 50); f.y.Snap(0); f.a.Snap(1);
    A.feed.push_front(f);
}
static void DemoBase() {
    A.token.s = L"MTA4NzQ1ODk2MzI1NDc4ODI5Ng.GxYz12.abcdefghijklmnopqrstu"; A.token.caret = A.token.anchor = (int)A.token.s.size();
    A.channel.s = L"https://discord.com/channels/@me/1187654321098765432"; A.channel.caret = A.channel.anchor = (int)A.channel.s.size();
}
static void DemoUser() {
    A.user.valid = true; A.user.id = "1087458963254788296"; A.user.globalName = "Zerko"; A.user.username = "zerko";
    A.userToken = WToUtf8(A.token.s);
    A.chan.ok = true; A.chan.name = g_langEN ? "general" : "général"; A.chan.type = 0; A.chanId = "1187654321098765432";
}

static void DemoState(const std::wstring& scene) {
    A.introDone = scene != L"intro";
    DemoBase();
    if (scene == L"idle") return;
    DemoUser();
    if (scene == L"ready") return;
    A.dry = false;
    A.filtersOpen = scene != L"dms"; A.contains.s = L"lol"; A.after.s = L"2024-01-01";
    if (scene == L"dms") { A.allDMs = true; A.contains.s.clear(); A.after.s.clear(); }
    if (scene == L"modal") { A.modal = M_CONFIRM; A.modalA.Snap(1); return; }
    A.phase = scene == L"done" ? P_DONE : P_RUNNING; A.runDry = false;
    A.stats.deleted = scene == L"done" ? 304 : 128; A.stats.total = 304; A.stats.failed = 2; A.stats.skipped = 5;
    A.stats.rate = 0.84; A.stats.delay = 1.6; A.stats.rlHits = 3; A.stats.pass = 1; A.stats.elapsed = 152; A.stats.eta = 209;
    if (scene == L"done") { A.stats.backedUp = 304; A.lastBackup = L"C:\\demo.txt"; }
    if (scene == L"dms") {
        A.stats.total = -1; A.stats.chanIdx = 7; A.stats.chanCount = 23; A.stats.chanName = L"Nova"; A.stats.deleted = 412;
        A.stats.rlHits = 1; A.stats.failed = 0; A.stats.skipped = 3; A.stats.backedUp = 412;
    }
    static const wchar_t* who[] = { L"Nova", L"Nova", L"Nova", L"Kai", L"Kai", L"Kai", L"Luna", L"Luna", L"Luna", L"Luna" };
    for (int i = 0; i < 10; ++i) { DemoFeed(i, X.now - 3 - (9 - i)); if (scene == L"dms") A.feed.front().it.where = who[i]; }
    LogLine_(std::wstring(TR(L"connecté en tant que ", L"logged in as ")) + L"Zerko", Lvl::Ok);
    LogLine_(TR(L"salon cible : général (1187654321098765432)", L"target: general (1187654321098765432)"), Lvl::Ok);
    LogLine_(TR(L"environ 304 message(s) à toi détecté(s).", L"about 304 of your messages found."), Lvl::Info);
    LogLine_(std::wstring(TR(L"sauvegarde : ", L"backup: ")) + L"C:\\Users\\you\\Documents\\ZerkoCleaner\\backup-20261207-142950.txt", Lvl::Info);
    LogLine_(std::wstring(TR(L"supprimé ", L"deleted ")) + L"1187654321098765432  " + DemoMsg(0), Lvl::Ok);
    LogLine_(TR(L"rate limit — pause 2.3 s (délai auto +0.6 s)", L"rate limit — waiting 2.3 s (auto delay +0.6 s)"), Lvl::Rate);
    LogLine_(std::wstring(TR(L"interdit ", L"forbidden ")) + L"1187654321098718000", Lvl::Warn);
    if (scene == L"done") { A.finishT = X.now - 0.5; LogLine_(TR(L"TERMINÉ — 304 message(s) supprimés, 2 échec(s), 5 ignoré(s).", L"DONE — 304 message(s) deleted, 2 failed, 5 skipped."), Lvl::Done); }
    if (scene == L"log") A.tab = 1;
}

struct Canvas {
    ComPtr<IWICBitmap> bmp; ComPtr<ID2D1RenderTarget> rt; UINT pw = 0, ph = 0;
    bool Init(int w, int h, float scale) {
        pw = (UINT)(w * scale); ph = (UINT)(h * scale);
        if (FAILED(G.wic->CreateBitmap(pw, ph, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bmp.GetAddressOf()))) return false;
        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96 * scale, 96 * scale);
        if (FAILED(G.fac->CreateWicBitmapRenderTarget(bmp.Get(), p, rt.GetAddressOf()))) return false;
        G.Bind(rt.Get(), scale);
        return true;
    }
    void Draw(int w, int h) {
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        G.xf = D2D1::Matrix3x2F::Identity(); G.alpha = 1;
        DrawFrame((float)w, (float)h);
        rt->EndDraw();
    }
};

static int Shot(const std::wstring& out, std::wstring scene, int w, int h, float scale) {
    if (scene.size() > 3 && scene.substr(scene.size() - 3) == L"_en") { g_langEN = true; scene.resize(scene.size() - 3); }
    Canvas cv; if (!cv.Init(w, h, scale)) return 2;
    g_fakeTime = 10; X.now = 10;
    A.introT0 = scene == L"intro" ? 10 - 0.5 : -100;
    DemoState(scene);
    A.logoSrc = LoadPngResource(101);
    int frames = scene == L"intro" ? 1 : 150;
    for (int i = 0; i < frames; ++i) {
        X.dt = 1 / 60.f;
        if (i) { g_fakeTime += X.dt; X.now = g_fakeTime; }
        if (scene == L"intro") { g_fakeTime = 10.3; X.now = g_fakeTime; }
        cv.Draw(w, h);
    }
    ComPtr<IWICStream> st; G.wic->CreateStream(st.GetAddressOf());
    if (FAILED(st->InitializeFromFilename(out.c_str(), GENERIC_WRITE))) return 4;
    ComPtr<IWICBitmapEncoder> enc; G.wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.GetAddressOf());
    enc->Initialize(st.Get(), WICBitmapEncoderNoCache);
    ComPtr<IWICBitmapFrameEncode> fr; enc->CreateNewFrame(fr.GetAddressOf(), nullptr);
    fr->Initialize(nullptr); fr->SetSize(cv.pw, cv.ph);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppPBGRA; fr->SetPixelFormat(&fmt);
    fr->WriteSource(cv.bmp.Get(), nullptr); fr->Commit(); enc->Commit();
    return 0;
}

static void BuildPalette(IWICBitmap* bmp, UINT w, UINT h, IWICPalette* pal) {
    std::vector<BYTE> px((size_t)w * h * 4);
    WICRect rc{ 0, 0, (INT)w, (INT)h };
    bmp->CopyPixels(&rc, w * 4, (UINT)px.size(), px.data());
    std::vector<uint32_t> cnt(32768, 0);
    std::vector<uint64_t> sr(32768, 0), sg(32768, 0), sb(32768, 0);
    for (size_t i = 0; i < px.size(); i += 4) {
        BYTE b = px[i], g = px[i + 1], r = px[i + 2];
        int k = (r >> 3) << 10 | (g >> 3) << 5 | (b >> 3);
        cnt[k]++; sr[k] += r; sg[k] += g; sb[k] += b;
    }
    std::vector<WICColor> cols;
    auto add = [&](Col c) { cols.push_back(0xFF000000u | (UINT)(c.r * 255 + .5f) << 16 | (UINT)(c.g * 255 + .5f) << 8 | (UINT)(c.b * 255 + .5f)); };
    for (Col c : { K::bg, K::panel, K::main, K::card, K::composer, K::sel, K::field, K::line, K::line2, K::ink, K::ink2, K::ink3, K::ink4, K::sim, K::live, K::red, K::green, K::amber, WHITE, Hex(0xDBDEE1), Hex(0x41434A) }) add(c);
    std::vector<int> idx;
    for (int k = 0; k < 32768; ++k) if (cnt[k]) idx.push_back(k);
    size_t room = 256 - cols.size();
    if (idx.size() > room) std::partial_sort(idx.begin(), idx.begin() + room, idx.end(), [&](int a, int b) { return cnt[a] > cnt[b]; });
    for (size_t i = 0; i < idx.size() && i < room; ++i) {
        int k = idx[i]; uint64_t n = cnt[k];
        cols.push_back(0xFF000000u | (UINT)(sr[k] / n) << 16 | (UINT)(sg[k] / n) << 8 | (UINT)(sb[k] / n));
    }
    pal->InitializeCustom(cols.data(), (UINT)cols.size());
}

static int Gif(const std::wstring& out, bool en, float scale) {
    g_langEN = en;
    const int w = 1280, h = 820, fps = 15;
    Canvas cv; if (!cv.Init(w, h, scale)) return 2;
    ComPtr<IWICStream> st; G.wic->CreateStream(st.GetAddressOf());
    if (FAILED(st->InitializeFromFilename(out.c_str(), GENERIC_WRITE))) return 4;
    ComPtr<IWICBitmapEncoder> enc;
    if (FAILED(G.wic->CreateEncoder(GUID_ContainerFormatGif, nullptr, enc.GetAddressOf()))) return 5;
    enc->Initialize(st.Get(), WICBitmapEncoderNoCache);
    {
        ComPtr<IWICMetadataQueryWriter> qw;
        if (SUCCEEDED(enc->GetMetadataQueryWriter(qw.GetAddressOf()))) {
            PROPVARIANT v; PropVariantInit(&v);
            static UCHAR app[] = "NETSCAPE2.0", data[] = { 3, 1, 0, 0, 0 };
            v.vt = VT_UI1 | VT_VECTOR; v.caub.cElems = 11; v.caub.pElems = app; qw->SetMetadataByName(L"/appext/Application", &v);
            v.caub.cElems = 5; v.caub.pElems = data; qw->SetMetadataByName(L"/appext/Data", &v);
        }
    }
    A.logoSrc = LoadPngResource(101);
    DemoBase(); DemoUser();
    A.dry = false; A.backup = true;
    g_fakeTime = 10; X.now = 10; A.introT0 = 10; A.introDone = false;
    const double tModal = 2.2, tRun = 3.6, total = 9.6;
    const int target = 36;
    bool runStarted = false; int added = 0;
    int nFrames = (int)(total * fps);
    double simT = 10;
    for (int fi = 0; fi < nFrames; ++fi) {
        double t = fi / (double)fps;
        for (int sub = 0; sub < 4; ++sub) {
            simT += 1.0 / (fps * 4); g_fakeTime = simT; X.now = simT; X.dt = 1.f / (fps * 4);
            double tt = simT - 10;
            if (tt >= tModal && tt < tRun && A.modal == M_NONE && !runStarted) A.modal = M_CONFIRM;
            if (tt >= tRun && !runStarted) {
                runStarted = true; A.modal = M_NONE;
                A.phase = P_RUNNING; A.runDry = false; A.stats = Stats(); A.stats.total = target; A.stats.pass = 1;
                A.lastBackup = L"C:\\demo.txt";
            }
            if (runStarted && A.phase == P_RUNNING) {
                int want = std::min(target, (int)((tt - tRun - 0.5) / 0.13));
                while (added < want) {
                    DemoFeed(added, X.now); ++added;
                    if (A.feed.front().it.kind == ItemKind::Deleted) A.stats.deleted++; else A.stats.skipped++;
                    A.stats.backedUp = added;
                }
                A.stats.elapsed = tt - tRun; A.stats.rate = A.stats.elapsed > 0 ? A.stats.deleted / A.stats.elapsed : 0;
                A.stats.eta = A.stats.rate > 0 ? (target - A.stats.deleted - A.stats.skipped) / A.stats.rate : -1;
                if (added >= target) { A.stats.total = A.stats.deleted; A.phase = P_DONE; A.finishT = X.now;
                    Toast_(Fmt(TR(L"Terminé — %d message(s) supprimés", L"Done — %d message(s) deleted"), A.stats.deleted), K::green, I_CHECK); }
            }
            cv.Draw(w, h);
        }
        ComPtr<IWICBitmapFrameEncode> fr; ComPtr<IPropertyBag2> props;
        if (FAILED(enc->CreateNewFrame(fr.GetAddressOf(), props.GetAddressOf()))) return 6;
        fr->Initialize(props.Get());
        fr->SetSize(cv.pw, cv.ph);
        ComPtr<IWICPalette> pal; G.wic->CreatePalette(pal.GetAddressOf());
        BuildPalette(cv.bmp.Get(), cv.pw, cv.ph, pal.Get());
        ComPtr<IWICFormatConverter> cvt; G.wic->CreateFormatConverter(cvt.GetAddressOf());
        if (FAILED(cvt->Initialize(cv.bmp.Get(), GUID_WICPixelFormat8bppIndexed, WICBitmapDitherTypeNone, pal.Get(), 0, WICBitmapPaletteTypeCustom))) return 7;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat8bppIndexed; fr->SetPixelFormat(&fmt);
        fr->SetPalette(pal.Get());
        ComPtr<IWICMetadataQueryWriter> qw;
        if (SUCCEEDED(fr->GetMetadataQueryWriter(qw.GetAddressOf()))) {
            PROPVARIANT v; PropVariantInit(&v); v.vt = VT_UI2; v.uiVal = (USHORT)(fi == nFrames - 1 ? 150 : 100 / fps);
            qw->SetMetadataByName(L"/grctlext/Delay", &v);
        }
        if (FAILED(fr->WriteSource(cvt.Get(), nullptr))) return 8;
        fr->Commit();
    }
    enc->Commit();
    return 0;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    pGetDpiForWindow = (UINT(WINAPI*)(HWND))GetProcAddress(u32, "GetDpiForWindow");
    pGetSystemMetricsForDpi = (int(WINAPI*)(int, UINT))GetProcAddress(u32, "GetSystemMetricsForDpi");

    int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 3 && !wcscmp(argv[1], L"--selftest")) return SelfTest(argv[2]);
    if (!G.Init()) { MessageBoxW(nullptr, L"Direct2D est indisponible sur ce PC.", L"Zerko Cleaner", MB_ICONERROR); return 1; }
    if (argc >= 4 && !wcscmp(argv[1], L"--shot")) {
        int w = argc >= 6 ? _wtoi(argv[4]) : 1280, h = argc >= 6 ? _wtoi(argv[5]) : 820;
        float sc = argc >= 7 ? (float)_wtof(argv[6]) : 1.f;
        return Shot(argv[2], argv[3], w, h, sc);
    }

    if (argc >= 3 && !wcscmp(argv[1], L"--gif")) return Gif(argv[2], argc >= 4 && !wcscmp(argv[3], L"en"), argc >= 5 ? (float)_wtof(argv[4]) : 0.75f);

    WinPlace wp = LoadSettings();
    A.logoSrc = LoadPngResource(101);
    LogLine_(TR(L"Prêt. Vérifie ton token pour commencer.", L"Ready. Verify your token to start."), Lvl::Info);

    WNDCLASSEXW wc{ sizeof wc };
    wc.style = CS_DBLCLKS; wc.lpfnWndProc = WndProc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1)); wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"ZerkoCleaner3";
    wc.hbrBackground = nullptr;
    RegisterClassExW(&wc);
    HWND h = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Zerko Cleaner", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820, nullptr, nullptr, hi, nullptr);
    if (!h) return 1;
    A.hwnd = h;
    A.bus->SetWindow(h);
    g_dpi = DpiOf(h); if (!g_dpi) g_dpi = 96;

    MARGINS mg{ 0, 0, 1, 0 }; DwmExtendFrameIntoClientArea(h, &mg);
    int corner = 2; DwmSetWindowAttribute(h, 33  , &corner, sizeof corner);
    BOOL dark = TRUE; DwmSetWindowAttribute(h, 20  , &dark, sizeof dark);
    COLORREF border = RGB(0x26, 0x26, 0x2C); DwmSetWindowAttribute(h, 34  , &border, sizeof border);

    if (wp.has) {
        SetWindowPos(h, nullptr, wp.rc.left, wp.rc.top, wp.rc.right - wp.rc.left, wp.rc.bottom - wp.rc.top, SWP_NOZORDER | SWP_FRAMECHANGED);
    } else {
        HMONITOR mon = MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(mon, &mi);
        int ww = MulDiv(1280, g_dpi, 96), hh = MulDiv(820, g_dpi, 96);
        RECT wa = mi.rcWork;
        ww = std::min<int>(ww, wa.right - wa.left - 40); hh = std::min<int>(hh, wa.bottom - wa.top - 40);
        SetWindowPos(h, nullptr, wa.left + (wa.right - wa.left - ww) / 2, wa.top + (wa.bottom - wa.top - hh) / 2, ww, hh, SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    A.introT0 = Now() + 0.08;
    ShowWindow(h, wp.has && wp.max ? SW_SHOWMAXIMIZED : SW_SHOW);
    UpdateWindow(h);

    bool quit = false;
    while (!quit) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit) break;
        Frame();
        if (!X.anim || IsIconic(h)) {
            double wait = X.wakeAt - Now();
            DWORD ms = (wait > 3600 || IsIconic(h)) ? 1000 : (DWORD)std::max(0.0, wait * 1000);
            MsgWaitForMultipleObjectsEx(0, nullptr, ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
    }
    A.ctl->stop = true;
    if (A.worker.joinable()) A.worker.join();
    CoUninitialize();
    return 0;
}
