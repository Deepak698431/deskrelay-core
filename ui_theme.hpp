#ifndef DESKRELAY_UI_THEME_HPP
#define DESKRELAY_UI_THEME_HPP

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>
#include <dwmapi.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#endif

namespace deskrelay_ui {

// ==============================================================================
// COLOR PALETTE (DARK SLATE + CYAN FLUENT IDENTITY)
// ==============================================================================
inline Gdiplus::Color BgCanvas()        { return Gdiplus::Color(255, 0x0D, 0x11, 0x17); } // #0D1117
inline Gdiplus::Color BgSidebar()       { return Gdiplus::Color(255, 0x11, 0x16, 0x22); } // #111622
inline Gdiplus::Color BgCard()          { return Gdiplus::Color(255, 0x15, 0x1B, 0x28); } // #151B28
inline Gdiplus::Color BgCardHover()     { return Gdiplus::Color(255, 0x1C, 0x24, 0x36); } // #1C2436
inline Gdiplus::Color BgInput()         { return Gdiplus::Color(255, 0x0B, 0x0F, 0x19); } // #0B0F19
inline Gdiplus::Color BgNavActive()     { return Gdiplus::Color(255, 0x16, 0x23, 0x33); }
inline Gdiplus::Color BgNavHover()      { return Gdiplus::Color(255, 0x16, 0x1E, 0x2D); }

inline Gdiplus::Color BorderSubtle()    { return Gdiplus::Color(255, 0x24, 0x30, 0x44); } // #243044
inline Gdiplus::Color BorderFocus()     { return Gdiplus::Color(255, 0x06, 0xB6, 0xD4); } // #06B6D4

inline Gdiplus::Color AccentPrimary()   { return Gdiplus::Color(255, 0x06, 0xB6, 0xD4); } // #06B6D4
inline Gdiplus::Color AccentHover()     { return Gdiplus::Color(255, 0x22, 0xD3, 0xEE); } // #22D3EE
inline Gdiplus::Color AccentPressed()   { return Gdiplus::Color(255, 0x08, 0x91, 0xB2); } // #0891B2
inline Gdiplus::Color AccentTextDark()  { return Gdiplus::Color(255, 0x04, 0x13, 0x1A); } // #04131A

inline Gdiplus::Color BtnSecFill()      { return Gdiplus::Color(255, 0x1E, 0x29, 0x3B); } // #1E293B
inline Gdiplus::Color BtnSecHover()     { return Gdiplus::Color(255, 0x28, 0x35, 0x48); } // #283548
inline Gdiplus::Color BtnSecPressed()   { return Gdiplus::Color(255, 0x18, 0x22, 0x32); }
inline Gdiplus::Color BtnSecBorder()    { return Gdiplus::Color(255, 0x33, 0x41, 0x55); } // #334155
inline Gdiplus::Color BtnSecText()      { return Gdiplus::Color(255, 0xE2, 0xE8, 0xF0); } // #E2E8F0

inline Gdiplus::Color BtnDangerFill()   { return Gdiplus::Color(255, 0x2A, 0x15, 0x1B); } // #2A151B
inline Gdiplus::Color BtnDangerHover()  { return Gdiplus::Color(255, 0x3B, 0x1A, 0x22); }
inline Gdiplus::Color BtnDangerBorder() { return Gdiplus::Color(255, 0xEF, 0x44, 0x44); } // #EF4444
inline Gdiplus::Color BtnDangerText()   { return Gdiplus::Color(255, 0xFC, 0xA5, 0xA5); }

inline Gdiplus::Color TextPrimary()     { return Gdiplus::Color(255, 0xF8, 0xFA, 0xFC); } // #F8FAFC
inline Gdiplus::Color TextSecondary()   { return Gdiplus::Color(255, 0x94, 0xA3, 0xB8); } // #94A3B8
inline Gdiplus::Color TextMuted()       { return Gdiplus::Color(255, 0x64, 0x74, 0x8B); } // #64748B

inline Gdiplus::Color StatusEmerald()   { return Gdiplus::Color(255, 0x10, 0xB9, 0x81); } // #10B981
inline Gdiplus::Color StatusAmber()     { return Gdiplus::Color(255, 0xF5, 0x9E, 0x0B); } // #F59E0B
inline Gdiplus::Color StatusRose()      { return Gdiplus::Color(255, 0xF4, 0x3F, 0x5E); } // #F43F5E

inline COLORREF InputBgColorRef()       { return RGB(0x0B, 0x0F, 0x19); }
inline COLORREF InputTextColorRef()     { return RGB(0xF8, 0xFA, 0xFC); }

// ==============================================================================
// GDI+ LIFECYCLE GUARD (SHARED BY PRO & CORE BUILDS)
// ==============================================================================
class UiGdiplusGuard {
public:
    UiGdiplusGuard() {
        Gdiplus::GdiplusStartupInput input;
        ok_ = (Gdiplus::GdiplusStartup(&token_, &input, nullptr) == Gdiplus::Ok);
    }
    ~UiGdiplusGuard() {
        if (ok_) {
            Gdiplus::GdiplusShutdown(token_);
        }
    }
    UiGdiplusGuard(const UiGdiplusGuard&) = delete;
    UiGdiplusGuard& operator=(const UiGdiplusGuard&) = delete;
    bool ok() const { return ok_; }

private:
    ULONG_PTR token_ = 0;
    bool ok_ = false;
};

// ==============================================================================
// WINDOWS 11 DWM DARK TITLEBAR & ROUNDED CORNERS
// ==============================================================================
inline void ApplyDarkDwmChrome(HWND hwnd) {
    if (!hwnd) {
        return;
    }
    BOOL dark_mode = TRUE;
    DwmSetWindowAttribute(hwnd, static_cast<DWORD>(20), &dark_mode, sizeof(dark_mode));

    COLORREF caption_color = RGB(0x0D, 0x11, 0x17);
    DwmSetWindowAttribute(hwnd, static_cast<DWORD>(35), &caption_color, sizeof(caption_color));

    COLORREF text_color = RGB(0xF8, 0xFA, 0xFC);
    DwmSetWindowAttribute(hwnd, static_cast<DWORD>(36), &text_color, sizeof(text_color));

    DWORD corner_pref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, static_cast<DWORD>(33), &corner_pref, sizeof(corner_pref));
}

