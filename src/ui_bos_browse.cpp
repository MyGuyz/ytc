// Brick OS look for YTC (brick-os DESIGN.md 7.5): the browse views other than TV (grid, carousel, 3D carousel,
// coverflow) share the TV view's top (status bar, search pill, tabs), its cards, its focus ring and its hint bar;
// and the small screens drawn the same way: the resume question, the cast picker, linked devices and the remote.
// Sizes are the 1024x768 mockup's px.
#include <SDL.h>
#include <cctype>
#include <cstdio>
#include "ui.h"
#include "i18n.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ui {

std::string humanize_age(const std::string& p);   // ui.cpp
int length_seconds(const std::string& s);          // ui.cpp
std::vector<std::string> wrap_text(const gfx::Font& f, const std::string& text, float max_w);   // ui.cpp

namespace {
const gfx::Color kBg{0, 0, 0, 1}, kWhite{1, 1, 1, 1};
const gfx::Color kSurf = gfx::Color::rgb(0x1C1C1F), kSurf2 = gfx::Color::rgb(0x2C2C30),
                 kText2 = gfx::Color::rgb(0xB4B4BA), kSep = gfx::Color::rgb(0x38383A),
                 kDanger = gfx::Color::rgb(0xFF453A);

// view_label_ is an internal English identity key; translate it only for display.
std::string tr_view_label(const std::string& label) {
    using S = i18n::Str;
    if (label == "Favorite Channels")  return i18n::tr(S::FavoriteChannels);
    if (label == "Favorite Playlists") return i18n::tr(S::FavoritePlaylists);
    if (label == "Watch Later")        return i18n::tr(S::WatchLater);
    if (label == "History")            return i18n::tr(S::History);
    if (label == "Downloads")          return i18n::tr(S::Downloads);
    return label;
}
}  // namespace

float App::browse_rows_top() const {
    const float u = win_->height() / 768.f;
    return 64 * u + 4 * u + (in_channel_view_ ? 102 * u : 0.f) + 48 * u;
}

// "author · views · age" (a channel: its subscribers)
std::string App::card_meta(const yt::SearchResult& v) {
    std::string meta;
    auto add = [&](const std::string& p) { if (!p.empty()) meta += (meta.empty() ? "" : " \xC2\xB7 ") + p; };
    if (v.is_channel()) add(v.subs_text);
    else {
        std::string author = v.author;
        if (author.empty() && !v.channel_id.empty()) author = chan_meta_.name(v.channel_id);
        add(author); add(v.is_post() ? post_likes(v.view_count_text) : v.view_count_text);
        add(humanize_age(v.published_text));
    }
    return meta;
}

// The picture of one item in r: the cover (a channel: its avatar), the watched bar, the duration pill, the corners.
void App::design_thumb(gfx::Renderer& rn, const yt::SearchResult& v, const gfx::Rect& tr, float rad, float alpha) {
    const float u = win_->height() / 768.f;
    rn.quad(tr, kSurf.with_a(alpha));
    gfx::Color tint{1, 1, 1, alpha};
    std::string url = v.thumbnail_url;
    if (url.empty() && v.is_channel()) url = chan_meta_.avatar(v.channel_id);
    if (!url.empty()) thumbs_.request(url);
    if (auto* tex = url.empty() ? nullptr : thumbs_.get(url)) {
        if (unsigned b = thumbs_.born(url)) {   // a picture that just came: it fades in (150 ms), no pop
            unsigned age = SDL_GetTicks() - b, ms = mo::dur(150);
            if (age < ms) { tint.a = alpha * mo::smooth((float)age / (float)ms); mo::keep(ms - age); }
        }
        if (v.is_channel()) {
            float av = tr.h * 0.82f;
            gfx::Rect ar{tr.x + (tr.w - av) / 2, tr.y + (tr.h - av) / 2, av, av};
            rn.textured_cover(ar, *tex, tint);
            rn.round_corners(ar, av / 2, kSurf.with_a(alpha));
        } else rn.textured_cover(tr, *tex, tint);
    } else if (v.is_post()) {
        const gfx::Font& mf = dz(DZ_META);
        rn.text(mf, mf.ellipsize(v.title.substr(0, v.title.find('\n')), tr.w - 24 * u), tr.x + 12 * u, tr.y + 12 * u,
                kText2.with_a(alpha));
    }
    // watched: a 5 high track (white 25 %) along the bottom, red (youtube) as far as the saved position
    int len = length_seconds(v.length_text);
    if (len > 0 && !v.video_id.empty()) {
        double pos = it_.resume_pos(v.video_id);
        if (pos > 0) {
            rn.quad({tr.x, tr.y + tr.h - 5 * u, tr.w, 5 * u}, kWhite.with_a(0.25f * alpha));
            rn.quad({tr.x, tr.y + tr.h - 5 * u, (float)(tr.w * std::min(1.0, pos / len)), 5 * u},
                    gfx::Color::rgb(0xFF0033).with_a(alpha));
        }
    }
    if (v.is_post() && v.post_images.size() > 1 && tr.w > 120 * u) {   // a post with pictures: "1/3" top right
        const gfx::Font& bf = dz(DZ_BADGE);
        std::string t = "1/" + std::to_string(v.post_images.size());
        float ic = 20 * u, bw = ic + 6 * u + bf.text_width(t) + 24 * u, bh = 34 * u;
        gfx::Rect br{tr.x + tr.w - 12 * u - bw, tr.y + 12 * u, bw, bh};
        rn.round_rect(br, bh / 2, kBg.with_a(0.72f * alpha));
        bos_icon(rn, "image", br.x + 12 * u, br.y + (bh - ic) / 2, ic, kWhite.with_a(alpha));
        rn.text(bf, t, br.x + 12 * u + ic + 6 * u, br.y + (bh - bf.line_height()) / 2, kWhite.with_a(alpha));
    }
    std::string pill = v.is_short ? std::string() : v.is_playlist() ? v.view_count_text : v.length_text;
    if (!pill.empty() && tr.w > 120 * u) {   // duration: 18/600 on black 80 %, radius 8, padding 2 8, 10 from the corner
        const gfx::Font& pf = dz(DZ_PILL);
        float pw = pf.text_width(pill) + 16 * u, ph = pf.line_height() + 4 * u;
        gfx::Rect pr{tr.x + tr.w - 10 * u - pw, tr.y + tr.h - 10 * u - ph, pw, ph};
        rn.round_rect(pr, 8 * u, kBg.with_a(0.8f * alpha));
        rn.text(pf, pill, pr.x + 8 * u, pr.y + 2 * u, kWhite.with_a(alpha));
    }
    rn.round_corners(tr, rad, kBg);
}

