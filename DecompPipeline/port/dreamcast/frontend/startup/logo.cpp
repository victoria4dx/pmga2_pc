// Native adaptation of Nils Keller's path and keyframe animation (see README).
#include "logo.hpp"
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace dreamcast {
namespace {
using namespace Gdiplus;
struct Vertex { short x, y; };
struct Node { short x, y; BYTE type; };
#include "logo_geometry.inc"

float unit(float x) { return std::clamp(x, 0.f, 1.f); }
float mix(float a, float b, float t) { return a + (b - a) * t; }

// CSS evaluates the Bezier's Y at the requested X rather than at the same parameter.
float ease(float x, float x1, float y1, float x2, float y2) {
    if (x <= 0 || x >= 1) return unit(x);
    auto cubic = [](float t, float a, float b) {
        return 3*t*(1-t)*((1-t)*a+t*b) + t*t*t;
    };
    float lo = 0, hi = 1;
    for (int i = 0; i < 14; ++i) {
        float mid = (lo + hi) / 2;
        if (cubic(mid, x1, x2) < x) lo = mid; else hi = mid;
    }
    return cubic((lo + hi)/2, y1, y2);
}

template<size_t N> struct Route {
    const Vertex (&points)[N];
    std::array<float,N> lengths{};
    explicit Route(const Vertex (&vertices)[N]) : points(vertices) {
        for (size_t i = 1; i < N; ++i)
            lengths[i] = lengths[i-1] + std::hypot(float(points[i].x-points[i-1].x),
                                                   float(points[i].y-points[i-1].y));
    }
    PointF at(float fraction) const {
        float distance = unit(fraction) * lengths.back();
        size_t i = std::lower_bound(lengths.begin()+1,lengths.end(),distance)-lengths.begin();
        float t = (distance-lengths[i-1]) / (lengths[i]-lengths[i-1]);
        return {mix(points[i-1].x, points[i].x, t)/16, mix(points[i-1].y, points[i].y, t)/16};
    }
};

// Decode each distinct outline once. Only plain coordinates survive a host GDI+ shutdown.
template<auto& nodes>
void fill(Graphics& g, Brush& brush) {
    constexpr size_t count = std::size(nodes);
    struct Outline {
        std::array<PointF,count> points;
        std::array<BYTE,count> types;
        Outline() {
            for (size_t i = 0; i < count; ++i) {
                points[i] = {nodes[i].x/16.f, nodes[i].y/16.f};
                types[i] = nodes[i].type;
            }
        }
    };
    static const Outline shape;
    GraphicsPath path(shape.points.data(),shape.types.data(),int(count),FillModeWinding);
    g.FillPath(&brush,&path);
}

void dot(Graphics& g, PointF p, Color ink, float opacity) {
    RectF box(p.X-10,p.Y-10,20,20);
    GraphicsPath circle;
    circle.AddEllipse(box);
    PathGradientBrush brush(&circle);
    brush.SetCenterPoint(p);
    Color solid(BYTE(255*unit(opacity)),ink.GetR(),ink.GetG(),ink.GetB());
    Color stops[]{Color(0,ink.GetR(),ink.GetG(),ink.GetB()),solid,solid};
    float offsets[]{0,.82f,1};
    brush.SetInterpolationColors(stops,offsets,3);
    g.FillEllipse(&brush,box);
}

void bounce(Graphics& g, float t, Color ink) {
    if (t < .9f || t >= 5.4f) return;
    static const Route route(bounceRoute);
    constexpr float times[]{0,.174f,.286f,.377f,.454f,.531f,.587f,.643f,.692f,.741f,1};
    constexpr float distances[]{1,.771f,.663f,.57f,.496f,.431f,.376f,.331f,.292f,.257f,0};
    float u = unit((t-.9f)/4.5f);
    auto i = std::lower_bound(times+1,times+11,u)-times-1;
    float v = (u-times[i])/(times[i+1]-times[i]);
    if (i == 0) v = ease(v,.42f,0,1,1);
    else if (i == 9) v = ease(v,.49f,.9f,.65f,.35f);
    else v = ease(v,.2f,.6f,.86f,.5f);
    dot(g,route.at(mix(distances[i],distances[i+1],v)),ink,ease(u/.05f,.42f,0,1,1));
}

void drawSpiral(Graphics& g, float phase, Color ink, SolidBrush& paper) {
    if (phase < 0) return;
    static const Route masks(maskRoute);
    auto state = g.Save();
    g.TranslateTransform(176.5f,101.5f);
    SolidBrush brush(ink);
    fill<swirl>(g,brush);
    // As each mask reaches the first point it coincides with mask zero.
    for (int i = 0; i < 100; ++i) {
        if (i && phase >= i*.0104f) continue;
        float remaining = i ? 1-ease(phase/(i*.0104f),.81f,.27f,1,1) : 0;
        PointF p = masks.at((i+1)*.01f*remaining);
        g.FillEllipse(&paper,p.X-10,p.Y-10,20.f,20.f);
    }
    g.Restore(state);
}

void wordmark(Graphics& g, float t) {
    if (t <= .9f + 25/31.f) return;
    constexpr float offsets[]{0,32.5f,46,68.5f,89.25f,124.75f,146.5f,167.25f,184.75f};
    constexpr int delays[]{25,41,54,65,76,84,92,99,106};
    constexpr float keys[]{0,.25f,.5f,.8f,1}, tops[]{55,10,0,20,10}, scales[]{1.25f,1,1.25f,.7f,1};
    constexpr void (*letters[])(Graphics&,Brush&) = {
        fill<glyphD>,fill<glyphr>,fill<glyphe>,fill<glypha>,fill<glyphm>,
        fill<glyphc>,fill<glypha>,fill<glyphs>,fill<glypht>};
    auto strip = g.Save();
    g.SetClip(RectF(0,203.5f,480,55),CombineModeIntersect);
    SolidBrush black(Color::Black);
    for (int i = 0; i < 9; ++i) {
        float u = unit((t-.9f-delays[i]/31.f)/(.07f*(9-i)+.1f));
        if (!u) continue;
        auto k = std::lower_bound(keys+1,keys+5,u)-keys-1;
        float f = (u-keys[k])/(keys[k+1]-keys[k]);
        float top = mix(tops[k],tops[k+1],f), scale = mix(scales[k],scales[k+1],f);
        auto state = g.Save();
        g.TranslateTransform(240-851/8.f+offsets[i],203.5f+top+(55-top)*(1-scale)/2);
        g.ScaleTransform(1,scale);
        letters[i](g,black);
        if (i == 8) {
            g.TranslateTransform(15,33.5f);
            fill<glyphTM>(g,black);
        }
        g.Restore(state);
    }
    g.Restore(strip);
}
} // namespace

bool drawLogo(Gdiplus::Graphics& g, int x, int y, int w, int h, unsigned ms, LogoStyle style) {
    using namespace Gdiplus;
    double duration = (std::max)(1u,style.spiralDurationMs);
    double shift = duration - 1040;
    bool playing = ms < 11733 + shift;
    if (w <= 0 || h <= 0) return playing;
    auto state = g.Save();
    g.SetClip(Rect(x,y,w,h),CombineModeIntersect);
    SolidBrush paper(Color::White);
    // At the native aspect ratio the opaque picture covers the whole target.
    if (ms < 890 || 3LL*w != 4LL*h) {
        SolidBrush border(Color::Black);
        g.FillRectangle(&border,x,y,w,h);
    }
    float scale = (std::min)(w/480.f,h/360.f);
    g.TranslateTransform(x+(w-480*scale)/2,y+(h-360*scale)/2);
    g.ScaleTransform(scale,scale);
    g.SetClip(RectF(0,0,480,360),CombineModeIntersect);
    if (ms >= 890) {
        g.FillRectangle(&paper,0,0,480,360);
        if (ms < 11449 + shift) {
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            Color ink(0xff000000u | (style.color & 0xffffffu));
            float t = ms/1000.f, phase = float((double(ms)-5350)*1.04/duration);
            drawSpiral(g,phase,ink,paper);
            wordmark(g,t);
            bounce(g,t,ink);
            if (phase >= .04f && phase < 1.04f) {
                static const Route tip(spiralRoute);
                float remaining = 1-ease(phase-.04f,.81f,.27f,1,1);
                dot(g,tip.at(remaining),ink,remaining);
            }
            if (ms > 10600 + shift) {
                SolidBrush fade(Color(BYTE(255*unit(float((ms-10600-shift)/849))),255,255,255));
                g.FillRectangle(&fade,0,0,480,360);
            }
        }
    }
    g.Restore(state);
    return playing;
}
} // namespace dreamcast