// ==============================================================================
// FONT FALLBACK HELPERS
// ==============================================================================
inline std::wstring ResolveFontFamilyName(const wchar_t* preferred,
                                          const wchar_t* secondary,
                                          const wchar_t* fallback) {
    auto exists = [](const wchar_t* name) -> bool {
        if (!name || name[0] == L'\0') {
            return false;
        }
        Gdiplus::FontFamily fam(name);
        return fam.GetLastStatus() == Gdiplus::Ok;
    };
    if (exists(preferred)) {
        return preferred;
    }
    if (secondary && exists(secondary)) {
        return secondary;
    }
    return fallback;
}

// ==============================================================================
// UI BUTTON & VECTOR ICON TYPES
// ==============================================================================
enum class ButtonStyle {
    Primary,
    Secondary,
    Danger,
    NavPill,
    TextLink
};

enum class IconType {
    None,
    Qr,
    Smartphone,
    Globe,
    Shield,
    Key,
    Copy,
    Refresh,
    Folder,
    Pause,
    Play,
    ArrowRight,
    ExternalLink
};

struct UiButton {
    int id = 0;
    Gdiplus::RectF rect{};
    std::wstring label;
    std::wstring badge;
    ButtonStyle style = ButtonStyle::Secondary;
    IconType icon = IconType::None;
    bool enabled = true;
    bool visible = true;
    bool active = false;
};