// One card (the TV view's): the picture cardw x thumbh (focused: x1.04 with the ring), the title 22, the meta 18.
void App::design_card(gfx::Renderer& rn, int i, float x, float ty, float cardw, float thumbh, bool foc) {
    const float u = win_->height() / 768.f, rad = 18 * u;
    const yt::SearchResult& v = results_[i];
    gfx::Rect tr = foc ? gfx::Rect{x - cardw * 0.02f, ty - thumbh * 0.02f, cardw * 1.04f, thumbh * 1.04f}
                       : gfx::Rect{x, ty, cardw, thumbh};
    design_thumb(rn, v, tr, rad, 1.f);
    if (foc && card_ring_) design_ring(rn, tr, rad);
    const gfx::Font &cf = dz(DZ_CARD), &tf = dz(foc ? DZ_CARD_FOC : DZ_CARD), &mf = dz(DZ_META);
    std::string title = v.is_post() ? v.title.substr(0, v.title.find('\n')) : v.title;
    float ly = ty + thumbh + 12 * u;
    rn.text(tf, tf.ellipsize(title, cardw), x, ly, kWhite);
    rn.text(mf, mf.ellipsize(card_meta(v), cardw), x, ly + cf.line_height() + 2 * u, kText2);
}

// The top of every browse view: the status bar, a channel's header, the search pill, the tab chips (or the page's
// name) and the quality badge. cx0: where the content starts (the TV view leaves room for its rail).
void App::design_browse_top(gfx::Renderer& rn, float cx0) {
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, bar = 64 * u, head_h = in_channel_view_ ? 102 * u : 0.f;
    const float top_y = bar + 4 * u + head_h, pill_h = 48 * u, rows_top = top_y + pill_h;
    const gfx::Font& rf = dz(DZ_ROW);
    rn.quad({0, 0, (float)W, rows_top + 4 * u}, kBg);   // + 4: the marks of the row scrolled above
    design_status_bar(rn);
    if (in_channel_view_) {   // avatar 96, name 44/700, "@handle · subscribers · videos" 24, the follow pill
        const float ay = bar + 4 * u, a = 96 * u;
        std::string cid = channel_info_.channel_id;
        std::string av = channel_info_.avatar_url.empty() ? chan_meta_.avatar(cid) : channel_info_.avatar_url;
        rn.round_rect({cx0, ay, a, a}, a / 2, bos_.primary);
        gfx::Texture* at = av.empty() ? nullptr : (thumbs_.request(av), thumbs_.get(av));
        if (at) { rn.textured_cover({cx0, ay, a, a}, *at, kWhite); rn.round_corners({cx0, ay, a, a}, a / 2, kBg); }
        else {
            std::string nm = channel_info_.name.empty() ? query_ : channel_info_.name;
            size_t e = nm.empty() ? 0 : 1;
            while (e < nm.size() && ((unsigned char)nm[e] & 0xC0) == 0x80) e++;
            const gfx::Font& lf = dz(DZ_CH_NAME);
            rn.text(lf, nm.substr(0, e), cx0 + (a - lf.text_width(nm.substr(0, e))) / 2,
                    ay + (a - lf.line_height()) / 2, kWhite);
        }
        bool fav = !cid.empty() && fav_ids_.count(cid);
        const gfx::Font& pf = dz(DZ_CM_NAME);
        std::string pl = i18n::tr(fav ? S::Subscribed : S::Subscribe);
        float pw = pf.text_width(pl) + (fav ? 24 * u + 10 * u : 0) + 48 * u, ph = 52 * u;
        gfx::Rect pr{W - 32 * u - pw, ay + 22 * u, pw, ph};
        rn.round_rect(pr, ph / 2, fav ? kSurf2 : kWhite);
        float px = pr.x + 24 * u;
        if (fav) { bos_icon(rn, "checkc", px, pr.y + (ph - 24 * u) / 2, 24 * u, gfx::Color::rgb(0x30D158)); px += 34 * u; }
        rn.text(pf, pl, px, pr.y + (ph - pf.line_height()) / 2, fav ? kWhite : kBg);
        const gfx::Font &nf = dz(DZ_CH_NAME), &hf = dz(DZ_SHEET_M);
        float nx = cx0 + a + 22 * u, nw = pr.x - 20 * u - nx;
        std::string name = channel_info_.name.empty() ? query_ : channel_info_.name;
        rn.text(nf, nf.ellipsize(name, nw), nx, ay + 4 * u, kWhite);
        std::string line;
        for (const std::string& p : {channel_info_.handle, channel_info_.subs_text, channel_info_.video_count_text})
            if (!p.empty()) line += (line.empty() ? "" : " \xC2\xB7 ") + p;
        rn.text(hf, hf.ellipsize(line, nw), nx, ay + 4 * u + nf.line_height(), kText2);
    }
    rn.round_rect({cx0, top_y, 220 * u, pill_h}, 24 * u, kSurf);
    bos_icon(rn, "search", cx0 + 18 * u, top_y + (pill_h - 24 * u) / 2, 24 * u, kText2);
    std::string q = (!query_.empty() && !in_channel_view_) ? query_ : std::string(i18n::tr(S::Search));
    const gfx::Font& sf = dz(DZ_SEARCH);
    rn.text(sf, sf.ellipsize(q, 220 * u - 70 * u), cx0 + 52 * u, top_y + (pill_h - sf.line_height()) / 2, kText2);
    float chip_x = cx0 + 220 * u + 12 * u, right = W - 32 * u;
    {   // quality badge: 20/600 text2, 1px #38383A, radius 10, padding 4 10
        int mh = effective_max_height();
        std::string qb = mh > 0 ? std::to_string(mh) + "p" : std::string("Auto");
        const gfx::Font& bf = dz(DZ_BADGE);
        float bw = bf.text_width(qb) + 20 * u, bh = bf.line_height() + 8 * u;
        gfx::Rect br{right - bw, top_y + (pill_h - bh) / 2, bw, bh};
        rn.round_rect(br, 10 * u, kSep);
        rn.round_rect({br.x + u, br.y + u, br.w - 2 * u, br.h - 2 * u}, 9 * u, kBg);
        rn.text(bf, qb, br.x + 10 * u, br.y + 4 * u, kText2);
        right = br.x - 12 * u;
    }
    if (channel_tabs_active() || home_tabs_active() || search_tabs_active()) {
        int active = channel_tabs_active() ? chan_tab_ : search_tabs_active() ? search_tab_ : home_tab_;
        const S kTabs[]       = {S::TabAll, S::TabVideos, S::TabShorts, S::TabPosts, S::TabPlaylists};
        const S kSearchTabs[] = {S::TabAll, S::TabVideos, S::TabShorts, S::FilterChannels, S::TabPlaylists};
        const S* tabs = search_tabs_active() ? kSearchTabs : kTabs;
        float ch = 48 * u, cy = top_y, words = 0;
        for (int i = 0; i < 5; ++i) words += dz(i == active ? DZ_CHIP_SEL : DZ_CHIP).text_width(i18n::tr(tabs[i]));
        // padding 22 as drawn; less when the five do not fit, down to 12
        float padx = std::max(12 * u, std::min(22 * u, (right - chip_x - words - 4 * 10 * u) / 10));
        float xs[5], ws[5];
        int shown = 0;
        for (int i = 0; i < 5; ++i) {   // the chips first, then the white pill (it glides, 150 ms), then the words
            const gfx::Font& f = dz(i == active ? DZ_CHIP_SEL : DZ_CHIP);
            float cw = f.text_width(i18n::tr(tabs[i])) + 2 * padx;
            if (chip_x + cw > right) break;
            rn.round_rect({chip_x, cy, cw, ch}, 24 * u, kSurf);
            xs[i] = chip_x; ws[i] = cw; shown = i + 1;
            chip_x += cw + 10 * u;
        }
        if (active >= 0 && active < shown) {
            long set = channel_tabs_active() ? 1 : search_tabs_active() ? 2 : 3;
            mo::Box b = g_chip_.at(set, active, {xs[active], cy, ws[active], ch});
            rn.round_rect({b.x, b.y, b.w, b.h}, 24 * u, kWhite);
        }
        for (int i = 0; i < shown; ++i) {
            bool st = i == active;
            const gfx::Font& f = dz(st ? DZ_CHIP_SEL : DZ_CHIP);
            rn.text(f, i18n::tr(tabs[i]), xs[i] + padx, cy + (ch - f.line_height()) / 2, st ? kBg : kText2);
        }
    } else {
        std::string page = in_channel_view_ ? query_ : tr_view_label(view_label_);
        if (refresh_running_) page = i18n::tr(S::Loading);
        rn.text(rf, rf.ellipsize(page, right - chip_x), chip_x, top_y + (pill_h - rf.line_height()) / 2, kWhite);
    }
}

