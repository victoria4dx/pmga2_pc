#pragma once

namespace Gdiplus { class Graphics; }

namespace dreamcast {
struct LogoStyle {
    unsigned color = 0xf25100;       // RGB for the spiral and moving dot
    unsigned spiralDurationMs = 1040;
};

// The host owns the clock and GDI+ session. An elapsed time can be rendered in any order.
bool drawLogo(Gdiplus::Graphics& target, int x, int y, int width, int height,
              unsigned elapsedMs, LogoStyle style = {});
}
