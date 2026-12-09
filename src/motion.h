// Motion for YTC (Brick OS DESIGN §5.7): the OS's curves and times, and what the main loop needs to know to
// draw nothing while nothing moves.
#pragma once
#include <algorithm>
#include <climits>
#include <cmath>

namespace mo {

unsigned now();                  // ms (SDL_GetTicks)
extern unsigned anim_until;      // frames are wanted until this time
extern unsigned frame;           // rendered frames so far (an overlay drawn in the last frame is still open)
extern float slow;               // YTC_SLOW=4: every time x4, to look at a move

// Something moves for `ms` more: keep drawing until then (+ one frame).
inline void keep(unsigned ms) {
    unsigned t = now() + ms + 20;
    if ((int)(t - anim_until) > 0) anim_until = t;
}
inline bool animating() { return (int)(anim_until - now()) > 0; }
inline unsigned dur(unsigned ms) { return std::max(1u, (unsigned)(ms * slow)); }

inline float clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
// out-quart: the board's cubic-bezier(.2,.8,.2,1), the OS's one curve for focus, sheets, drawers
inline float out(float t) { t = 1 - clamp01(t); return 1 - t * t * t * t; }
inline float smooth(float t) { t = clamp01(t); return t * t * (3 - 2 * t); }
float bezier(float x1, float y1, float x2, float y2, float t);
// the page change's curve, cubic-bezier(0.4, 0, 0.2, 1) (§5.7 "Push a page")
inline float std_curve(float t) { return bezier(0.4f, 0, 0.2f, 1, t); }

// A value that eases to where it is set, from where it is now.
struct Tween {
    float from = 0, to = 0;
    unsigned t0 = 0, ms = 1;
    bool init = false;
    float value() const {
        if (!init) return to;
        float t = (float)(now() - t0) / (float)ms;
        return t >= 1 ? to : from + (to - from) * out(t);
    }
    void set(float target, unsigned d) {
        if (!init) { from = to = target; init = true; return; }
        if (target == to) return;
        from = value(); to = target; t0 = now(); ms = dur(d);
        keep(ms);
    }
    void snap(float v) { from = to = v; init = true; }
};

struct Box { float x = 0, y = 0, w = 0, h = 0; };

// A focus highlight that glides from where it was drawn last to where it belongs now (150 ms). A new list (ctx)
// or one not drawn in the last frame starts where it belongs.
struct Glide {
    Box from, last;
    unsigned t0 = 0, ms = 1, seen = 0;
    long ctx = LONG_MIN, key = LONG_MIN;
    Box at(long c, long k, Box target, unsigned d = 150) {
        bool fresh = c != ctx || (seen != frame && seen + 1 != frame);   // drawn twice in a frame: the same move
        if (fresh) { ctx = c; key = k; from = target; t0 = 0; }
        else if (k != key) { key = k; from = last; t0 = now(); ms = dur(d); keep(ms); }
        seen = frame;
        float e = t0 ? out((float)(now() - t0) / (float)ms) : 1;
        Box b{from.x + (target.x - from.x) * e, from.y + (target.y - from.y) * e,
              from.w + (target.w - from.w) * e, from.h + (target.h - from.h) * e};
        last = b;
        return b;
    }
};

// An overlay that slides in when it opens: 0 → 1 over `d` ms from the first frame it is drawn.
struct Appear {
    unsigned t0 = 0, seen = 0, ms = 1;
    float k(unsigned d) {
        if (!t0 || (seen != frame && seen + 1 != frame)) { t0 = now(); ms = dur(d); keep(ms); }
        seen = frame;
        return out((float)(now() - t0) / (float)ms);
    }
};

// The end of a list (§5.10 bump): the focus nudges 12 px towards the wall and back, 160 ms.
struct Bump {
    unsigned t0 = 0, ms = 1;
    float dx = 0, dy = 0;
    void hit(float x, float y) { dx = x; dy = y; t0 = now(); ms = dur(160); keep(ms); }
    float k() const {
        if (!t0) return 0;
        float t = (float)(now() - t0) / (float)ms;
        return t >= 1 ? 0 : std::sin(t * 3.14159265f);
    }
};

}  // namespace mo