void App::design_browse_hints(gfx::Renderer& rn) {
    using S = i18n::Str;
    if (results_.empty()) {
        design_hint_bar(rn, {{"B", i18n::tr(S::HintBack)}, {"Y", i18n::tr(S::HintSearch)}},
                        {{"START", i18n::tr(S::HintMenu)}});
    } else if (in_channel_view_) {
        bool fav = !channel_info_.channel_id.empty() && fav_ids_.count(channel_info_.channel_id);
        const yt::SearchResult* v = sel_ >= 0 && sel_ < (int)results_.size() ? &results_[sel_] : nullptr;
        S a = v && v->is_post() && v->video_id.empty() ? S::HintReadPost : S::HintPlay;
        design_hint_bar(rn, {{"A", i18n::tr(a)}, {"B", i18n::tr(S::HintBack)},
                             {"X", i18n::tr(fav ? S::Unfollow : S::Subscribe)}},
                        {{"L1 R1", i18n::tr(S::HintTab)}});
    } else {
        const yt::SearchResult* v = sel_ >= 0 && sel_ < (int)results_.size() ? &results_[sel_] : nullptr;
        S a = v && v->is_post() && v->video_id.empty() ? S::HintReadPost : S::HintPlay;
        design_hint_bar(rn, {{"A", i18n::tr(a)}, {"B", i18n::tr(S::HintBack)},
                             {"X", i18n::tr(S::HintFollow)}, {"Y", i18n::tr(S::HintSearch)}},
                        {{"SELECT", i18n::tr(S::HintOptions)}});
    }
}

// Nothing to show: one line 36/700 white and up to two 26 text2, centred in the content area.
bool App::browse_empty_overlay(gfx::Renderer& rn) {
    if (!results_.empty()) return false;
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    const char* l1; const char* l2 = ""; const char* l3 = "";
    if (retry_pending_ || (refresh_running_ && retry_attempt_ > 0)) {
        l1 = i18n::tr(S::WaitingNetwork); l2 = i18n::tr(S::Reconnecting);
    } else if (refresh_running_) {
        l1 = i18n::tr(S::Loading);
    } else if (channel_tabs_active() || (home_tabs_active() && !home_items_.empty()) ||
               (search_tabs_active() && !search_base_.empty())) {
        l1 = i18n::tr(S::NothingInTab); l2 = i18n::tr(S::SwitchTabsHint);
    } else if (view_label_ == "Favorite Channels") {
        l1 = i18n::tr(S::NoFavorites); l2 = i18n::tr(S::FavHint2); l3 = i18n::tr(S::FavHint3);
    } else if (view_label_ == "Favorite Playlists") {
        l1 = i18n::tr(S::NoFavPlaylists); l2 = i18n::tr(S::FavPlHint2);
    } else if (view_label_ == "Watch Later") {
        l1 = i18n::tr(S::WatchLaterEmpty); l2 = i18n::tr(S::WlHint2); l3 = i18n::tr(S::WlHint3);
    } else if (view_label_ == "History") {
        l1 = i18n::tr(S::NoHistory); l2 = i18n::tr(S::HistHint2); l3 = i18n::tr(S::HistHint3);
    } else {
        l1 = query_.empty() ? i18n::tr(S::NoVideosYet) : i18n::tr(S::NoResults);
        l2 = i18n::tr(S::SearchHint);
        l3 = query_.empty() ? i18n::tr(S::HomeHint3) : i18n::tr(S::SearchHint3);
    }
    const gfx::Font &tf = dz(DZ_PANEL_T), &bf = dz(DZ_DESC);
    float top = browse_rows_top(), bottom = H - 64 * u;
    float bh = tf.line_height() + (l2[0] ? 12 * u + bf.line_height() : 0) + (l3[0] ? 4 * u + bf.line_height() : 0);
    float y = top + (bottom - top - bh) / 2;
    std::string s1 = tf.ellipsize(l1, W - 80 * u);
    rn.text(tf, s1, (W - tf.text_width(s1)) / 2, y, kWhite);
    y += tf.line_height() + 12 * u;
    for (const char* l : {l2, l3}) {
        if (!l[0]) continue;
        std::string s = bf.ellipsize(l, W - 80 * u);
        rn.text(bf, s, (W - bf.text_width(s)) / 2, y, kText2);
        y += bf.line_height() + 4 * u;
    }
    return true;
}

App::GridMetrics App::grid_metrics() const {
    GridMetrics m;
    const float u = win_->height() / 768.f;
    m.s = u;
    m.hbar = browse_rows_top();
    m.pad = 32 * u;
    m.gutter = 22 * u;
    m.cardw = (win_->width() - m.pad * 2 - m.gutter * (cols_ - 1)) / cols_;
    m.thumbh = m.cardw * 9.f / 16.f;
    m.meta_h = 12 * u + dz(DZ_CARD).line_height() + 2 * u + dz(DZ_META).line_height();
    m.cardh = m.thumbh + m.meta_h;
    m.rowstep = m.cardh + 28 * u;
    m.tabs_h = 0;
    m.top = m.hbar + 20 * u;
    m.fh = 64 * u;
    return m;
}

