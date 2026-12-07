#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite_1.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <cmath>
#include <algorithm>
using Microsoft::WRL::ComPtr;

static const float PI = 3.14159265358979f;

struct Col {
    float r = 0, g = 0, b = 0, a = 1;
    Col() {}
    constexpr Col(float r_, float g_, float b_, float a_ = 1) : r(r_), g(g_), b(b_), a(a_) {}
    Col A(float m) const { return Col(r, g, b, a * m); }
};
inline Col Hex(unsigned v, float a = 1) { return Col(((v >> 16) & 255) / 255.f, ((v >> 8) & 255) / 255.f, (v & 255) / 255.f, a); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline Col Mix(Col a, Col b, float t) { return Col(Lerp(a.r, b.r, t), Lerp(a.g, b.g, t), Lerp(a.b, b.b, t), Lerp(a.a, b.a, t)); }
inline float Clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
inline float EaseOutCubic(float t) { t = Clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
inline float EaseOutExpo(float t) { t = Clamp01(t); return t >= 1 ? 1 : 1 - powf(2, -10 * t); }
inline float EaseInOutCubic(float t) { t = Clamp01(t); return t < .5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
inline float EaseOutBack(float t) { t = Clamp01(t); const float c1 = 1.4f, c3 = c1 + 1; return 1 + c3 * powf(t - 1, 3) + c1 * powf(t - 1, 2); }

struct Spring {
    float x = 0, v = 0, t = 0;
    float k = 260, d = 30;
    Spring() {}
    Spring(float s, float k_ = 260, float d_ = 30) : x(s), t(s), k(k_), d(d_) {}
    void To(float tt) { t = tt; }
    void Snap(float s) { x = t = s; v = 0; }
    bool Active() const { return fabsf(x - t) > 0.0005f || fabsf(v) > 0.0005f; }
    bool Step(float dt) {
        if (!Active()) { x = t; v = 0; return false; }
        dt = std::min(dt, 0.05f);
        int n = std::max(1, (int)ceilf(dt / (1.f / 240.f)));
        float h = dt / n;
        for (int i = 0; i < n; ++i) { float a = -k * (x - t) - d * v; v += a * h; x += v * h; }
        return Active();
    }
};

struct R {
    float x = 0, y = 0, w = 0, h = 0;
    R() {}
    R(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}
    float r() const { return x + w; }
    float b() const { return y + h; }
    float cx() const { return x + w / 2; }
    float cy() const { return y + h / 2; }
    bool Has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    R In(float p) const { return R(x + p, y + p, w - 2 * p, h - 2 * p); }
    R In(float px, float py) const { return R(x + px, y + py, w - 2 * px, h - 2 * py); }
    R Off(float dx, float dy) const { return R(x + dx, y + dy, w, h); }
    D2D1_RECT_F D() const { return D2D1::RectF(x, y, x + w, y + h); }
};

enum Font { F_UI = 0, F_DISPLAY = 1, F_MONO = 2 };
enum HAlign { AL = 0, AC = 1, AR = 2 };

enum Icon {
    I_CHECK, I_X, I_MIN, I_MAX, I_RESTORE, I_EYE, I_EYEOFF, I_LOCK, I_HASH, I_COPY, I_DOWNLOAD,
    I_FILE, I_TRASH, I_PAUSE, I_PLAY, I_STOP, I_CHEVRON, I_FLASK, I_ALERT, I_CALENDAR, I_FILTER,
    I_CLOCK, I_ZAP, I_TIMER, I_BAN, I_ACTIVITY, I_USER, I_INFO, I_LIST, I_SEARCH, I_SHIELD, I_SLIDERS, I_COUNT
};

class Gfx {
public:
    ComPtr<ID2D1Factory> fac;
    ComPtr<IDWriteFactory> dw;
    ComPtr<IWICImagingFactory> wic;
    ID2D1RenderTarget* rt = nullptr;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<ID2D1StrokeStyle> round;
    std::wstring fam[3];
    DWRITE_FONT_STRETCH stretch[3] = { DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STRETCH_NORMAL };
    ComPtr<IWICBitmap> noiseSrc;
    ComPtr<ID2D1BitmapBrush> noise;
    float alpha = 1;
    std::vector<float> alphaStack;
    D2D1_MATRIX_3X2_F xf = D2D1::Matrix3x2F::Identity();
    std::vector<D2D1_MATRIX_3X2_F> xfStack;
    float pxScale = 1;
    ComPtr<ID2D1PathGeometry> icons[I_COUNT];
    bool iconFill[I_COUNT] = {};

    bool Init() {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, fac.GetAddressOf()))) return false;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)dw.GetAddressOf()))) return false;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.GetAddressOf())))) return false;
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        fac->CreateStrokeStyle(sp, nullptr, 0, round.GetAddressOf());
        ComPtr<IDWriteFontCollection> col;
        dw->GetSystemFontCollection(col.GetAddressOf());
        auto pick = [&](std::initializer_list<const wchar_t*> names) {
            for (auto n : names) { UINT32 i; BOOL ex = FALSE; col->FindFamilyName(n, &i, &ex); if (ex) return std::wstring(n); }
            return std::wstring(L"Segoe UI");
        };
        fam[F_UI] = pick({ L"Segoe UI Variable Text", L"Segoe UI" });
        fam[F_DISPLAY] = pick({ L"Segoe UI Variable Display", L"Segoe UI" });
        fam[F_MONO] = pick({ L"Cascadia Mono", L"Consolas" });
        const UINT N = 160;
        std::vector<uint32_t> px(N * N);
        uint32_t seed = 0x9E3779B9u;
        for (auto& p : px) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; uint32_t v = seed & 255, a = 255; p = (a << 24) | (v << 16) | (v << 8) | v; }
        wic->CreateBitmapFromMemory(N, N, GUID_WICPixelFormat32bppPBGRA, N * 4, N * N * 4, (BYTE*)px.data(), noiseSrc.GetAddressOf());
        BuildIcons();
        return true;
    }

    void Bind(ID2D1RenderTarget* target, float scale) {
        rt = target; pxScale = scale;
        brush.Reset();
        rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush.GetAddressOf());
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        noise.Reset();
        ComPtr<ID2D1Bitmap> nb;
        if (noiseSrc && SUCCEEDED(rt->CreateBitmapFromWicBitmap(noiseSrc.Get(), nullptr, nb.GetAddressOf())))
            rt->CreateBitmapBrush(nb.Get(), D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP), noise.GetAddressOf());
    }
    void Grain(const R& r, float a) {
        if (!noise) return;
        noise->SetOpacity(a * alpha);
        noise->SetTransform(D2D1::Matrix3x2F::Scale(1 / pxScale, 1 / pxScale));
        rt->FillRectangle(r.D(), noise.Get());
    }

    void PushAlpha(float a) { alphaStack.push_back(alpha); alpha *= a; }
    void PopAlpha() { alpha = alphaStack.back(); alphaStack.pop_back(); }
    void PushXf(const D2D1_MATRIX_3X2_F& m) { xfStack.push_back(xf); xf = m * xf; rt->SetTransform(xf); }
    void PopXf() { xf = xfStack.back(); xfStack.pop_back(); rt->SetTransform(xf); }
    void PushClip(const R& r) { rt->PushAxisAlignedClip(r.D(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
    void PopClip() { rt->PopAxisAlignedClip(); }

    ID2D1SolidColorBrush* B(Col c) { brush->SetColor(D2D1::ColorF(c.r, c.g, c.b, c.a * alpha)); return brush.Get(); }
    float Snap(float v) const { return roundf(v * pxScale) / pxScale; }

    void Fill(const R& r, Col c) { rt->FillRectangle(r.D(), B(c)); }
    void FillRR(const R& r, float rad, Col c) { rt->FillRoundedRectangle(D2D1::RoundedRect(r.D(), rad, rad), B(c)); }
    void StrokeRR(const R& r, float rad, Col c, float w = 1) {
        R q = r.In(w / 2);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(q.D(), std::max(0.f, rad - w / 2), std::max(0.f, rad - w / 2)), B(c), w);
    }
    void HLine(float x0, float x1, float y, Col c, float w = 1) { float yy = Snap(y); rt->FillRectangle(D2D1::RectF(x0, yy, x1, yy + w), B(c)); }
    void VLine(float x, float y0, float y1, Col c, float w = 1) { float xx = Snap(x); rt->FillRectangle(D2D1::RectF(xx, y0, xx + w, y1), B(c)); }
    void Line(float x0, float y0, float x1, float y1, Col c, float w = 1) { rt->DrawLine({ x0, y0 }, { x1, y1 }, B(c), w, round.Get()); }
    void Circle(float cx, float cy, float rad, Col c) { rt->FillEllipse(D2D1::Ellipse({ cx, cy }, rad, rad), B(c)); }
    void Ring(float cx, float cy, float rad, Col c, float w) { rt->DrawEllipse(D2D1::Ellipse({ cx, cy }, rad, rad), B(c), w); }
    void Arc(float cx, float cy, float rad, float a0, float a1, Col c, float w) {
        if (a1 - a0 < 0.001f) return;
        if (a1 - a0 >= 2 * PI - 0.0001f) { Ring(cx, cy, rad, c, w); return; }
        ComPtr<ID2D1PathGeometry> g; fac->CreatePathGeometry(g.GetAddressOf());
        ComPtr<ID2D1GeometrySink> s; g->Open(s.GetAddressOf());
        auto pt = [&](float a) { return D2D1::Point2F(cx + sinf(a) * rad, cy - cosf(a) * rad); };
        s->BeginFigure(pt(a0), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddArc(D2D1::ArcSegment(pt(a1), D2D1::SizeF(rad, rad), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                   (a1 - a0) > PI ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        s->EndFigure(D2D1_FIGURE_END_OPEN); s->Close();
        rt->DrawGeometry(g.Get(), B(c), w, round.Get());
    }
    void Shadow(const R& r, float rad, float spread, float strength, float dy = 6) {
        const int n = 10;
        for (int i = n; i >= 1; --i) {
            float t = i / (float)n, e = spread * t;
            FillRR(R(r.x - e, r.y - e + dy * t, r.w + 2 * e, r.h + 2 * e), rad + e, Col(0, 0, 0, strength * (1 - t) * (1 - t) * 0.5f));
        }
    }
    void Gradient(const R& r, Col a, Col b, bool vertical, float rad = 0) {
        D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(a.r, a.g, a.b, a.a * alpha) }, { 1, D2D1::ColorF(b.r, b.g, b.b, b.a * alpha) } };
        ComPtr<ID2D1GradientStopCollection> sc; rt->CreateGradientStopCollection(st, 2, sc.GetAddressOf());
        ComPtr<ID2D1LinearGradientBrush> lb;
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({ r.x, r.y }, vertical ? D2D1::Point2F(r.x, r.b()) : D2D1::Point2F(r.r(), r.y)),
                                      sc.Get(), lb.GetAddressOf());
        if (rad > 0) rt->FillRoundedRectangle(D2D1::RoundedRect(r.D(), rad, rad), lb.Get());
        else rt->FillRectangle(r.D(), lb.Get());
    }
    void Radial(float cx, float cy, float rx, float ry, Col c) {
        D2D1_GRADIENT_STOP st[3] = { { 0, D2D1::ColorF(c.r, c.g, c.b, c.a * alpha) }, { 0.45f, D2D1::ColorF(c.r, c.g, c.b, c.a * alpha * 0.45f) }, { 1, D2D1::ColorF(c.r, c.g, c.b, 0) } };
        ComPtr<ID2D1GradientStopCollection> sc; rt->CreateGradientStopCollection(st, 3, sc.GetAddressOf());
        ComPtr<ID2D1RadialGradientBrush> rb;
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({ cx, cy }, { 0, 0 }, rx, ry), sc.Get(), rb.GetAddressOf());
        rt->FillEllipse(D2D1::Ellipse({ cx, cy }, rx, ry), rb.Get());
    }

    struct FmtKey { int f; int sz; int w; bool operator==(const FmtKey& o) const { return f == o.f && sz == o.sz && w == o.w; } };
    struct FmtHash { size_t operator()(const FmtKey& k) const { return k.f * 1000003u ^ k.sz * 7919u ^ k.w; } };
    struct Fmt { ComPtr<IDWriteTextFormat> f; ComPtr<IDWriteInlineObject> ell; };
    std::unordered_map<FmtKey, Fmt, FmtHash> fmts;
    std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>> lcache;

    Fmt& GetFmt(Font f, float size, int weight) {
        FmtKey k{ (int)f, (int)lroundf(size * 10), weight };
        auto it = fmts.find(k);
        if (it != fmts.end()) return it->second;
        Fmt x;
        dw->CreateTextFormat(fam[f].c_str(), nullptr, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL,
                             stretch[f], size, L"fr-fr", x.f.GetAddressOf());
        x.f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        dw->CreateEllipsisTrimmingSign(x.f.Get(), x.ell.GetAddressOf());
        return fmts[k] = x;
    }
    IDWriteTextLayout* Layout(const std::wstring& s, Font f, float size, int weight, float w, float h,
                              HAlign ha, bool wrap = false, float tracking = 0) {
        wchar_t kb[96];
        swprintf(kb, 96, L"%d|%d|%d|%d|%d|%d|%d|%d|", (int)f, (int)lroundf(size * 10), weight, (int)lroundf(w * 4),
                 (int)lroundf(h * 4), (int)ha, (int)wrap, (int)lroundf(tracking * 100));
        std::wstring key = kb + s;
        auto it = lcache.find(key);
        if (it != lcache.end()) return it->second.Get();
        if (lcache.size() > 4000) lcache.clear();
        Fmt& fm = GetFmt(f, size, weight);
        ComPtr<IDWriteTextLayout> L;
        dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fm.f.Get(), std::max(1.f, w), std::max(1.f, h), L.GetAddressOf());
        L->SetTextAlignment(ha == AL ? DWRITE_TEXT_ALIGNMENT_LEADING : ha == AC ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
        L->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        L->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        if (!wrap) {
            DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            L->SetTrimming(&tr, fm.ell.Get());
        }
        if (tracking != 0) {
            ComPtr<IDWriteTextLayout1> L1;
            if (SUCCEEDED(L.As(&L1))) L1->SetCharacterSpacing(tracking / 2, tracking / 2, 0, { 0, (UINT32)s.size() });
        }
        lcache[key] = L;
        return L.Get();
    }
    void Text(const std::wstring& s, const R& r, Font f, float size, int weight, Col c, HAlign ha = AL, float tracking = 0) {
        if (s.empty() || c.a * alpha <= 0.002f) return;
        IDWriteTextLayout* L = Layout(s, f, size, weight, r.w, r.h, ha, false, tracking);
        rt->DrawTextLayout({ r.x, r.y }, L, B(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    void TextWrap(const std::wstring& s, const R& r, Font f, float size, int weight, Col c, HAlign ha = AL) {
        if (s.empty()) return;
        IDWriteTextLayout* L = Layout(s, f, size, weight, r.w, r.h, ha, true);
        rt->DrawTextLayout({ r.x, r.y }, L, B(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    float Measure(const std::wstring& s, Font f, float size, int weight, float tracking = 0) {
        if (s.empty()) return 0;
        IDWriteTextLayout* L = Layout(s, f, size, weight, 100000, 100, AL, false, tracking);
        DWRITE_TEXT_METRICS m; L->GetMetrics(&m);
        return m.widthIncludingTrailingWhitespace;
    }
    float MeasureWrapH(const std::wstring& s, Font f, float size, int weight, float w) {
        IDWriteTextLayout* L = Layout(s, f, size, weight, w, 10000, AL, true);
        DWRITE_TEXT_METRICS m; L->GetMetrics(&m);
        return m.height;
    }

    void BuildIcons() {
        auto circ = [](float cx, float cy, float r) {
            wchar_t b[160]; swprintf(b, 160, L"M%g %g A%g %g 0 1 0 %g %g A%g %g 0 1 0 %g %g Z ", cx - r, cy, r, r, cx + r, cy, r, r, cx - r, cy);
            return std::wstring(b);
        };
        auto rrect = [](float x, float y, float w, float h, float r) {
            wchar_t b[260];
            swprintf(b, 260, L"M%g %g H%g A%g %g 0 0 1 %g %g V%g A%g %g 0 0 1 %g %g H%g A%g %g 0 0 1 %g %g V%g A%g %g 0 0 1 %g %g Z ",
                     x + r, y, x + w - r, r, r, x + w, y + r, y + h - r, r, r, x + w - r, y + h, x + r, r, r, x, y + h - r, y + r, r, r, x + r, y);
            return std::wstring(b);
        };
        std::wstring d[I_COUNT];
        d[I_CHECK] = L"M5 12.5 L10 17.5 L19 7";
        d[I_X] = L"M6.5 6.5 L17.5 17.5 M17.5 6.5 L6.5 17.5";
        d[I_MIN] = L"M6 12 H18";
        d[I_MAX] = rrect(6, 6, 12, 12, 1.5f);
        d[I_RESTORE] = rrect(5.5f, 8.5f, 10, 10, 1.5f) + L"M8.5 5.5 H16.5 A2 2 0 0 1 18.5 7.5 V15.5";
        d[I_EYE] = L"M2.5 12 C5.5 6.5 18.5 6.5 21.5 12 C18.5 17.5 5.5 17.5 2.5 12 Z " + circ(12, 12, 3);
        d[I_EYEOFF] = d[I_EYE] + L"M4 4 L20 20";
        d[I_LOCK] = rrect(5, 11, 14, 10, 2) + L"M8 11 V7.5 A4 4 0 0 1 16 7.5 V11";
        d[I_HASH] = L"M10 4 L8 20 M16 4 L14 20 M4.5 9 H20 M4 15 H19.5";
        d[I_COPY] = rrect(8.5f, 8.5f, 11.5f, 11.5f, 2) + L"M15.5 8.5 V6 A2 2 0 0 0 13.5 4 H6 A2 2 0 0 0 4 6 V13.5 A2 2 0 0 0 6 15.5 H8.5";
        d[I_DOWNLOAD] = L"M12 4 V15 M7 10.5 L12 15.5 L17 10.5 M4.5 19.5 H19.5";
        d[I_FILE] = L"M14 3 H7 A2 2 0 0 0 5 5 V19 A2 2 0 0 0 7 21 H17 A2 2 0 0 0 19 19 V8 Z M14 3 V8 H19 M9 13 H15 M9 17 H13";
        d[I_TRASH] = L"M4 7 H20 M9.5 7 V4.5 H14.5 V7 M6.5 7 L7.4 19.2 A2 2 0 0 0 9.4 21 H14.6 A2 2 0 0 0 16.6 19.2 L17.5 7 M10 11 V17 M14 11 V17";
        d[I_PAUSE] = L"M9 5.5 V18.5 M15 5.5 V18.5";
        d[I_PLAY] = L"M7.5 5.2 L18.5 12 L7.5 18.8 Z"; iconFill[I_PLAY] = true;
        d[I_STOP] = rrect(6.5f, 6.5f, 11, 11, 2); iconFill[I_STOP] = true;
        d[I_CHEVRON] = L"M6.5 9.5 L12 15 L17.5 9.5";
        d[I_FLASK] = L"M9 3 H15 M10 3 V9.5 L4.6 18.6 A1.6 1.6 0 0 0 6 21 H18 A1.6 1.6 0 0 0 19.4 18.6 L14 9.5 V3 M7.2 15 H16.8";
        d[I_ALERT] = L"M10.3 4.2 A2 2 0 0 1 13.7 4.2 L21.2 17.5 A2 2 0 0 1 19.5 20.5 H4.5 A2 2 0 0 1 2.8 17.5 Z M12 9.5 V13.5 M12 17 V17.01";
        d[I_CALENDAR] = rrect(4, 5.5f, 16, 15, 2) + L"M4 10.5 H20 M8.5 3.5 V7 M15.5 3.5 V7";
        d[I_FILTER] = L"M4 5 H20 L14 12.5 V19 L10 17 V12.5 Z";
        d[I_CLOCK] = circ(12, 12, 9) + L"M12 7.5 V12 L15 14";
        d[I_ZAP] = L"M13 2.5 L4.5 13.5 H12 L11 21.5 L19.5 10.5 H12 Z";
        d[I_TIMER] = circ(12, 13.5f, 7.5f) + L"M12 13.5 L15 10.5 M10 3 H14";
        d[I_BAN] = circ(12, 12, 9) + L"M5.7 5.7 L18.3 18.3";
        d[I_ACTIVITY] = L"M3 12 H7 L10 4.5 L14 19.5 L17 12 H21";
        d[I_USER] = circ(12, 8, 4) + L"M4.5 20.5 A7.5 7.5 0 0 1 19.5 20.5";
        d[I_INFO] = circ(12, 12, 9) + L"M12 11 V16.5 M12 7.8 V7.81";
        d[I_LIST] = L"M9 6 H20 M9 12 H20 M9 18 H20 M4.5 6 V6.01 M4.5 12 V12.01 M4.5 18 V18.01";
        d[I_SEARCH] = circ(11, 11, 7) + L"M16 16 L20.5 20.5";
        d[I_SHIELD] = L"M12 3 L19.5 6 V11.5 C19.5 16 16.3 19.6 12 21 C7.7 19.6 4.5 16 4.5 11.5 V6 Z";
        d[I_SLIDERS] = L"M4 7 H13 M17 7 H20 M4 17 H7 M11 17 H20 " + circ(15, 7, 2) + circ(9, 17, 2);
        for (int i = 0; i < I_COUNT; ++i) icons[i] = ParsePath(d[i]);
    }
    ComPtr<ID2D1PathGeometry> ParsePath(const std::wstring& p) {
        ComPtr<ID2D1PathGeometry> g; fac->CreatePathGeometry(g.GetAddressOf());
        ComPtr<ID2D1GeometrySink> s; g->Open(s.GetAddressOf());
        size_t i = 0; wchar_t cmd = 0; float cx = 0, cy = 0, sx = 0, sy = 0; bool open = false;
        auto num = [&]() -> float {
            while (i < p.size() && (p[i] == L' ' || p[i] == L',')) ++i;
            const wchar_t* st = p.c_str() + i; wchar_t* e = nullptr; float v = wcstof(st, &e); i += e - st; return v;
        };
        auto isNumStart = [&]() { size_t j = i; while (j < p.size() && (p[j] == L' ' || p[j] == L',')) ++j;
                                  return j < p.size() && (iswdigit(p[j]) || p[j] == L'-' || p[j] == L'.'); };
        auto endFig = [&](bool closed) { if (open) { s->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN); open = false; } };
        while (i < p.size()) {
            while (i < p.size() && p[i] == L' ') ++i;
            if (i >= p.size()) break;
            if (iswalpha(p[i])) cmd = p[i++];
            else if (!isNumStart()) { ++i; continue; }
            bool rel = iswlower(cmd) != 0; wchar_t C = towupper(cmd);
            if (C == L'Z') { endFig(true); cx = sx; cy = sy; continue; }
            if (C == L'M') {
                float x = num(), y = num(); if (rel) { x += cx; y += cy; }
                endFig(false);
                s->BeginFigure({ x, y }, D2D1_FIGURE_BEGIN_HOLLOW); open = true;
                cx = sx = x; cy = sy = y; cmd = rel ? L'l' : L'L';
            } else if (C == L'L') { float x = num(), y = num(); if (rel) { x += cx; y += cy; } s->AddLine({ x, y }); cx = x; cy = y; }
            else if (C == L'H') { float x = num(); if (rel) x += cx; s->AddLine({ x, cy }); cx = x; }
            else if (C == L'V') { float y = num(); if (rel) y += cy; s->AddLine({ cx, y }); cy = y; }
            else if (C == L'C') {
                float x1 = num(), y1 = num(), x2 = num(), y2 = num(), x = num(), y = num();
                if (rel) { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy; }
                s->AddBezier(D2D1::BezierSegment({ x1, y1 }, { x2, y2 }, { x, y })); cx = x; cy = y;
            } else if (C == L'A') {
                float rx = num(), ry = num(), rot = num(), large = num(), sweep = num(), x = num(), y = num();
                if (rel) { x += cx; y += cy; }
                s->AddArc(D2D1::ArcSegment({ x, y }, { rx, ry }, rot, sweep != 0 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                           large != 0 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                cx = x; cy = y;
            } else ++i;
        }
        endFig(false);
        s->Close();
        return g;
    }
    void DrawIcon(Icon ic, float cx, float cy, float size, Col c, float stroke = 1.7f) {
        float sc = size / 24.f;
        PushXf(D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(cx - size / 2, cy - size / 2));
        if (iconFill[ic]) rt->FillGeometry(icons[ic].Get(), B(c));
        rt->DrawGeometry(icons[ic].Get(), B(c), stroke / sc, round.Get());
        PopXf();
    }
    void DrawCheckProgress(float cx, float cy, float size, Col c, float t, float stroke = 2.2f) {
        t = Clamp01(t); if (t <= 0) return;
        float sc = size / 24.f;
        D2D1_POINT_2F p[3] = { { 5, 12.5f }, { 10, 17.5f }, { 19, 7 } };
        float l1 = hypotf(5, 5), l2 = hypotf(9, 10.5f), L = (l1 + l2) * t;
        auto tp = [&](D2D1_POINT_2F a) { return D2D1::Point2F(cx - size / 2 + a.x * sc, cy - size / 2 + a.y * sc); };
        if (L <= l1) {
            float k = L / l1; Line(tp(p[0]).x, tp(p[0]).y, Lerp(tp(p[0]).x, tp(p[1]).x, k), Lerp(tp(p[0]).y, tp(p[1]).y, k), c, stroke);
        } else {
            float k = (L - l1) / l2;
            Line(tp(p[0]).x, tp(p[0]).y, tp(p[1]).x, tp(p[1]).y, c, stroke);
            Line(tp(p[1]).x, tp(p[1]).y, Lerp(tp(p[1]).x, tp(p[2]).x, k), Lerp(tp(p[1]).y, tp(p[2]).y, k), c, stroke);
        }
    }

    ComPtr<IWICBitmapSource> DecodeImage(const void* data, size_t size, bool duotone = false) {
        ComPtr<IWICStream> st; ComPtr<IWICBitmapDecoder> dec; ComPtr<IWICBitmapFrameDecode> fr; ComPtr<IWICFormatConverter> cv;
        if (FAILED(wic->CreateStream(st.GetAddressOf()))) return nullptr;
        if (FAILED(st->InitializeFromMemory((BYTE*)data, (DWORD)size))) return nullptr;
        if (FAILED(wic->CreateDecoderFromStream(st.Get(), nullptr, WICDecodeMetadataCacheOnLoad, dec.GetAddressOf()))) return nullptr;
        if (FAILED(dec->GetFrame(0, fr.GetAddressOf()))) return nullptr;
        if (FAILED(wic->CreateFormatConverter(cv.GetAddressOf()))) return nullptr;
        if (FAILED(cv->Initialize(fr.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeMedianCut))) return nullptr;
        ComPtr<IWICBitmap> bmp;
        if (FAILED(wic->CreateBitmapFromSource(cv.Get(), WICBitmapCacheOnLoad, bmp.GetAddressOf()))) return nullptr;
        if (duotone) {
            UINT w, h; bmp->GetSize(&w, &h);
            WICRect rc{ 0, 0, (INT)w, (INT)h };
            ComPtr<IWICBitmapLock> lk;
            if (SUCCEEDED(bmp->Lock(&rc, WICBitmapLockRead | WICBitmapLockWrite, lk.GetAddressOf()))) {
                UINT stride, sz; BYTE* d; lk->GetStride(&stride); lk->GetDataPointer(&sz, &d);
                for (UINT y = 0; y < h; ++y) for (UINT x = 0; x < w; ++x) {
                    BYTE* p = d + y * stride + x * 4;
                    float a = p[3] / 255.f; if (a <= 0) continue;
                    float l = (0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2]) / 255.f / a;
                    l = Clamp01((l - 0.5f) * 1.35f + 0.5f);
                    p[0] = (BYTE)(Lerp(13, 223, l) * a); p[1] = (BYTE)(Lerp(13, 232, l) * a); p[2] = (BYTE)(Lerp(12, 236, l) * a);
                }
            }
        }
        ComPtr<IWICBitmapSource> src; bmp.As(&src);
        return src;
    }
};
