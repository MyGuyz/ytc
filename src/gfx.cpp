#include <cmath>
#include <algorithm>
#include "gfx.h"
extern "C" {
#include "text_thai.h"
}
#include <SDL.h>
// Desktop builds (Windows/macOS/desktop Linux) use real OpenGL via GLEW to load
// the 2.0 entry points uniformly; the ARM handhelds have only GLES2.
#ifdef YTC_GL_DESKTOP
  #include <GL/glew.h>
#else
  #include <SDL_opengles2.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>

#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb_truetype.h"

namespace gfx {

// ---------- Texture ----------
Texture::~Texture() { if (id_) glDeleteTextures(1, &id_); }
Texture::Texture(Texture&& o) noexcept : id_(o.id_), w_(o.w_), h_(o.h_) { o.id_ = 0; }
Texture& Texture::operator=(Texture&& o) noexcept {
    if (this != &o) { if (id_) glDeleteTextures(1, &id_);
        id_ = o.id_; w_ = o.w_; h_ = o.h_; o.id_ = 0; }
    return *this;
}
std::unique_ptr<Texture> Texture::from_rgba(const uint8_t* px, int w, int h) {
    auto t = std::make_unique<Texture>();
    glGenTextures(1, &t->id_);
    glBindTexture(GL_TEXTURE_2D, t->id_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    t->w_ = w; t->h_ = h;
    return t;
}
std::unique_ptr<Texture> Texture::from_encoded(const uint8_t* data, size_t n) {
    int w, h, ch;
    uint8_t* px = stbi_load_from_memory(data, (int)n, &w, &h, &ch, 4);
    if (!px) return nullptr;
    auto t = from_rgba(px, w, h);
    stbi_image_free(px);
    return t;
}
std::unique_ptr<Texture> Texture::create_empty(int w, int h) {
    std::vector<uint8_t> zero(w * h * 4, 0);
    return from_rgba(zero.data(), w, h);
}
void Texture::update(int x, int y, int w, int h, const uint8_t* rgba) {
    if (!id_ || w <= 0 || h <= 0) return;
    glBindTexture(GL_TEXTURE_2D, id_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}
void Texture::reset_empty(int w, int h) {
    if (!id_) return;
    std::vector<uint8_t> zero(w * h * 4, 0);
    glBindTexture(GL_TEXTURE_2D, id_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero.data());
    w_ = w; h_ = h;
}

// ---------- Font (UTF-8, on-demand glyph cache) ----------

uint32_t utf8_next(const std::string& s, size_t& i) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x80) { i += 1; return c; }
    if ((c >> 5) == 0x6 && i + 1 < s.size()) {
        uint32_t cp = ((c & 0x1F) << 6) | ((uint8_t)s[i+1] & 0x3F);
        i += 2; return cp;
    }
    if ((c >> 4) == 0xE && i + 2 < s.size()) {
        uint32_t cp = ((c & 0x0F) << 12) | (((uint8_t)s[i+1] & 0x3F) << 6)
                    | ((uint8_t)s[i+2] & 0x3F);
        i += 3; return cp;
    }
    if ((c >> 3) == 0x1E && i + 3 < s.size()) {
        uint32_t cp = ((c & 0x07) << 18) | (((uint8_t)s[i+1] & 0x3F) << 12)
                    | (((uint8_t)s[i+2] & 0x3F) << 6) | ((uint8_t)s[i+3] & 0x3F);
        i += 4; return cp;
    }
    i += 1; return 0xFFFD;
}

// Emoji-ish codepoints (incl. joiners/selectors): when the font lacks them, SKIP
// silently instead of rendering tofu — titles read cleanly without the decorations.
static bool is_emoji_like(uint32_t cp) {
    return cp >= 0x1F000 ||                          // pictographs, emoticons, ...
           (cp >= 0x2600 && cp <= 0x27BF) ||         // misc symbols / dingbats
           (cp >= 0x2B00 && cp <= 0x2BFF) ||         // misc symbols and arrows
           (cp >= 0xFE00 && cp <= 0xFE0F) ||         // variation selectors
           cp == 0x200D || cp == 0x20E3;             // ZWJ, combining keycap
}

// Font file bytes, shared by every Font loaded from the same path: the UI loads
// three sizes, and without this each would hold its own copy of the CJK font.
static std::shared_ptr<const std::vector<uint8_t>> read_font_file(const std::string& path) {
    static std::mutex m;
    static std::unordered_map<std::string, std::weak_ptr<const std::vector<uint8_t>>> cache;
    std::lock_guard<std::mutex> lk(m);
    if (auto sp = cache[path].lock()) return sp;
    std::ifstream f(path, std::ios::binary);
    if (!f) return nullptr;
    auto bytes = std::make_shared<std::vector<uint8_t>>(
        (std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes->empty()) return nullptr;
    cache[path] = bytes;
    return bytes;
}

// Thai: SDL-less stb_truetype has no shaping, so Thai marks are swapped for glyphs the
// Thai font has pre-positioned (text_thai.c). Idempotent: shaped text shapes to itself.
static std::string thai_shape(const std::string& s) {
    if (!TextThai_has(s.c_str())) return s;
    std::vector<char> out(s.size() * 2 + 16);
    if (TextThai_toGlyphs(s.c_str(), out.data(), (int)out.size()) <= 0) return s;
    return std::string(out.data());
}
std::string plain_text(const std::string& s) {
    std::string t;
    for (size_t i = 0; i < s.size();) {
        auto at = [&](size_t k) { return i + k < s.size() ? (unsigned char)s[i + k] : 0u; };
        if (at(0) == 0xEF && at(1) == 0xB8 && at(2) >= 0x80 && at(2) <= 0x8F) { i += 3; continue; }              // FE00-FE0F
        if (at(0) == 0xE2 && at(1) == 0x83 && at(2) == 0xA3) { i += 3; continue; }                               // 20E3
        if (at(0) == 0xE2 && at(1) == 0x81 && at(2) >= 0xA6 && at(2) <= 0xA9) { i += 3; continue; }              // 2066-2069
        if (at(0) == 0xF0 && at(1) == 0x9F && at(2) == 0x8F && at(3) >= 0xBB && at(3) <= 0xBF) { i += 4; continue; }  // 1F3FB-F
        t += s[i++];
    }
    return thai_shape(t);
}
static bool thai_cp(uint32_t cp) {
    return (cp >= 0x0E00 && cp <= 0x0E7F) || (cp >= 0xF700 && cp <= 0xF72F);
}

std::unique_ptr<Font> Font::load(const std::string& path, float pixel_h,
                                 const std::string& fallback_path, const std::string& thai_path) {
    auto font = std::make_unique<Font>();
    font->ttf_ = read_font_file(path);
    if (!font->ttf_) return nullptr;
    auto* info = new stbtt_fontinfo();
    if (!stbtt_InitFont(info, font->ttf_->data(),
                        stbtt_GetFontOffsetForIndex(font->ttf_->data(), 0))) {
        delete info;
        return nullptr;
    }
    font->info_ = info;
    bool em = pixel_h < 0;   // Brick OS: a negative size is a CSS-style em size (DESIGN.md px)
    if (em) pixel_h = -pixel_h;
    font->latin_primary_ = em;
    font->pixel_h_ = pixel_h;
    font->scale_ = em ? stbtt_ScaleForMappingEmToPixels(info, pixel_h) : stbtt_ScaleForPixelHeight(info, pixel_h);
    int asc, desc, gap; stbtt_GetFontVMetrics(info, &asc, &desc, &gap);
    font->ascent_ = asc * font->scale_;
    font->line_h_ = (asc - desc + gap) * font->scale_;
    font->atlas_w_ = font->atlas_h_ = 1024;
    font->atlas_ = Texture::create_empty(font->atlas_w_, font->atlas_h_);
    if (!fallback_path.empty()) {
        if (auto fb = read_font_file(fallback_path)) {
            auto* fi = new stbtt_fontinfo();
            if (stbtt_InitFont(fi, fb->data(), stbtt_GetFontOffsetForIndex(fb->data(), 0))) {
                // Same em size as the primary (how browsers mix CJK into Latin text),
                // not the same pixel height: CJK fonts have much taller ascent+descent,
                // so matching pixel height would shrink the ideographs.
                float em_px = font->scale_ / stbtt_ScaleForMappingEmToPixels(info, 1.0f);
                font->fb_scale_ = stbtt_ScaleForMappingEmToPixels(fi, em_px);
                font->fb_ttf_ = std::move(fb);
                font->fb_info_ = fi;
            } else {
                delete fi;
            }
        }
    }
    if (!thai_path.empty()) {
        if (auto th = read_font_file(thai_path)) {
            auto* ti = new stbtt_fontinfo();
            if (stbtt_InitFont(ti, th->data(), stbtt_GetFontOffsetForIndex(th->data(), 0))) {
                float em_px = font->scale_ / stbtt_ScaleForMappingEmToPixels(info, 1.0f);
                font->thai_scale_ = stbtt_ScaleForMappingEmToPixels(ti, em_px);
                font->thai_ttf_ = std::move(th);
                font->thai_info_ = ti;
            } else {
                delete ti;
            }
        }
    }
    return font;
}
Font::~Font() {
    delete static_cast<stbtt_fontinfo*>(info_);
    delete static_cast<stbtt_fontinfo*>(fb_info_);
    delete static_cast<stbtt_fontinfo*>(thai_info_);
    for (Extra& e : extra_) delete static_cast<stbtt_fontinfo*>(e.info);
}

void Font::load_extra() const {
    if (extra_loaded_) return;
    extra_loaded_ = true;
    const char* env = std::getenv("YTC_FONTS");
    if (!env) return;
    auto* info = static_cast<const stbtt_fontinfo*>(info_);
    float em_px = scale_ / stbtt_ScaleForMappingEmToPixels(info, 1.0f);
    std::string list = env;
    for (size_t a = 0; a <= list.size();) {
        size_t b = list.find(':', a);
        if (b == std::string::npos) b = list.size();
        if (auto ttf = b > a ? read_font_file(list.substr(a, b - a)) : nullptr) {
            auto* ei = new stbtt_fontinfo();
            if (stbtt_InitFont(ei, ttf->data(), stbtt_GetFontOffsetForIndex(ttf->data(), 0)))
                extra_.push_back({std::move(ttf), ei, stbtt_ScaleForMappingEmToPixels(ei, em_px)});
            else
                delete ei;
        }
        a = b + 1;
    }
}

const Font::Glyph* Font::glyph(uint32_t cp) const {
    auto it = glyphs_.find(cp);
    if (it != glyphs_.end()) return it->second.w < 0 ? nullptr : &it->second;
    if ((cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0x200D || cp == 0x20E3 || (cp >= 0x1F3FB && cp <= 0x1F3FF) ||
        (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F)) {
        Glyph miss{}; miss.w = -1;   // joiners, variation selectors, skin tones, direction marks: never drawn
        glyphs_[cp] = miss;
        return nullptr;
    }
    auto* info = static_cast<const stbtt_fontinfo*>(info_);
    float scale = scale_;
    int gi = 0;
    // Thai and its mark glyphs always from the Thai font; Latin and punctuation too, so a
    // line reads in one typeface (Brick OS: IBM Plex Sans Thai). Symbols (arrows, keyboard
    // keys) stay with the primary font, which has them.
    if (thai_info_ && (thai_cp(cp) || (!latin_primary_ && cp >= 0x20 && cp < 0x2070))) {
        auto* th = static_cast<const stbtt_fontinfo*>(thai_info_);
        if (int tg = stbtt_FindGlyphIndex(th, (int)cp)) { info = th; gi = tg; scale = thai_scale_; }
    }
    if (gi == 0) gi = stbtt_FindGlyphIndex(info, (int)cp);
    if (gi == 0 && fb_info_) {
        auto* fb = static_cast<const stbtt_fontinfo*>(fb_info_);
        if (int fg = stbtt_FindGlyphIndex(fb, (int)cp)) { info = fb; gi = fg; scale = fb_scale_; }
    }
    if (gi == 0) {   // Brick OS: the system's fonts for every other language, symbols and emoji
        load_extra();
        for (const Extra& e : extra_) {
            auto* ei = static_cast<const stbtt_fontinfo*>(e.info);
            if (int eg = stbtt_FindGlyphIndex(ei, (int)cp)) { info = ei; gi = eg; scale = e.scale; break; }
        }
    }
    if (gi == 0) {
        // Not in either font. Emoji-ish -> skip; otherwise show a tofu box (U+25A1).
        if (!is_emoji_like(cp) && cp != 0x25A1) {
            if (const Glyph* tofu = glyph(0x25A1)) {
                glyphs_[cp] = *tofu;
                return &glyphs_[cp];
            }
        }
        Glyph miss{}; miss.w = -1;                 // sentinel: skip entirely
        glyphs_[cp] = miss;
        return nullptr;
    }
    int adv, lsb;
    stbtt_GetGlyphHMetrics(info, gi, &adv, &lsb);
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(info, gi, scale, scale, &x0, &y0, &x1, &y1);
    int gw = x1 - x0, gh = y1 - y0;

    if (pen_x_ + gw + 1 > atlas_w_) { pen_x_ = 1; pen_y_ += row_h_ + 1; row_h_ = 0; }
    if (pen_y_ + gh + 1 > atlas_h_) {
        // Atlas full. Latin/Cyrillic/Greek never get here; a screen of Japanese
        // (titles + description + comments) can hold 1000+ distinct kanji, which
        // overflows 1024^2 at larger sizes. First time: grow to 2048^2 so it stops
        // thrashing; after that restart packing. Either way cached glyphs
        // re-rasterize lazily (text already batched this frame may blank for a frame).
        glyphs_.clear();
        pen_x_ = pen_y_ = 1; row_h_ = 0;
        GLint max_tex = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
        if (atlas_w_ < 2048 && max_tex >= 2048) {
            atlas_w_ = atlas_h_ = 2048;
            atlas_->reset_empty(atlas_w_, atlas_h_);
        }
    }

    if (gw > 0 && gh > 0) {
        std::vector<uint8_t> mono(gw * gh);
        stbtt_MakeGlyphBitmap(info, mono.data(), gw, gh, gw, scale, scale, gi);
        std::vector<uint8_t> rgba(gw * gh * 4);
        for (int i2 = 0; i2 < gw * gh; ++i2) {
            rgba[i2*4+0] = 255; rgba[i2*4+1] = 255; rgba[i2*4+2] = 255;
            rgba[i2*4+3] = mono[i2];
        }
        atlas_->update(pen_x_, pen_y_, gw, gh, rgba.data());
    }
    Glyph g;
    g.x0 = (float)pen_x_; g.y0 = (float)pen_y_;
    g.x1 = (float)(pen_x_ + gw); g.y1 = (float)(pen_y_ + gh);
    g.xoff = (float)x0; g.yoff = (float)y0;
    g.xadv = adv * scale;
    g.w = gw; g.h = gh;
    if (gh > row_h_) row_h_ = gh;
    pen_x_ += gw + 1;
    auto [ins, ok] = glyphs_.emplace(cp, g);
    return &ins->second;
}
float Font::text_width(const std::string& s0) const {
    const std::string s = thai_shape(s0);
    float w = 0;
    size_t i = 0;
    while (i < s.size()) {
        const Glyph* g = glyph(utf8_next(s, i));
        if (g) w += g->xadv;
    }
    return w;
}
std::string Font::ellipsize(const std::string& s0, float max_w) const {
    const std::string s = thai_shape(s0);
    if (text_width(s) <= max_w) return s;
    float ell = text_width("...");
    std::string out;
    float w = 0;
    size_t i = 0;
    while (i < s.size()) {
        size_t start = i;
        const Glyph* g = glyph(utf8_next(s, i));
        float cw = g ? g->xadv : 0;
        if (w + cw + ell > max_w) break;
        out.append(s, start, i - start);           // whole UTF-8 sequence, never split
        w += cw;
    }
    return out + "...";
}

// ---------- Window ----------
std::unique_ptr<Window> Window::create(int w, int h, const std::string& title,
                                       const std::string& driver) {
    // Set the video driver via env var (portable across SDL versions; the
    // SDL_HINT_VIDEODRIVER macro only exists in SDL >= 2.0.22).
    if (!driver.empty()) SDL_setenv("SDL_VIDEODRIVER", driver.c_str(), 1);   // SDL_setenv: portable
#ifdef YTC_GL_DESKTOP
    // Desktop controllers: map face buttons by POSITION (south = A), not by the printed
    // label. Without this, SDL reports a Nintendo-layout pad with A/B and X/Y swapped,
    // which doesn't match our A=confirm/B=back layout. (Handhelds keep their behavior.)
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) < 0) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return nullptr;
    }
#ifdef YTC_GL_DESKTOP
    // Desktop OpenGL 2.1 (compatibility) — same feature set our GLES2 code needs.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    const char* drv = SDL_GetCurrentVideoDriver();
    bool headless = drv && std::strcmp(drv, "offscreen") == 0;
    Uint32 mode = getenv("YTC_WINDOWED") ? (SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE)
                                              : SDL_WINDOW_FULLSCREEN_DESKTOP;
    Uint32 flags = SDL_WINDOW_OPENGL | (headless ? SDL_WINDOW_HIDDEN : mode);
    SDL_Window* win = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, w, h, flags);
    if (!win) { std::fprintf(stderr, "CreateWindow: %s\n", SDL_GetError()); return nullptr; }
    SDL_GLContext gl = SDL_GL_CreateContext(win);
    if (!gl) { std::fprintf(stderr, "GL_CreateContext: %s\n", SDL_GetError()); return nullptr; }
    SDL_GL_MakeCurrent(win, gl);