void App::render_grid(gfx::Renderer& rn) {
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.clear(kBg);
    if (!browse_empty_overlay(rn)) {
        GridMetrics m = grid_metrics();
        int n = (int)results_.size();
        int first_row = std::max(0, (int)((scroll_ - m.top) / m.rowstep) - 3);
        int last_row = (int)((scroll_ - m.top + H) / m.rowstep) + 3;
        for (int i = first_row * cols_; i < std::min(n, (last_row + 1) * cols_); ++i) {
            float x = m.pad + (i % cols_) * (m.cardw + m.gutter);
            float y = m.top + (i / cols_) * m.rowstep - scroll_;
            if (y + m.cardh > -2 * m.rowstep && y < H + 2 * m.rowstep) {   // fetch two rows around the screen
                const yt::SearchResult& pv = results_[i];
                if (!pv.thumbnail_url.empty()) thumbs_.request(pv.thumbnail_url);
                else if (pv.is_channel()) { std::string a = chan_meta_.avatar(pv.channel_id);
                                            if (!a.empty()) thumbs_.request(a); }
            }
            if (y + m.cardh < m.hbar - 20 * u || y > H) continue;
            design_card(rn, i, x, y, m.cardw, m.thumbh, i == sel_ && !tab_focus_);
        }
    }
    design_browse_top(rn, 32 * u);
    design_browse_hints(rn);
    design_toast(rn);
    rn.end();
}

// Under the centred picture of the strips: the title 30/700, the meta 24 text2, "n / N" 18 text2.
void App::design_center_meta(gfx::Renderer& rn, float y) {
    const int W = win_->width();
    const float u = win_->height() / 768.f;
    const yt::SearchResult& v = results_[sel_];
    const gfx::Font &tf = dz(DZ_ROW), &mf = dz(DZ_SHEET_M), &pf = dz(DZ_META);
    std::string t = tf.ellipsize(v.is_post() ? v.title.substr(0, v.title.find('\n')) : v.title, W * 0.8f);
    rn.text(tf, t, (W - tf.text_width(t)) / 2, y, kWhite);
    y += tf.line_height() + 4 * u;
    std::string m = mf.ellipsize(card_meta(v), W * 0.8f);
    rn.text(mf, m, (W - mf.text_width(m)) / 2, y, kText2);
    y += mf.line_height() + 10 * u;
    std::string pos = std::to_string(sel_ + 1) + " / " + std::to_string(results_.size());
    rn.text(pf, pos, (W - pf.text_width(pos)) / 2, y, kText2);
}

// The strips' visible items, farthest first (the near ones draw over them).
void App::strip_visible(float reach) {
    int n = (int)results_.size();
    vis_.clear();
    int lo = std::max(0, (int)std::floor(carousel_pos_ - reach));
    int hi = std::min(n - 1, (int)std::ceil(carousel_pos_ + reach));
    for (int i = lo; i <= hi; ++i)
        if (std::abs(i - carousel_pos_) <= reach) vis_.push_back(i);
    std::sort(vis_.begin(), vis_.end(), [&](int a, int b) {
        return std::abs(a - carousel_pos_) > std::abs(b - carousel_pos_); });
    for (int i = std::max(0, sel_ - 5); i < std::min(n, sel_ + 6); ++i)
        if (!results_[i].thumbnail_url.empty()) thumbs_.request(results_[i].thumbnail_url);
}

// Carousel (§5.3): the focused picture big in the middle with the ring, the others smaller and dimmer beside it,
// apart (no overlap), so every one keeps its rounded corners.
void App::render_carousel(gfx::Renderer& rn) {
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.clear(kBg);
    if (!browse_empty_overlay(rn)) {
        update_carousel_anim();
        float top = browse_rows_top();
        float bw = W * 0.44f, bh = bw * 9.f / 16.f, cx = W / 2.f, cy = top + 40 * u + bh / 2;
        float step = bw * 0.91f;
        strip_visible(2.6f);
        for (int i : vis_) {
            float d = i - carousel_pos_, dist = std::abs(d);
            float sc = std::max(0.5f, 1.f - dist * 0.3f), a = std::max(0.35f, 1.f - dist * 0.45f);
            float w = bw * sc, h = bh * sc;
            gfx::Rect r{cx + d * step - w / 2, cy - h / 2, w, h};
            bool foc = i == sel_ && dist < 0.5f && !tab_focus_;
            design_thumb(rn, results_[i], r, 18 * u * sc, a);
            if (foc) design_ring(rn, r, 18 * u);
        }
        design_center_meta(rn, cy + bh / 2 + 32 * u);
    }
    design_browse_top(rn, 32 * u);
    design_browse_hints(rn);
    design_toast(rn);
    rn.end();
}

// 3D carousel: the centre picture flat and large with the ring, the side ones turned inward and receding.
void App::render_carousel3d(gfx::Renderer& rn) {
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.clear(kBg);
    if (!browse_empty_overlay(rn)) {
        update_carousel_anim();
        float top = browse_rows_top();
        float cw = W * 0.42f, chh = cw * 9.f / 16.f, cx = W / 2.f, cy = top + 40 * u + chh / 2;
        float spacing = cw * 0.56f;
        strip_visible(4.5f);
        const float kMaxAng = 1.05f, kPersp = 0.32f;
        for (int i : vis_) {
            float d = i - carousel_pos_, dist = std::abs(d);
            float sc = std::max(0.62f, 1.f - dist * 0.10f);
            float hw = cw * 0.5f * sc, hh = chh * 0.5f * sc, x = cx + d * spacing;
            float alpha = std::max(0.25f, 1.f - dist * 0.24f);
            if (dist < 0.12f) {
                gfx::Rect r{x - hw, cy - hh, hw * 2, hh * 2};
                design_thumb(rn, results_[i], r, 18 * u, 1.f);
                if (!tab_focus_) design_ring(rn, r, 18 * u);
                continue;
            }
            float ang = std::max(-kMaxAng, std::min(kMaxAng, d)) * 0.9f;
            float cosA = std::cos(ang), sinA = std::sin(ang);
            float lX = x - hw * cosA, rX = x + hw * cosA, lY = hh * (1.f + kPersp * sinA), rY = hh * (1.f - kPersp * sinA);
            const auto& v = results_[i];
            gfx::Texture* tex = v.thumbnail_url.empty() ? nullptr : thumbs_.get(v.thumbnail_url);
            if (tex) rn.textured_quad4(lX, cy - lY, rX, cy - rY, rX, cy + rY, lX, cy + lY, *tex, gfx::Color{1, 1, 1, alpha});
            else rn.quad4(lX, cy - lY, rX, cy - rY, rX, cy + rY, lX, cy + lY, kSurf.with_a(alpha));
        }
        design_center_meta(rn, cy + chh / 2 + 32 * u);
    }
    design_browse_top(rn, 32 * u);
    design_browse_hints(rn);
    design_toast(rn);
    rn.end();
}

