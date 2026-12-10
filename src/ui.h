// UI layer: a 10-foot results grid driven by real search + async thumbnails.
// Renders through gfx (GLES2). Input is gamepad/keyboard via SDL. Designed to
// run interactively (KMSDRM on device) or headless (offscreen) for screenshots.
#pragma once
#include "gfx.h"
#include "motion.h"
#include "innertube.h"
#include "i18n.h"
#include "cast.h"
#include "http.h"
#include "player.h"
#include <string>
#include <vector>
#include <memory>
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <deque>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace ui {

struct Theme {
    // Brick OS: iOS-style dark (system background / grouped cells / labels).
    gfx::Color bg        = gfx::Color::rgb(0x000000);
    gfx::Color panel     = gfx::Color::rgb(0x1c1c1e);
    gfx::Color card      = gfx::Color::rgb(0x1c1c1e);
    gfx::Color card_sel  = gfx::Color::rgb(0x3a3a3c);
    gfx::Color accent    = gfx::Color::rgb(0xff3b30); // YouTube-ish red
    gfx::Color text       = gfx::Color::rgb(0xffffff);
    gfx::Color text_dim  = gfx::Color::rgb(0x98989f);
    gfx::Color thumb_bg  = gfx::Color::rgb(0x2c2c2e);
    gfx::Color ring      = gfx::Color::rgb(0xffffff); // focus ring / active tab
    gfx::Color chip      = gfx::Color::rgb(0x2c2c2e); // idle tab
};

// Downloads thumbnail bytes on a worker thread; textures are created on the GL
// thread in pump(). GL objects must only touch the render thread.
class ThumbCache {
public:
    ThumbCache();
    ~ThumbCache();
    void request(const std::string& url);          // idempotent
    gfx::Texture* get(const std::string& url);      // nullptr until ready
    void pump(int max_uploads = 2);                 // GL-thread: upload decoded
    bool busy() const { return outstanding_ > 0; }  // pictures asked for, not in yet
    unsigned born(const std::string& url) const {   // when it arrived (0: long ago / unknown)
        auto it = born_.find(url);
        return it == born_.end() ? 0 : it->second;
    }
private:
    std::atomic<int> outstanding_{0};
    std::unordered_map<std::string, unsigned> born_;
    struct Pending { std::string url; std::vector<uint8_t> bytes; bool ok; };
    void worker();
    void evict_lru();                               // GL-thread: cap resident textures
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex m_;
    std::deque<std::string> queue_;
    std::vector<Pending> done_;
    std::unordered_map<std::string, std::unique_ptr<gfx::Texture>> tex_;
    std::unordered_map<std::string, bool> requested_;
    std::unordered_map<std::string, uint64_t> used_;   // url -> last-used tick (LRU)
    uint64_t tick_ = 0;
    static constexpr size_t kMaxTextures = 128;         // ~30MB of mqdefault textures
};

// Async per-channel metadata (video count) for channel tiles. Worker thread calls
// Innertube::channel_info() (which uses its own HttpClient) and caches the result.
class ChannelMetaCache {
public:
    explicit ChannelMetaCache(yt::Innertube* it);
    ~ChannelMetaCache();
    void request(const std::string& channel_id);          // idempotent
    std::string video_count(const std::string& channel_id); // "" until ready
    std::string avatar(const std::string& channel_id);      // avatar URL, "" until ready
    std::string name(const std::string& channel_id);        // channel name, "" until ready
private:
    void worker();
    yt::Innertube* it_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex m_;
    std::deque<std::string> queue_;
    std::unordered_map<std::string, std::string> vcount_;   // id -> "528 videos"
    std::unordered_map<std::string, std::string> avatar_;   // id -> avatar URL
    std::unordered_map<std::string, std::string> name_;     // id -> channel name
    std::unordered_map<std::string, bool> requested_;
};

// Background restricted-delivery checker for the "hide restricted videos" filter.
// One lightweight /player call per UNIQUE channel (using one of its videos), paced
// serially; verdicts cached in memory and persisted (restricted_cache.json) so a
// channel is only ever checked once. Runs only while the filter is enabled.
class RestrictedCheck {
public:
    explicit RestrictedCheck(yt::Innertube* it);
    ~RestrictedCheck();
    void request(const std::string& channel_id, const std::string& video_id); // idempotent
    int  verdict(const std::string& channel_id);  // 1 restricted, 0 clean, -1 unknown
    void put(const std::string& channel_id, bool restricted);  // play-time verdict
    bool drain_dirty();                           // true once when new verdicts landed
private:
    void worker();
    yt::Innertube* it_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> dirty_{false};
    std::mutex m_;
    std::deque<std::pair<std::string, std::string>> queue_;   // (channel_id, video_id)
    std::unordered_map<std::string, int> verdict_;            // seeded from disk cache
    std::unordered_set<std::string> requested_;
};

class App {
public:
    App(const std::string& config_path, gfx::Window* win);
    ~App();
    void set_results(std::vector<yt::SearchResult> r);
    void test_end_playback(int idx);   // TEST-ONLY: simulate EOF of results_[idx]
    void test_neighbour(int dir) { play_neighbour(dir); }   // TEST-ONLY: L1 (-1) / R1 (+1) in the player
    std::string test_now() const {     // TEST-ONLY: the clip on now, its list index, the mode
        return now_playing_item_.video_id + " [" + std::to_string(now_playing_index_) + "] mode=" +
               std::to_string((int)mode_) + " " + now_playing_item_.title;
    }
    void search(const std::string& query);
    void load_home();            // "Home": RSS feed from favorite channels (empty by default)
    void load_favorites();       // favorite channels as tiles (local channels.json)
    void load_watch_later();     // watch-later videos as tiles (local watch_later.json)
    void load_downloads();       // offline downloads as tiles (downloads/*.info)
    void load_history();         // previously-watched videos as tiles (local history.json)
    void open_main_menu();       // top-level menu (Start button): views + navigation

    // Input actions (mapped from SDL events by the caller).
    enum class Action { None, Up, Down, Left, Right, Select, Back, Search, Menu, Sort };
    void input(Action a);
    // DESIGN §5.7: false while nothing on the screen can change (the main loop then draws nothing)
    bool wants_frame();
    unsigned status_sig();             // what the status bar shows (mute, the minute): a change redraws
    void sfx_button(int sdl_button);   // a press handled outside input() (the keyboard, START, L1/R1): its sound

    // Text entry (from a physical keyboard, in Search mode).
    void input_text(const std::string& utf8);
    void backspace();
    // Brick OS: gamepad typing on the on-screen keyboard (B delete, Y space, X clear,
    // L Thai/English, R shift, Start search, Select close). False = not handled here.
    bool kb_pad(int sdl_button);
    void kb_trigger(bool right, int value);   // L2/R2 move the caret
    bool screen_dark() const { return screen_dark_; }

    void render(gfx::Renderer& rn);     // one frame
    void pump_async();                  // per-loop async work (thumbs + mpv events)
    void on_resize();                   // re-bake fonts for the new window height
    void toggle_view();                 // cycle browse view (Grid -> Carousel -> 3D -> Coverflow)
    void cycle_tab(int dir);            // L/R shoulders: switch channel/Home tab
    void seek_chapter(int dir);          // L2/R2 while playing: previous/next chapter (none: -/+30 s)
    bool player_pad(int sdl_button);     // DESIGN 7.7: L1/R1 clip, X captions, START hide (player, Shorts)
    void trigger(bool right);            // L2/R2 pressed: chapters in the player, a page in lists
    enum class ViewMode { Grid, Carousel, Carousel3D, Coverflow, Shelves };
    bool in_subview() const { return in_channel_view_; }   // channel/playlist view active?
    bool menu_open() const { return menu_open_; }
    void set_held(bool h) { held_ = h; }
    bool wants_quit() const { return quit_requested_; }
    void launch_load();   // Brick OS: the app loading scene the OS left up (/tmp/bos_launch_scene), if any
    void drop_quit_prompt() { quit_prompt_open_ = false; }   // the page alone, for the OS's last frame     // set by the menu's Exit item
    // Brick OS: hand the clip's sound to "ytc --bg" (a request in /tmp/ytbg) and stop the player. forced = the
    // Listen-in-background tile; otherwise only while a clip plays and the setting is on.
    bool exit_to_background(bool forced);
    void resume_background(const std::string& video_id);   // reopen the clip the sound came from
    bool player_paused() const { return player_.paused(); } // for tests/telemetry

    const yt::SearchResult* selected() const;
    int selected_index() const { return sel_; }
    int results_count() const { return (int)results_.size(); }

    enum class Mode { Grid, Loading, Playing, Search };
    Mode mode() const { return mode_; }

private:
    void ensure_visible();
    void load_fonts();
    int  compute_columns() const;   // responsive column count from window width
    // Grid layout metrics — computed once so render and scrolling never disagree.
    struct GridMetrics { float s, hbar, pad, gutter, cardw, thumbh, meta_h, cardh, rowstep, top, fh, tabs_h; };
    GridMetrics grid_metrics() const;
    void render_grid(gfx::Renderer& rn);
    // TV view (ViewMode::Shelves): icon rail + rows of tiles grouped by kind.
    struct Shelf { std::string title; std::vector<int> idx; };   // idx: into results_
    void rebuild_shelves();
    bool locate_shelf(int sel, int& row, int& col) const;
    int rail_page() const;              // rail item of the page on screen
    void rail_activate();
    void shelves_input(Action a);
    void render_shelves(gfx::Renderer& rn);
    void draw_rail_icon(gfx::Renderer& rn, int item, float cx, float cy, float u, gfx::Color c);
    void render_carousel(gfx::Renderer& rn);
    void render_carousel3d(gfx::Renderer& rn);   // spread 3D carousel
    void render_coverflow(gfx::Renderer& rn);    // traditional stacked coverflow
    // Shared per-tile drawing (grid/carousel/coverflow) — parity by construction.
    // Precomputed metadata lines per result (composed + humanize_age done ONCE, not
    // every frame). Rebuilt when results_ changes; draw_meta ellipsizes on demand.
    struct TileLines { std::string l1, l2, l3; };
    std::vector<TileLines> tile_lines_;
    std::vector<int> vis_;   // reused scratch for carousel/coverflow visible indices
    void build_tile_lines();
    static TileLines compose_lines(const yt::SearchResult& v, ChannelMetaCache& cmeta);
    bool browse_empty_overlay(gfx::Renderer& rn);            // centre empty/loading text
    void draw_status_banner(gfx::Renderer& rn, float top_y, float s); // transient msg, clamped
    void render_player(gfx::Renderer& rn);
    void render_loading(gfx::Renderer& rn);
    void render_search(gfx::Renderer& rn);
    void draw_spinner(gfx::Renderer& rn, float cx, float cy, float r, gfx::Color c);
    void request_playback();            // kick off async resolve of selected video
    void save_resume_position();        // persist the current playback position (or clear)
    void render_resume_prompt(gfx::Renderer& rn);
    void start_resolve(const std::string& video_id, const std::string& title, double start_pos);
    void replay_current(double at_seconds);  // re-resolve the playing video, resume at pos
    void poll_resolve();                // main thread: finish a completed resolve
    void open_channel(const yt::SearchResult& ch);   // browse a channel's uploads
    void open_playlist(const yt::SearchResult& pl);  // browse a playlist's videos
    void poll_channel_info();           // GL thread: apply a finished channel-info fetch
    void maybe_load_more();             // kick off next-page fetch when near the bottom
    void poll_more();                   // GL thread: append a finished next page
    void maybe_load_more_home();        // home feed: page each channel deeper near the bottom
    void poll_more_home();              // GL thread: merge a finished home page into home_items_

    // Casting: picker + code entry + remote control (see the Cast module).
    void open_cast_picker();            // capture the current video, kick discovery, open the overlay
    void open_link_picker();            // Linked Devices -> "Add a device": discover linkable TVs
    void rebuild_picker_rows();         // build cast_devices_ from cast_all_ for the current mode
    void poll_cast_discovery();         // apply a finished discovery
    void poll_cast_play();              // apply a finished play() -> enter remote mode
    void cast_activate();               // Select in the picker (dispatches by mode)
    void cast_activate_cast();          // cast-mode Select: cast to a device, or "Add a device"
    void start_cast(const yt::Cast::Device& d);   // async play() the target on a device
    void submit_cast_code(const std::string& code);  // pair with the typed code, then cast
    void cast_command(const std::string& type, double arg = 0);  // remote command to the TV
    void stop_casting();                // leave remote mode
    double cast_est_pos() const;        // estimated TV position (base + elapsed) for seek
    void render_cast_picker(gfx::Renderer& rn);
    void render_remote(gfx::Renderer& rn);
    void confirm_remove_device();       // actually forget the selected device (after Yes)
public:
    void test_seed_manage(const std::string& name) {   // testing only: fake paired device
        yt::Cast::Device d; d.name = name; cast_paired_ = { d };
        open_settings_devices(false);
    }
    void test_open_numeric_kb();   // testing only: open the TV-code numeric keypad
    void test_show_description(const std::string& title, const std::string& body) {  // testing
        desc_title_ = title; desc_text_ = body.empty() ? "(no description)" : body;
        desc_lines_.clear(); desc_wrap_w_ = 0; desc_scroll_ = 0;
        post_has_video_ = false; desc_is_post_ = false; desc_post_id_.clear();
        desc_loading_ = false; desc_open_ = true;
    }
    void test_download(const std::string& id, const std::string& title) {   // testing only
        yt::SearchResult t; t.kind = yt::SearchResult::Kind::Video; t.video_id = id;
        t.title = title; t.author = "Test"; start_download(t);
    }
    bool test_download_busy() const { return dl_running_.load(); }
    void test_load_downloads() { load_downloads(); }
    void test_open_comments(const std::string& id) {   // testing only
        yt::SearchResult t;
        if (id.rfind("Ugk", 0) == 0) { t.kind = yt::SearchResult::Kind::Post; t.post_id = id;
            t.channel_id = "UCX6OQ3DkcsbYNE6H8uQQuVA"; }   // test: MrBeast
        else { t.kind = yt::SearchResult::Kind::Video; t.video_id = id; }
        open_comments(t);
    }
private:
    void link_device(const std::string& code);   // async pair (no cast)
    void poll_cast_link();              // apply a finished link
    void refresh_favorites();           // reload the favorite-id cache from channels.json
    void refresh_favorite_playlists();  // reload the favorite-playlist-id cache
    void load_favorite_playlists();     // the Favorite Playlists view
    void refresh_watch_later();         // reload the watch-later id cache
    void refresh_downloads();           // reload the downloaded-id cache
    void start_download(const yt::SearchResult& t);   // begin an async download
    void poll_download();               // apply a finished download on the GL thread
    void filter_hidden(std::vector<yt::SearchResult>& items);  // drop restricted/Shorts per settings
    void queue_restricted_checks();     // background-check unknown channels in results_
    void refresh_current_view(bool is_retry = false);  // ASYNC re-fetch of the current list
    void poll_refresh();                // GL thread: apply a finished background refresh
    std::string view_sig() const;       // identity of the current view (discard stale refreshes)
    void open_menu();                   // context options menu for the current item
    void open_settings();               // settings submenu (from the Start menu)
    void open_description(const yt::SearchResult& v);  // scrollable description overlay
    void open_channel_description(const std::string& channel_id, const std::string& name);
    void open_post(const yt::SearchResult& p);   // full post text in the overlay
    void poll_description();            // GL thread: fill the overlay when fetched
    void render_description(gfx::Renderer& rn);
    void menu_activate();               // run the highlighted menu item
    void render_menu(gfx::Renderer& rn);

    // Menu items. The Select-button menu carries per-item actions (Context); the
    // Start-button menu carries top-level navigation (Main).
    enum class MenuAction { FavoriteToggle, FavoritePlaylistToggle, WatchLaterToggle, OpenChannel,
                            ShowDescription, ShowChannelDescription, ShowPlaylistDescription,
                            ShowComments, PlayPostVideo,
                            GoHome, GoFavorites, GoFavoritePlaylists, GoWatchLater, GoHistory,
                            GoSettings, CycleMaxQuality, ToggleStats,
                            ToggleHideRestricted, ToggleAskResume,
                            CycleView, CycleVolume, CycleHwdec, CycleAspect, CycleSpeed,
                            CycleAudioLang, CycleCaptionLang, CycleAudioTrack,
                            CycleCaptionSize, CycleCaptionStyle,
                            GoSettingsAudio, GoSettingsVideo, GoSettingsCaptions,
                            GoSettingsPlayback, GoSettingsBrowsing,
                            AddSearchToFeed, GoCustomFeed, FeedSourceRow,
                            FeedRemoveYes, FeedRemoveNo, GoHomeFeedMenu,
                            GoSettingsLanguage, DeviceRow, DeviceAdd, DeviceRemoveYes, DeviceRemoveNo,
                            ToggleFeedFavorites, ToggleFeedHistory, ToggleFeedCustom, ToggleFeedRec,
                            GoPlayback,
                            ToggleSponsorBlock, CycleCaptions, ToggleAutoplay, ListenBackground, ToggleBgOnExit,
                            CycleLanguage, ClearHistory, CastToDevice,
                            GoLinkedDevices, DownloadVideo, RemoveDownload, GoDownloads,
                            OpenSearchFilters, CycleFilterType, CycleFilterDuration,
                            CycleFilterDate, CycleFilterSort, Quit };
    enum class MenuKind { Context, Main, Settings, SearchFilters,
                          SettingsAudio, SettingsVideo, SettingsCaptions,
                          SettingsPlayback, SettingsBrowsing, SettingsHomeFeed,
                          FeedManage, FeedRemoveConfirm,
                          SettingsLanguage, SettingsDevices, DeviceRemoveConfirm,
                          PlayerPlayback };   // player options > Playback (per-video knobs)
    // The player options menu or its Playback page (per-video override rows).
    static bool is_submenu_action(MenuAction a);   // row opens a page (draw a chevron)
    static bool is_value_action(MenuAction a);     // row cycles a value with Left/Right
    bool player_menu_kind(MenuKind k) const {
        return k == MenuKind::Context || k == MenuKind::PlayerPlayback;
    }
    // Any of the Settings pages (top level or a submenu)?
    bool settings_kind(MenuKind k) const {
        return k == MenuKind::Settings || k == MenuKind::SettingsAudio ||
               k == MenuKind::SettingsVideo || k == MenuKind::SettingsCaptions ||
               k == MenuKind::SettingsPlayback || k == MenuKind::SettingsBrowsing ||
               k == MenuKind::SettingsHomeFeed || k == MenuKind::SettingsLanguage ||
               k == MenuKind::SettingsDevices || k == MenuKind::DeviceRemoveConfirm;
    }
    struct MenuItem { std::string label; MenuAction action; };
    void adjust_setting(MenuAction a, int dir);  // Left/Right cycle a setting's value
    void adjust_volume(int delta);               // Up/Down in the player: app-local volume
    void open_search();
    void kb_activate();                 // press the currently-highlighted OSK key
    void submit_search();

    // Result of a background resolve (URLs copied out so no Format* dangles).
    struct ResolveResult {
        bool ok = false;
        bool paced = false;        // made-for-kids restricted delivery: ranges beyond
                                   // a sliding window 403, so seeking must be clamped
        long video_bitrate = 0;    // bits/s of the chosen video format
        std::string status, video_url, audio_url, user_agent, title, description, author;
        std::string audio_lang;    // track_lang of the chosen audio ("" = single-audio)
        std::vector<yt::AudioTrackInfo> audio_tracks;   // for the player track picker
        std::string storyboard;    // the seek preview's spec (VideoInfo::storyboard_spec)
    };

    // Description overlay (over the grid or the player).
    bool desc_open_ = false, desc_loading_ = false, desc_paused_ = false;
    // Post-with-video overlay: a selectable video thumbnail on top + the post text
    // below. post_focus_ 0 = video (A plays), 1 = text (Up/Down scrolls).
    bool post_has_video_ = false;
    bool desc_is_post_ = false;          // this desc overlay is a community post
    std::string desc_post_id_;           // post id (for its comments), if any
    std::string desc_post_channel_;      // the post's owning channel id
    int  post_focus_ = 0;   // the post page's button: [เล่นคลิป,] ความคิดเห็น
    std::string post_thumb_url_;
    // Brick OS post page (board v2-YouTubePost): its pictures, the one shown and where the strip is (a spring
    // like the carousel's), and the full-screen picture view.
    yt::SearchResult post_item_;
    std::vector<std::string> post_images_;
    int post_img_ = 0;
    float post_img_pos_ = 0, post_img_vel_ = 0;
    unsigned post_img_last_ = 0;
    bool post_full_ = false;
    void render_post(gfx::Renderer& rn);
    void update_post_spring();
    std::string post_likes(const std::string& raw) const;   // "359 likes" -> "ถูกใจ 359"
    std::string desc_title_, desc_text_;
    std::vector<std::string> desc_lines_;   // word-wrapped cache
    float desc_wrap_w_ = 0, desc_scroll_ = 0;
    std::thread desc_thread_;
    std::atomic<bool> desc_running_{false}, desc_done_{false};
    std::mutex desc_m_;
    std::string desc_pending_, desc_pending_id_;
    std::string now_playing_desc_;          // free copy from the playback resolve
    std::vector<double> now_playing_chapters_; // timestamped chapters parsed from description

    // Comments overlay (over the grid or the player). Scrollable; pages on demand.
    bool comments_open_ = false, comments_loading_ = false, comments_paused_ = false;
    bool comments_is_post_ = false;
    std::string comments_target_id_;        // video_id or post_id being shown
    std::string comments_channel_id_;       // post only: owning channel (for post-detail)
    std::string comments_title_;
    std::vector<yt::Comment> comments_;
    std::string comments_cont_;             // next-page token ("" = no more)
    std::string comments_total_;            // real total count text ("176"), from page 1
    int comments_sort_ = 0;                 // 0 = Top, 1 = Newest
    std::string comments_sort_top_, comments_sort_newest_;   // sort continuations (page 1)
    std::string comments_next_sort_token_;  // when set, the next fetch uses this token
    float comments_scroll_ = 0;
    int   comments_sel_ = 0;                // selected displayed comment (top-level or reply)
    bool  comments_dirty_ = true;           // rebuild the line/unit cache
    // Flat, wrapped render lines built from comments_ (rewrapped on width change).
    // kind 0 meta,1 body,2 spacer,3 toggle. For meta: author holds the name (colored if
    // creator), text holds the trailing time/likes.
    struct CommentLine { std::string text; int kind; int indent; std::string author; bool creator; };
    std::vector<CommentLine> comment_lines_;
    // One selectable displayed comment (spans several lines).
    struct CommentUnit { int line_start, line_count; bool is_top; int top_idx; };
    std::vector<CommentUnit> comment_units_;
    float comments_wrap_w_ = 0;
    std::thread comments_thread_;
    std::atomic<bool> comments_running_{false}, comments_done_{false};
    std::mutex comments_m_;
    yt::CommentPage comments_pending_;
    bool comments_pending_reset_ = false;   // true = first page (replace), false = append
    // Each open bumps the generation; async results tagged with an older gen are stale
    // and discarded (prevents one video's comments/count leaking into the next).
    std::atomic<unsigned> comments_gen_{0};
    unsigned comments_pending_gen_ = 0, comments_reply_pending_gen_ = 0;
    bool comments_want_fetch_ = false;      // a first-page fetch is queued
    void maybe_start_comment_fetch();
    // Async reply loading (for the expanded comment at comments_reply_idx_).
    std::thread comments_reply_thread_;
    std::atomic<bool> comments_reply_running_{false}, comments_reply_done_{false};
    yt::CommentPage comments_reply_pending_;
    int comments_reply_idx_ = -1;
    void open_comments(const yt::SearchResult& t);
    void load_more_comments();
    void poll_comments();
    void poll_comments_page();              // page/reply result handler
    void pump_reply_loads();                // background reply loader (1 at a time)
    void toggle_comment_replies();          // expand/collapse the selected comment
    void toggle_comment_sort();             // switch Top <-> Newest (X)
    void toggle_search_sort();              // search results: cycle Relevance/Newest/Popular (X)
    void load_search_tab(int tab);          // search results: switch All/Videos/Shorts/Playlists
    void apply_search_view(bool keep_selection);   // rebuild results_ (tab filter + sort)
    bool search_tabs_active() const {       // tabs on the search-results screen
        return !query_.empty() && !in_channel_view_ && view_label_.empty();
    }
    // Footer hint for the browse views: search results get an extra "X: sort".
    const char* browse_footer() const {
        return i18n::tr(query_.empty() ? i18n::Str::FooterBrowse
                                       : i18n::Str::FooterSearchResults);
    }
    void render_comments(gfx::Renderer& rn);
    void close_comments();

    // SponsorBlock: async-fetched skip segments for the playing video.
    bool sponsorblock_ = false;             // setting "sponsorblock" (default off)
    std::vector<yt::SponsorSegment> sb_segments_;
    std::vector<bool> sb_skipped_;          // per-segment: already auto-skipped this play
    std::thread sb_thread_;
    std::atomic<bool> sb_running_{false}, sb_done_{false};
    std::mutex sb_m_;
    std::vector<yt::SponsorSegment> sb_pending_;
    int sb_sig_ = 0;                        // bumped per video; discards stale fetches
    void start_sponsorblock(const std::string& video_id);
    void poll_sponsorblock();

    // Captions/subtitles for the playing video (async track list; on-demand VTT fetch).
    std::vector<yt::CaptionTrack> cc_tracks_;
    int cc_sel_ = 0;                        // 0 = Off, 1..N = cc_tracks_[sel-1]
    std::unordered_map<std::string,std::string> cc_paths_;  // lang_code -> temp VTT path
    std::thread cc_thread_;
    std::atomic<bool> cc_running_{false}, cc_done_{false};
    std::mutex cc_m_;
    std::vector<yt::CaptionTrack> cc_pending_;
    int cc_sig_ = 0;
    std::string cc_list_want_;   // queued track-list fetch (video id); worker busy
    void maybe_start_cc_list();  // start it once the worker is free — never blocks
    // Async VTT download for the selected track (so cycling captions never blocks).
    std::thread cc_dl_thread_;
    std::atomic<bool> cc_dl_running_{false}, cc_dl_done_{false};
    std::string cc_dl_vtt_, cc_dl_lang_;   // pending result + which language it is for
    int cc_dl_res_sig_ = 0;                // cc_sig_ the result belongs to (guarded by cc_m_)
    std::string cc_dl_want_url_, cc_dl_want_key_;  // queued request (latest selection wins)
    std::string cc_dl_want_tlang_;                 // auto-translate target for that request
    bool cc_fail_pending_ = false;                 // show "Captions unavailable" once the
                                                   // options menu closes (so it's seen)
    std::vector<std::string> cc_failed_langs_;     // languages whose fetch failed for THIS
                                                   // video — synthetic (translated) entries
                                                   // for them are dropped, not re-offered
    void maybe_start_cc_download();        // start the queued fetch if the worker is free
    void start_captions(const std::string& video_id);
    void poll_captions();
    void apply_caption_selection();        // off / cached sub-add / kick async download
    std::string cc_current_key() const;    // cache key for the active CC selection
    void poll_caption_download();          // install a finished VTT if still selected

    // Autoplay: when a video ends, play the next one automatically.
    bool autoplay_ = false;                // setting "autoplay" (default off)
    bool bg_on_exit_ = true;               // setting "bg_on_exit": quitting during a clip keeps its sound
    std::string playing_audio_url_, playing_video_url_, playing_ua_, playing_author_;   // for the hand-over
    bool bg_handed_ = false;               // the sound went to "ytc --bg"
    int  home_sources_ = 9;                // "home_sources" bitmask: 1 Favorites,
                                           // 2 History, 4 Custom (saved searches);
                                           // enabled sources interleave into Home
    int  lang_ = 0;                        // "lang": UI/content language index (i18n)

    // ---- Casting (Option B: play on a TV's own YouTube app via the Lounge API) ----
    bool cast_picker_open_ = false;        // device-picker overlay is up
    enum class PickerMode { Cast, Link };  // Cast = play here; Link = pair (from Linked Devices)
    PickerMode cast_picker_mode_ = PickerMode::Cast;
    std::vector<yt::Cast::Device> cast_devices_;   // the rows for the current mode
    std::vector<yt::Cast::Device> cast_all_;        // full discovery
    int cast_sel_ = 0;
    std::string cast_link_name_;           // device name chosen to link (for storage/toast)
    std::string cast_target_id_, cast_target_title_;   // the video we're casting
    int cast_target_pos_ = 0;                          // hand-off position (seconds)
    bool cast_target_is_short_ = false;                // Shorts need the web-receiver path
    // async discovery
    std::thread cast_disc_thread_;
    std::atomic<bool> cast_disc_running_{false}, cast_disc_done_{false};
    std::mutex cast_disc_m_;
    std::vector<yt::Cast::Device> cast_disc_pending_;
    // async play (token -> bind -> setPlaylist)
    std::thread cast_play_thread_;
    std::atomic<bool> cast_play_running_{false}, cast_play_done_{false};
    std::mutex cast_play_m_;
    yt::Cast::Session cast_play_pending_;
    std::string cast_play_name_;           // device name being cast to (for the toast/remote)
    // The on-screen keyboard is generic: callers set the title + placeholder and a
    // mode that decides what submit does. The submit key always reads "Enter".
    enum class KbMode { Search, CastCode, LinkDevice };
    KbMode kb_mode_ = KbMode::Search;
    std::string kb_title_, kb_placeholder_;
    // Device-linking modes use the dedicated numeric keypad (digits only).
    bool kb_numeric() const { return kb_mode_ == KbMode::CastCode || kb_mode_ == KbMode::LinkDevice; }

    // Settings -> Linked Devices (a settings page): the paired TVs, the one asked about for removal
    std::vector<yt::Cast::Device> cast_paired_;
    int cast_manage_sel_ = 0;
    std::thread cast_link_thread_;         // async pair_with_code for "Link a device"
    std::atomic<bool> cast_link_running_{false}, cast_link_done_{false};
    std::mutex cast_link_m_;
    std::string cast_link_result_;         // paired screenId ("" on failure)
    // active remote session (after a successful cast)
    bool casting_ = false;                 // remote mode active
    yt::Cast::Session cast_session_;
    std::string cast_name_;                // TV being controlled
    bool cast_paused_ = false;             // our best guess of TV play state (for the A toggle)
    unsigned cast_started_ms_ = 0;         // ticks when the estimated-position clock started
    double cast_base_pos_ = 0;             // estimated position at cast_started_ms_ (seconds)
    int cast_vol_ = 100;                   // our local estimate of TV volume (0..100)
    // Real TV position, read from the lounge event backchannel (accurate seek).
    std::thread cast_events_thread_;
    std::atomic<bool> cast_events_run_{false};
    std::atomic<double> cast_ev_pos_{0}, cast_ev_dur_{0};
    std::atomic<unsigned> cast_ev_ts_{0};  // ticks when cast_ev_pos_ was received
    std::atomic<int> cast_ev_state_{-1};   // 1 playing, 2 paused, 3 buffering
    std::atomic<bool> cast_ev_valid_{false};
    unsigned cast_nowplaying_at_ = 0;      // last periodic getNowPlaying request
    // Remote commands run on a worker so a button press never blocks the UI thread.
    std::thread cast_cmd_thread_;
    std::atomic<bool> cast_cmd_running_{false};
    int  now_playing_index_ = -1;          // index in results_ the playing video came from
    // DESIGN 7.7 "next": YouTube's own recommendations for the playing clip (/next), fetched while it plays
    std::thread rel_thread_;
    std::atomic<bool> rel_running_{false}, rel_done_{false};
    std::mutex rel_m_;
    std::vector<yt::SearchResult> rel_pending_;
    std::string rel_pending_for_;          // the clip rel_pending_ is for
    // DESIGN 7.7 "next": the stream of YouTube's next clip, found while this one plays, so R1 and the end start it
    // without the ~2-4 s resolve. Its own Innertube (it_ belongs to the resolve thread).
    std::string config_path_;
    std::thread pre_thread_;
    std::atomic<bool> pre_running_{false};
    std::mutex pre_m_;
    std::string pre_id_;                   // the clip pre_info_ is
    yt::VideoInfo pre_info_;
    bool pre_ok_ = false;
    std::chrono::steady_clock::time_point pre_made_;
    void preresolve(const std::string& video_id);
    bool take_preresolved(const std::string& video_id, yt::VideoInfo& info);
    std::string rec_for_;                  // the clip rec_ is for
    std::vector<yt::SearchResult> rec_;    // its recommendations
    std::unordered_set<std::string> played_ids_;   // clips played in this run: never picked as "next" again
    std::vector<std::pair<yt::SearchResult, int>> back_stack_;   // L1: the clips played before this one
    bool rec_wait_ = false, rec_wait_ended_ = false;   // "next" asked for before rec_ arrived
    bool keeps_order() const;              // a playlist, Watch Later, Downloads: "next" is the list's next
    void prefetch_rec(const std::string& video_id);
    const yt::SearchResult* pick_rec() const;   // the first recommendation not played yet, or null
    void play_rec(bool ended);             // R1 / the clip ended: YouTube's next
    void play_forward(const yt::SearchResult& v, int index);   // play_item, remembering this one for L1
    // Staged autoplay: after a video ends we wait for the last popup to clear, show an
    // "Up next: <title>" popup on the grid, then start the next video.
    enum class AutoState { None, WaitClear, ShowUpNext };
    AutoState auto_state_ = AutoState::None;
    unsigned auto_show_until_ = 0;
    yt::SearchResult auto_next_item_;
    int auto_next_index_ = -1;
    void handle_playback_ended();          // EOF: arm autoplay / related / back to grid
    int  find_next_playable(int from_index) const;  // next video row after index, or -1
    void arm_upnext(const yt::SearchResult& v, int index);  // stage the up-next sequence
    void step_autoplay();                  // WaitClear -> ShowUpNext -> play (in pump_async)
    void cancel_autoplay();                // any user input during the countdown cancels it
    void poll_related_autoplay();
    void play_item(const yt::SearchResult& v, int index);  // launch a video (no resume prompt)

    Theme theme_;
    gfx::Window* win_;
    std::unique_ptr<gfx::Font> font_title_, font_body_, font_small_;
    std::unique_ptr<gfx::Font> font_icon_;   // DejaVu symbols for the TV view's rail
    std::vector<Shelf> shelves_;
    size_t shelves_src_n_ = (size_t)-1;      // results_.size() the shelves were built from
    std::vector<float> shelf_off_;           // eased horizontal scroll per row
    std::vector<int> shelf_col_;             // last focused tile per row
    float shelves_scroll_ = 0;               // eased vertical scroll
    bool rail_focus_ = false;
    int rail_sel_ = 1;
    int fonts_baked_h_ = 0;   // window height the current font atlases were baked for
    yt::Innertube it_;
    yt::Cast cast_;
    ThumbCache thumbs_;
    ChannelMetaCache chan_meta_{&it_};   // async video-count for channel tiles
    std::vector<yt::SearchResult> results_;
    // Search-results tabs + sort: results_ is the display list; search_base_ keeps the
    // canonical relevance order of ALL result types (grows with pagination) so we can
    // filter (tab) and re-sort without another network call.
    std::vector<yt::SearchResult> search_base_;
    int  search_tab_ = 0;                   // 0=All 1=Videos 2=Shorts 3=Playlists
    int  search_sort_ = 0;                  // 0=Relevance 1=Newest 2=Popular (by views)
    // Server-side search filters (a "Search Filters" options menu). 0 = Off for each;
    // reset on every fresh search. Sent as an Innertube `params` protobuf.
    int  filt_type_ = 0;      // 0 Off 1 Videos 2 Channels 3 Playlists
    int  filt_duration_ = 0;  // 0 Off 1 Under 3min 2 3-20min 3 Over 20min
    int  filt_date_ = 0;      // 0 Off 1 Today 2 This week 3 This month 4 This year
    int  filt_sort_ = 0;      // 0 Off 1 Relevance 2 Popularity
    int  filt_snapshot_[4] = {0,0,0,0};     // filter state when the modal opened (change detect)
    void run_search();                      // (re-)issue query_ with the current filters
    void open_search_filters(bool snapshot = true);   // the "Search Filters" modal
    std::string query_;
    std::string view_label_;   // header label for menu views ("Watch Later" etc.); "" = Latest/search
    int sel_ = 0;       // selected card index
    int cols_ = 3;
    float scroll_ = 0;  // pixels
    ViewMode view_mode_ = ViewMode::Grid;   // persisted browse view (settings.json "view")
    float carousel_pos_ = 0;      // smoothly-animated position (carousel + 3D carousel)
    float carousel_vel_ = 0;      // spring velocity (SmoothDamp)
    unsigned anim_last_ms_ = 0;   // last frame time for dt
    void update_carousel_anim();  // critically-damped glide of carousel_pos_ toward sel_

    // Channel/playlist-browse subview (one level deep) + its back state.
    bool in_channel_view_ = false;
    std::string subview_playlist_;      // non-empty => the subview is a PLAYLIST
    // Tab strips (All / Videos / Shorts / Playlists) — channel views AND Home.
    int  chan_tab_ = 0;                 // channel view: 0=All 1=Videos 2=Shorts 3=Posts 4=Playlists
    int  home_tab_ = 0;                 // Home: same indices
    bool tab_focus_ = false;            // d-pad focus is on the tab strip
    void load_channel_tab(int tab);     // ASYNC fetch + show the given channel tab (0..4)
    void load_home_tab(int tab);        // Home: local filter (All/Videos/Shorts) or async playlists
    void apply_home_tab();              // rebuild results_ from home_items_ for home_tab_
    bool channel_tabs_active() const {  // tabs in a channel subview
        return in_channel_view_ && subview_playlist_.empty();
    }
    bool home_tabs_active() const {     // tabs on the Home screen
        return !in_channel_view_ && query_.empty() && view_label_.empty();
    }
    // Home master data (unfiltered) + lazily-fetched playlists.
    std::vector<yt::SearchResult> home_items_;
    std::vector<yt::SearchResult> home_playlists_;
    bool home_playlists_loaded_ = false;
    std::vector<yt::SearchResult> home_posts_;
    bool home_posts_loaded_ = false;
    // Back stack: each subview push (channel or playlist) snapshots the full view
    // state, so channel -> playlist -> Back -> Back unwinds correctly at any depth.
    struct ViewState {
        std::vector<yt::SearchResult> results;
        std::string query, view_label;
        std::string cont_token, cont_endpoint, cont_channel_id;
        bool in_channel_view = false;
        std::string subview_playlist;
        int chan_tab = 0;
        yt::ChannelInfo channel_info;
        int sel = 0;
        float scroll = 0;
    };
    std::vector<ViewState> view_stack_;
    void push_view();                    // snapshot current view onto the stack
    bool pop_view();                     // restore the top snapshot (false if empty)
    std::unordered_set<std::string> fav_ids_;   // cached favorite channel ids
    std::unordered_set<std::string> fav_pl_ids_;  // cached favorite playlist ids

    // Async channel-info fetch (fills the channel-view header without blocking).
    std::thread chinfo_thread_;
    std::atomic<bool> chinfo_running_{false};
    std::atomic<bool> chinfo_done_{false};
    std::mutex chinfo_m_;
    yt::ChannelInfo chinfo_pending_;
    yt::ChannelInfo channel_info_;              // displayed (matches current channel view)

    // Pagination: continuation cursor for the current feed + async "load more".
    std::string cont_token_, cont_endpoint_, cont_channel_id_;
    std::thread more_thread_;
    std::atomic<bool> more_running_{false};
    std::atomic<bool> more_done_{false};
    std::mutex more_m_;
    yt::Innertube::Feed more_pending_;

    // Home feed pages via per-channel continuation (not a single token), so it gets
    // its own cursor + async "load more" worker, appending into home_items_.
    yt::Innertube::HomeCursor home_cursor_;        // All/Videos/Shorts sub-tabs
    yt::Innertube::HomeCursor home_pl_cursor_;     // Playlists sub-tab (separate feed)
    yt::Innertube::HomeCursor home_posts_cursor_;  // Posts sub-tab (separate feed)
    yt::Innertube::HomeCursor& home_cursor_for(int tab);  // pick the active tab's cursor
    std::thread home_more_thread_;
    std::atomic<bool> home_more_running_{false};
    std::atomic<bool> home_more_done_{false};
    std::mutex home_more_m_;
    std::vector<yt::SearchResult> home_more_pending_;
    yt::Innertube::HomeCursor home_more_cursor_pending_;   // cursor advanced by the worker
    int home_more_tab_ = 0;                               // which sub-tab the in-flight page is for

    // Async view refresh (hide-filter toggled off -> re-fetch without blocking the UI).
    std::thread refresh_thread_;
    std::atomic<bool> refresh_running_{false};
    std::atomic<bool> refresh_done_{false};
    std::mutex refresh_m_;
    yt::Innertube::Feed refresh_pending_;
    yt::Innertube::HomeCursor refresh_home_cursor_;   // home-feed cursor from the worker
    std::string refresh_sig_;           // view identity when the refresh was started
    int refresh_kind_ = 0;              // what the worker fetched (see refresh enum in .cpp)
    int refresh_home_source_ = 0;       // home_sources_ a home fetch was built with;
                                        // a mismatch on completion -> discard + refetch
    // Auto-retry with incremental backoff when a network fetch fails (e.g. app
    // opened before wifi reconnected after wake).
    bool retry_pending_ = false;
    int  retry_attempt_ = 0;
    unsigned retry_at_ = 0;             // SDL ticks when the next retry fires

    Mode mode_ = Mode::Grid;
    Player player_;
    unsigned controls_until_ = 0;   // deadline (SDL ticks) to keep the info overlay shown
    // DESIGN 7.5 player motion: the overlay's alpha (eased toward shown / hidden), the seek bar's "seeking"
    // weight, the ±10 s mark (when, which way, how far), the play/pause pop
    float ov_a_ = 0, seek_k_ = 0, dim_a_ = 0;
    unsigned ov_tick_ = 0, seek_fx_at_ = 0, pp_at_ = 0;
    int seek_fx_sum_ = 0;
    bool pp_paused_ = false;
    void seek_fx(int secs);
    // the centre buttons (|◀ ⟲5 play ⟳10 ▶|): which one has the focus (2 = play/pause), where the ring is drawn
    // (eased), whether the whole controls are up (▲, A, paused) or only the seek bar (◀▶ from nothing)
    int ctl_focus_ = 2;
    float ctl_fx_ = 2, hide_k_ = 0;
    bool ctl_full_ = true;
    void seek_by(int secs);
    void ctl_press(int i);
    void player_seek_mark(gfx::Renderer& rn);
    double resume_pos_ = 0;         // seek here once the next stream loads (quality re-resolve)
    bool bg_handoff_ = false;       // the player starts silent; poll_bg_handoff swaps the sounds (7.5c)
    bool bg_hold_ = false;          // the player paused, waiting for the sound to reach its second
    double bg_handoff_from_ = 0;
    uint32_t bg_handoff_until_ = 0;
    void poll_bg_handoff();
    // The HOME panel shows and controls the clip on screen (7.5c): /tmp/ytfg, the same files as the background sound's
    void poll_panel();
    void close_panel();
    int panel_cmd_fd_ = -1;
    uint32_t panel_next_ = 0;       // SDL ticks: the next state write
    std::string panel_id_;          // the clip its picture was fetched for
    std::string panel_thumb_;       // "" until it is in
    std::thread panel_thumb_thread_;
    std::atomic<bool> panel_thumb_done_{false}, panel_thumb_ok_{false}, panel_thumb_running_{false};
    std::string bg_resume_id_;      // the background sound's clip, reopened: start at its second (7.5c)
    bool quality_dirty_ = false;    // quality changed in the player menu; re-resolve on close
    // Per-video overrides from the player options menu (NOT persisted; the global
    // Settings values are untouched and return on the next video). -1 = none.
    int quality_override_ = -1;     // max_height for THIS video (0 = Auto)
    int quality_ceil_ = 0;          // YTC_QUALITY_CEIL: highest choosable height (0 = none)
    int aspect_override_ = -1;      // 0 Fit / 1 Zoom / 2 Stretch for THIS video
    int effective_max_height() const { return quality_override_ >= 0 ? quality_override_ : play_prefs_.max_height; }
    int effective_aspect() const     { return aspect_override_ >= 0 ? aspect_override_ : aspect_mode_; }
    // Seek debounce: coalesce rapid Left/Right presses into ONE seek so we don't fire a
    // burst of range requests that googlevideo rate-limits (403) -> stall/drop-to-grid.
    double pending_seek_ = 0;       // accumulated relative seek (seconds), not yet applied
    bool   has_pending_seek_ = false;
    unsigned pending_seek_at_ = 0;  // SDL ticks of the last seek keypress
    // Restricted (paced) delivery state for the playing video.
    bool playing_paced_ = false;    // deep ranges 403; clamp seeks to the safe window
    long playing_vbitrate_ = 0;     // bits/s (for byte-window -> seconds math)
    double played_max_ = 0;         // high-water playback position this session
    bool stats_for_nerds_ = false;  // overlay decode/stream stats during playback
    double playback_speed_ = 1.0;   // per-video playback speed (resets to 1.0 each video)
    int  volume_ = 100;             // app-local volume % (0..150), persisted "volume"
    unsigned volume_overlay_until_ = 0;  // deadline to show the volume indicator
    int  hwdec_mode_ = 0;           // 0 = Hardware, 1 = Software; "hwdec"
    bool hwdec_capable_ = false;    // a manifest bundle's detect + check both pass
    std::string hwdec_hw_value_ = "auto-copy-safe";  // mpv "hwdec" for Hardware mode
                                                     // (from the matched bundle)
    bool media_flag_on_ = false;    // YTC_MEDIA_FLAG file present (a video is playing)
    bool screen_dark_ = false;      // YTC_SCREEN_OFF_FLAG file present (screen is off)
    bool hwdec_probed_this_video_ = false;  // learned hwdec-current for this video yet?
    // Startup detection runs on a worker (the desktop hw-device probe does a real
    // vaInitialize; must not sit on the first-frame path). poll_hwdec_detect()
    // applies the result on the UI thread; until then the auto-copy-safe default
    // stands, which is what mpv would pick anyway.
    std::thread hwdec_thread_;
    std::atomic<bool> hwdec_detect_done_{false};
    bool hwdec_det_capable_ = false;        // worker results (read after done flag)
    std::string hwdec_det_value_, hwdec_det_via_;
    void start_hwdec_detect();
    void poll_hwdec_detect();
    std::string hwdec_mode_str() const;   // hwdec_mode_ -> mpv "hwdec" value
    int  aspect_mode_ = 0;          // 0 = Fit (bars), 1 = Zoom (crop), 2 = Stretch; "aspect"
    // Multi-audio (dub) preferences. Global default (settings.json "audio_lang"):
    // "app" = match the UI language, "orig" = original track, or a language code.
    // The player-menu Audio Track row sets a per-video override (NOT persisted).
    std::string audio_lang_pref_ = "app";
    std::string cc_lang_pref_ = "app";   // "cc_lang": "app" or a language code — the
                                         // language captions START on when turned on;
                                         // never turns captions on by itself
    std::string audio_override_lang_;    // per-video track choice; cleared on new video
    bool audio_dirty_ = false;           // track changed in the player menu; re-resolve on close
    std::vector<yt::AudioTrackInfo> playing_audio_tracks_;  // tracks of the playing video
    std::string playing_audio_lang_;     // track actually playing ("" = single-audio)
    std::string cc_restore_key_;         // replay only: re-select this caption language
                                         // once the track list arrives (else captions
                                         // start Off — nothing auto-enables them)
    std::string effective_audio_lang() const;  // override/setting -> AudioPrefs.lang value
    int cc_size_ = 1;    // caption size 0 small / 1 medium / 2 large; "cc_size"
    int cc_style_ = 0;   // caption style 0..5 (white .. yellow-on-blue); "cc_style"
    void open_settings_audio();     // Settings > Audio submenu
    void open_settings_video();     // Settings > Video submenu
    void open_settings_captions();  // Settings > Captions submenu
    void open_settings_playback();  // Settings > Playback submenu
    void open_settings_browsing();  // Settings > Browsing submenu
    void open_settings_language();  // Settings > Language (one row, ◀▶ change it)
    void open_settings_devices(bool refresh = true);   // Settings > Linked Devices: the TVs + "Add a device"
    void open_feed_manage();        // Browsing > Custom Feed: saved-search list
    void open_settings_homefeed();  // Browsing > Home Feed: source toggles
    int feed_remove_idx_ = -1;      // source pending removal (FeedRemoveConfirm)
    void reopen_settings_menu();    // rebuild whichever settings page is current
    void open_player_playback();    // player options > Playback: Quality/Aspect/Speed/
                                    // Captions/Audio Track/Stats (per-video, unsaved)
    void reopen_player_menu();      // rebuild the player menu page that is current
    std::string now_playing_title_;
    yt::SearchResult now_playing_item_;   // context for the player options menu
    std::string status_msg_;

    // Options / main menu (overlays grid or player).
    bool menu_open_ = false;
    MenuKind menu_kind_ = MenuKind::Context;
    bool quit_requested_ = false;
    bool menu_paused_ = false;   // menu auto-paused the player; resume on close
    int menu_sel_ = 0;
    std::vector<MenuItem> menu_items_;
    yt::SearchResult menu_target_;        // the item the menu acts on
    std::unordered_set<std::string> wl_ids_;   // cached watch-later video ids
    std::unordered_set<std::string> dl_ids_;   // cached downloaded video ids

    // Offline download (one at a time), run on a worker thread.
    std::thread dl_thread_;
    std::atomic<bool> dl_running_{false}, dl_done_{false}, dl_ok_{false}, dl_cancel_{false};
    std::atomic<int> dl_progress_{0};          // 0..100
    std::string dl_id_, dl_title_;             // the download in flight
    RestrictedCheck rcheck_{&it_};             // per-channel restricted-delivery verdicts
    bool hide_restricted_ = false;             // setting: filter restricted channels from lists
    bool ask_resume_ = true;                   // setting: prompt to resume partially-watched videos

    // Resume prompt (shown before playback when a saved position exists).
    bool resume_prompt_open_ = false;
    // Brick OS DESIGN 5.13 "App loading scene": the OS's last frame, carried on until Home's list is in
    struct LaunchScene {
        bool on = false;
        unsigned t0 = 0, ready = 0;
        gfx::Color bg, icon, track;
        std::string name, sub;
        std::unique_ptr<gfx::Texture> tex;
    } launch_;
    bool launch_scene(gfx::Renderer& rn, bool over);   // true: the scene alone this frame
    // The seek preview (DESIGN 7.5 Player): one level of YouTube's storyboard sheets for the clip playing
    struct Storyboard {
        std::string url;      // with $M for the sheet's number
        int w = 0, h = 0, count = 0, cols = 0, rows = 0, interval_ms = 0;
        bool ok() const { return w > 0 && count > 0 && cols > 0 && rows > 0; }
    } sb_;
    void storyboard_set(const std::string& spec);
    void seek_preview(gfx::Renderer& rn, double t, double dur, float cx, float bottom, float a);
    bool settings_from_rail_ = false;   // Settings opened on the rail: B goes back to the rail, not START's menu
    bool quit_prompt_open_ = false;  // "Leave YouTube?" after B on Home (a box in the middle, DESIGN 5.7)
    int quit_prompt_sel_ = 0;        // 0 ออก (first), 1 ยกเลิก
    unsigned quit_prompt_t0_ = 0, quit_prompt_close_ = 0;  // when it opened / began to close (0: not closing)
    float quit_prompt_f_ = 1, quit_prompt_from_ = 1; unsigned quit_prompt_ft_ = 0;  // the focus's glide
    void render_quit_prompt(gfx::Renderer& rn);
    void open_quit_prompt();
    double stall_pos_ = 0; unsigned stall_since_ = 0; bool stall_moved_ = false;  // made-for-kids wall
    // DESIGN 7.7: the "next" row (Down in the player); 7.8: Shorts mode
    bool upnext_open_ = false; int upnext_sel_ = 0;
    std::vector<yt::SearchResult> upnext_items_; std::vector<int> upnext_idx_;   // the row's clips; list index or -1
    bool shorts_mode_ = false; unsigned shorts_anim_at_ = 0; int shorts_anim_dir_ = 0;
    std::string shorts_prev_thumb_; int cc_last_ = 0;
    int neighbour_index(int dir) const;
    void play_neighbour(int dir);
    void toggle_captions();
    void open_upnext();
    void render_upnext(gfx::Renderer& rn);
    void render_shorts(gfx::Renderer& rn, double pos, double dur, float alpha);
    void render_shorts_loading(gfx::Renderer& rn);
    void shorts_column(gfx::Renderer& rn, const yt::SearchResult& v, float alpha);
    std::vector<int> shorts_list() const;
    int  resume_prompt_sel_ = 0;               // 0 = Resume, 1 = Start over
    double resume_prompt_pos_ = 0;
    yt::SearchResult resume_prompt_item_;
    unsigned status_until_ = 0;   // SDL_GetTicks() deadline for the status banner

    // Default playback quality cap. All resolutions stay AVAILABLE, but we don't
    // default to 4K (too heavy for most targets). The future settings menu edits
    // this; YTC_MAXHEIGHT overrides it for testing (0 = uncapped).
    yt::VideoPrefs play_prefs_;

    // On-screen keyboard (Search mode).
    std::string query_input_;
    int kb_row_ = 0, kb_col_ = 0;
    int  kb_caret_ = 0;        // insertion index into query_input_ (ASCII, byte==char)
    bool kb_shift_ = false;    // one-shot uppercase for the next letter
    bool kb_thai_ = false;     // Brick OS: Thai Kedmanee layout instead of QWERTY
    // Brick OS: YouTube autocomplete shown as chips above the keyboard (Up from the
    // top row focuses them, A searches one). Fetched off-thread, debounced.
    std::vector<std::string> sugg_;
    bool sugg_focus_ = false;
    int  sugg_col_ = 0;
    std::string sugg_seen_, sugg_asked_;
    unsigned sugg_seen_ms_ = 0;
    std::thread sugg_thread_;
    std::atomic<bool> sugg_running_{false}, sugg_done_{false};
    std::mutex sugg_m_;
    std::string sugg_res_q_;
    std::vector<std::string> sugg_res_;
    int trig_l_ = 0, trig_r_ = 0;
    bool kb_caps_ = false;              // L1 twice quickly: caps lock until L1 again
    unsigned kb_l1_at_ = 0, kb_trig_at_ = 0, kb_trig_last_ = 0; int kb_trig_dir_ = 0;
    void kb_caret_step(int dir);
    void kb_tick();                     // L2/R2 held: the caret repeats
    void pump_suggestions();
    // Brick OS DESIGN.md: its fonts (Inter + the Thai font at em px, 768-high screen) and pieces
    enum DZ { DZ_STATUS, DZ_PCT, DZ_ROW, DZ_CARD, DZ_META, DZ_CHIP, DZ_CHIP_SEL, DZ_PILL, DZ_HINT, DZ_HINTKEY,
              DZ_LABEL, DZ_QUERY, DZ_KEY, DZ_KBTN, DZ_KHINT, DZ_KCHIP, DZ_BADGE,
              DZ_HKEYW, DZ_SEARCH, DZ_TOAST, DZ_DRAWER, DZ_CARD_FOC,
              DZ_SET_LABEL, DZ_SET_LABEL_F, DZ_SET_VALUE, DZ_SET_HEAD, DZ_TILE, DZ_SHEET_T, DZ_SHEET_M,
              DZ_CHIP_VAL, DZ_CHAPTER,
              DZ_PANEL_T, DZ_CM_NAME, DZ_CM_META, DZ_CM_TEXT, DZ_CM_REPLY, DZ_DESC_T, DZ_DESC, DZ_CH_NAME, DZ_DLG_T, DZ_DLG_B, DZ_N };
    std::unique_ptr<gfx::Font> dz_[DZ_N];
    std::unique_ptr<gfx::Texture> rail_tex_[6];
    void load_design_fonts();
    const gfx::Font& dz(int i) const { return dz_[i] ? *dz_[i] : *font_body_; }
    void design_status_bar(gfx::Renderer& rn, const std::string& title = "YouTube", float alpha = 1,
                           bool band = true, float dy = 0);
    // Brick OS look (ui_bos.cpp): the OS's ธีมสี and แถบสถานะ, its icons, toast, focus ring, drawer
    struct BosLook {
        gfx::Color focus = gfx::Color::rgb(0xF2F2F7), onfocus = gfx::Color::rgb(0x0B0B0D);
        gfx::Color primary = gfx::Color::rgb(0x4A9BFF), onprimary = gfx::Color::rgb(0xFFFFFF);
        gfx::Color hint = gfx::Color::rgb(0xF2F2F7), onhint = gfx::Color::rgb(0x0B0B0D);
        int bar_bits = 63; bool clock24 = true;
    } bos_;
    unsigned bos_read_ms_ = 0;
    void bos_refresh();
    std::map<std::string, std::unique_ptr<gfx::Texture>> bos_icons_;
    void bos_icon(gfx::Renderer& rn, const char* name, float x, float y, float size, gfx::Color c);
    void design_toast(gfx::Renderer& rn);
    void design_ring(gfx::Renderer& rn, const gfx::Rect& r, float radius);
    void design_drawer(gfx::Renderer& rn, const std::vector<std::pair<const char*, std::string>>& rows, int sel,
                       int current);
    void render_main_drawer(gfx::Renderer& rn);
    // ui_bos_menu.cpp: the menus drawn the Brick OS way
    int settings_cat() const;
    bool settings_page() const;
    void design_menu_row(gfx::Renderer& rn, const MenuItem& it, gfx::Rect r, bool foc, bool sep);
    void render_options_sheet(gfx::Renderer& rn);
    void render_list_sheet(gfx::Renderer& rn);
    void render_settings_page(gfx::Renderer& rn);
    // ui_bos_player.cpp
    void player_overlay(gfx::Renderer& rn, double pos, double dur, float alpha);
    void player_volume(gfx::Renderer& rn, float alpha);
    void design_side_panel(gfx::Renderer& rn, gfx::Rect& panel);   // comments / description
    yt::SearchResult desc_item_;   // what the description panel shows (author, views, date)
    void follow_selected();   // X in the TV view: follow / unfollow the tile's channel
    using Hints = std::vector<std::pair<std::string, std::string>>;
    void design_hint_bar(gfx::Renderer& rn, const Hints& right, const Hints& left = {}, float alpha = 1,
                         bool band = true);
    // ui_bos_browse.cpp: the browse views and the small screens
    float browse_rows_top() const;
    std::string card_meta(const yt::SearchResult& v);
    void design_thumb(gfx::Renderer& rn, const yt::SearchResult& v, const gfx::Rect& r, float rad, float alpha);
    void design_card(gfx::Renderer& rn, int i, float x, float ty, float cardw, float thumbh, bool foc);
    void design_browse_top(gfx::Renderer& rn, float cx0);
    void design_browse_hints(gfx::Renderer& rn);
    void design_center_meta(gfx::Renderer& rn, float y);
    void strip_visible(float reach);
    struct SheetRow { std::string label, value; bool danger; const char* icon; };
    void design_sheet(gfx::Renderer& rn, const std::string& heading, const std::string& note,
                      const std::vector<SheetRow>& rows, int sel, const Hints& right, const Hints& left = {});
    // DESIGN 5.7 wrap: held_ is true while main_ui injects a held direction's repeats
    bool held_ = false;
    int wrap_step(int& sel, int n, int dir);
    void grid_step(int& sel, int n, int cols, Action a);

    // ---- motion and sounds (DESIGN §5.7, §5.10) ----
    void input_(Action a);
    int input_depth_ = 0;
    int sfx_next_ = 0;                 // the sound of the press being handled (BosSfx)
    Action last_action_ = Action::None;
    mo::Bump bump_;                    // the end of a list
    mo::Glide g_ring_, g_drawer_, g_menu_drawer_, g_set_l_, g_set_r_, g_sheet_, g_tiles_, g_chip_;
    mo::Appear ap_drawer_, ap_sheet_, ap_panel_;
    mo::Tween shelves_tw_;
    std::vector<mo::Tween> shelf_tw_;
    bool card_ring_ = true, row_fill_ = true;   // false: the caller draws the focus (it glides)
    mo::Box glide(mo::Glide& g, long ctx, long key, mo::Box target);   // + the bump
    void focus_fill(gfx::Renderer& rn, mo::Glide& g, long ctx, long key, const gfx::Rect& r, float radius);
    // a page change (§5.7 "Push a page"): the last frame and the new page's first, slid 40 px over 320 ms
    std::string page_key() const;
    std::string pt_key_;
    bool pt_prev_browse_ = false, pt_need_new_ = false;
    unsigned pt_t0_ = 0;
    int pt_dir_ = 1;
    bool render_transition(gfx::Renderer& rn);
    void render_live(gfx::Renderer& rn);
    unsigned toast_t0_ = 0;
    std::string toast_shown_;
    bool kb_sym_ = false;      // the #+= symbols page
    void kb_clamp();

    // Async resolve (Select -> background thread -> play on the GL thread).
    std::thread resolve_thread_;
    std::atomic<bool> resolve_running_{false};
    std::atomic<bool> resolve_done_{false};
    std::mutex resolve_m_;
    ResolveResult resolve_result_;
    std::string loading_title_;
};

} // namespace ui
