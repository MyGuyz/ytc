#include "motion.h"
#include <SDL.h>
#include <cstdlib>

namespace mo {

unsigned anim_until = 0;
unsigned frame = 0;
float slow = [] {
    const char* s = std::getenv("YTC_SLOW");
    float v = s ? (float)std::atof(s) : 1.f;
    return v >= 1 ? v : 1.f;
}();

unsigned now() { return SDL_GetTicks(); }

// y for x = t on a CSS cubic-bezier (Newton on x, as the browser does)
float bezier(float x1, float y1, float x2, float y2, float t) {
    t = clamp01(t);
    auto bx = [&](float s) { float i = 1 - s; return 3 * i * i * s * x1 + 3 * i * s * s * x2 + s * s * s; };
    auto by = [&](float s) { float i = 1 - s; return 3 * i * i * s * y1 + 3 * i * s * s * y2 + s * s * s; };
    auto dx = [&](float s) { float i = 1 - s; return 3 * i * i * x1 + 6 * i * s * (x2 - x1) + 3 * s * s * (1 - x2); };
    float s = t;
    for (int k = 0; k < 6; ++k) {
        float d = dx(s);
        if (std::abs(d) < 1e-5f) break;
        s = clamp01(s - (bx(s) - t) / d);
    }
    return by(s);
}

}  // namespace mo