// Coverflow: side pictures parked at a fixed inward tilt, stacked close; the moving one folds flat at the centre.
void App::render_coverflow(gfx::Renderer& rn) {
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.clear(kBg);
    if (!browse_empty_overlay(rn)) {
        update_carousel_anim();
        float top = browse_rows_top();
        float cw = W * 0.42f, chh = cw * 9.f / 16.f, cx = W / 2.f, cy = top + 40 * u + chh / 2;
        const float kTilt = 1.15f;
        float parkX = cw * 0.62f, stackX = cw * 0.28f;
        strip_visible(6.5f);
        for (int i : vis_) {
            float d = i - carousel_pos_, ad = std::abs(d), sgn = d < 0 ? -1.f : 1.f;
            float slide = std::min(ad, 1.f), extra = std::max(0.f, ad - 1.f);
            float ang = kTilt * (d < 0 ? -slide : slide);
            float scale = 1.f - 0.12f * slide - 0.03f * std::min(extra, 4.f);
            float hw = cw * 0.5f * scale, hh = chh * 0.5f * scale;
            float x = cx + sgn * (parkX * slide + stackX * extra);
            float alpha = std::max(0.28f, 1.f - 0.10f * slide - 0.18f * std::min(extra, 4.f));
            if (ad < 0.10f) {
                gfx::Rect r{x - hw, cy - hh, hw * 2, hh * 2};
                design_thumb(rn, results_[i], r, 18 * u, 1.f);
                if (!tab_focus_) design_ring(rn, r, 18 * u);
                continue;
            }
            float cosA = std::cos(ang), sinA = std::sin(ang), persp = 0.35f;
            float lX = x - hw * cosA, rX = x + hw * cosA, lY = hh * (1.f - persp * sinA), rY = hh * (1.f + persp * sinA);
            const auto& v = results_[i];
            gfx::Texture* tex = v.thumbnail_url.empty() ? nullptr : thumbs_.get(v.thumbnail_url);
            if (tex) rn.textured_quad4(lX, cy - lY, rX, cy - rY, rX, cy + rY, lX, cy + lY, *tex, gfx::Color{1, 1, 1, alpha});
            else rn.quad4(lX, cy - lY, rX, cy - rY, rX, cy + rY, lX, cy + lY, kSurf.with_a(alpha));
        }
        design_center_meta(rn, cy + chh / 2 + 32 * u);
    }
    design_browse_top(rn, 32 * u);
    design_browse_hints(rn);
    design_toast(rn);
    rn.end();
}

// A §5.7 sheet of plain rows over the page (60 % black behind): title 34/700, a note 24 text2, rows 88 (40/500),
// the focused row on the focus colour; a danger row's words in red.
void App::design_sheet(gfx::Renderer& rn, const std::string& heading, const std::string& note,
                       const std::vector<SheetRow>& rows, int sel, const Hints& right, const Hints& left) {
    bos_refresh();
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f, bottom = H - 64 * u, rh = 88 * u, padx = 40 * u;
    float k_in = ap_sheet_.k(220);
    rn.quad({0, 64 * u, (float)W, bottom - 64 * u}, kBg.with_a(0.6f * k_in));
    const gfx::Font &hf = dz(DZ_SHEET_T), &nf = dz(DZ_SHEET_M);
    int n = (int)rows.size();
    float head = 24 * u + hf.line_height() + (note.empty() ? 0 : nf.line_height()) + 16 * u;
    float max_list = bottom - 104 * u - head - 28 * u;
    int vis = std::max(1, std::min(n, (int)(max_list / rh)));
    float sh = head + vis * rh + 28 * u, top = bottom - sh;
    rn.set_xform(0, (1 - k_in) * (sh + 40 * u));
    rn.round_rect({0, top, (float)W, sh + 40 * u}, 32 * u, kSurf);
    rn.text(hf, hf.ellipsize(heading, W - 2 * padx), padx, top + 24 * u, kWhite);
    if (!note.empty()) rn.text(nf, nf.ellipsize(note, W - 2 * padx), padx, top + 24 * u + hf.line_height(), kText2);
    int first = n > vis ? std::min(std::max(0, sel - vis / 2), n - vis) : 0;
    float y = top + head;
    if (sel >= first && sel < first + vis) {
        gfx::Rect r{padx - 8 * u, y + (sel - first) * rh, W - 2 * padx + 16 * u, rh};
        float dw = r.w * 0.02f, dh = r.h * 0.02f;
        focus_fill(rn, g_sheet_, (long)std::hash<std::string>{}(heading), sel,
                   {r.x - dw, r.y - dh, r.w + 2 * dw, r.h + 2 * dh}, 22 * u);
    }
    for (int k = 0; k < vis && first + k < n; ++k) {
        int i = first + k;
        gfx::Rect r{padx - 8 * u, y + k * rh, W - 2 * padx + 16 * u, rh};
        bool foc = i == sel;
        if (!foc && k + 1 < vis && i + 1 < n && i + 1 != sel) rn.quad({r.x + 28 * u, r.y + r.h - 1, r.w - 28 * u, std::max(1.f, u)}, kSep);
        gfx::Color tc = foc ? bos_.onfocus : rows[i].danger ? kDanger : kWhite;
        const gfx::Font &lf = dz(foc ? DZ_SET_LABEL_F : DZ_SET_LABEL), &vf = dz(DZ_SET_VALUE);
        float lx = r.x + 28 * u, rx = r.x + r.w - 24 * u, cy = r.y + r.h / 2;
        if (rows[i].icon) {
            bos_icon(rn, rows[i].icon, lx, cy - 16 * u, 32 * u, tc);
            lx += 48 * u;
        }
        if (!rows[i].value.empty()) {
            std::string v = vf.ellipsize(rows[i].value, r.w * 0.4f);
            rn.text(vf, v, rx - vf.text_width(v), cy - vf.line_height() / 2, foc ? bos_.onfocus : kText2);
            rx -= vf.text_width(v) + 20 * u;
        }
        rn.text(lf, lf.ellipsize(rows[i].label, rx - lx), lx, cy - lf.line_height() / 2, tc);
    }
    rn.set_xform(0, 0);
    rn.quad({0, bottom, (float)W, (float)H - bottom}, kBg);   // the sheet goes under the hint bar
    design_hint_bar(rn, right, left);
}

// Opening a video: the page dims to 60 % black between the bars; the spinner in the focus colour, "Loading" 26
// white and the title 24 text2 under it.
void App::render_loading(gfx::Renderer& rn) {
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.quad({0, 64 * u, (float)W, (float)H - 128 * u}, kBg.with_a(0.6f));
    float cy = H / 2.f - 30 * u;
    draw_spinner(rn, W / 2.f, cy, 34 * u, bos_.focus);
    const gfx::Font &tf = dz(DZ_TOAST), &mf = dz(DZ_SHEET_M);
    std::string msg = i18n::tr(i18n::Str::Loading);
    float y = cy + 56 * u;
    rn.text(tf, msg, (W - tf.text_width(msg)) / 2, y, kWhite);
    std::string t = mf.ellipsize(loading_title_, W * 0.7f);
    rn.text(mf, t, (W - mf.text_width(t)) / 2, y + tf.line_height() + 4 * u, kText2);
    rn.end();
}

// ---------- the resume question ----------
void App::render_resume_prompt(gfx::Renderer& rn) {
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    rn.begin(W, H);
    int m = (int)resume_prompt_pos_ / 60, sec = (int)resume_prompt_pos_ % 60;
    char tb[16];
    std::snprintf(tb, sizeof tb, "%d:%02d", m, sec);
    design_sheet(rn, resume_prompt_item_.title, "",
                 {{std::string(i18n::tr(S::ResumeFrom)) + " " + tb, "", false, "play"},
                  {i18n::tr(S::StartOver), "", false, "repeat"}},
                 resume_prompt_sel_, {{"A", i18n::tr(S::HintSelect)}, {"B", i18n::tr(S::HintClose)}});
    rn.end();
}