#ifdef YTC_GL_DESKTOP
    glewExperimental = GL_TRUE;
    glewInit();          // with glewExperimental this returns a benign error yet loads
    glGetError();        // fully; swallow the spurious GL_INVALID_ENUM it leaves behind.
#endif

    auto out = std::make_unique<Window>();
    out->win_ = win; out->gl_ = gl;
    SDL_GL_GetDrawableSize(win, &out->w_, &out->h_);
    if (out->w_ == 0) { out->w_ = w; out->h_ = h; }
    return out;
}
Window::~Window() {
    if (gl_) SDL_GL_DeleteContext((SDL_GLContext)gl_);
    if (win_) SDL_DestroyWindow((SDL_Window*)win_);
    SDL_Quit();
}
void Window::refresh_size() {
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize((SDL_Window*)win_, &w, &h);
    if (w > 0 && h > 0) { w_ = w; h_ = h; }
}
void Window::swap() { SDL_GL_SwapWindow((SDL_Window*)win_); }
bool Window::screenshot(const std::string& path) const {
    std::vector<uint8_t> px(w_ * h_ * 4);
    glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    // Flip vertically (GL origin is bottom-left).
    std::vector<uint8_t> flip(w_ * h_ * 4);
    for (int y = 0; y < h_; ++y)
        std::memcpy(&flip[y * w_ * 4], &px[(h_ - 1 - y) * w_ * 4], w_ * 4);
    return stbi_write_png(path.c_str(), w_, h_, 4, flip.data(), w_ * 4) != 0;
}

