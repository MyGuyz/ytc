// Brick OS menu sounds in YTC (DESIGN.md §5.10): the OS's tones, its level (Settings › เสียงเมนู) and its pack.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
	BOS_SFX_NONE,
	BOS_SFX_MOVE,	// focus moved
	BOS_SFX_OK,		// A
	BOS_SFX_BACK,	// B
	BOS_SFX_BUMP,	// a held direction reached the end
	BOS_SFX_ON,		// a switch went on
	BOS_SFX_OFF,	// a switch went off
	BOS_SFX_OPEN,	// a sheet came up
	BOS_SFX_LAUNCH, // a game or app starts
	BOS_SFX_WIN,
	BOS_SFX_FAV,
	BOS_SFX_UNFAV,
	BOS_SFX_COUNT
} BosSfx;
extern int ytc_sfx_vol;	 // 0 off, 1 soft, 2 normal (minuisettings menusounds)
extern int ytc_sfx_pack; // 0..2 (menusoundpack)
void BOS_sfxInit(void);
void BOS_sfx(BosSfx id);	  // play now
void BOS_sfxSoft(BosSfx id);  // play now, quieter (held repeats)
void BOS_sfxQuit(int wait_ms);
#ifdef __cplusplus
}
#endif
