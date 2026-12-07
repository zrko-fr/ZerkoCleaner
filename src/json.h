#pragma once
#include <string>
#include <vector>
#include <utility>
#include <cstdlib>
#include <cstdio>
#include <cstring>

struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;

    static const JVal& nil() { static JVal z; return z; }
    const JVal& operator[](const char* k) const {
        if (t == Obj) for (auto& kv : o) if (kv.first == k) return kv.second;
        return nil();
    }
    const JVal& operator[](size_t i) const { return (t == Arr && i < a.size()) ? a[i] : nil(); }
    size_t size() const { return t == Arr ? a.size() : (t == Obj ? o.size() : 0); }
    bool isNull() const { return t == Null; }
    std::string str(const std::string& def = "") const { return (t == Str || t == Num) ? s : def; }
    double num(double def = 0) const {
        if (t == Num) return n;
        if (t == Str) { char* e = nullptr; double v = strtod(s.c_str(), &e); return (e && *e == 0 && !s.empty()) ? v : def; }
        return def;
    }
    bool boolean(bool def = false) const { return t == Bool ? b : def; }
};

namespace jdetail {
struct P {
    const char* p; const char* e; int depth = 0;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    static void put(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
        else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    }
    bool hex4(unsigned& v) {
        if (e - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p++; v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool str(std::string& out) {
        if (p >= e || *p != '"') return false;
        ++p;
        while (p < e) {
            char c = *p++;
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (p >= e) return false;
            char x = *p++;
            switch (x) {
            case '"': out += '"'; break; case '\\': out += '\\'; break; case '/': out += '/'; break;
            case 'b': out += '\b'; break; case 'f': out += '\f'; break; case 'n': out += '\n'; break;
            case 'r': out += '\r'; break; case 't': out += '\t'; break;
            case 'u': {
                unsigned cp; if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && e - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    p += 2; unsigned lo; if (!hex4(lo)) return false;
                    if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    else { put(out, 0xFFFD); cp = lo; }
                } else if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
                put(out, cp); break;
            }
            default: return false;
            }
        }
        return false;
    }
    bool val(JVal& v) {
        if (++depth > 96) return false;
        ws();
        if (p >= e) return false;
        bool ok = true;
        char c = *p;
        if (c == '{') {
            v.t = JVal::Obj; ++p; ws();
            if (p < e && *p == '}') { ++p; }
            else for (;;) {
                ws(); std::string k; if (!str(k)) { ok = false; break; }
                ws(); if (p >= e || *p != ':') { ok = false; break; } ++p;
                v.o.emplace_back(std::move(k), JVal());
                if (!val(v.o.back().second)) { ok = false; break; }
                ws(); if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == '}') { ++p; break; }
                ok = false; break;
            }
        } else if (c == '[') {
            v.t = JVal::Arr; ++p; ws();
            if (p < e && *p == ']') { ++p; }
            else for (;;) {
                v.a.emplace_back();
                if (!val(v.a.back())) { ok = false; break; }
                ws(); if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == ']') { ++p; break; }
                ok = false; break;
            }
        } else if (c == '"') {
            v.t = JVal::Str; ok = str(v.s);
        } else if (c == 't' && e - p >= 4 && !strncmp(p, "true", 4)) { v.t = JVal::Bool; v.b = true; p += 4; }
        else if (c == 'f' && e - p >= 5 && !strncmp(p, "false", 5)) { v.t = JVal::Bool; v.b = false; p += 5; }
        else if (c == 'n' && e - p >= 4 && !strncmp(p, "null", 4)) { v.t = JVal::Null; p += 4; }
        else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* s0 = p;
            while (p < e && (*p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E' || (*p >= '0' && *p <= '9'))) ++p;
            v.t = JVal::Num; v.s.assign(s0, p); v.n = strtod(v.s.c_str(), nullptr);
        } else ok = false;
        --depth;
        return ok;
    }
};
}

inline bool JParse(const std::string& txt, JVal& out) {
    out = JVal();
    jdetail::P p{ txt.data(), txt.data() + txt.size() };
    if (!p.val(out)) { out = JVal(); return false; }
    p.ws();
    return p.p == p.e;
}

inline std::string JEscape(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break; case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
    }
    return o + "\"";
}