bool Window::save_last_frame(const std::string& path) const {
    std::vector<uint8_t> px(w_ * h_ * 4);
    glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    int wh[2] = {w_ / 2, h_ / 2};
    std::vector<uint32_t> out((size_t)wh[0] * wh[1]);
    for (int y = 0; y < wh[1]; ++y)
        for (int x = 0; x < wh[0]; ++x) {
            unsigned c[3] = {0, 0, 0};
            for (int k = 0; k < 4; ++k) {   // a 2x2 average; GL rows run bottom-up
                const uint8_t* p = &px[((h_ - 1 - (2 * y + k / 2)) * w_ + 2 * x + k % 2) * 4];
                c[0] += p[0]; c[1] += p[1]; c[2] += p[2];
            }
            out[(size_t)y * wh[0] + x] = 0xFF000000u | (c[0] / 4) << 16 | (c[1] / 4) << 8 | (c[2] / 4);
        }
    std::string part = path + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(wh, sizeof(int), 2, f) == 2 && std::fwrite(out.data(), 4, out.size(), f) == out.size();
    std::fclose(f);
    if (ok) return std::rename(part.c_str(), path.c_str()) == 0;
    std::remove(part.c_str());
    return false;
}

// ---------- Renderer ----------
static unsigned compile(GLenum type, const char* src) {
    unsigned s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    int ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512]; glGetShaderInfoLog(s, 512, nullptr, log);
        std::fprintf(stderr, "shader: %s\n", log); }
    return s;
}
Renderer::Renderer() {
    // Desktop GLSL 1.20 needs a #version line and rejects the ES `precision` qualifier;
    // GLES defaults to #version 100 and requires the precision. `attribute`/`varying`/
    // `texture2D`/`gl_FragColor` are valid in both, so only the preamble differs.
#ifdef YTC_GL_DESKTOP
    const char* VER = "#version 120\n"; const char* PREC = "";
#else
    const char* VER = ""; const char* PREC = "precision mediump float;";
#endif
    std::string vs = std::string(VER) +
        "attribute vec2 aPos; attribute vec2 aUV; attribute vec4 aCol;"
        "uniform vec2 uProj; varying vec2 vUV; varying vec4 vCol;"
        "void main(){ vUV=aUV; vCol=aCol;"
        " gl_Position=vec4(aPos.x/uProj.x*2.0-1.0, 1.0-aPos.y/uProj.y*2.0, 0.0, 1.0);}";
    std::string fs = std::string(VER) + PREC +
        " varying vec2 vUV; varying vec4 vCol;"
        "uniform sampler2D uTex;"
        "void main(){ gl_FragColor = texture2D(uTex, vUV) * vCol; }";
    prog_ = glCreateProgram();
    unsigned v = compile(GL_VERTEX_SHADER, vs.c_str()), f = compile(GL_FRAGMENT_SHADER, fs.c_str());
    glAttachShader(prog_, v); glAttachShader(prog_, f);
    glBindAttribLocation(prog_, 0, "aPos");
    glBindAttribLocation(prog_, 1, "aUV");
    glBindAttribLocation(prog_, 2, "aCol");
    glLinkProgram(prog_);
    glDeleteShader(v); glDeleteShader(f);
    u_proj_ = glGetUniformLocation(prog_, "uProj");
    {   // the ring: aUV carries the pixel offset from the rect's centre; coverage from the rounded-box distance
        std::string rfs = std::string(VER) + PREC +
            " varying vec2 vUV; varying vec4 vCol;"
            "uniform vec2 uHalf; uniform float uRad; uniform float uTh;"
            "void main(){ vec2 q = abs(vUV) - uHalf + vec2(uRad);"
            " float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - uRad;"
            " float a = clamp(0.5 - d, 0.0, 1.0) - clamp(0.5 - d - uTh, 0.0, 1.0);"
            " gl_FragColor = vec4(vCol.rgb, vCol.a * a); }";
        ring_prog_ = glCreateProgram();
        unsigned rv = compile(GL_VERTEX_SHADER, vs.c_str()), rf = compile(GL_FRAGMENT_SHADER, rfs.c_str());
        glAttachShader(ring_prog_, rv); glAttachShader(ring_prog_, rf);
        glBindAttribLocation(ring_prog_, 0, "aPos");
        glBindAttribLocation(ring_prog_, 1, "aUV");
        glBindAttribLocation(ring_prog_, 2, "aCol");
        glLinkProgram(ring_prog_);
        glDeleteShader(rv); glDeleteShader(rf);
        ur_proj_ = glGetUniformLocation(ring_prog_, "uProj");
        ur_half_ = glGetUniformLocation(ring_prog_, "uHalf");
        ur_rad_ = glGetUniformLocation(ring_prog_, "uRad");
        ur_th_ = glGetUniformLocation(ring_prog_, "uTh");
    }
    glGenBuffers(1, &vbo_);
    uint8_t white[4] = {255,255,255,255};
    glGenTextures(1, &white_);
    glBindTexture(GL_TEXTURE_2D, white_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    // Corner masks: white with alpha = coverage of a radius-64 circle centred in a
    // 128px square (disc) and its complement (notch); each corner samples a quadrant.
    std::vector<uint8_t> disc(128 * 128 * 4), notch(128 * 128 * 4);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            float dx = x + 0.5f - 64, dy = y + 0.5f - 64;
            float cov = 64.5f - std::sqrt(dx * dx + dy * dy);
            cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
            uint8_t* d = &disc[(y * 128 + x) * 4];
            uint8_t* n = &notch[(y * 128 + x) * 4];
            d[0] = d[1] = d[2] = n[0] = n[1] = n[2] = 255;
            d[3] = (uint8_t)(cov * 255 + 0.5f);
            n[3] = (uint8_t)(255 - d[3]);
        }
    disc_ = Texture::from_rgba(disc.data(), 128, 128);
    notch_ = Texture::from_rgba(notch.data(), 128, 128);
    for (Texture* t : {disc_.get(), notch_.get()}) {   // small corners sample a shrunk level: no stair steps
        glBindTexture(GL_TEXTURE_2D, t->id());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    }
}
Renderer::~Renderer() {
    if (vbo_) glDeleteBuffers(1, &vbo_);
    if (white_) glDeleteTextures(1, &white_);
    if (prog_) glDeleteProgram(prog_);
    if (ring_prog_) glDeleteProgram(ring_prog_);
}
void Renderer::begin(int fb_w, int fb_h) {
    fb_w_ = fb_w; fb_h_ = fb_h;
    glViewport(0, 0, fb_w, fb_h);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog_);
    glUniform2f(u_proj_, (float)fb_w, (float)fb_h);
    cur_tex_ = 0;
}
void Renderer::clear(Color c) {
    glClearColor(c.r, c.g, c.b, c.a);
    glClear(GL_COLOR_BUFFER_BIT);
}
void Renderer::set_texture(unsigned tex) {
    if (tex != cur_tex_) { flush(); cur_tex_ = tex; }
}
void Renderer::push(float x, float y, float u, float v, Color c) {
    verts_.push_back({x + ox_, y + oy_, u, v, c.r, c.g, c.b, c.a * oa_});
}
void Renderer::quad(const Rect& r, Color c) {
    set_texture(white_);
    push(r.x, r.y, 0,0, c);       push(r.x+r.w, r.y, 1,0, c);   push(r.x+r.w, r.y+r.h, 1,1, c);
    push(r.x, r.y, 0,0, c);       push(r.x+r.w, r.y+r.h, 1,1, c); push(r.x, r.y+r.h, 0,1, c);
}
void Renderer::textured(const Rect& r, const Texture& t, Color tint) {
    set_texture(t.id());
    push(r.x, r.y, 0,0, tint);       push(r.x+r.w, r.y, 1,0, tint);   push(r.x+r.w, r.y+r.h, 1,1, tint);
    push(r.x, r.y, 0,0, tint);       push(r.x+r.w, r.y+r.h, 1,1, tint); push(r.x, r.y+r.h, 0,1, tint);
}
void Renderer::textured_part(const Rect& r, const Texture& t, const Rect& src, Color tint) {
    float tw = (float)t.width(), th = (float)t.height();
    if (tw <= 0 || th <= 0) return;
    float u0 = src.x / tw, v0 = src.y / th, u1 = (src.x + src.w) / tw, v1 = (src.y + src.h) / th;
    set_texture(t.id());
    push(r.x, r.y, u0,v0, tint);     push(r.x+r.w, r.y, u1,v0, tint);   push(r.x+r.w, r.y+r.h, u1,v1, tint);
    push(r.x, r.y, u0,v0, tint);     push(r.x+r.w, r.y+r.h, u1,v1, tint); push(r.x, r.y+r.h, u0,v1, tint);
}
void Renderer::textured_cover(const Rect& r, const Texture& t, Color tint) {
    // "cover" crop: scale to fill r, center-crop the overflow via UVs.
    float tw = t.width(), th = t.height();
    float ra = r.w / r.h, ta = tw / th;
    float u0=0, v0=0, u1=1, v1=1;
    if (ta > ra) { float s = ra / ta; u0 = (1-s)/2; u1 = 1-u0; }
    else         { float s = ta / ra; v0 = (1-s)/2; v1 = 1-v0; }
    set_texture(t.id());
    push(r.x, r.y, u0,v0, tint);     push(r.x+r.w, r.y, u1,v0, tint);   push(r.x+r.w, r.y+r.h, u1,v1, tint);
    push(r.x, r.y, u0,v0, tint);     push(r.x+r.w, r.y+r.h, u1,v1, tint); push(r.x, r.y+r.h, u0,v1, tint);
}
void Renderer::vgrad(const Rect& r, Color a, Color b) {
    set_texture(white_);
    push(r.x, r.y, 0,0, a);       push(r.x+r.w, r.y, 1,0, a);   push(r.x+r.w, r.y+r.h, 1,1, b);
    push(r.x, r.y, 0,0, a);       push(r.x+r.w, r.y+r.h, 1,1, b); push(r.x, r.y+r.h, 0,1, b);
}
void Renderer::quad4(float x0,float y0, float x1,float y1, float x2,float y2, float x3,float y3, Color c) {
    set_texture(white_);
    push(x0,y0,0,0,c); push(x1,y1,1,0,c); push(x2,y2,1,1,c);
    push(x0,y0,0,0,c); push(x2,y2,1,1,c); push(x3,y3,0,1,c);
}
void Renderer::textured_quad4(float x0,float y0, float x1,float y1, float x2,float y2, float x3,float y3,
                              const Texture& t, Color tint) {
    set_texture(t.id());
    push(x0,y0,0,0,tint); push(x1,y1,1,0,tint); push(x2,y2,1,1,tint);
    push(x0,y0,0,0,tint); push(x2,y2,1,1,tint); push(x3,y3,0,1,tint);
}
void Renderer::corner(const Rect& r, float rad, int which, const Texture& t, Color c) {
    // which: 0 TL, 1 TR, 2 BR, 3 BL — the matching quadrant of the 128px mask.
    float x = (which == 1 || which == 2) ? r.x + r.w - rad : r.x;
    float y = (which >= 2) ? r.y + r.h - rad : r.y;
    float u0 = (which == 1 || which == 2) ? 0.5f : 0.f, v0 = (which >= 2) ? 0.5f : 0.f;
    float u1 = u0 + 0.5f, v1 = v0 + 0.5f;
    set_texture(t.id());
    push(x, y, u0,v0, c);         push(x+rad, y, u1,v0, c);     push(x+rad, y+rad, u1,v1, c);
    push(x, y, u0,v0, c);         push(x+rad, y+rad, u1,v1, c); push(x, y+rad, u0,v1, c);
}
void Renderer::round_rect(const Rect& r, float rad, Color c) {
    rad = std::min(rad, std::min(r.w, r.h) / 2);
    if (rad < 1 || !disc_) { quad(r, c); return; }
    quad({r.x + rad, r.y, r.w - 2*rad, r.h}, c);
    quad({r.x, r.y + rad, rad, r.h - 2*rad}, c);
    quad({r.x + r.w - rad, r.y + rad, rad, r.h - 2*rad}, c);
    for (int k = 0; k < 4; ++k) corner(r, rad, k, *disc_, c);
}
void Renderer::ring(const Rect& r, float rad, float th, Color c) {
    rad = std::min(rad, std::min(r.w, r.h) / 2);
    flush();
    c.a *= oa_;
    const float hw = r.w / 2, hh = r.h / 2, cx = r.x + hw + ox_, cy = r.y + hh + oy_, m = 1;   // 1 px margin for the AA edge
    V v[6] = {{cx - hw - m, cy - hh - m, -hw - m, -hh - m, c.r, c.g, c.b, c.a},
              {cx + hw + m, cy - hh - m,  hw + m, -hh - m, c.r, c.g, c.b, c.a},
              {cx + hw + m, cy + hh + m,  hw + m,  hh + m, c.r, c.g, c.b, c.a},
              {cx - hw - m, cy - hh - m, -hw - m, -hh - m, c.r, c.g, c.b, c.a},
              {cx + hw + m, cy + hh + m,  hw + m,  hh + m, c.r, c.g, c.b, c.a},
              {cx - hw - m, cy + hh + m, -hw - m,  hh + m, c.r, c.g, c.b, c.a}};
    glUseProgram(ring_prog_);
    glUniform2f(ur_proj_, (float)fb_w_, (float)fb_h_);
    glUniform2f(ur_half_, hw, hh);
    glUniform1f(ur_rad_, rad);
    glUniform1f(ur_th_, th);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    const char* base = (const char*)v;
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,sizeof(V),base);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,sizeof(V),base + 8);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2,4,GL_FLOAT,GL_FALSE,sizeof(V),base + 16);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glUseProgram(prog_);
}
void Renderer::round_corners(const Rect& r, float rad, Color outside, int corners) {
    rad = std::min(rad, std::min(r.w, r.h) / 2);
    if (rad < 1 || !notch_) return;
    for (int k = 0; k < 4; ++k)
        if (corners & (1 << k)) corner(r, rad, k, *notch_, outside);
}
void Renderer::text(const Font& f, const std::string& s0, float x, float y, Color c) {
    const std::string s = thai_shape(s0);
    set_texture(f.atlas()->id());
    float pen_x = x, pen_y = y + f.ascent_;   // y is top of line
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = utf8_next(s, i);
        const Font::Glyph* g = f.glyph(cp);   // may rasterize into the atlas now
        if (!g) continue;                     // unsupported (e.g. emoji) — skip
        float aw = (float)f.atlas_w_, ah = (float)f.atlas_h_;   // the atlas may have grown
        float x0 = pen_x + g->xoff, y0 = pen_y + g->yoff;
        float x1 = x0 + g->w, y1 = y0 + g->h;
        float u0 = g->x0/aw, v0 = g->y0/ah, u1 = g->x1/aw, v1 = g->y1/ah;
        push(x0,y0,u0,v0,c); push(x1,y0,u1,v0,c); push(x1,y1,u1,v1,c);
        push(x0,y0,u0,v0,c); push(x1,y1,u1,v1,c); push(x0,y1,u0,v1,c);
        pen_x += g->xadv;
    }
}
void Renderer::flush() {
    if (verts_.empty()) return;
    glBindBuffer(GL_ARRAY_BUFFER, 0);   // client-side arrays: no buffer to wait on between batches
    const char* base = (const char*)verts_.data();
    glEnableVertexAttribArray(0); glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,sizeof(V),base);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,sizeof(V),base + 8);
    glEnableVertexAttribArray(2); glVertexAttribPointer(2,4,GL_FLOAT,GL_FALSE,sizeof(V),base + 16);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, cur_tex_ ? cur_tex_ : white_);
    glDrawArrays(GL_TRIANGLES, 0, (int)verts_.size());
    verts_.clear();
}
void Renderer::end() { flush(); }