// B on Home: leave YouTube? (the first row leaves, red; B or the second row stays)
void App::open_quit_prompt() {
    quit_prompt_open_ = true;
    quit_prompt_sel_ = 0;   // ออก first (user 2026-12-09); B is always ยกเลิก
    quit_prompt_f_ = quit_prompt_from_ = 0;
    quit_prompt_t0_ = SDL_GetTicks(), quit_prompt_ft_ = 0, quit_prompt_close_ = 0;
}

// "Leave YouTube?" as the Brick OS leave box (DESIGN 5.7 "Leave popup", the same as every app's BOS_askQuit): the
// page dims to 60 % black between the bars while the box pops up from 88 % past its size and settles (240 ms); the
// §7.1 card, 660 wide, surface, radius 28: a danger circle 88 with power, the question 40/700 centred, two buttons
// side by side 80 high: ออก (danger words) and ยกเลิก. The focus starts on ออก and glides 120 ms; on ออก it is red
// with white words. Closing (B, or ยกเลิก): it shrinks to 94 % and fades with the dim, 160 ms.
void App::render_quit_prompt(gfx::Renderer& rn) {
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    unsigned now = SDL_GetTicks();
    auto out3 = [](float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1 - (1 - t) * (1 - t) * (1 - t); };
    float dim = 1, scale = 1, alpha = 1;
    if (quit_prompt_close_) {
        float t = (now - quit_prompt_close_) / 160.f;
        if (t >= 1) { quit_prompt_open_ = false; quit_prompt_close_ = 0; return; }
        float e = out3(t);
        dim = 1 - e, scale = 1 - 0.06f * e, alpha = 1 - e;
    } else {
        float t = (now - quit_prompt_t0_) / 240.f;
        if (t < 1) {
            float c3 = 2.2f, c1 = 1.2f, x = t - 1;   // the kit's BOS_easeBack(t, 1.2)
            dim = out3(t), scale = 0.88f + 0.12f * (1 + c3 * x * x * x + c1 * x * x), alpha = std::min(1.f, t * 2.5f);
        }
    }
    {   // the focus glides 120 ms between the buttons
        float t = quit_prompt_ft_ ? (now - quit_prompt_ft_) / 120.f : 1;
        quit_prompt_f_ = quit_prompt_from_ + (quit_prompt_sel_ - quit_prompt_from_) * out3(t);
    }
    bos_refresh();
    rn.begin(W, H);
    rn.quad({0, 64 * u, (float)W, H - 128 * u}, gfx::Color{0, 0, 0, 0.6f * dim});
    const gfx::Font &tf = dz(DZ_DLG_T), &bf = dz(DZ_DLG_B);
    const float bw0 = 660 * u, pad = 40 * u, circ = 88 * u, bh0 = 80 * u, gap0 = 24 * u;
    std::string head = tf.ellipsize(i18n::tr(S::QuitAsk), bw0 - 2 * pad);
    float h0 = pad + circ + 22 * u + tf.line_height() + 32 * u + bh0 + pad;
    float cx = W / 2.f, cy = 64 * u + (H - 128 * u) * 0.47f;
    auto X = [&](float x) { return cx + (x - cx) * scale; };
    auto Y = [&](float y) { return cy + (y - cy) * scale; };
    float x0 = cx - bw0 / 2, y0 = cy - h0 / 2;
    auto A = [&](gfx::Color c) { return c.with_a(c.a * alpha); };
    rn.round_rect({X(x0), Y(y0), bw0 * scale, h0 * scale}, 28 * u * scale, A(kSurf));
    float ty = y0 + pad;
    rn.round_rect({X(cx - circ / 2), Y(ty), circ * scale, circ * scale}, circ / 2 * scale, A(kDanger));
    float ic = 50 * u * scale;
    bos_icon(rn, "power", X(cx) - ic / 2, Y(ty + circ / 2) - ic / 2, ic, A(kWhite));
    ty += circ + 22 * u;
    float ta = alpha * alpha;   // the words come in a little after the box (they do not scale)
    rn.text(tf, head, X(cx) - tf.text_width(head) / 2, Y(ty + tf.line_height() / 2) - tf.line_height() / 2,
            kWhite.with_a(ta));
    float by = y0 + h0 - pad - bh0, bw = (bw0 - 2 * pad - gap0) / 2;
    for (int i = 0; i < 2; ++i)
        rn.round_rect({X(x0 + pad + i * (bw + gap0)), Y(by), bw * scale, bh0 * scale}, bh0 / 2 * scale, A(kSurf2));
    int near = quit_prompt_f_ < 0.5f ? 0 : 1;
    float fx = x0 + pad + quit_prompt_f_ * (bw + gap0);
    rn.round_rect({X(fx), Y(by), bw * scale, bh0 * scale}, bh0 / 2 * scale, A(near == 0 ? kDanger : bos_.focus));
    const char* words[2] = {i18n::tr(S::QuitLeave), i18n::tr(S::QuitStay)};
    for (int i = 0; i < 2; ++i) {
        gfx::Color c = i == near ? (i == 0 ? kWhite : bos_.onfocus) : i == 0 ? kDanger : kWhite;
        std::string w = words[i];
        float mx = x0 + pad + i * (bw + gap0) + bw / 2, my = by + bh0 / 2;
        rn.text(bf, w, X(mx) - bf.text_width(w) / 2, Y(my) - bf.line_height() / 2, c.with_a(c.a * ta));
    }
    if (!quit_prompt_close_)
        design_hint_bar(rn, {{"A", i18n::tr(S::HintSelect)}, {"B", i18n::tr(S::QuitStay)}});
    rn.end();
}

// ---------- cast: the device picker, linked devices, the remote ----------
void App::render_cast_picker(gfx::Renderer& rn) {
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    bool link = cast_picker_mode_ == PickerMode::Link;
    rn.begin(W, H);
    std::vector<SheetRow> rows;
    for (const auto& d : cast_devices_)
        rows.push_back({d.name, (!link && d.kind == yt::Cast::Kind::CastDevice && d.screen_id.empty()) ? "Chromecast" : "",
                        false, "tv"});
    if (!link) rows.push_back({i18n::tr(S::CastAddDevice), "", false, "plus"});
    const char* note = cast_disc_running_ ? i18n::tr(S::CastSearching)
                     : cast_play_running_ ? i18n::tr(S::CastConnecting)
                     : cast_devices_.empty() ? i18n::tr(S::CastNoDevices) : "";
    design_sheet(rn, i18n::tr(link ? S::CastAddDevice : S::MenuCastToDevice), note, rows, cast_sel_,
                 {{"A", i18n::tr(S::HintSelect)}, {"B", i18n::tr(S::HintClose)}});
    rn.end();
}

