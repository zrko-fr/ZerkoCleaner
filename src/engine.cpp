#include "engine.h"
#include "json.h"
#include <algorithm>
#include <cmath>
#include <climits>

bool g_langEN = false;
static const long long DISCORD_EPOCH = 1420070400000LL;
static const wchar_t* API_HOST = L"discord.com";
static const char* API_PREFIX = "/api/v10";
static const wchar_t* UA = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
                           L"(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36";

std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
std::string WToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::wstring LowerW(const std::wstring& s) {
    if (s.empty()) return s;
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr, 0);
    std::wstring o(n, 0);
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), (int)s.size(), &o[0], n, nullptr, nullptr, 0);
    return o;
}
static std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static bool IsSnowflakeStr(const std::string& s) {
    if (s.size() < 17 || s.size() > 20) return false;
    for (char c : s) if (c < '0' || c > '9') return false;
    return true;
}

std::string ParseChannelId(const std::string& rawIn) {
    std::string raw = Trim(rawIn);
    if (raw.empty()) return "";
    if (IsSnowflakeStr(raw)) return raw;
    size_t se = raw.find("://");
    if (se == std::string::npos) return "";
    std::string scheme = raw.substr(0, se);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), ::tolower);
    if (scheme != "https" && scheme != "http") return "";
    std::string rest = raw.substr(se + 3);
    size_t pe = rest.find_first_of("/?#");
    std::string netloc = rest.substr(0, pe);
    std::string path = pe == std::string::npos ? "" : rest.substr(pe);
    size_t q = path.find_first_of("?#");
    if (q != std::string::npos) path = path.substr(0, q);
    size_t at = netloc.rfind('@');
    std::string host = at == std::string::npos ? netloc : netloc.substr(at + 1);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    std::transform(host.begin(), host.end(), host.begin(), ::tolower);
    while (!host.empty() && host.back() == '.') host.pop_back();
    static const char* allowed[] = { "discord.com", "www.discord.com", "canary.discord.com",
                                     "ptb.discord.com", "discordapp.com", "www.discordapp.com" };
    bool ok = false;
    for (auto a : allowed) if (host == a) ok = true;
    if (!ok) return "";
    std::vector<std::string> parts;
    size_t i = 0;
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        if (j > i) parts.push_back(path.substr(i, j - i));
        i = j + 1;
    }
    if (parts.size() >= 3 && parts[0] == "channels") {
        if ((parts[1] == "@me" || IsSnowflakeStr(parts[1])) && IsSnowflakeStr(parts[2])) return parts[2];
    }
    return "";
}

static long long DaysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

