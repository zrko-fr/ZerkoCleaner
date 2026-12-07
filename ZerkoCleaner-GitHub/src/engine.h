#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <atomic>
#include <memory>
#include <cstdint>
#include <cstdio>

extern bool g_langEN;
inline const wchar_t* TR(const wchar_t* fr, const wchar_t* en) { return g_langEN ? en : fr; }

std::string ParseChannelId(const std::string& raw);
bool SnowflakeFromDate(const std::string& date, bool endOfDay, long long& sf, bool& has);
std::wstring HumanEta(double seconds);
std::wstring Utf8ToW(const std::string& s);
std::string WToUtf8(const std::wstring& s);
std::wstring LowerW(const std::wstring& s);

enum class Lvl { Info, Ok, Done, Warn, Rate, Error, Sim, Muted };

struct Stats {
    int found = 0, deleted = 0, failed = 0, skipped = 0, rlHits = 0, pass = 0;
    long long total = -1;
    double rate = 0, elapsed = 0, eta = -1, delay = 1.0;
    int chanIdx = 0, chanCount = 0;
    std::wstring chanName;
    int backedUp = 0;
};

enum class ItemKind { Deleted, Sim, Gone, Forbidden, Error };
struct Item { std::string id; std::wstring preview, where; ItemKind kind = ItemKind::Deleted; };

struct UserInfo {
    bool valid = false;
    std::string id, username, globalName, discriminator, avatar;
    std::wstring Display() const;
};
struct ChannelInfo { bool ok = false; std::string name; int type = -1; std::wstring Display() const; };

struct Event {
    enum Type { Log, StatsEv, ItemEv, VerifyResult, ChannelResult, Avatar, Finished } type = Log;
    Lvl lvl = Lvl::Info;
    std::wstring text;
    Stats stats;
    Item item;
    UserInfo user;
    ChannelInfo chan;
    std::string channelId;
    std::string token;
    std::vector<uint8_t> bytes;
    int tag = 0;
};

class Bus {
public:
    void SetWindow(HWND h) { hwnd_ = h; }
    void Push(Event e);
    std::vector<Event> Drain();
private:
    std::mutex m_;
    std::vector<Event> q_;
    HWND hwnd_ = nullptr;
};

struct Ctl { std::atomic<bool> stop{ false }, pause{ false }; };

struct RunParams {
    std::string channel;
    double delay = 1.0;
    bool dry = true;
    std::wstring contains;
    std::string after, before;
    int maxPasses = 4;
    bool allDMs = false;
    std::wstring backupPath;
};

struct HttpResp {
    bool transportOk = false;
    int status = 0;
    std::string body;
    std::map<std::string, std::string> headers;
    std::string Header(const char* k) const { auto it = headers.find(k); return it == headers.end() ? "" : it->second; }
};

class Http {
public:
    Http();
    ~Http();
    HttpResp Request(const wchar_t* method, const std::wstring& host, const std::wstring& path,
                     const std::wstring& extraHeaders, int timeoutMs = 20000);
private:
    HINTERNET ses_ = nullptr;
    std::map<std::wstring, HINTERNET> cons_;
};

std::vector<uint8_t> HttpGetBytes(const std::wstring& host, const std::wstring& path);

class Engine {
public:
    Engine(std::string token, std::shared_ptr<Bus> bus, std::shared_ptr<Ctl> ctl);
    bool ValidateToken(UserInfo& out);
    bool GetChannelInfo(const std::string& channelId, ChannelInfo& out);
    void Run(const RunParams& p);
    const std::string& Token() const { return token_; }

private:
    void Log(const std::wstring& m, Lvl l = Lvl::Info);
    void EmitStats();
    bool CheckStop();
    void Sleep(double seconds);
    void RespectRateHeaders(const HttpResp& r);
    bool Req(const wchar_t* method, const std::string& path, HttpResp& out);
    long long EstimateTotal(const std::string& channelId);
    struct Target { std::string id; std::wstring name; };
    bool ListDMs(std::vector<Target>& out);
    bool RunChannel(const Target& t, const RunParams& p, const std::wstring& needle,
                    bool hasAfter, long long afterSf, bool hasBefore, long long beforeSf, FILE* backup);

    std::string token_;
    std::shared_ptr<Bus> bus_;
    std::shared_ptr<Ctl> ctl_;
    Http http_;
    UserInfo user_;

    Stats st_;
    ULONGLONG t0_ = 0;
    double baseDelay_ = 1.0, penalty_ = 0;
    int successStreak_ = 0;
};