// The remote: "Casting to <TV>" 24 text2, the title 36/700, a 128 primary circle with play / pause, the time,
// the volume pill; the hint bar.
void App::render_remote(gfx::Renderer& rn) {
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.clear(kBg);
    design_status_bar(rn);
    const gfx::Font &mf = dz(DZ_SHEET_M), &tf = dz(DZ_PANEL_T), &vf = dz(DZ_SET_VALUE), &pf = dz(DZ_TOAST);
    float y = 150 * u;
    std::string to = mf.ellipsize(std::string(i18n::tr(S::CastingTo)) + "  " + cast_name_, W - 80 * u);
    bos_icon(rn, "cast", (W - mf.text_width(to)) / 2 - 40 * u, y + (mf.line_height() - 28 * u) / 2, 28 * u, kText2);
    rn.text(mf, to, (W - mf.text_width(to)) / 2, y, kText2);
    y += mf.line_height() + 14 * u;
    std::string t = tf.ellipsize(cast_target_title_, W - 120 * u);
    rn.text(tf, t, (W - tf.text_width(t)) / 2, y, kWhite);
    y += tf.line_height() + 40 * u;
    float d = 128 * u, cx = W / 2.f;
    rn.round_rect({cx - d / 2, y, d, d}, d / 2, bos_.primary);
    bos_icon(rn, cast_paused_ ? "play" : "pause", cx - 32 * u, y + d / 2 - 32 * u, 64 * u, bos_.onprimary);
    y += d + 28 * u;
    int p = (int)cast_est_pos();
    char tb[16];
    std::snprintf(tb, sizeof tb, "%d:%02d", p / 60, p % 60);
    rn.text(vf, tb, (W - vf.text_width(tb)) / 2, y, kWhite);
    y += vf.line_height() + 16 * u;
    std::string vol = std::to_string(cast_vol_) + "%";
    float pw = 32 * u + 12 * u + pf.text_width(vol) + 48 * u, ph = 52 * u;
    gfx::Rect pr{(W - pw) / 2, y, pw, ph};
    rn.round_rect(pr, ph / 2, kSurf2);
    bos_icon(rn, cast_vol_ > 0 ? "sound" : "mute", pr.x + 24 * u, pr.y + (ph - 32 * u) / 2, 32 * u, kWhite);
    rn.text(pf, vol, pr.x + 24 * u + 32 * u + 12 * u, pr.y + (ph - pf.line_height()) / 2, kWhite);
    design_hint_bar(rn, {{"A", i18n::tr(S::HintPlayPause)}, {"B", i18n::tr(S::HintStopCast)}},
                    {{"\xE2\x86\x90\xE2\x86\x92", i18n::tr(S::HintSeek)}, {"\xE2\x86\x91\xE2\x86\x93", i18n::tr(S::HintVolume)}});
    design_toast(rn);
    rn.end();
}

// ---------- Post page (brick-os board v2-YouTubePost) ----------
std::string App::post_likes(const std::string& raw) const {
    static const std::string suf = " likes";
    if (raw.size() <= suf.size() || raw.compare(raw.size() - suf.size(), suf.size(), suf) != 0) return raw;
    std::string n = raw.substr(0, raw.size() - suf.size());
    char buf[96];
    std::snprintf(buf, sizeof buf, i18n::tr(i18n::Str::PostLikes), n.c_str());
    return buf;
}

// The pictures move like the carousel: a critically damped spring toward the one shown (settles in about 0.2 s).
void App::update_post_spring() {
    unsigned now = SDL_GetTicks();
    float dt = post_img_last_ ? (now - post_img_last_) / 1000.f : 0.016f;
    post_img_last_ = now;
    if (dt > 0.05f) dt = 0.05f;
    const float om = 2.f / 0.20f, x = om * dt, ex = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
    float target = (float)post_img_, chg = post_img_pos_ - target, tmp = (post_img_vel_ + om * chg) * dt;
    post_img_vel_ = (post_img_vel_ - om * tmp) * ex;
    post_img_pos_ = target + (chg + tmp) * ex;
    if (std::abs(post_img_pos_ - target) < 0.001f && std::abs(post_img_vel_) < 0.02f) {
        post_img_pos_ = target; post_img_vel_ = 0; post_img_last_ = 0;
    }
}

// A picture of the post fitted whole (contain) into r, on the surface colour with rounded corners.
static void fit_texture(gfx::Renderer& rn, const gfx::Texture& t, const gfx::Rect& r) {
    float k = std::min(r.w / t.width(), r.h / t.height());
    float w = t.width() * k, h = t.height() * k;
    rn.textured({r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h}, t);
}

// The full-screen picture asks for a bigger copy (=s1024) of the same picture.
static std::string big_url(const std::string& u) {
    size_t p = u.find("=s");
    if (p == std::string::npos) return u;
    size_t e = p + 2;
    while (e < u.size() && std::isdigit((unsigned char)u[e])) ++e;
    return u.substr(0, p) + "=s1024" + u.substr(e);
}