bool SnowflakeFromDate(const std::string& dateIn, bool endOfDay, long long& sf, bool& has) {
    sf = 0; has = false;
    std::string d = Trim(dateIn);
    if (d.empty()) return true;
    int y = 0, m = 0, dd = 0; size_t i = 0; int n = 0;
    while (i < d.size() && isdigit((unsigned char)d[i]) && n < 4) { y = y * 10 + (d[i] - '0'); ++i; ++n; }
    if (n != 4 || i >= d.size() || d[i] != '-') return false;
    ++i; n = 0;
    while (i < d.size() && isdigit((unsigned char)d[i]) && n < 2) { m = m * 10 + (d[i] - '0'); ++i; ++n; }
    if (n == 0 || i >= d.size() || d[i] != '-') return false;
    ++i; n = 0;
    while (i < d.size() && isdigit((unsigned char)d[i]) && n < 2) { dd = dd * 10 + (d[i] - '0'); ++i; ++n; }
    if (n == 0 || i != d.size()) return false;
    if (y < 1 || m < 1 || m > 12 || dd < 1) return false;
    static const int mdays[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (dd > mdays[m - 1] + (m == 2 && leap ? 1 : 0)) return false;
    long long ms = DaysFromCivil(y, m, dd) * 86400000LL + (endOfDay ? 86399999LL : 0);
    long long rel = ms - DISCORD_EPOCH;
    const long long maxRel = LLONG_MAX >> 22;
    if (rel > maxRel) sf = LLONG_MAX;
    else if (rel < -maxRel) sf = LLONG_MIN;
    else sf = rel * (1LL << 22);
    has = true;
    return true;
}

std::wstring HumanEta(double seconds) {
    if (seconds < 0 || std::isnan(seconds)) return L"--";
    long long s = (long long)seconds;
    long long h = s / 3600, m = (s % 3600) / 60, sec = s % 60;
    wchar_t b[64];
    if (h) swprintf(b, 64, L"%lldh%02lldm", h, m);
    else if (m) swprintf(b, 64, L"%lldm%02llds", m, sec);
    else swprintf(b, 64, L"%llds", sec);
    return b;
}

std::wstring UserInfo::Display() const {
    std::string n = !globalName.empty() ? globalName : username;
    if (!discriminator.empty() && discriminator != "0") n += "#" + discriminator;
    return Utf8ToW(n);
}
std::wstring ChannelInfo::Display() const {
    if (!name.empty()) return Utf8ToW(name);
    return (type == 1 || type == 3) ? TR(L"DM privé", L"Private DM") : TR(L"Salon sans nom", L"Unnamed channel");
}

#define WM_APP_WAKE (WM_APP + 1)
void Bus::Push(Event e) {
    { std::lock_guard<std::mutex> g(m_); q_.push_back(std::move(e)); }
    if (hwnd_) PostMessageW(hwnd_, WM_APP_WAKE, 0, 0);
}
std::vector<Event> Bus::Drain() {
    std::lock_guard<std::mutex> g(m_);
    std::vector<Event> out;
    out.swap(q_);
    return out;
}

Http::Http() {
    ses_ = WinHttpOpen(UA, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses_) ses_ = WinHttpOpen(UA, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (ses_) {
        DWORD prot = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000  ;
        if (!WinHttpSetOption(ses_, WINHTTP_OPTION_SECURE_PROTOCOLS, &prot, sizeof prot)) {
            prot = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
            WinHttpSetOption(ses_, WINHTTP_OPTION_SECURE_PROTOCOLS, &prot, sizeof prot);
        }
    }
}
Http::~Http() {
    for (auto& kv : cons_) WinHttpCloseHandle(kv.second);
    if (ses_) WinHttpCloseHandle(ses_);
}

HttpResp Http::Request(const wchar_t* method, const std::wstring& host, const std::wstring& path,
                       const std::wstring& extraHeaders, int timeoutMs) {
    HttpResp r;
    if (!ses_) return r;
    WinHttpSetTimeouts(ses_, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET con = cons_[host];
    if (!con) {
        con = WinHttpConnect(ses_, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!con) { cons_.erase(host); return r; }
        cons_[host] = con;
    }
    HINTERNET h = WinHttpOpenRequest(con, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!h) return r;
    BOOL ok = WinHttpSendRequest(h, extraHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extraHeaders.c_str(),
                                 extraHeaders.empty() ? 0 : (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
              && WinHttpReceiveResponse(h, nullptr);
    if (ok) {
        DWORD code = 0, sz = sizeof code;
        WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &code, &sz, WINHTTP_NO_HEADER_INDEX);
        r.status = (int)code;
        DWORD hl = 0;
        WinHttpQueryHeaders(h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &hl, WINHTTP_NO_HEADER_INDEX);
        if (hl) {
            std::wstring raw(hl / sizeof(wchar_t), 0);
            if (WinHttpQueryHeaders(h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, &raw[0], &hl, WINHTTP_NO_HEADER_INDEX)) {
                std::string a = WToUtf8(raw);
                size_t i = 0;
                while (i < a.size()) {
                    size_t j = a.find("\r\n", i);
                    if (j == std::string::npos) j = a.size();
                    std::string line = a.substr(i, j - i);
                    size_t c = line.find(':');
                    if (c != std::string::npos) {
                        std::string k = line.substr(0, c);
                        std::transform(k.begin(), k.end(), k.begin(), ::tolower);
                        r.headers[k] = Trim(line.substr(c + 1));
                    }
                    i = j + 2;
                }
            }
        }
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(h, &avail)) { ok = FALSE; break; }
            if (!avail) break;
            size_t old = r.body.size();
            r.body.resize(old + avail);
            DWORD got = 0;
            if (!WinHttpReadData(h, &r.body[old], avail, &got)) { ok = FALSE; break; }
            r.body.resize(old + got);
            if (r.body.size() > 32 * 1024 * 1024) { ok = FALSE; break; }
        }
        r.transportOk = ok != FALSE;
    }
    WinHttpCloseHandle(h);
    if (!r.transportOk) {
        WinHttpCloseHandle(con);
        cons_.erase(host);
    }
    return r;
}

std::vector<uint8_t> HttpGetBytes(const std::wstring& host, const std::wstring& path) {
    Http http;
    HttpResp r = http.Request(L"GET", host, path, L"", 15000);
    if (!r.transportOk || r.status != 200) return {};
    return std::vector<uint8_t>(r.body.begin(), r.body.end());
}

static std::string CleanToken(const std::string& t) {
    std::string s = Trim(t);
    while (!s.empty() && (s.front() == '"' || s.front() == '\'')) s.erase(s.begin());
    while (!s.empty() && (s.back() == '"' || s.back() == '\'')) s.pop_back();
    s = Trim(s);
    for (char c : s) if ((unsigned char)c < 0x21 || (unsigned char)c > 0x7E) return "";
    return s;
}

Engine::Engine(std::string token, std::shared_ptr<Bus> bus, std::shared_ptr<Ctl> ctl)
    : token_(CleanToken(token)), bus_(std::move(bus)), ctl_(ctl ? std::move(ctl) : std::make_shared<Ctl>()) {}

void Engine::Log(const std::wstring& m, Lvl l) {
    if (!bus_) return;
    Event e; e.type = Event::Log; e.text = m; e.lvl = l;
    bus_->Push(std::move(e));
}

void Engine::EmitStats() {
    double elapsed = t0_ ? (GetTickCount64() - t0_) / 1000.0 : 0;
    st_.elapsed = elapsed;
    st_.rate = elapsed > 0 ? st_.deleted / elapsed : 0;
    st_.eta = -1;
    if (st_.total > 0 && st_.rate > 0) st_.eta = std::max(0.0, (double)(st_.total - st_.deleted)) / st_.rate;
    st_.delay = baseDelay_ + penalty_;
    if (!bus_) return;
    Event e; e.type = Event::StatsEv; e.stats = st_;
    bus_->Push(std::move(e));
}

bool Engine::CheckStop() {
    while (ctl_->pause && !ctl_->stop) ::Sleep(100);
    return ctl_->stop;
}

void Engine::Sleep(double seconds) {
    ULONGLONG end = GetTickCount64() + (ULONGLONG)(std::max(0.0, seconds) * 1000.0);
    while (GetTickCount64() < end) {
        if (CheckStop()) return;
        ULONGLONG left = end - GetTickCount64();
        ::Sleep((DWORD)std::min<ULONGLONG>(50, left));
    }
}

void Engine::RespectRateHeaders(const HttpResp& r) {
    std::string rem = r.Header("x-ratelimit-remaining"), reset = r.Header("x-ratelimit-reset-after");
    if (rem.empty() || reset.empty()) return;
    if ((int)atof(rem.c_str()) <= 0) {
        double wait = atof(reset.c_str()) + 0.3;
        if (wait > 0) Sleep(std::min(wait, 15.0));
    }
}

bool Engine::Req(const wchar_t* method, const std::string& path, HttpResp& out) {
    if (token_.empty()) { out = HttpResp(); out.transportOk = true; out.status = 401; return true; }
    std::wstring hdr = L"Authorization: " + Utf8ToW(token_) + L"\r\nUser-Agent: " + UA +
                       L"\r\nContent-Type: application/json\r\nX-Discord-Locale: fr\r\n";
    std::wstring wpath = Utf8ToW(std::string(API_PREFIX) + path);
    int backoff = 2, attempts = 0;
    while (!ctl_->stop) {
        HttpResp r = http_.Request(method, API_HOST, wpath, hdr);
        if (!r.transportOk) {
            ++attempts;
            if (attempts >= 5) {
                Log(std::wstring(TR(L"réseau indisponible après ", L"network unavailable after ")) + std::to_wstring(attempts) + TR(L" tentatives", L" attempts"), Lvl::Error);
                return false;
            }
            Log(std::wstring(TR(L"réseau : nouvelle tentative ", L"network: retry ")) + std::to_wstring(attempts) + TR(L"/5 dans ", L"/5 in ") + std::to_wstring(backoff) + L" s", Lvl::Warn);
            Sleep(backoff);
            backoff = std::min(backoff * 2, 16);
            continue;
        }
        attempts = 0;
        if (r.status == 429) {
            double retry = -1; bool global = false;
            JVal j;
            if (JParse(r.body, j)) { retry = j["retry_after"].num(-1); global = j["global"].boolean(false); }
            if (retry < 0) { std::string ra = r.Header("retry-after"); retry = ra.empty() ? 1.0 : atof(ra.c_str()); }
            std::string g = r.Header("x-ratelimit-global");
            std::transform(g.begin(), g.end(), g.begin(), ::tolower);
            if (g == "true") global = true;
            double wait = std::min(retry, 600.0) + 0.5;
            st_.rlHits++;
            successStreak_ = 0;
            penalty_ = std::min(penalty_ + 0.6, 8.0);
            wchar_t b[160];
            swprintf(b, 160, TR(L"rate limit %s— pause %.1f s (délai auto +%.1f s)", L"rate limit %s— waiting %.1f s (auto delay +%.1f s)"), global ? L"GLOBAL " : L"", wait, penalty_);
            Log(b, Lvl::Rate);
            EmitStats();
            Sleep(wait);
            continue;
        }
        out = std::move(r);
        return true;
    }
    return false;
}

bool Engine::ValidateToken(UserInfo& out) {
    out = UserInfo();
    HttpResp r;
    if (!Req(L"GET", "/users/@me", r) || r.status != 200) return false;
    JVal j;
    if (!JParse(r.body, j) || j["id"].str().empty()) return false;
    out.valid = true;
    out.id = j["id"].str();
    out.username = j["username"].str();
    out.globalName = j["global_name"].str();
    out.discriminator = j["discriminator"].str();
    out.avatar = j["avatar"].str();
    user_ = out;
    return true;
}

bool Engine::GetChannelInfo(const std::string& channelId, ChannelInfo& out) {
    out = ChannelInfo();
    HttpResp r;
    if (!Req(L"GET", "/channels/" + channelId, r) || r.status != 200) return false;
    JVal j;
    if (!JParse(r.body, j)) return false;
    out.ok = true;
    out.name = j["name"].str();
    out.type = (int)j["type"].num(-1);
    if (out.name.empty() && j["recipients"].size() > 0) {
        const JVal& u = j["recipients"][(size_t)0];
        out.name = u["global_name"].str(u["username"].str());
        if (j["recipients"].size() > 1) out.name += " +" + std::to_string(j["recipients"].size() - 1);
    }
    return true;
}

long long Engine::EstimateTotal(const std::string& channelId) {
    if (!user_.valid) return -1;
    HttpResp r;
    if (!Req(L"GET", "/channels/" + channelId + "/messages/search?author_id=" + user_.id, r) || r.status != 200) return -1;
    JVal j;
    if (!JParse(r.body, j)) return -1;
    const JVal& t = j["total_results"];
    if (t.t != JVal::Num) return -1;
    return (long long)t.n;
}

bool Engine::ListDMs(std::vector<Target>& out) {
    out.clear();
    HttpResp r;
    if (!Req(L"GET", "/users/@me/channels", r) || r.status != 200) return false;
    JVal j;
    if (!JParse(r.body, j) || j.t != JVal::Arr) return false;
    std::vector<std::pair<long long, Target>> v;
    for (size_t i = 0; i < j.size(); ++i) {
        const JVal& c = j[i];
        int type = (int)c["type"].num(-1);
        std::string last = c["last_message_id"].str();
        if ((type != 1 && type != 3) || last.empty()) continue;
        Target t; t.id = c["id"].str();
        std::string n = c["name"].str();
        const JVal& rc = c["recipients"];
        if (n.empty() && rc.size() > 0) {
            n = rc[(size_t)0]["global_name"].str(rc[(size_t)0]["username"].str());
            if (rc.size() > 1) n += " +" + std::to_string(rc.size() - 1);
        }
        t.name = n.empty() ? std::wstring(TR(L"Conversation", L"Conversation")) : Utf8ToW(n);
        if (!t.id.empty()) v.push_back({ _strtoi64(last.c_str(), nullptr, 10), t });
    }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& e : v) out.push_back(e.second);
    return true;
}

static void BackupWrite(FILE* f, const std::wstring& s) {
    if (!f) return;
    std::string u = WToUtf8(s);
    fwrite(u.data(), 1, u.size(), f);
}

bool Engine::RunChannel(const Target& t, const RunParams& p, const std::wstring& needle,
                        bool hasAfter, long long afterSf, bool hasBefore, long long beforeSf, FILE* backup) {
    const std::string uid = user_.id;
    if (backup) BackupWrite(backup, L"\r\n=== " + t.name + L" (" + Utf8ToW(t.id) + L") ===\r\n");
    std::map<std::string, bool> saved;
    for (int pass = 1; pass <= p.maxPasses; ++pass) {
        if (CheckStop()) return false;
        st_.pass = pass;
        int doneThisPass = 0;
        if (pass > 1) Log(std::wstring(TR(L"— passe #", L"— pass #")) + std::to_wstring(pass) + L" —");
        EmitStats();

        std::string before;
        bool endHistory = false, broke = false;
        while (!endHistory && !CheckStop()) {
            std::string path = "/channels/" + t.id + "/messages?limit=100" + (before.empty() ? "" : "&before=" + before);
            HttpResp r;
            if (!Req(L"GET", path, r)) return false;
            if (r.status == 401 || r.status == 403) { Log(TR(L"accès refusé à cette conversation (401/403)", L"access denied to this conversation (401/403)"), Lvl::Error); return true; }
            if (r.status == 404) { Log(TR(L"conversation introuvable (404)", L"conversation not found (404)"), Lvl::Error); return true; }
            if (r.status != 200) {
                Log(std::wstring(TR(L"erreur lecture historique : ", L"history read error: ")) + std::to_wstring(r.status), Lvl::Error);
                Sleep(2);
                continue;
            }
            RespectRateHeaders(r);
            JVal msgs;
            if (!JParse(r.body, msgs) || msgs.t != JVal::Arr) { Log(TR(L"réponse illisible de l'API", L"unreadable API response"), Lvl::Error); return true; }
            if (msgs.size() == 0) break;
            before = msgs[msgs.size() - 1]["id"].str();
            if (before.empty()) break;

            for (size_t i = 0; i < msgs.size(); ++i) {
                if (CheckStop()) { broke = true; break; }
                const JVal& m = msgs[i];
                if (m["author"]["id"].str() != uid) continue;
                std::string mid = m["id"].str();
                long long midv = _strtoi64(mid.c_str(), nullptr, 10);
                std::wstring content = Utf8ToW(m["content"].str());
                if (!needle.empty() && LowerW(content).find(needle) == std::wstring::npos) continue;
                if (hasAfter && midv < afterSf) continue;
                if (hasBefore && midv > beforeSf) continue;

                st_.found++;
                if (backup && !saved[mid]) {
                    std::string ts = m["timestamp"].str();
                    if (ts.size() >= 16) { ts = ts.substr(0, 16); ts[10] = ' '; }
                    std::wstring line = L"[" + Utf8ToW(ts) + L"] " + content + L"\r\n";
                    const JVal& at = m["attachments"];
                    for (size_t a = 0; a < at.size(); ++a) line += L"    " + std::wstring(TR(L"pièce jointe : ", L"attachment: ")) + Utf8ToW(at[a]["url"].str()) + L"\r\n";
                    BackupWrite(backup, line);
                    fflush(backup);
                    saved[mid] = true;
                    st_.backedUp++;
                }
                for (auto& c : content) if (c == L'\n' || c == L'\r' || c == L'\t') c = L' ';
                std::wstring preview = content.substr(0, 80);
                Item it; it.id = mid; it.preview = preview; it.where = p.allDMs ? t.name : L"";

                if (p.dry) {
                    st_.deleted++; doneThisPass++;
                    it.kind = ItemKind::Sim;
                    Log(L"[sim] " + Utf8ToW(mid) + L"  " + preview.substr(0, 50), Lvl::Sim);
                } else {
                    HttpResp d;
                    if (!Req(L"DELETE", "/channels/" + t.id + "/messages/" + mid, d)) return false;
                    if (d.status == 204) {
                        RespectRateHeaders(d);
                        st_.deleted++; doneThisPass++;
                        if (++successStreak_ >= 5 && penalty_ > 0) { penalty_ = std::max(0.0, penalty_ - 0.3); successStreak_ = 0; }
                        it.kind = ItemKind::Deleted;
                        Log(std::wstring(TR(L"supprimé ", L"deleted ")) + Utf8ToW(mid) + L"  " + preview.substr(0, 50), Lvl::Ok);
                    } else if (d.status == 404) {
                        st_.skipped++; it.kind = ItemKind::Gone;
                        Log(std::wstring(TR(L"déjà supprimé ", L"already gone ")) + Utf8ToW(mid), Lvl::Muted);
                    } else if (d.status == 403) {
                        st_.failed++; it.kind = ItemKind::Forbidden;
                        Log(std::wstring(TR(L"interdit ", L"forbidden ")) + Utf8ToW(mid), Lvl::Warn);
                    } else {
                        st_.failed++; it.kind = ItemKind::Error;
                        Log(std::wstring(TR(L"échec ", L"failed ")) + Utf8ToW(mid) + TR(L" : erreur ", L": error ") + std::to_wstring(d.status), Lvl::Error);
                    }
                }
                if (bus_) { Event e; e.type = Event::ItemEv; e.item = it; bus_->Push(std::move(e)); }
                EmitStats();
                if (!p.dry) Sleep(baseDelay_ + penalty_);
            }
            if (broke) return false;
            Sleep(0.25);
        }

        EmitStats();
        if (ctl_->stop) return false;
        if (doneThisPass == 0) break;
        if (p.dry) break;
        Log(std::wstring(TR(L"passe #", L"pass #")) + std::to_wstring(pass) + L" : " + std::to_wstring(doneThisPass) + TR(L" traité(s), vérification…", L" processed, checking again…"));
    }
    return true;
}

void Engine::Run(const RunParams& p) {
    baseDelay_ = std::max(0.3, p.delay);
    penalty_ = 0; successStreak_ = 0;
    st_ = Stats();
    st_.delay = baseDelay_;

    if (!user_.valid) { UserInfo u; if (!ValidateToken(u)) { Log(TR(L"token invalide.", L"invalid token."), Lvl::Error); return; } }

    long long afterSf, beforeSf; bool hasAfter, hasBefore;
    if (!SnowflakeFromDate(p.after, false, afterSf, hasAfter) || !SnowflakeFromDate(p.before, true, beforeSf, hasBefore)) {
        Log(TR(L"date invalide : utilise le format AAAA-MM-JJ", L"invalid date: use the YYYY-MM-DD format"), Lvl::Error); return;
    }
    if (hasAfter && hasBefore && afterSf > beforeSf) {
        Log(TR(L"la date « après » doit être antérieure ou égale à « avant ».", L"the \"after\" date must come before the \"before\" date."), Lvl::Error); return;
    }

    std::vector<Target> targets;
    if (p.allDMs) {
        if (!ListDMs(targets)) { Log(TR(L"impossible de lire la liste de tes conversations privées.", L"could not read your DM list."), Lvl::Error); return; }
        Log(std::to_wstring(targets.size()) + TR(L" conversation(s) privée(s) à parcourir.", L" DM conversation(s) to go through."), Lvl::Ok);
        st_.chanCount = (int)targets.size();
    } else {
        std::string channel = ParseChannelId(p.channel);
        if (channel.empty()) { Log(TR(L"ID de salon invalide.", L"invalid channel ID."), Lvl::Error); return; }
        ChannelInfo info;
        Target t; t.id = channel;
        t.name = GetChannelInfo(channel, info) ? info.Display() : Utf8ToW(channel);
        Log(std::wstring(TR(L"salon cible : ", L"target: ")) + t.name + L" (" + Utf8ToW(channel) + L")", Lvl::Ok);
        targets.push_back(t);
        st_.total = EstimateTotal(channel);
        if (st_.total >= 0) Log(std::wstring(TR(L"environ ", L"about ")) + std::to_wstring(st_.total) + TR(L" message(s) à toi détecté(s).", L" of your messages found."));
        else Log(TR(L"total inconnu (DM) — progression en direct.", L"total unknown (DM) — live progress."));
    }
    if (ctl_->stop) { Log(TR(L"arrêté par l'utilisateur.", L"stopped by user."), Lvl::Warn); return; }
    if (p.dry) Log(TR(L"MODE SIMULATION : rien ne sera réellement supprimé.", L"SIMULATION MODE: nothing will actually be deleted."), Lvl::Warn);

    FILE* backup = nullptr;
    if (!p.dry && !p.backupPath.empty()) {
        if (_wfopen_s(&backup, p.backupPath.c_str(), L"ab") != 0) backup = nullptr;
        if (backup) {
            SYSTEMTIME s; GetLocalTime(&s);
            wchar_t b[200];
            swprintf(b, 200, L"\xFEFF" L"ZerkoCleaner — %s %04d-%02d-%02d %02d:%02d — %s\r\n", TR(L"sauvegarde du", L"backup of"),
                     s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, user_.Display().c_str());
            BackupWrite(backup, b);
            Log(std::wstring(TR(L"sauvegarde : ", L"backup: ")) + p.backupPath, Lvl::Info);
        } else Log(TR(L"impossible de créer le fichier de sauvegarde — arrêt par sécurité.", L"could not create the backup file — stopping to be safe."), Lvl::Error);
        if (!backup) return;
    }

    t0_ = GetTickCount64();
    EmitStats();
    const std::wstring needle = LowerW(p.contains);
    for (size_t k = 0; k < targets.size(); ++k) {
        if (CheckStop()) break;
        if (p.allDMs) {
            st_.chanIdx = (int)k + 1; st_.chanName = targets[k].name;
            Log(L"[" + std::to_wstring(k + 1) + L"/" + std::to_wstring(targets.size()) + L"] " + targets[k].name);
        }
        EmitStats();
        if (!RunChannel(targets[k], p, needle, hasAfter, afterSf, hasBefore, beforeSf, backup) && ctl_->stop) break;
    }
    if (backup) fclose(backup);

    EmitStats();
    if (ctl_->stop) Log(TR(L"arrêté par l'utilisateur.", L"stopped by user."), Lvl::Warn);
    else {
        Log((g_langEN ? L"DONE — " + std::to_wstring(st_.deleted) + (p.dry ? L" message(s) found, " : L" message(s) deleted, ") +
                            std::to_wstring(st_.failed) + L" failed, " + std::to_wstring(st_.skipped) + L" skipped."
                      : L"TERMINÉ — " + std::to_wstring(st_.deleted) + (p.dry ? L" message(s) simulés, " : L" message(s) supprimés, ") +
                            std::to_wstring(st_.failed) + L" échec(s), " + std::to_wstring(st_.skipped) + L" ignoré(s)."), Lvl::Done);
    }
}
