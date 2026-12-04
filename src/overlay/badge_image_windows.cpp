// SPDX-License-Identifier: GPL-2.0-or-later

#include "overlay/badge_image.hpp"

#include <windows.h>

// gdiplus.h needs objidl.h, which WIN32_LEAN_AND_MEAN leaves out, and min and max, which NOMINMAX
// removes
#include <objidl.h>

#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

namespace sentiment::overlay {

namespace {

// sizes at 1080p, in pixels
constexpr double kDotSize = 14;
constexpr double kPadding = 6;
constexpr double kGap = 8;
constexpr double kFontSize = 15;
constexpr double kNoticeHeight = 30;
constexpr double kNoticePadding = 12;
constexpr double kMargin = 16;

// colours as alpha, red, green, blue
const Gdiplus::Color kDotColor{255, 232, 56, 56};
const Gdiplus::Color kPausedDotColor{255, 200, 200, 204};
const Gdiplus::Color kDotOutline{170, 0, 0, 0};
const Gdiplus::Color kNoticeBackground{215, 24, 24, 28};
const Gdiplus::Color kFailureBackground{225, 112, 28, 28};
const Gdiplus::Color kNoticeText{255, 255, 255, 255};

// the pixels a size at 1080p takes at this scale
int scaled(double size, double scale)
{
    return static_cast<int>(std::lround(size * scale));
}

// the text as the UTF-16 GDI+ takes
std::wstring widen(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

// a rectangle with rounded ends
void add_pill(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& box)
{
    const float diameter = box.Height;
    path.AddArc(box.X, box.Y, diameter, diameter, 90, 180);
    path.AddArc(box.X + box.Width - diameter, box.Y, diameter, diameter, 270, 180);
    path.CloseFigure();
}

} // namespace

// measures the notice first, so the picture is exactly as big as what is drawn
BadgeImage render_badge(const Badge& badge, Corner corner, double scale)
{
    if (badge.dot == Dot::none && !badge.notice) {
        return {};
    }
    const Gdiplus::FontFamily family{L"Segoe UI"};
    const Gdiplus::Font font{&family, static_cast<Gdiplus::REAL>(kFontSize * scale), Gdiplus::FontStyleRegular,
                             Gdiplus::UnitPixel};
    const int dot_box = badge.dot == Dot::none ? 0 : scaled(kDotSize + 2 * kPadding, scale);
    const int gap = badge.dot != Dot::none && badge.notice ? scaled(kGap, scale) : 0;

    std::wstring text;
    int notice_width = 0;
    if (badge.notice) {
        text = widen(badge.notice->text);
        Gdiplus::Bitmap measuring{1, 1, PixelFormat32bppPARGB};
        Gdiplus::Graphics graphics{&measuring};
        Gdiplus::RectF bounds;
        graphics.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF{0, 0}, &bounds);
        notice_width = static_cast<int>(std::ceil(bounds.Width)) + 2 * scaled(kNoticePadding, scale);
    }

    BadgeImage image;
    image.width = dot_box + gap + notice_width;
    image.height = std::max(dot_box, badge.notice ? scaled(kNoticeHeight, scale) : 0);
    image.pixels.assign(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height), 0);

    // draws straight into the vector, in the premultiplied format the window wants
    Gdiplus::Bitmap bitmap{image.width, image.height, image.width * 4, PixelFormat32bppPARGB,
                           reinterpret_cast<BYTE*>(image.pixels.data())};
    Gdiplus::Graphics graphics{&bitmap};
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);

    // in a left corner the notice sits to the right of the dot, in a right corner to its left
    const bool dot_on_left = corner == Corner::top_left || corner == Corner::bottom_left;
    const int dot_x = dot_on_left ? 0 : image.width - dot_box;
    const int notice_x = dot_on_left ? dot_box + gap : 0;

    if (badge.dot != Dot::none && badge.dot_lit) {
        const float size = static_cast<float>(kDotSize * scale);
        const float x = static_cast<float>(dot_x) + (static_cast<float>(dot_box) - size) / 2;
        const float y = (static_cast<float>(image.height) - size) / 2;
        const Gdiplus::SolidBrush fill{badge.dot == Dot::paused ? kPausedDotColor : kDotColor};
        const Gdiplus::Pen outline{kDotOutline, static_cast<Gdiplus::REAL>(1.5 * scale)};
        graphics.FillEllipse(&fill, x, y, size, size);
        graphics.DrawEllipse(&outline, x, y, size, size);
    }
    if (badge.notice) {
        const float height = static_cast<float>(kNoticeHeight * scale);
        const Gdiplus::RectF box{static_cast<float>(notice_x), (static_cast<float>(image.height) - height) / 2,
                                 static_cast<float>(notice_width), height};
        Gdiplus::GraphicsPath pill;
        add_pill(pill, box);
        const Gdiplus::SolidBrush background{badge.notice->failure ? kFailureBackground : kNoticeBackground};
        graphics.FillPath(&background, &pill);
        Gdiplus::StringFormat format;
        format.SetAlignment(Gdiplus::StringAlignmentCenter);
        format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        const Gdiplus::SolidBrush brush{kNoticeText};
        graphics.DrawString(text.c_str(), -1, &font, box, &format, &brush);
    }
    graphics.Flush(Gdiplus::FlushIntentionSync);
    return image;
}

// proportional to the height above 1080
double badge_scale(int monitor_height)
{
    return std::max(1.0, monitor_height / 1080.0);
}

// measured from the edges the corner touches
ScreenRect badge_position(const ScreenRect& area, Corner corner, int width, int height, double scale)
{
    const int margin = scaled(kMargin, scale);
    const bool left = corner == Corner::top_left || corner == Corner::bottom_left;
    const bool top = corner == Corner::top_left || corner == Corner::top_right;
    return ScreenRect{
        left ? area.left + margin : area.left + area.width - margin - width,
        top ? area.top + margin : area.top + area.height - margin - height,
        width,
        height,
    };
}

// GDI+ must be started once before any of its objects exist
GdiplusSession::GdiplusSession()
{
    const Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
        throw std::runtime_error{"GDI+ can't start"};
    }
    token_ = token;
}

// every GDI+ object must be gone by now
GdiplusSession::~GdiplusSession()
{
    Gdiplus::GdiplusShutdown(static_cast<ULONG_PTR>(token_));
}

} // namespace sentiment::overlay