// Pictures left (480 square, "k / n" and dots under them), the author, age and likes and the whole text right
// (↑↓), then the buttons [เล่นคลิป] [ความคิดเห็น]. Y: the picture full screen (←→ still change it, B back).
void App::render_post(gfx::Renderer& rn) {
    using S = i18n::Str;
    const int W = win_->width(), H = win_->height();
    const float u = H / 768.f;
    bos_refresh();
    rn.begin(W, H);
    rn.quad({0, 0, (float)W, (float)H}, kBg);
    update_post_spring();
    const yt::SearchResult& p = post_item_;
    const int nimg = (int)post_images_.size();
    auto badge = [&](float cx, float y, int k) {
        const gfx::Font& bf = dz(DZ_BADGE);
        std::string t = std::to_string(k + 1) + " / " + std::to_string(nimg);
        float bw = bf.text_width(t) + 24 * u, bh = 34 * u;
        rn.round_rect({cx - bw / 2, y, bw, bh}, bh / 2, kBg.with_a(0.72f));
        rn.text(bf, t, cx - bf.text_width(t) / 2, y + (bh - bf.line_height()) / 2, kWhite);
    };
    int k0 = std::max(0, (int)std::floor(post_img_pos_) - 1), k1 = std::min(nimg - 1, (int)std::ceil(post_img_pos_) + 1);

    if (post_full_ && nimg > 0) {   // the picture, whole, between the bars
        design_status_bar(rn, i18n::tr(S::TabPosts));
        float top = 64 * u, ah = H - 128 * u;
        for (int k = k0; k <= k1; ++k) {
            gfx::Rect r{(k - post_img_pos_) * W, top, (float)W, ah};
            std::string bu = big_url(post_images_[k]);
            thumbs_.request(bu);
            gfx::Texture* t = thumbs_.get(bu);
            if (!t) t = thumbs_.get(post_images_[k]);   // the smaller one until the big one is in
            if (t) fit_texture(rn, *t, r);
        }
        if (nimg > 1) badge(W / 2.f, top + 16 * u, post_img_);
        Hints left;
        if (nimg > 1) left.push_back({"\xE2\x86\x90\xE2\x86\x92", i18n::tr(S::HintPictures)});
        design_hint_bar(rn, {{"B", i18n::tr(S::HintBack)}}, left);
        rn.end();
        return;
    }

    const float top = 64 * u + 16 * u, box = 480 * u, bx = 32 * u;
    bool pics = nimg > 0, clip = post_has_video_ && !pics;
    if (pics) {
        for (int k = k0; k <= k1; ++k) {
            gfx::Rect r{bx + (k - post_img_pos_) * (box + 24 * u), top, box, box};
            rn.round_rect(r, 24 * u, kSurf);
            if (gfx::Texture* t = thumbs_.get(post_images_[k])) fit_texture(rn, *t, r);
            rn.round_corners(r, 24 * u, kBg);
        }
        rn.quad({0, top - 2 * u, bx, box + 4 * u}, kBg);   // what slid out of the box
        rn.quad({bx + box, top - 2 * u, W - bx - box, box + 4 * u}, kBg);
        if (nimg > 1) {
            badge(bx + box - 52 * u, top + 16 * u, post_img_);
            float dw = 10 * u, cur = 28 * u, gap = 8 * u, tw = (nimg - 1) * (dw + gap) + cur;
            float x = bx + (box - tw) / 2, y = top + box + 20 * u;
            for (int k = 0; k < nimg; ++k) {
                float w = k == post_img_ ? cur : dw;
                rn.round_rect({x, y, w, dw}, dw / 2, k == post_img_ ? kWhite : kSurf2);
                x += w + gap;
            }
        }
    } else if (clip) {   // the clip: its picture with a play mark
        gfx::Rect r{bx, top, box, box * 9.f / 16.f};
        rn.round_rect(r, 24 * u, kSurf);
        if (!post_thumb_url_.empty())
            if (gfx::Texture* t = thumbs_.get(post_thumb_url_)) rn.textured_cover(r, *t);
        rn.round_corners(r, 24 * u, kBg);
        float pc = 88 * u;
        rn.round_rect({r.x + (r.w - pc) / 2, r.y + (r.h - pc) / 2, pc, pc}, pc / 2, kBg.with_a(0.6f));
        bos_icon(rn, "play", r.x + (r.w - 44 * u) / 2 + 3 * u, r.y + (r.h - 44 * u) / 2, 44 * u, kWhite);
    }
    design_status_bar(rn, i18n::tr(S::TabPosts));

    // the right column (all the width when the post has no picture)
    const float cx = (pics || clip) ? bx + box + 32 * u : bx, cw = W - 32 * u - cx;
    float y = top;
    {   // the author: avatar 56, name, then age · likes
        float av = 56 * u;
        gfx::Rect ar{cx, y, av, av};
        std::string au = chan_meta_.avatar(p.channel_id);
        gfx::Texture* at = nullptr;
        if (!au.empty()) { thumbs_.request(au); at = thumbs_.get(au); }
        if (at) rn.textured_cover(ar, *at);
        else rn.round_rect(ar, av / 2, gfx::Color::rgb(0x5E5CE6));
        rn.round_corners(ar, av / 2, kBg);
        std::string name = p.author.empty() ? chan_meta_.name(p.channel_id) : p.author;
        const gfx::Font &nf = dz(DZ_DESC_T), &mf = dz(DZ_SHEET_M);
        float tx = cx + av + 14 * u, tw = cw - av - 14 * u;
        rn.text(nf, nf.ellipsize(name, tw), tx, y + av / 2 - nf.line_height() + 4 * u, kWhite);
        std::string meta = humanize_age(p.published_text);
        std::string likes = post_likes(p.view_count_text);
        if (!likes.empty()) meta += (meta.empty() ? "" : " \xC2\xB7 ") + likes;
        rn.text(mf, mf.ellipsize(meta, tw), tx, y + av / 2 + 2 * u, kText2);
        y += av + 18 * u;
    }
    // the buttons along the bottom of the column
    bool com = !desc_post_id_.empty();
    std::vector<std::pair<const char*, S>> btns;
    if (post_has_video_) btns.push_back({"play", S::PostPlayClip});
    if (com) btns.push_back({"comment", S::HintComments});
    if (post_focus_ >= (int)btns.size()) post_focus_ = 0;
    const float bh = 72 * u, bot = H - 64 * u - 16 * u;
    float body_bot = btns.empty() ? bot : bot - bh - 14 * u;
    if (!btns.empty()) {
        float gap = 12 * u, w = (cw - gap * (btns.size() - 1)) / btns.size(), x = cx;
        for (int i = 0; i < (int)btns.size(); ++i) {
            bool on = i == post_focus_;
            gfx::Rect r{x, bot - bh, w, bh};
            rn.round_rect(r, 20 * u, on ? bos_.focus : kSurf);
            gfx::Color c = on ? bos_.onfocus : kWhite;
            const gfx::Font& f = dz(DZ_TILE);
            bos_icon(rn, btns[i].first, r.x + 22 * u, r.y + (bh - 32 * u) / 2, 32 * u, c);
            rn.text(f, f.ellipsize(i18n::tr(btns[i].second), w - 80 * u), r.x + 68 * u,
                    r.y + (bh - f.line_height()) / 2, c);
            x += w + gap;
        }
    }
    // the whole text, ↑↓
    const gfx::Font& bf = dz(DZ_DESC);
    if (desc_lines_.empty() || desc_wrap_w_ != cw) {
        desc_lines_ = wrap_text(bf, desc_text_, cw);
        desc_wrap_w_ = cw;
    }
    float lh = bf.line_height() + 8 * u, total = desc_lines_.size() * lh, view = body_bot - y;
    float max_scroll = total > view ? total - view : 0;
    desc_scroll_ = std::max(0.f, std::min(desc_scroll_, max_scroll));
    float ly = y - desc_scroll_;
    for (const auto& l : desc_lines_) {
        if (ly >= y - 0.5f && ly <= body_bot - lh * 0.6f) rn.text(bf, l, cx, ly, kWhite);
        ly += lh;
    }
    if (max_scroll > 0) {
        float knob = std::max(32 * u, view * (view / total));
        float ky = y + (view - knob) * (desc_scroll_ / max_scroll);
        rn.round_rect({W - 18 * u, ky, 4 * u, knob}, 2 * u, gfx::Color::rgb(0x6E6E73));
    }

    Hints right, left;
    if (!btns.empty()) right.push_back({"A", i18n::tr(btns[post_focus_].second)});
    right.push_back({"B", i18n::tr(S::HintBack)});
    if (pics) right.push_back({"Y", i18n::tr(S::HintFullScreen)});
    if (nimg > 1) left.push_back({"\xE2\x86\x90\xE2\x86\x92", i18n::tr(S::HintPictures)});
    else if (btns.size() == 2) left.push_back({"\xE2\x86\x90\xE2\x86\x92", i18n::tr(S::HintSelect)});
    if (max_scroll > 0) left.push_back({"\xE2\x86\x91\xE2\x86\x93", i18n::tr(S::HintScroll)});
    design_hint_bar(rn, right, left);
    design_toast(rn);
    rn.end();
}

}  // namespace ui
