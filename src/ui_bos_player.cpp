// Brick OS look for YTC, the player's overlay (brick-os DESIGN.md 7.5, mockup youtube_player_modern_mockup,
// 2026-12-10): the controls over the picture on dark fades, the centre transport, the red bar, the ±10 s mark.
// Sizes are the 1024x768 mockup's px.
#include "ui.h"
#include "i18n.h"
#include <SDL.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <cstdlib>

namespace ui {

namespace {
const gfx::Color kBg{0, 0, 0, 1}, kWhite{1, 1, 1, 1}, kText2 = gfx::Color::rgb(0xB4B4BA);
std::string tstr(double t) {
    if (t < 0) t = 0;
    int h = (int)t / 3600, m = (int)t / 60 % 60, s = (int)t % 60;
    char b[24];
    if (h) std::snprintf(b, sizeof b, "%d:%02d:%02d", h, m, s);
    else std::snprintf(b, sizeof b, "%d:%02d", m, s);
    return b;
}
// the chapter's name: the description line holding its timestamp, without the timestamp and the dashes around it
std::string chapter_name(const std::string& desc, double t) {
    int h = (int)t / 3600, m = (int)t / 60 % 60, s = (int)t % 60;
    char a[24], b[24], c[24];
    std::snprintf(a, sizeof a, "%d:%02d", h * 60 + m, s);
    std::snprintf(b, sizeof b, "%02d:%02d", h * 60 + m, s);
    std::snprintf(c, sizeof c, "%d:%02d:%02d", h, m, s);
    size_t at = 0;
    while (at < desc.size()) {
        size_t end = desc.find('\n', at);
        if (end == std::string::npos) end = desc.size();
        std::string line = desc.substr(at, end - at);
        for (const char* tok : {c, b, a}) {
            size_t p = line.find(tok);
            if (p == std::string::npos) continue;
            size_t q = p + std::string(tok).size();
            if (q < line.size() && (std::isdigit((unsigned char)line[q]) || line[q] == ':')) continue;
            if (p > 0 && (std::isdigit((unsigned char)line[p - 1]) || line[p - 1] == ':')) continue;
            std::string name = line.substr(0, p) + line.substr(q);
            auto junk = [](char ch) { return ch == ' ' || ch == '-' || ch == '|' || ch == ':' || ch == '(' ||
                                             ch == ')' || ch == '[' || ch == ']' || ch == '\t' || ch == '\r'; };
            while (!name.empty() && junk(name.front())) name.erase(name.begin());
            while (!name.empty() && junk(name.back())) name.pop_back();
            // an en/em dash at the start (UTF-8 E2 80 93 / 94)
            while (name.size() >= 3 && (unsigned char)name[0] == 0xE2 && (unsigned char)name[1] == 0x80 &&
                   ((unsigned char)name[2] == 0x93 || (unsigned char)name[2] == 0x94)) {
                name.erase(0, 3);
                while (!name.empty() && junk(name.front())) name.erase(name.begin());
            }
            return name;
        }
        at = end + 1;
    }
    return "";
}
}  // namespace

// DESIGN 7.5 player (modern, approved 2026-12-10): no black bands; the controls lie on the picture over dark fades
// top and bottom. Top: a back mark, the name and "channel · views", the status on the same row. Centre: |◀ ⟲10
// (play/pause) ⟳10 ▶|. Bottom: the time, chips on the right, the red bar (chapter gaps), the hints without a band.
// While ◀▶ are pressed the top and the middle go, the bar thickens and the time rides over the knob.
void App::player_overlay(gfx::Renderer& rn, double pos, double dur, float alpha) {
    using S = i18n::Str;
    bos_refresh();
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    const unsigned now = SDL_GetTicks();
    const float sk = seek_k_ * seek_k_ * (3 - 2 * seek_k_), hk = hide_k_ * hide_k_ * (3 - 2 * hide_k_);
    const float ka = alpha * (1 - hk);   // the top and the centre: away while only the seek bar is up
    const gfx::Color glass = gfx::Color::rgb(0x1C1C1E);
    auto white = [&](float a) { return kWhite.with_a(a); };
    auto text2 = [&](float a) { return kText2.with_a(a); };

    // the picture dims under the controls (35 %, as YouTube does), 25 % more while paused; less while seeking
    float dim = alpha * (0.35f * (1 - hk) + 0.25f * dim_a_);
    if (dim > 0.003f) rn.quad({0, 0, (float)W, (float)H}, kBg.with_a(dim));

    // ---- top: the fade, the back mark, the name, the status (slides 8 px down as it comes)
    {
        float a = ka, dy = -8 * u * (1 - alpha);
        if (a > 0.003f) {
            rn.vgrad({0, 0, (float)W, 100 * u}, kBg.with_a(a), kBg.with_a(a));
            rn.vgrad({0, 100 * u, (float)W, 75 * u}, kBg.with_a(a), kBg.with_a(0.55f * a));
            rn.vgrad({0, 175 * u, (float)W, 75 * u}, kBg.with_a(0.55f * a), kBg.with_a(0));
            float d = 56 * u, bx = 32 * u, by = 28 * u + dy;
            rn.round_rect({bx, by, d, d}, d / 2, glass.with_a(0.72f * a));
            bos_icon(rn, "chevl", bx + 14 * u, by + 14 * u, 28 * u, white(a));
            const gfx::Font &tf = dz(DZ_SHEET_T), &mf = dz(DZ_SHEET_M);
            float tx = bx + d + 20 * u, tw = W - tx - 380 * u;
            float ty = by + d / 2 - (tf.line_height() + mf.line_height()) / 2;
            rn.text(tf, tf.ellipsize(now_playing_title_, tw), tx, ty, white(a));
            std::string meta;
            auto add = [&](const std::string& p) { if (!p.empty()) meta += (meta.empty() ? "" : " \xC2\xB7 ") + p; };
            add(now_playing_item_.author);
            add(now_playing_item_.view_count_text);
            rn.text(mf, mf.ellipsize(meta, tw), tx, ty + tf.line_height(), text2(a));
            design_status_bar(rn, "", a, false, by + d / 2 - 32 * u);
        }
    }

    // ---- centre: |◀ ⟲10 (play/pause) ⟳10 ▶|; the middle one pops 12 % when it changes
    if (ka > 0.003f) {
        float cx = W / 2.f, cy = H / 2.f, is = 54 * u;
        const gfx::Font& nf = dz(DZ_BADGE);
        auto icon = [&](const char* n, float x, const char* num) {
            bos_icon(rn, n, x - is / 2, cy - is / 2, is, white(0.92f * ka));
            if (num) rn.text(nf, num, x - nf.text_width(num) / 2, cy - nf.line_height() / 2 + 2 * u, white(0.92f * ka));
        };
        // the focus: a glass disc under a small button and the ring of the theme's focus colour, gliding
        {
            static const float xs[5] = {-237, -135, 0, 135, 237};
            float f = std::max(0.f, std::min(4.f, ctl_fx_));
            int i0 = std::min(3, (int)f);
            float t = f - i0, x = cx + (xs[i0] + (xs[i0 + 1] - xs[i0]) * t) * u;
            auto dia = [](int i) { return i == 2 ? 112.f : 84.f; };
            float d = (dia(i0) + (dia(i0 + 1) - dia(i0)) * t) * u;
            if (std::abs(f - 2) > 0.05f)
                rn.round_rect({x - d / 2, cy - d / 2, d, d}, d / 2, glass.with_a(0.72f * ka * std::min(1.f, std::abs(f - 2))));
            float g = 6 * u, rt = 4 * u;
            rn.ring({x - d / 2 - g, cy - d / 2 - g, d + 2 * g, d + 2 * g}, d / 2 + g, rt, bos_.focus.with_a(ka));
        }
        icon("prev", cx - 237 * u, nullptr);
        icon("rew10", cx - 135 * u, "5");
        icon("fwd30", cx + 135 * u, "10");
        icon("next", cx + 237 * u, nullptr);
        float t = pp_at_ ? (now - pp_at_) / 220.f : 1.f, pop = t < 1 ? 0.12f * std::sin(t * 3.14159f) : 0.f;
        float d = 112 * u * (1 + pop);
        bool paused = player_.paused();
        rn.round_rect({cx - d / 2, cy - d / 2, d, d}, d / 2, paused ? white(ka) : glass.with_a(0.72f * ka));
        float id = 66 * u * (1 + pop);
        bos_icon(rn, paused ? "play" : "pause", cx - id / 2, cy - id / 2, id,   // the icon centres itself
                 paused ? kBg.with_a(ka) : white(ka));
    }

    // ---- bottom: the fade, the time row with chips, the bar, the hints (slides 8 px up as it comes)
    const float dy = 8 * u * (1 - alpha);
    rn.vgrad({0, H - 300 * u + dy, (float)W, 90 * u}, kBg.with_a(0), kBg.with_a(0.6f * alpha));
    rn.vgrad({0, H - 210 * u + dy, (float)W, 96 * u}, kBg.with_a(0.6f * alpha), kBg.with_a(alpha));
    rn.quad({0, H - 114 * u + dy, (float)W, 114 * u - dy}, kBg.with_a(alpha));

    std::string chapter;
    if (dur > 0 && !now_playing_chapters_.empty()) {
        int cur = 0;
        for (int i = 0; i < (int)now_playing_chapters_.size(); ++i)
            if (now_playing_chapters_[i] <= pos + 0.5) cur = i;
        chapter = chapter_name(now_playing_desc_, now_playing_chapters_[cur]);
    }
    const gfx::Font &timef = dz(DZ_CHIP_VAL), &mf = dz(DZ_SHEET_M);
    const float row_y = 566 * u + dy, chip_h = 48 * u, rcy = row_y + chip_h / 2;
    if (ka > 0.003f) {
        float x = 40 * u;
        std::string cur = tstr(pos);
        rn.text(timef, cur, x, rcy - timef.line_height() / 2, white(ka));
        x += timef.text_width(cur) + 10 * u;
        std::string rest = dur > 0 ? "/ " + tstr(dur) : "";
        if (!chapter.empty()) rest += " \xC2\xB7 " + chapter;
        // chips from the right
        int mh = effective_max_height();
        char sp[16];
        std::snprintf(sp, sizeof sp, "%gx", playback_speed_);
        std::string cc = cc_sel_ > 0 && cc_sel_ <= (int)cc_tracks_.size() ? cc_tracks_[cc_sel_ - 1].name
                                                                           : std::string(i18n::tr(S::Off));
        bool fav = !now_playing_item_.channel_id.empty() && fav_ids_.count(now_playing_item_.channel_id);
        struct Chip { const char* icon; std::string value; } chips[4] = {
            {"heart", i18n::tr(fav ? S::Subscribed : S::Subscribe)},
            {"cc", cc},
            {"speed", sp},
            {"hd", mh > 0 ? std::to_string(mh) + "p" : std::string("Auto")}};
        float rx = W - 40 * u, left_end = x + std::min(mf.text_width(rest), 260 * u) + 20 * u;
        for (auto& c : chips) {
            std::string v = timef.ellipsize(c.value, 150 * u);
            float w = 20 * u + 26 * u + 10 * u + timef.text_width(v) + 20 * u;
            if (rx - w < left_end) break;
            rx -= w;
            rn.round_rect({rx, row_y, w, chip_h}, chip_h / 2, glass.with_a(0.72f * ka));
            bos_icon(rn, c.icon, rx + 20 * u, rcy - 13 * u, 26 * u, white(ka));
            rn.text(timef, v, rx + 20 * u + 26 * u + 10 * u, rcy - timef.line_height() / 2, white(ka));
            rx -= 12 * u;
        }
        if (!rest.empty())
            rn.text(mf, mf.ellipsize(rest, rx - x - 20 * u), x, rcy - mf.line_height() / 2, text2(ka));
    }

    // the bar: 8 high (12 while seeking), chapter gaps cut out, the knob 22 (28)
    float frac = dur > 0 ? (float)std::min(1.0, std::max(0.0, pos / dur)) : 0.f;
    const float px = 40 * u, pw = W - 80 * u, ph = (8 + 4 * sk) * u, bar_y = 644 * u + dy;
    rn.round_rect({px, bar_y - ph / 2, pw, ph}, ph / 2, kWhite.with_a(0.25f * alpha));
    if (frac > 0) rn.round_rect({px, bar_y - ph / 2, std::max(ph, pw * frac), ph}, ph / 2,
                                gfx::Color::rgb(0xFF0033).with_a(alpha));
    if (dur > 0)
        for (size_t i = 1; i < now_playing_chapters_.size(); ++i) {
            double t = now_playing_chapters_[i];
            if (t > 0 && t < dur) rn.quad({px + pw * (float)(t / dur) - 2 * u, bar_y - ph / 2, 4 * u, ph}, kBg.with_a(alpha));
        }
    float kd = (22 + 6 * sk) * u, kx = px + pw * frac;
    rn.round_rect({kx - kd / 2, bar_y - kd / 2, kd, kd}, kd / 2, white(alpha));
    if (sk > 0.003f) {   // seeking: the time over the knob, both times under the bar
        float a = alpha * sk;
        std::string cur = tstr(pos);
        float bw = timef.text_width(cur) + 28 * u, bh = 44 * u;
        float bx = std::max(px, std::min(px + pw - bw, kx - bw / 2)), by = bar_y - 30 * u - bh;
        seek_preview(rn, pos, dur, kx, by - 14 * u, a);   // the frame there, over the time
        rn.round_rect({bx, by, bw, bh}, bh / 2, glass.with_a(0.85f * a));
        rn.text(timef, cur, bx + 14 * u, by + bh / 2 - timef.line_height() / 2, white(a));
        float ty = bar_y + 22 * u;
        rn.text(timef, cur, px, ty, white(a));
        if (dur > 0) {
            std::string rem = "\xE2\x88\x92" + tstr(dur - pos);   // U+2212
            rn.text(timef, rem, px + pw - timef.text_width(rem), ty, text2(a));
        }
    }
    // DESIGN 7.7 keys, no band: playing L1 R1 / X B A หยุด; paused Y / SELECT B A เล่น
    if (ka > 0.003f) {
        bool on_play = ctl_focus_ == 2;
        if (player_.paused())
            design_hint_bar(rn, {{"A", i18n::tr(on_play ? S::HintPlay : S::HintSelect)}, {"B", i18n::tr(S::HintBack)},
                                 {"SELECT", i18n::tr(S::HintOptions)}},
                            {{"Y", i18n::tr(S::HintComments)}}, ka, false);
        else
            design_hint_bar(rn, {{"A", i18n::tr(on_play ? S::HintPause : S::HintSelect)}, {"B", i18n::tr(S::HintBack)},
                                 {"X", i18n::tr(S::HintCaptions)}},
                            {{"L1 R1", i18n::tr(S::HintPrevNext)}}, ka, false);
    }
}

// YouTube's storyboard spec: "<base with $L and $N>|w#h#count#cols#rows#interval#name#sigh|…", one level per "|",
// smallest first. The largest level up to 320 wide is kept; a sheet is cols x rows frames, frame i at i*interval ms.
void App::storyboard_set(const std::string& spec) {
    sb_ = Storyboard{};
    if (spec.empty()) return;
    std::vector<std::string> part;
    for (size_t a = 0, b; a <= spec.size(); a = b + 1) {
        b = spec.find('|', a);
        if (b == std::string::npos) b = spec.size();
        part.push_back(spec.substr(a, b - a));
    }
    if (part.size() < 2) return;
    int pick = -1, pw = 0;
    std::vector<std::vector<std::string>> lv;
    for (size_t i = 1; i < part.size(); ++i) {
        std::vector<std::string> f;
        for (size_t a = 0, b; a <= part[i].size(); a = b + 1) {
            b = part[i].find('#', a);
            if (b == std::string::npos) b = part[i].size();
            f.push_back(part[i].substr(a, b - a));
        }
        lv.push_back(f);
        int w = f.size() >= 8 ? std::atoi(f[0].c_str()) : 0;
        if (f.size() >= 8 && w > pw && w <= 320 && f[6] != "default") { pick = (int)lv.size() - 1; pw = w; }
    }
    if (pick < 0) return;
    const auto& f = lv[pick];
    std::string url = part[0], name = f[6];
    auto put = [](std::string& s, const std::string& key, const std::string& v) {
        for (size_t at; (at = s.find(key)) != std::string::npos;) s.replace(at, key.size(), v);
    };
    put(url, "$L", std::to_string(pick));
    put(url, "$N", name);   // the name keeps its "$M" (the sheet's number) for later
    url += (url.find('?') == std::string::npos ? "?sigh=" : "&sigh=") + f[7];
    sb_.url = url;
    sb_.w = std::atoi(f[0].c_str()); sb_.h = std::atoi(f[1].c_str()); sb_.count = std::atoi(f[2].c_str());
    sb_.cols = std::atoi(f[3].c_str()); sb_.rows = std::atoi(f[4].c_str()); sb_.interval_ms = std::atoi(f[5].c_str());
    std::fprintf(stderr, "[sb] %dx%d, %d frames, %dx%d a sheet, every %d ms\n", sb_.w, sb_.h, sb_.count, sb_.cols, sb_.rows,
                 sb_.interval_ms);
}

// the frame at t over the knob (centre cx, its bottom at `bottom`): 16:9, 256 wide, in a glass frame; nothing until
// its sheet is in (the sheet is asked for at once and kept by the picture cache)
void App::seek_preview(gfx::Renderer& rn, double t, double dur, float cx, float bottom, float a) {
    if (!sb_.ok() || a <= 0.003f) return;
    int per = sb_.cols * sb_.rows;
    double step = sb_.interval_ms > 0 ? sb_.interval_ms / 1000.0 : (dur > 0 ? dur / sb_.count : 0);
    if (step <= 0) return;
    int i = std::min(sb_.count - 1, std::max(0, (int)(t / step)));
    std::string url = sb_.url;
    size_t m = url.find("$M");
    if (m != std::string::npos) url.replace(m, 2, std::to_string(i / per));
    thumbs_.request(url);
    gfx::Texture* tex = thumbs_.get(url);
    if (!tex) { mo::keep(100); return; }   // drawn again when it is in
    int k = i % per;
    gfx::Rect src{(float)(k % sb_.cols * sb_.w), (float)(k / sb_.cols * sb_.h), (float)sb_.w, (float)sb_.h};
    const float u = win_->height() / 768.f, pw = 256 * u, ph = pw * 9 / 16, fr = 4 * u;
    const float W = (float)win_->width(), x = std::max(40 * u, std::min(W - 40 * u - pw, cx - pw / 2)), y = bottom - ph;
    rn.round_rect({x - fr, y - fr, pw + 2 * fr, ph + 2 * fr}, 14 * u, gfx::Color::rgb(0x1C1C1E).with_a(0.9f * a));
    rn.textured_part({x, y, pw, ph}, *tex, src, gfx::Color::rgb(0xFFFFFF).with_a(a));
}

// a relative seek: added up and fired once the presses settle (pump_async), with the ±N mark
void App::seek_by(int secs) {
    pending_seek_ += secs;
    has_pending_seek_ = true;
    pending_seek_at_ = SDL_GetTicks();
    seek_fx(secs);
}

// A on a centre button: |◀ the clip before, ⟲ back 5 s, ⟳ on 10 s, ▶| the next clip (play/pause is A itself)
void App::ctl_press(int i) {
    switch (i) {
        case 0: upnext_open_ = false; play_neighbour(-1); break;
        case 1: seek_by(-5); break;
        case 3: seek_by(10); break;
        case 4: upnext_open_ = false; play_neighbour(+1); break;
        default: break;
    }
}

// ◀▶ pressed: which way and how far, added up while the presses come within 0.8 s the same way
void App::seek_fx(int secs) {
    unsigned now = SDL_GetTicks();
    if (!seek_fx_at_ || now - seek_fx_at_ > 800 || (seek_fx_sum_ > 0) != (secs > 0)) seek_fx_sum_ = 0;
    seek_fx_sum_ += secs;
    seek_fx_at_ = now;
}

// the ±10 s mark: a soft half-disc on that side with the arrows and "+10 วินาที"; holds 400 ms, fades 400 ms
void App::player_seek_mark(gfx::Renderer& rn) {
    if (!seek_fx_at_ || seek_fx_sum_ == 0) return;
    unsigned el = SDL_GetTicks() - seek_fx_at_;
    if (el >= 800) return;
    float a = el < 400 ? 1.f : 1.f - (el - 400) / 400.f;
    a = a * a * (3 - 2 * a);
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, r = 256 * u, cy = H / 2.f;
    bool fwd = seek_fx_sum_ > 0;
    // the half-disc: a fan of triangles from the screen edge
    float ex = fwd ? (float)W + 120 * u : -120 * u, ccx = fwd ? ex - 0 : ex;
    const int n = 24;
    for (int i = 0; i < n; ++i) {
        float a0 = 3.14159f * (0.5f + (float)i / n), a1 = 3.14159f * (0.5f + (float)(i + 1) / n);
        float s = fwd ? 1.f : -1.f;
        float x0 = ccx + s * std::cos(a0) * r * 1.6f, y0 = cy - std::sin(a0) * r;
        float x1 = ccx + s * std::cos(a1) * r * 1.6f, y1 = cy - std::sin(a1) * r;
        rn.quad4(ccx, cy, x0, y0, x1, y1, ccx, cy, kWhite.with_a(0.12f * a));
    }
    const gfx::Font& f = dz(DZ_CHIP_VAL);
    char b[48];
    std::snprintf(b, sizeof b, "%s%d %s", fwd ? "+" : "\xE2\x88\x92", std::abs(seek_fx_sum_), i18n::tr(i18n::Str::Seconds));
    float tx = fwd ? W - 70 * u - f.text_width(b) : 70 * u, is = 44 * u;
    float ix = tx + f.text_width(b) / 2 - is / 2;
    bos_icon(rn, fwd ? "next" : "prev", ix, cy - is - 6 * u, is, kWhite.with_a(a));
    rn.text(f, b, tx, cy + 6 * u, kWhite.with_a(a));
}

// the volume (Up/Down in the player): a pill (surface2) with the sound icon, a bar in primary and the number
void App::player_volume(gfx::Renderer& rn, float a) {
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, bw = 420 * u, bh = 72 * u, bx = (W - bw) / 2, by = H * 0.3f;
    rn.round_rect({bx, by, bw, bh}, bh / 2, gfx::Color::rgb(0x2C2C30).with_a(0.95f * a));
    bos_icon(rn, volume_ == 0 ? "mute" : "sound", bx + 28 * u, by + (bh - 32 * u) / 2, 32 * u, kWhite.with_a(a));
    const gfx::Font& f = dz(DZ_CHIP_VAL);
    std::string pct = std::to_string(volume_) + "%";
    float tw = f.text_width("150%");
    float tx = bx + 28 * u + 32 * u + 20 * u, tr = bx + bw - 28 * u - tw - 16 * u;
    rn.round_rect({tx, by + bh / 2 - 5 * u, tr - tx, 10 * u}, 5 * u, kWhite.with_a(0.25f * a));
    float fr = std::min(1.f, volume_ / 150.f);
    if (fr > 0) rn.round_rect({tx, by + bh / 2 - 5 * u, std::max(10 * u, (tr - tx) * fr), 10 * u}, 5 * u,
                              bos_.primary.with_a(a));
    rn.quad({tx + (tr - tx) * (100.f / 150.f) - u, by + bh / 2 - 10 * u, 2 * u, 20 * u}, kWhite.with_a(0.6f * a));
    rn.text(f, pct, bx + bw - 28 * u - f.text_width(pct), by + (bh - f.line_height()) / 2, kWhite.with_a(a));
}

// ---------- DESIGN 7.7: the "next" row (Down in the player) ----------
void App::render_upnext(gfx::Renderer& rn) {
    using S = i18n::Str;
    bos_refresh();
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, bottom = H - 64 * u;
    const float cw = 240 * u, ch = 135 * u, gap = 24 * u;
    const gfx::Font &lf = dz(DZ_SHEET_M), &tf = dz(DZ_CARD), &tff = dz(DZ_CARD_FOC);
    float top = bottom - 24 * u - tf.line_height() - 12 * u - ch - 16 * u - lf.line_height() - 20 * u;
    rn.quad({0, top, (float)W, (float)H - top}, kBg.with_a(0.75f));
    rn.text(lf, i18n::tr(S::UpNext), 40 * u, top + 20 * u, kWhite);
    int n = (int)upnext_items_.size();
    float y = top + 20 * u + lf.line_height() + 16 * u;
    // keep the focused card on screen: scroll by whole cards
    int first = std::max(0, upnext_sel_ - (int)((W - 80 * u) / (cw + gap)) + 1);
    for (int k = first; k < n; ++k) {
        float x = 40 * u + (k - first) * (cw + gap);
        if (x > W) break;
        const yt::SearchResult& v = upnext_items_[k];
        gfx::Rect r{x, y, cw, ch};
        bool foc = k == upnext_sel_;
        design_thumb(rn, v, r, 18 * u, foc ? 1.f : 0.6f);
        if (foc) design_ring(rn, r, 18 * u);   // DESIGN 1: the ring last
        const gfx::Font& f = foc ? tff : tf;
        rn.text(f, f.ellipsize(v.title, cw), x, y + ch + 12 * u, foc ? kWhite : kText2);
    }
    design_hint_bar(rn, {{"A", i18n::tr(S::HintPlay)}, {"B", i18n::tr(S::HintClose)}}, {});
}

// ---------- DESIGN 7.8: Shorts ----------
// the title in at most two lines of w (Thai has no spaces: break between characters, never before a mark)
static std::vector<std::string> two_lines(const gfx::Font& f, const std::string& s, float w) {
    auto mark = [](unsigned cp) { return cp == 0x0E31 || (cp >= 0x0E34 && cp <= 0x0E3A) || (cp >= 0x0E47 && cp <= 0x0E4E); };
    std::vector<std::string> out;
    size_t start = 0, i = 0, last_ok = 0, last_space = std::string::npos;
    while (i < s.size() && out.size() < 1) {
        unsigned char c0 = s[i];
        size_t len = c0 < 0x80 ? 1 : c0 < 0xE0 ? 2 : c0 < 0xF0 ? 3 : 4;
        unsigned cp = c0;
        if (len == 3) cp = ((c0 & 15) << 12) | ((s[i + 1] & 63) << 6) | (s[i + 2] & 63);
        if (!mark(cp)) last_ok = i;
        if (c0 == ' ') last_space = i;
        if (f.text_width(s.substr(start, i + len - start)) > w) {
            size_t cut = last_space != std::string::npos && last_space > start ? last_space : last_ok;
            if (cut <= start) cut = i;
            out.push_back(s.substr(start, cut - start));
            start = cut;
            while (start < s.size() && s[start] == ' ') ++start;
            break;
        }
        i += len;
    }
    if (out.empty()) { out.push_back(s); return out; }
    if (start < s.size()) out.push_back(f.ellipsize(s.substr(start), w));
    return out;
}

void App::shorts_column(gfx::Renderer& rn, const yt::SearchResult& v, float a) {
    const int H = win_->height();
    const float u = H / 768.f, x = 760 * u, w = 240 * u;
    const gfx::Font &nf = dz(DZ_CARD_FOC), &tf = dz(DZ_SHEET_M), &mf = dz(DZ_META);
    float y = 40 * u;
    std::string ch = v.author.empty() ? now_playing_item_.author : v.author;
    rn.round_rect({x, y, 48 * u, 48 * u}, 24 * u, gfx::Color::rgb(0x3A3A3E).with_a(a));
    std::string av_url = v.channel_id.empty() ? std::string() : chan_meta_.avatar(v.channel_id);
    if (!av_url.empty()) thumbs_.request(av_url);
    if (auto* av = av_url.empty() ? nullptr : thumbs_.get(av_url)) {
        rn.textured_cover({x, y, 48 * u, 48 * u}, *av, {1, 1, 1, a});
        rn.round_corners({x, y, 48 * u, 48 * u}, 24 * u, kBg);
    }
    rn.text(nf, nf.ellipsize(ch, w - 60 * u), x + 60 * u, y + (48 * u - nf.line_height()) / 2, kWhite.with_a(a));
    y += 48 * u + 18 * u;
    for (auto& l : two_lines(tf, v.title, w)) { rn.text(tf, l, x, y, kWhite.with_a(a)); y += tf.line_height(); }
    y += 8 * u;
    if (!v.view_count_text.empty()) { rn.text(mf, mf.ellipsize(v.view_count_text, w), x, y, kText2.with_a(a)); y += mf.line_height(); }
    std::vector<int> list = shorts_list();
    int at = 0;
    for (int k = 0; k < (int)list.size(); ++k) if (list[k] == now_playing_index_) at = k;
    if (!list.empty()) {
        std::string pos = std::to_string(at + 1) + " / " + std::to_string(list.size());
        rn.text(nf, pos, x, y + 32 * u, kWhite.with_a(a));
    }
    // the dots on the left: where in the list (at most 7 around the current one)
    int n = (int)list.size(), lo = std::max(0, std::min(at - 3, n - 7)), hi = std::min(n, lo + 7);
    float dy = H / 2.f - ((hi - lo) * 18 * u + 20 * u) / 2;
    for (int k = lo; k < hi; ++k) {
        bool cur = k == at;
        float hgt = cur ? 28 * u : 8 * u;
        rn.round_rect({272 * u, dy, 8 * u, hgt}, 4 * u, (cur ? kWhite : gfx::Color::rgb(0x48484A)).with_a(a));
        dy += hgt + 10 * u;
    }
}

void App::render_shorts(gfx::Renderer& rn, double pos, double dur, float alpha) {
    using S = i18n::Str;
    bos_refresh();
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, vw = H * 9.f / 16.f, vx = (W - vw) / 2;
    // the watched line along the clip's bottom: always there
    float frac = dur > 0 ? (float)std::min(1.0, std::max(0.0, pos / dur)) : 0.f;
    rn.quad({vx, H - 5 * u, vw, 5 * u}, kWhite.with_a(0.25f));
    rn.quad({vx, H - 5 * u, vw * frac, 5 * u}, gfx::Color::rgb(0xFF0033));
    if (player_.paused()) {
        float d = 120 * u, cx = W / 2.f, cy = H * 0.5f;
        rn.round_rect({cx - d / 2, cy - d / 2, d, d}, d / 2, kBg.with_a(0.5f));
        bos_icon(rn, "pause", cx - 30 * u, cy - 30 * u, 60 * u, kWhite);
    }
    if (alpha <= 0.001f) return;
    shorts_column(rn, now_playing_item_, alpha);
    // the arrows on the left
    const gfx::Font& hf = dz(DZ_SHEET_M);
    auto arrow = [&](const char* key, S label, float y) {
        float d = 40 * u, kw = std::max(d, hf.text_width(key) + 20 * u);
        rn.round_rect({40 * u, y, kw, d}, 12 * u, gfx::Color::rgb(0x73E6F5).with_a(alpha));
        rn.text(hf, key, 40 * u + (kw - hf.text_width(key)) / 2, y + (d - hf.line_height()) / 2, kBg.with_a(alpha));
        std::string t = hf.ellipsize(i18n::tr(label), 250 * u - kw - 10 * u);
        rn.text(hf, t, 40 * u + kw + 10 * u, y + (d - hf.line_height()) / 2, kWhite.with_a(alpha));
    };
    arrow("\xE2\x96\xB2\xE2\x96\xBC", S::HintPrevNext, 40 * u);
    design_hint_bar(rn, {{"A", i18n::tr(S::HintPlayPause)}, {"B", i18n::tr(S::HintBack)},
                         {"Y", i18n::tr(S::HintComments)}}, {});
}

// a Short on its way: the last one slides out, this one in (ease-out 180 ms), its picture until it plays
void App::render_shorts_loading(gfx::Renderer& rn) {
    bos_refresh();
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, vw = H * 9.f / 16.f, vx = (W - vw) / 2;
    rn.begin(W, H);
    rn.clear(kBg);
    float t = 1;
    if (shorts_anim_at_) {
        t = (SDL_GetTicks() - shorts_anim_at_) / 180.f;
        if (t >= 1) { t = 1; }
        t = 1 - (1 - t) * (1 - t) * (1 - t);   // ease-out
    }
    auto pic = [&](const std::string& url, float y) {
        rn.quad({vx, y, vw, (float)H}, gfx::Color::rgb(0x1C1C1F));
        if (url.empty()) return;
        thumbs_.request(url);
        if (auto* tex = thumbs_.get(url)) rn.textured_cover({vx, y, vw, (float)H}, *tex, {1, 1, 1, 1});
    };
    float d = shorts_anim_dir_ < 0 ? -1.f : 1.f;
    if (shorts_anim_at_ && t < 1) pic(shorts_prev_thumb_, -d * H * t);
    pic(now_playing_item_.thumbnail_url, d * H * (1 - t));
    rn.quad({0, 0, vx, (float)H}, kBg);              // the sides stay black over the sliding pictures
    rn.quad({vx + vw, 0, W - vx - vw, (float)H}, kBg);
    if (t >= 1) {
        rn.round_rect({W / 2.f - 50 * u, H / 2.f - 50 * u, 100 * u, 100 * u}, 50 * u, kBg.with_a(0.5f));
        draw_spinner(rn, W / 2.f, H / 2.f, 30 * u, kWhite);
    }
    shorts_column(rn, now_playing_item_, 1.f);
    rn.end();
}

}  // namespace ui