// ==============================================================================
// ROUNDED RECTANGLE & CARD PRIMITIVES
// ==============================================================================
inline void AddRoundedRectPath(Gdiplus::GraphicsPath& path,
                               const Gdiplus::RectF& rect,
                               float radius) {
    const float max_r = (std::min)(rect.Width, rect.Height) * 0.5f;
    const float r = (radius < 0.0f) ? 0.0f : ((radius > max_r) ? max_r : radius);
    if (r <= 0.01f) {
        path.AddRectangle(rect);
        path.CloseFigure();
        return;
    }
    const float d = r * 2.0f;
    path.AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rect.X + rect.Width - d, rect.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rect.X + rect.Width - d, rect.Y + rect.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(rect.X, rect.Y + rect.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void FillRoundedRect(Gdiplus::Graphics& g,
                            const Gdiplus::RectF& rect,
                            float radius,
                            const Gdiplus::Color& fill) {
    Gdiplus::GraphicsPath path;
    AddRoundedRectPath(path, rect, radius);
    Gdiplus::SolidBrush brush(fill);
    g.FillPath(&brush, &path);
}

inline void StrokeRoundedRect(Gdiplus::Graphics& g,
                              const Gdiplus::RectF& rect,
                              float radius,
                              const Gdiplus::Color& stroke,
                              float width = 1.0f) {
    Gdiplus::GraphicsPath path;
    AddRoundedRectPath(path, rect, radius);
    Gdiplus::Pen pen(stroke, width);
    pen.SetAlignment(Gdiplus::PenAlignmentInset);
    g.DrawPath(&pen, &path);
}

inline void DrawCard(Gdiplus::Graphics& g,
                     const Gdiplus::RectF& rect,
                     float radius,
                     const Gdiplus::Color& fill,
                     const Gdiplus::Color& border,
                     float border_width = 1.0f) {
    FillRoundedRect(g, rect, radius, fill);
    StrokeRoundedRect(g, rect, radius, border, border_width);
}

// ==============================================================================
// PROGRAMMATIC VECTOR ICONS (STROKED PATHS, ZERO EMOJI DEPENDENCY)
// ==============================================================================
inline void DrawVectorIcon(Gdiplus::Graphics& g,
                           IconType icon,
                           const Gdiplus::RectF& box,
                           const Gdiplus::Color& color,
                           float stroke_w = 1.5f) {
    if (icon == IconType::None) {
        return;
    }
    const float x = box.X;
    const float y = box.Y;
    const float w = box.Width;
    const float h = box.Height;

    Gdiplus::Pen pen(color, stroke_w);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush brush(color);

    switch (icon) {
        case IconType::Qr: {
            const float b = w * 0.36f;
            Gdiplus::GraphicsPath p1, p2, p3;
            AddRoundedRectPath(p1, { x + w * 0.08f, y + h * 0.08f, b, b }, w * 0.06f);
            AddRoundedRectPath(p2, { x + w * 0.56f, y + h * 0.08f, b, b }, w * 0.06f);
            AddRoundedRectPath(p3, { x + w * 0.08f, y + h * 0.56f, b, b }, w * 0.06f);
            g.DrawPath(&pen, &p1);
            g.DrawPath(&pen, &p2);
            g.DrawPath(&pen, &p3);
            g.FillRectangle(&brush, x + w * 0.58f, y + h * 0.58f, w * 0.14f, h * 0.14f);
            g.FillRectangle(&brush, x + w * 0.78f, y + h * 0.58f, w * 0.12f, h * 0.14f);
            g.FillRectangle(&brush, x + w * 0.58f, y + h * 0.78f, w * 0.14f, h * 0.12f);
            g.FillRectangle(&brush, x + w * 0.78f, y + h * 0.78f, w * 0.12f, h * 0.12f);
            break;
        }
        case IconType::Smartphone: {
            Gdiplus::GraphicsPath body;
            AddRoundedRectPath(body, { x + w * 0.22f, y + h * 0.06f, w * 0.56f, h * 0.88f }, w * 0.12f);
            g.DrawPath(&pen, &body);
            g.DrawLine(&pen, x + w * 0.42f, y + h * 0.80f, x + w * 0.58f, y + h * 0.80f);
            break;
        }
        case IconType::Globe: {
            g.DrawEllipse(&pen, x + w * 0.08f, y + h * 0.08f, w * 0.84f, h * 0.84f);
            g.DrawEllipse(&pen, x + w * 0.30f, y + h * 0.08f, w * 0.40f, h * 0.84f);
            g.DrawLine(&pen, x + w * 0.10f, y + h * 0.50f, x + w * 0.90f, y + h * 0.50f);
            break;
        }
        case IconType::Shield: {
            Gdiplus::PointF pts[5] = {
                { x + w * 0.50f, y + h * 0.07f },
                { x + w * 0.86f, y + h * 0.22f },
                { x + w * 0.80f, y + h * 0.62f },
                { x + w * 0.50f, y + h * 0.93f },
                { x + w * 0.20f, y + h * 0.62f }
            };
            Gdiplus::PointF shield[6] = {
                pts[0], pts[1], pts[2], pts[3], pts[4], { x + w * 0.14f, y + h * 0.22f }
            };
            g.DrawPolygon(&pen, shield, 6);
            g.DrawLine(&pen, x + w * 0.36f, y + h * 0.52f, x + w * 0.47f, y + h * 0.63f);
            g.DrawLine(&pen, x + w * 0.47f, y + h * 0.63f, x + w * 0.67f, y + h * 0.40f);
            break;
        }
        case IconType::Key: {
            g.DrawEllipse(&pen, x + w * 0.08f, y + h * 0.26f, w * 0.42f, h * 0.42f);
            g.DrawLine(&pen, x + w * 0.48f, y + h * 0.47f, x + w * 0.92f, y + h * 0.47f);
            g.DrawLine(&pen, x + w * 0.76f, y + h * 0.47f, x + w * 0.76f, y + h * 0.66f);
            g.DrawLine(&pen, x + w * 0.90f, y + h * 0.47f, x + w * 0.90f, y + h * 0.62f);
            break;
        }
        case IconType::Copy: {
            Gdiplus::GraphicsPath back, front;
            AddRoundedRectPath(back, { x + w * 0.12f, y + h * 0.10f, w * 0.54f, h * 0.60f }, w * 0.09f);
            AddRoundedRectPath(front, { x + w * 0.34f, y + h * 0.30f, w * 0.54f, h * 0.60f }, w * 0.09f);
            g.DrawPath(&pen, &back);
            g.DrawPath(&pen, &front);
            break;
        }
        case IconType::Refresh: {
            g.DrawArc(&pen, x + w * 0.14f, y + h * 0.14f, w * 0.72f, h * 0.72f, -30.0f, 300.0f);
            g.DrawLine(&pen, x + w * 0.72f, y + h * 0.14f, x + w * 0.86f, y + h * 0.32f);
            g.DrawLine(&pen, x + w * 0.86f, y + h * 0.32f, x + w * 0.65f, y + h * 0.34f);
            break;
        }
        case IconType::Folder: {
            Gdiplus::PointF pts[6] = {
                { x + w * 0.08f, y + h * 0.24f },
                { x + w * 0.38f, y + h * 0.24f },
                { x + w * 0.48f, y + h * 0.36f },
                { x + w * 0.92f, y + h * 0.36f },
                { x + w * 0.92f, y + h * 0.84f },
                { x + w * 0.08f, y + h * 0.84f }
            };
            g.DrawPolygon(&pen, pts, 6);
            break;
        }
        case IconType::Pause: {
            g.DrawLine(&pen, x + w * 0.34f, y + h * 0.20f, x + w * 0.34f, y + h * 0.80f);
            g.DrawLine(&pen, x + w * 0.66f, y + h * 0.20f, x + w * 0.66f, y + h * 0.80f);
            break;
        }
        case IconType::Play: {
            Gdiplus::PointF tri[3] = {
                { x + w * 0.26f, y + h * 0.18f },
                { x + w * 0.82f, y + h * 0.50f },
                { x + w * 0.26f, y + h * 0.82f }
            };
            g.DrawPolygon(&pen, tri, 3);
            break;
        }
        case IconType::ArrowRight: {
            g.DrawLine(&pen, x + w * 0.16f, y + h * 0.50f, x + w * 0.84f, y + h * 0.50f);
            g.DrawLine(&pen, x + w * 0.56f, y + h * 0.24f, x + w * 0.84f, y + h * 0.50f);
            g.DrawLine(&pen, x + w * 0.56f, y + h * 0.76f, x + w * 0.84f, y + h * 0.50f);
            break;
        }
        case IconType::ExternalLink: {
            g.DrawLine(&pen, x + w * 0.24f, y + h * 0.76f, x + w * 0.80f, y + h * 0.20f);
            g.DrawLine(&pen, x + w * 0.44f, y + h * 0.20f, x + w * 0.80f, y + h * 0.20f);
            g.DrawLine(&pen, x + w * 0.80f, y + h * 0.20f, x + w * 0.80f, y + h * 0.56f);
            break;
        }
        case IconType::None:
        default:
            break;
    }
}

// ==============================================================================
// PILL BADGE & CUSTOM BUTTON DRAWING
// ==============================================================================
inline float MeasureTextWidth(Gdiplus::Graphics& g,
                              const std::wstring& text,
                              const Gdiplus::Font& font) {
    Gdiplus::RectF bounds{};
    Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsMeasureTrailingSpaces | Gdiplus::StringFormatFlagsNoWrap);
    g.MeasureString(text.c_str(), static_cast<INT>(text.size()), &font, Gdiplus::PointF(0, 0), &fmt, &bounds);
    return bounds.Width + 2.0f;
}

inline Gdiplus::RectF DrawPillBadge(Gdiplus::Graphics& g,
                                    float x,
                                    float y,
                                    float height,
                                    const std::wstring& text,
                                    const Gdiplus::Font& font,
                                    const Gdiplus::Color& fill,
                                    const Gdiplus::Color& border,
                                    const Gdiplus::Color& fg,
                                    float pad_x) {
    const float tw = MeasureTextWidth(g, text, font);
    const float width = tw + pad_x * 2.0f;
    const Gdiplus::RectF pill(x, y, width, height);
    DrawCard(g, pill, height * 0.5f, fill, border, 1.0f);

    Gdiplus::SolidBrush tb(fg);
    Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
    fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, pill, &fmt, &tb);
    return pill;
}