void Renderer::grab(int slot) {
    if (slot < 0 || slot > 1 || fb_w_ <= 0 || fb_h_ <= 0) return;
    flush();
    if (!grab_tex_[slot]) {
        glGenTextures(1, &grab_tex_[slot]);
        glBindTexture(GL_TEXTURE_2D, grab_tex_[slot]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else glBindTexture(GL_TEXTURE_2D, grab_tex_[slot]);
    if (grab_w_[slot] != fb_w_ || grab_h_[slot] != fb_h_) {   // RGB: the window has no alpha to copy
        glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 0, 0, fb_w_, fb_h_, 0);
        grab_w_[slot] = fb_w_; grab_h_[slot] = fb_h_;
    } else glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, fb_w_, fb_h_);
    cur_tex_ = ~0u;   // force the next set_texture to rebind
}

void Renderer::draw_grab(int slot, const Rect& s, const Rect& d, float a) {
    if (!grabbed(slot) || a <= 0) return;
    const float W = (float)grab_w_[slot], H = (float)grab_h_[slot];
    float u0 = s.x / W, u1 = (s.x + s.w) / W, v0 = 1 - s.y / H, v1 = 1 - (s.y + s.h) / H;   // rows are bottom-up
    Color c{1, 1, 1, a};
    set_texture(grab_tex_[slot]);
    push(d.x, d.y, u0, v0, c);       push(d.x + d.w, d.y, u1, v0, c);   push(d.x + d.w, d.y + d.h, u1, v1, c);
    push(d.x, d.y, u0, v0, c);       push(d.x + d.w, d.y + d.h, u1, v1, c); push(d.x, d.y + d.h, u0, v1, c);
}

} // namespace gfx