inline void DrawCustomButton(Gdiplus::Graphics& g,
                             const UiButton& btn,
                             const Gdiplus::Font& font,
                             float scale,
                             bool hovered,
                             bool pressed) {
    if (!btn.visible) {
        return;
    }

    if (btn.style == ButtonStyle::TextLink) {
        const Gdiplus::Color fg = !btn.enabled
            ? TextMuted()
            : (pressed ? AccentPressed() : (hovered ? AccentHover() : AccentPrimary()));
        const float icon_sz = 12.0f * scale;
        const float gap = 5.0f * scale;
        const float tw = MeasureTextWidth(g, btn.label, font);
        const bool has_icon = (btn.icon != IconType::None);
        const float content_w = tw + (has_icon ? (icon_sz + gap) : 0.0f);
        const float start_x = btn.rect.X + btn.rect.Width - content_w;

        Gdiplus::SolidBrush tb(fg);
        Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
        fmt.SetAlignment(Gdiplus::StringAlignmentNear);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        Gdiplus::RectF tr(start_x, btn.rect.Y, tw + 4.0f * scale, btn.rect.Height);
        g.DrawString(btn.label.c_str(), static_cast<INT>(btn.label.size()), &font, tr, &fmt, &tb);
        if (has_icon) {
            Gdiplus::RectF ibox(start_x + tw + gap, btn.rect.Y + (btn.rect.Height - icon_sz) * 0.5f, icon_sz, icon_sz);
            DrawVectorIcon(g, btn.icon, ibox, fg, 1.4f * scale);
        }
        return;
    }

    if (btn.style == ButtonStyle::NavPill) {
        const float r = 8.0f * scale;
        if (btn.active) {
            FillRoundedRect(g, btn.rect, r, BgNavActive());
            StrokeRoundedRect(g, btn.rect, r, Gdiplus::Color(90, 0x06, 0xB6, 0xD4), 1.0f);
            // Left 3px cyan accent bar
            const Gdiplus::RectF bar(
                btn.rect.X + 4.0f * scale,
                btn.rect.Y + 9.0f * scale,
                3.0f * scale,
                btn.rect.Height - 18.0f * scale);
            FillRoundedRect(g, bar, 1.5f * scale, AccentPrimary());
        } else if (hovered) {
            FillRoundedRect(g, btn.rect, r, BgNavHover());
        }

        const Gdiplus::Color fg = btn.active
            ? TextPrimary()
            : (hovered ? BtnSecText() : TextSecondary());
        const Gdiplus::Color ic = btn.active ? AccentPrimary() : fg;

        const float icon_sz = 15.0f * scale;
        float text_x = btn.rect.X + 14.0f * scale;
        if (btn.icon != IconType::None) {
            const Gdiplus::RectF ibox(
                btn.rect.X + 13.0f * scale,
                btn.rect.Y + (btn.rect.Height - icon_sz) * 0.5f,
                icon_sz,
                icon_sz);
            DrawVectorIcon(g, btn.icon, ibox, ic, 1.45f * scale);
            text_x = ibox.X + icon_sz + 9.0f * scale;
        }
        float right_pad = 8.0f * scale;
        if (!btn.badge.empty()) {
            Gdiplus::FontFamily bff(L"Segoe UI");
            Gdiplus::Font bfont(&bff, 8.5f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            const float bw = MeasureTextWidth(g, btn.badge, bfont) + 10.0f * scale;
            const float bh = 16.0f * scale;
            const float bx = btn.rect.X + btn.rect.Width - bw - 7.0f * scale;
            const float by = btn.rect.Y + (btn.rect.Height - bh) * 0.5f;
            DrawPillBadge(
                g, bx, by, bh, btn.badge, bfont,
                Gdiplus::Color(42, 0x06, 0xB6, 0xD4), Gdiplus::Color(115, 0x06, 0xB6, 0xD4),
                AccentHover(), 5.0f * scale);
            right_pad = bw + 12.0f * scale;
        }
        Gdiplus::RectF tr(
            text_x,
            btn.rect.Y,
            (btn.rect.X + btn.rect.Width) - text_x - right_pad,
            btn.rect.Height);
        Gdiplus::SolidBrush tb(fg);
        Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
        fmt.SetAlignment(Gdiplus::StringAlignmentNear);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        g.DrawString(btn.label.c_str(), static_cast<INT>(btn.label.size()), &font, tr, &fmt, &tb);
        return;
    }

    Gdiplus::Color fill = BtnSecFill();
    Gdiplus::Color border = BtnSecBorder();
    Gdiplus::Color fg = BtnSecText();

    if (btn.style == ButtonStyle::Primary) {
        if (!btn.enabled) {
            fill = Gdiplus::Color(255, 0x1A, 0x2B, 0x36);
            border = Gdiplus::Color(255, 0x24, 0x3B, 0x4A);
            fg = TextMuted();
        } else if (pressed) {
            fill = AccentPressed();
            border = AccentPressed();
            fg = AccentTextDark();
        } else if (hovered) {
            fill = AccentHover();
            border = AccentHover();
            fg = AccentTextDark();
        } else {
            fill = AccentPrimary();
            border = AccentPrimary();
            fg = AccentTextDark();
        }
    } else if (btn.style == ButtonStyle::Danger) {
        if (!btn.enabled) {
            fill = Gdiplus::Color(255, 0x19, 0x1B, 0x22);
            border = Gdiplus::Color(255, 0x2A, 0x2F, 0x3D);
            fg = TextMuted();
        } else if (pressed) {
            fill = Gdiplus::Color(255, 0x45, 0x18, 0x20);
            border = BtnDangerBorder();
            fg = Gdiplus::Color(255, 0xFE, 0xCA, 0xCA);
        } else if (hovered) {
            fill = BtnDangerHover();
            border = BtnDangerBorder();
            fg = BtnDangerText();
        } else {
            fill = BtnDangerFill();
            border = BtnDangerBorder();
            fg = BtnDangerBorder();
        }
    } else {
        // Secondary
        if (!btn.enabled) {
            fill = Gdiplus::Color(255, 0x15, 0x1B, 0x26);
            border = Gdiplus::Color(255, 0x21, 0x2A, 0x3A);
            fg = TextMuted();
        } else if (pressed) {
            fill = BtnSecPressed();
            border = AccentPrimary();
            fg = TextPrimary();
        } else if (hovered) {
            fill = BtnSecHover();
            border = Gdiplus::Color(255, 0x47, 0x55, 0x69);
            fg = TextPrimary();
        }
    }

    DrawCard(g, btn.rect, 8.0f * scale, fill, border, 1.0f);

    const float icon_sz = 14.0f * scale;
    const float gap = 7.0f * scale;
    const float tw = MeasureTextWidth(g, btn.label, font);
    const bool has_icon = (btn.icon != IconType::None);
    const bool trailing_arrow = (btn.icon == IconType::ArrowRight || btn.icon == IconType::ExternalLink);

    float content_w = tw + (has_icon ? (icon_sz + gap) : 0.0f);
    float start_x = btn.rect.X + (btn.rect.Width - content_w) * 0.5f;

    Gdiplus::SolidBrush tb(fg);
    Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
    fmt.SetAlignment(Gdiplus::StringAlignmentNear);
    fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    if (has_icon && !trailing_arrow) {
        Gdiplus::RectF ibox(start_x, btn.rect.Y + (btn.rect.Height - icon_sz) * 0.5f, icon_sz, icon_sz);
        DrawVectorIcon(g, btn.icon, ibox, fg, 1.45f * scale);
        Gdiplus::RectF tr(start_x + icon_sz + gap, btn.rect.Y, tw + 8.0f * scale, btn.rect.Height);
        g.DrawString(btn.label.c_str(), static_cast<INT>(btn.label.size()), &font, tr, &fmt, &tb);
    } else if (has_icon && trailing_arrow) {
        Gdiplus::RectF tr(start_x, btn.rect.Y, tw + 6.0f * scale, btn.rect.Height);
        g.DrawString(btn.label.c_str(), static_cast<INT>(btn.label.size()), &font, tr, &fmt, &tb);
        Gdiplus::RectF ibox(start_x + tw + gap, btn.rect.Y + (btn.rect.Height - icon_sz) * 0.5f, icon_sz, icon_sz);
        DrawVectorIcon(g, btn.icon, ibox, fg, 1.45f * scale);
    } else {
        Gdiplus::RectF tr(btn.rect.X, btn.rect.Y, btn.rect.Width, btn.rect.Height);
        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        g.DrawString(btn.label.c_str(), static_cast<INT>(btn.label.size()), &font, tr, &fmt, &tb);
    }
}

} // namespace deskrelay_ui

#endif // DESKRELAY_UI_THEME_HPP
