/* See LICENSE for license details. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include <linux/input-event-codes.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include <pixman.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#define GLYPH_CACHE_SIZE 512

#include "xdg-shell-client-protocol.h"
#include "xdg-decoration-client-protocol.h"

char *argv0;
#include "arg.h"
#include "lt.h"
#include "win.h"

enum {
	ShiftMask   = 1 << 0,
	ControlMask = 1 << 1,
	Mod1Mask    = 1 << 2,
	Mod2Mask    = 1 << 3,
	Mod3Mask    = 1 << 4,
	Mod4Mask    = 1 << 5,
};

#define WL_ANY_MOD  UINT_MAX
#define WL_NO_MOD   0
#define WL_SCROLL_U 0x1000
#define WL_SCROLL_D 0x1001

typedef struct {
	uint mod;
	xkb_keysym_t keysym;
	void (*func)(const Arg *);
	const Arg arg;
} Shortcut;

typedef struct {
	uint mod;
	uint button;
	void (*func)(const Arg *);
	const Arg arg;
	uint release;
} MouseShortcut;

typedef struct {
	xkb_keysym_t k;
	uint mask;
	char *s;
	signed char appkey;
	signed char appcursor;
} Key;

static void clipcopy(const Arg *);
static void clippaste(const Arg *);
static void numlock(const Arg *);
static void selpaste(const Arg *);
static void zoom(const Arg *);
static void zoomabs(const Arg *);
static void zoomreset(const Arg *);
static void ttysend(const Arg *);

#include "config.h"

#define IS_SET(flag) ((win.mode & (flag)) != 0)

typedef struct {
	uint8_t r, g, b, a;
} Color;

typedef struct {
	int tw, th;
	int w, h;
	int ch, cw;
	int mode;
	int cursor;
} TermWindow;

typedef struct {
	FT_Face face;
	FcPattern *pattern;
	int ascent, descent, height, width;
	int badslant, badweight;
} Font;

typedef struct {
	struct wl_display *dpy;
	struct wl_registry *reg;
	struct wl_compositor *comp;
	struct wl_shm *shm;
	struct wl_seat *seat;
	struct wl_keyboard *kbd;
	struct wl_pointer *ptr;
	struct wl_data_device_manager *ddm;
	struct wl_data_device *ddev;
	struct wl_data_source *clip_src;
	struct wl_data_offer *clip_offer;
	struct xdg_wm_base *wm;
	struct zxdg_decoration_manager_v1 *decomgr;
	struct zxdg_toplevel_decoration_v1 *deco;
	struct wl_surface *surf;
	struct xdg_surface *xdgsurf;
	struct xdg_toplevel *toplevel;

	struct wl_shm_pool *pool;
	struct wl_buffer *buf;
	void *shm_data;
	size_t shm_size;
	pixman_image_t *pix;

	struct xkb_context *xkb_ctx;
	struct xkb_keymap *xkb_map;
	struct xkb_state *xkb_state;
	uint mods;
	int ptr_x, ptr_y;
	uint buttons;
	int configured;
	int pending_w, pending_h;
	int closed;
	uint32_t serial;
	int32_t rep_rate;
	int32_t rep_delay;
	uint32_t rep_key;
	int rep_active;
	struct timespec rep_next;
} WLWindow;

typedef struct {
	Color *col;
	size_t collen;
	FT_Library ft;
	Font font, bfont, ifont, ibfont;
} DC;

static DC dc;
static WLWindow wl;
static TermWindow win;
static char *primary_sel = NULL;
static char *clipboard_sel = NULL;
static struct timespec tclick1, tclick2;
static char *usedfont = NULL;
static double usedfontsize = 0;
static double defaultfontsize = 0;
static char *opt_class = NULL;
static char **opt_cmd = NULL;
static char *opt_font = NULL;
static char *opt_io = NULL;
static char *opt_line = NULL;
static char *opt_name = NULL;
static char *opt_title = NULL;

static int
create_shm_file(size_t size)
{
	char tmpl[] = "/tmp/lt-shm-XXXXXX";
	int fd = mkstemp(tmpl);
	if (fd < 0)
		die("mkstemp: %s\n", strerror(errno));
	unlink(tmpl);
	if (ftruncate(fd, size) < 0) {
		close(fd);
		die("ftruncate: %s\n", strerror(errno));
	}
	return fd;
}

static void
destroy_shm(void)
{
	if (wl.pix) {
		pixman_image_unref(wl.pix);
		wl.pix = NULL;
	}
	if (wl.buf) {
		wl_buffer_destroy(wl.buf);
		wl.buf = NULL;
	}
	if (wl.pool) {
		wl_shm_pool_destroy(wl.pool);
		wl.pool = NULL;
	}
	if (wl.shm_data) {
		munmap(wl.shm_data, wl.shm_size);
		wl.shm_data = NULL;
		wl.shm_size = 0;
	}
}

static void
alloc_shm(int w, int h)
{
	int stride = w * 4;
	size_t size = (size_t)stride * (size_t)h;
	int fd;

	destroy_shm();
	fd = create_shm_file(size);
	wl.shm_data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (wl.shm_data == MAP_FAILED) {
		close(fd);
		die("mmap: %s\n", strerror(errno));
	}
	wl.shm_size = size;
	wl.pool = wl_shm_create_pool(wl.shm, fd, size);
	wl.buf = wl_shm_pool_create_buffer(wl.pool, 0, w, h, stride,
									   WL_SHM_FORMAT_ARGB8888);
	close(fd);
	wl.pix = pixman_image_create_bits(PIXMAN_a8r8g8b8, w, h,
									  wl.shm_data, stride);
}

static pixman_color_t
to_pixman(Color c)
{
	return (pixman_color_t){
		.red   = (uint16_t)c.r * 257,
		.green = (uint16_t)c.g * 257,
		.blue  = (uint16_t)c.b * 257,
		.alpha = (uint16_t)c.a * 257,
	};
}

static void
fill_rect(int x, int y, int w, int h, Color c)
{
	pixman_color_t pc = to_pixman(c);
	pixman_box32_t box = { x, y, x + w, y + h };
	if (!wl.pix || w <= 0 || h <= 0)
		return;
	pixman_image_fill_boxes(PIXMAN_OP_SRC, wl.pix, &pc, 1, &box);
}

static int
parse_hex_color(const char *s, Color *out)
{
	unsigned int r, g, b;
	if (!s)
		return 0;
	if (sscanf(s, "#%02x%02x%02x", &r, &g, &b) == 3) {
		*out = (Color){ r, g, b, 255 };
		return 1;
	}
	return 0;
}

static ushort
sixd_to_8bit(int x)
{
	return x == 0 ? 0 : 55 + 40 * x;
}

static int
xloadcolor(int i, const char *name, Color *ncolor)
{
	if (!name) {
		if (BETWEEN(i, 16, 255)) {
			if (i < 6 * 6 * 6 + 16) {
				ncolor->r = sixd_to_8bit(((i - 16) / 36) % 6);
				ncolor->g = sixd_to_8bit(((i - 16) / 6) % 6);
				ncolor->b = sixd_to_8bit((i - 16) % 6);
			} else {
				uint8_t v = 8 + 10 * (i - (6 * 6 * 6 + 16));
				ncolor->r = ncolor->g = ncolor->b = v;
			}
			ncolor->a = 255;
			return 1;
		}
		name = colorname[i];
	}
	return parse_hex_color(name, ncolor);
}

void
xloadcols(void)
{
	size_t i;
	if (!dc.col) {
		dc.collen = MAX(LEN(colorname), 256);
		dc.col = xmalloc(dc.collen * sizeof(Color));
	}
	for (i = 0; i < dc.collen; i++) {
		if (!xloadcolor((int)i, NULL, &dc.col[i]))
			dc.col[i] = (Color){ 0, 0, 0, 255 };
	}
}

int
xgetcolor(int x, unsigned char *r, unsigned char *g, unsigned char *b)
{
	if (!BETWEEN(x, 0, (int)dc.collen - 1))
		return 1;
	*r = dc.col[x].r;
	*g = dc.col[x].g;
	*b = dc.col[x].b;
	return 0;
}

int
xsetcolorname(int x, const char *name)
{
	Color nc;
	if (!BETWEEN(x, 0, (int)dc.collen - 1))
		return 1;
	if (!xloadcolor(x, name, &nc))
		return 1;
	dc.col[x] = nc;
	return 0;
}

static int
load_face(Font *f, FcPattern *pat, double px)
{
	FcPattern *cfg = FcPatternDuplicate(pat);
	FcPattern *match;
	FcResult res;
	FcChar8 *file = NULL;
	int idx = 0;

	if (!cfg)
		return 1;
	FcConfigSubstitute(NULL, cfg, FcMatchPattern);
	FcDefaultSubstitute(cfg);
	match = FcFontMatch(NULL, cfg, &res);
	if (!match) {
		FcPatternDestroy(cfg);
		return 1;
	}
	if (FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch) {
		FcPatternDestroy(match);
		FcPatternDestroy(cfg);
		return 1;
	}
	FcPatternGetInteger(match, FC_INDEX, 0, &idx);
	if (FT_New_Face(dc.ft, (const char *)file, idx, &f->face)) {
		FcPatternDestroy(match);
		FcPatternDestroy(cfg);
		return 1;
	}
	FT_Set_Pixel_Sizes(f->face, 0, (FT_UInt)px);
	f->pattern = cfg;
	f->ascent = (int)(f->face->size->metrics.ascender >> 6);
	f->descent = (int)(-(f->face->size->metrics.descender >> 6));
	f->height = f->ascent + f->descent;
	{
		const char *p;
		int maxw = 0;
		for (p = ascii_printable; *p; p++) {
			if (FT_Load_Char(f->face, (unsigned char)*p, FT_LOAD_DEFAULT) == 0) {
				int adv = (int)((f->face->glyph->advance.x + 63) >> 6);
				if (adv > maxw)
					maxw = adv;
			}
		}
		f->width = maxw > 0 ? maxw : (int)ceil(px * 0.6);
	}
	FcPatternDestroy(match);
	return 0;
}

static void
unload_face(Font *f)
{
	if (f->face) {
		FT_Done_Face(f->face);
		f->face = NULL;
	}
	if (f->pattern) {
		FcPatternDestroy(f->pattern);
		f->pattern = NULL;
	}
}

static void
xunloadfonts(void)
{
	unload_face(&dc.font);
	unload_face(&dc.bfont);
	unload_face(&dc.ifont);
	unload_face(&dc.ibfont);
}

static void
xloadfonts(const char *fontstr, double fontsize)
{
	FcPattern *pat = FcNameParse((const FcChar8 *)fontstr);
	double val = 12;

	if (!pat)
		die("can't parse font %s\n", fontstr);
	if (fontsize > 1) {
		FcPatternDel(pat, FC_PIXEL_SIZE);
		FcPatternDel(pat, FC_SIZE);
		FcPatternAddDouble(pat, FC_PIXEL_SIZE, fontsize);
		usedfontsize = fontsize;
	} else {
		if (FcPatternGetDouble(pat, FC_PIXEL_SIZE, 0, &val) == FcResultMatch)
			usedfontsize = val;
		else {
			FcPatternAddDouble(pat, FC_PIXEL_SIZE, 12);
			usedfontsize = 12;
		}
		defaultfontsize = usedfontsize;
	}

	if (load_face(&dc.font, pat, usedfontsize))
		die("can't open font %s\n", fontstr);

	win.cw = MAX(1, (int)ceilf(dc.font.width * cwscale));
	win.ch = MAX(1, (int)ceilf(dc.font.height * chscale));

	FcPatternDel(pat, FC_STYLE);
	FcPatternDel(pat, FC_FULLNAME);

	FcPatternDel(pat, FC_SLANT);
	FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC);
	if (load_face(&dc.ifont, pat, usedfontsize))
		dc.ifont.badslant = 1;

	FcPatternDel(pat, FC_WEIGHT);
	FcPatternAddInteger(pat, FC_WEIGHT, FC_WEIGHT_BOLD);
	if (load_face(&dc.ibfont, pat, usedfontsize))
		dc.ibfont.badweight = 1;

	FcPatternDel(pat, FC_SLANT);
	FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ROMAN);
	if (load_face(&dc.bfont, pat, usedfontsize))
		dc.bfont.badweight = 1;

	FcPatternDestroy(pat);
}

static Color
resolve_color(uint32_t c)
{
	if (IS_TRUECOL(c))
		return (Color){ (c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff, 255 };
	if (c < dc.collen)
		return dc.col[c];
	return dc.col[defaultfg];
}

static int
draw_block(Rune u, int x, int y, int w, int h, Color fg)
{
  int hw = w / 2, hh = h / 2;

  if (u < 0x2580 || u > 0x259F)
    return 0;

  switch (u) {
  case 0x2580: /* ▀ upper half */
    fill_rect(x, y, w, hh, fg);
    return 1;
  case 0x2581: case 0x2582: case 0x2583: case 0x2584: /* ▁..▄ lower 1/8..4/8 */
  case 0x2585: case 0x2586: case 0x2587: {            /* ▅..▇ lower 5/8..7/8 */
    int bh = (h * (u - 0x2580) + 4) / 8;
    fill_rect(x, y + h - bh, w, bh, fg);
    return 1;
  }
  case 0x2588: /* █ full block */
    fill_rect(x, y, w, h, fg);
    return 1;
  case 0x2589: case 0x258A: case 0x258B: case 0x258C: /* ▉..▌ left 7/8..4/8 */
  case 0x258D: case 0x258E: case 0x258F: {            /* ▍..▏ left 3/8..1/8 */
    int bw = (w * (0x2590 - u) + 4) / 8;
    fill_rect(x, y, bw, h, fg);
    return 1;
  }
  case 0x2590: /* ▐ right half */
    fill_rect(x + hw, y, w - hw, h, fg);
    return 1;
  case 0x2594: { /* ▔ upper 1/8 */
    int bh = MAX(1, (h + 4) / 8);
    fill_rect(x, y, w, bh, fg);
    return 1;
  }
  case 0x2595: { /* ▕ right 1/8 */
    int bw = MAX(1, (w + 4) / 8);
    fill_rect(x + w - bw, y, bw, h, fg);
    return 1;
  }
  case 0x2596: /* ▖ quadrant lower left */
    fill_rect(x, y + hh, hw, h - hh, fg);
    return 1;
  case 0x2597: /* ▗ quadrant lower right */
    fill_rect(x + hw, y + hh, w - hw, h - hh, fg);
    return 1;
  case 0x2598: /* ▘ quadrant upper left */
    fill_rect(x, y, hw, hh, fg);
    return 1;
  case 0x2599: /* ▙ upper left + lower left + lower right */
    fill_rect(x, y, hw, h, fg);
    fill_rect(x + hw, y + hh, w - hw, h - hh, fg);
    return 1;
  case 0x259A: /* ▚ upper left + lower right */
    fill_rect(x, y, hw, hh, fg);
    fill_rect(x + hw, y + hh, w - hw, h - hh, fg);
    return 1;
  case 0x259B: /* ▛ upper left + upper right + lower left */
    fill_rect(x, y, w, hh, fg);
    fill_rect(x, y + hh, hw, h - hh, fg);
    return 1;
  case 0x259C: /* ▜ upper left + upper right + lower right */
    fill_rect(x, y, w, hh, fg);
    fill_rect(x + hw, y + hh, w - hw, h - hh, fg);
    return 1;
  case 0x259D: /* ▝ quadrant upper right */
    fill_rect(x + hw, y, w - hw, hh, fg);
    return 1;
  case 0x259E: /* ▞ upper right + lower left */
    fill_rect(x + hw, y, w - hw, hh, fg);
    fill_rect(x, y + hh, hw, h - hh, fg);
    return 1;
  case 0x259F: /* ▟ upper right + lower left + lower right */
    fill_rect(x + hw, y, w - hw, h, fg);
    fill_rect(x, y + hh, hw, h - hh, fg);
    return 1;
  default:
    return 0;
  }
}

typedef struct {
	Rune u;
	FT_Face face;
	int bold;
	pixman_image_t *mask;
	uint8_t *buf;
	int w, h;
	int left, top;
} GlyphCacheEntry;

static GlyphCacheEntry gcache[GLYPH_CACHE_SIZE];

static void
clear_glyph_cache(void)
{
	int i;
	for (i = 0; i < GLYPH_CACHE_SIZE; i++) {
		if (gcache[i].mask) {
			pixman_image_unref(gcache[i].mask);
			gcache[i].mask = NULL;
		}
		free(gcache[i].buf);
		gcache[i].buf = NULL;
		gcache[i].face = NULL;
		gcache[i].u = 0;
	}
}

static GlyphCacheEntry *
get_cached_glyph(Font *f, Rune u, int need_bold, int *is_bitmap_out)
{
	unsigned int idx = ((unsigned int)u * 2654435761U ^
	                    (unsigned int)(uintptr_t)f->face ^
	                    (unsigned int)need_bold) % GLYPH_CACHE_SIZE;
	GlyphCacheEntry *e = &gcache[idx];

	if (e->mask && e->u == u && e->face == f->face && e->bold == need_bold) {
		*is_bitmap_out = (f->face->glyph->format == FT_GLYPH_FORMAT_BITMAP);
		return e;
	}

	if (FT_Load_Char(f->face, u, FT_LOAD_DEFAULT) != 0)
		return NULL;

	int is_bm = (f->face->glyph->format == FT_GLYPH_FORMAT_BITMAP);
	*is_bitmap_out = is_bm;
	if (need_bold && !is_bm)
		FT_GlyphSlot_Embolden(f->face->glyph);
	FT_Render_Glyph(f->face->glyph, FT_RENDER_MODE_NORMAL);

	FT_Bitmap *bm = &f->face->glyph->bitmap;
	if (bm->width == 0 || bm->rows == 0 || bm->pixel_mode != FT_PIXEL_MODE_GRAY)
		return NULL;

	if (e->mask) {
		pixman_image_unref(e->mask);
		e->mask = NULL;
	}
	free(e->buf);
	e->buf = NULL;

	int stride = ((int)bm->width + 3) & ~3;
	e->buf = calloc((size_t)stride * bm->rows, 1);
	if (!e->buf)
		return NULL;

	unsigned int r;
	for (r = 0; r < bm->rows; r++)
		memcpy(e->buf + (size_t)r * stride,
		       bm->buffer + (size_t)r * bm->pitch, bm->width);

	e->mask = pixman_image_create_bits(PIXMAN_a8, (int)bm->width, (int)bm->rows,
	                                   (uint32_t *)e->buf, stride);
	if (!e->mask) {
		free(e->buf);
		e->buf = NULL;
		return NULL;
	}

	e->u = u;
	e->face = f->face;
	e->bold = need_bold;
	e->w = (int)bm->width;
	e->h = (int)bm->rows;
	e->left = f->face->glyph->bitmap_left;
	e->top = f->face->glyph->bitmap_top;
	return e;
}

static void
draw_glyph(Glyph g, int col, int row)
{
	int x = borderpx + col * win.cw;
	int y = borderpx + row * win.ch;
	int w = win.cw * ((g.mode & ATTR_WIDE) ? 2 : 1);
	Color fg = resolve_color(g.fg);
	Color bg = resolve_color(g.bg);
	Font *f = &dc.font;
	int need_bold = (g.mode & ATTR_BOLD) != 0;

	if (IS_SET(MODE_REVERSE)) {
		Color t = fg;
		fg = bg;
		bg = t;
	}
	if (g.mode & ATTR_REVERSE) {
		Color t = fg;
		fg = bg;
		bg = t;
	}
	if ((g.mode & ATTR_INVISIBLE) ||
		((g.mode & ATTR_BLINK) && (win.mode & MODE_BLINK)))
		fg = bg;

	fill_rect(x, y, w, win.ch, bg);

	if (draw_block(g.u, x, y, w, win.ch, fg))
		return;

	if ((g.mode & ATTR_BOLD) && (g.mode & ATTR_ITALIC) && dc.ibfont.face)
		f = &dc.ibfont;
	else if ((g.mode & ATTR_ITALIC) && dc.ifont.face)
		f = &dc.ifont;
	else if ((g.mode & ATTR_BOLD) && dc.bfont.face)
		f = &dc.bfont;

	if (need_bold && f->face && (f->face->style_flags & FT_STYLE_FLAG_BOLD))
		need_bold = 0;

	if (g.u != ' ' && g.u != 0 &&
		FT_Load_Char(f->face, g.u, FT_LOAD_DEFAULT) == 0) {
		FT_Bitmap *bm;
		int gx, gy, is_bitmap;

		is_bitmap = (f->face->glyph->format == FT_GLYPH_FORMAT_BITMAP);
		if (need_bold && !is_bitmap)
			FT_GlyphSlot_Embolden(f->face->glyph);
		FT_Render_Glyph(f->face->glyph, FT_RENDER_MODE_NORMAL);

		bm = &f->face->glyph->bitmap;
		gx = x + f->face->glyph->bitmap_left;
		gy = y + dc.font.ascent - f->face->glyph->bitmap_top;
		if (bm->width > 0 && bm->rows > 0 &&
			bm->pixel_mode == FT_PIXEL_MODE_GRAY) {
			int stride = ((int)bm->width + 3) & ~3;
			uint8_t *aligned = calloc((size_t)stride * bm->rows, 1);
			if (aligned) {
				unsigned int r;
				pixman_image_t *mask, *src;
				pixman_color_t pc = to_pixman(fg);
				for (r = 0; r < bm->rows; r++)
					memcpy(aligned + (size_t)r * stride,
					       bm->buffer + (size_t)r * bm->pitch,
					       bm->width);
				mask = pixman_image_create_bits(
					PIXMAN_a8, (int)bm->width, (int)bm->rows,
					(uint32_t *)aligned, stride);
				src = pixman_image_create_solid_fill(&pc);
				if (mask && src) {
					pixman_image_composite32(
						PIXMAN_OP_OVER, src, mask, wl.pix,
						0, 0, 0, 0, gx, gy,
						(int)bm->width, (int)bm->rows);
					if (need_bold && is_bitmap) {
						int bw = (int)bm->width;
						if (gx + 1 + bw > x + w)
							bw = x + w - (gx + 1);
						if (bw > 0)
							pixman_image_composite32(
								PIXMAN_OP_OVER, src, mask, wl.pix,
								0, 0, 0, 0, gx + 1, gy,
								bw, (int)bm->rows);
					}
				}
				if (src)
					pixman_image_unref(src);
				if (mask)
					pixman_image_unref(mask);
				free(aligned);
			}
		}
	}
	if (g.mode & ATTR_UNDERLINE)
		fill_rect(x, y + (int)(dc.font.ascent * chscale) + 1, w, 1, fg);
	if (g.mode & ATTR_STRUCK)
		fill_rect(x, y + (int)(2 * dc.font.ascent * chscale / 3), w, 1, fg);
}

int
xstartdraw(void)
{
	return wl.pix != NULL;
}
void
xdrawline(Line line, int x1, int y1, int x2)
{
	int x;
	for (x = x1; x < x2; x++) {
		Glyph g = line[x];
		if (g.mode == ATTR_WDUMMY)
			continue;
		if (selected(x, y1))
			g.mode ^= ATTR_REVERSE;
		draw_glyph(g, x, y1);
	}
}
void
xdrawcursor(int cx, int cy, Glyph g, int ox, int oy, Glyph og)
{
	Color drawcol;
	if (selected(ox, oy))
		og.mode ^= ATTR_REVERSE;
	draw_glyph(og, ox, oy);
	if (IS_SET(MODE_HIDE))
		return;
	g.mode &= ATTR_BOLD | ATTR_ITALIC | ATTR_UNDERLINE | ATTR_STRUCK | ATTR_WIDE;
	if (selected(cx, cy)) {
		g.fg = defaultfg;
		g.bg = defaultrcs;
	} else {
		g.fg = defaultbg;
		g.bg = defaultcs;
	}
	drawcol = dc.col[g.bg];
	if (IS_SET(MODE_FOCUSED)) {
		switch (win.cursor) {
			case 7:
				g.u = 0x2603;
				/* FALLTHROUGH */
				case 0:
				case 1:
				case 2:
					draw_glyph(g, cx, cy);
					break;
				case 3:
				case 4:
					fill_rect(borderpx + cx * win.cw,
							  borderpx + (cy + 1) * win.ch - cursorthickness,
							  win.cw, cursorthickness, drawcol);
					break;
				case 5:
				case 6:
					fill_rect(borderpx + cx * win.cw,
							  borderpx + cy * win.ch,
			   cursorthickness, win.ch, drawcol);
					break;
		}
	} else {
		int x = borderpx + cx * win.cw;
		int y = borderpx + cy * win.ch;
		fill_rect(x, y, win.cw, 1, drawcol);
		fill_rect(x, y, 1, win.ch, drawcol);
		fill_rect(x + win.cw - 1, y, 1, win.ch, drawcol);
		fill_rect(x, y + win.ch - 1, win.cw, 1, drawcol);
	}
}
void
xfinishdraw(void)
{
	if (!wl.surf || !wl.buf)
		return;
	wl_surface_attach(wl.surf, wl.buf, 0, 0);
	wl_surface_damage_buffer(wl.surf, 0, 0, win.w, win.h);
	wl_surface_commit(wl.surf);
}
void
xximspot(int x, int y)
{
	(void)x;
	(void)y;
}
void
xsettitle(char *p)
{
	if (!p || p[0] == '\0')
		p = opt_title ? opt_title : "lt";
	if (wl.toplevel)
		xdg_toplevel_set_title(wl.toplevel, p);
}
void
xseticontitle(char *p)
{
	xsettitle(p);
}
void
xsetpointermotion(int set)
{
	(void)set;
}
void
xsetmode(int set, unsigned int flags)
{
	int mode = win.mode;
	MODBIT(win.mode, set, flags);
	if ((win.mode & MODE_REVERSE) != (mode & MODE_REVERSE))
		redraw();
}
int
xsetcursor(int cursor)
{
	if (!BETWEEN(cursor, 0, 7))
		return 1;
	win.cursor = cursor;
	return 0;
}
void
xbell(void)
{
	(void)bellvolume;
}
static void
data_source_send(void *data, struct wl_data_source *src,
				 const char *mime, int32_t fd)
{
	(void)data;
	(void)src;
	(void)mime;
	if (clipboard_sel)
		(void)!write(fd, clipboard_sel, strlen(clipboard_sel));
	close(fd);
}
static void
data_source_cancelled(void *data, struct wl_data_source *src)
{
	(void)data;
	wl_data_source_destroy(src);
	if (wl.clip_src == src)
		wl.clip_src = NULL;
}
static const struct wl_data_source_listener data_source_listener = {
	.send = data_source_send,
	.cancelled = data_source_cancelled,
};
void
clipcopy(const Arg *dummy)
{
	(void)dummy;
	free(clipboard_sel);
	clipboard_sel = primary_sel ? xstrdup(primary_sel) : NULL;
	if (!clipboard_sel || !wl.ddm || !wl.ddev)
		return;
	if (wl.clip_src)
		wl_data_source_destroy(wl.clip_src);
	wl.clip_src = wl_data_device_manager_create_data_source(wl.ddm);
	wl_data_source_add_listener(wl.clip_src, &data_source_listener, NULL);
	wl_data_source_offer(wl.clip_src, "text/plain;charset=utf-8");
	wl_data_source_offer(wl.clip_src, "text/plain");
	wl_data_device_set_selection(wl.ddev, wl.clip_src, wl.serial);
}
void
clippaste(const Arg *dummy)
{
	int pfd[2];
	char buf[4096];
	ssize_t n, i;
	(void)dummy;
	if (!wl.clip_offer || pipe(pfd) < 0)
		return;
	wl_data_offer_receive(wl.clip_offer, "text/plain;charset=utf-8", pfd[1]);
	wl_display_flush(wl.dpy);
	close(pfd[1]);
	if (IS_SET(MODE_BRCKTPASTE))
		ttywrite("\033[200~", 6, 0);
	while ((n = read(pfd[0], buf, sizeof(buf))) > 0) {
		for (i = 0; i < n; i++)
			if (buf[i] == '\n')
				buf[i] = '\r';
		ttywrite(buf, (size_t)n, 1);
	}
	if (IS_SET(MODE_BRCKTPASTE))
		ttywrite("\033[201~", 6, 0);
	close(pfd[0]);
}

void
selpaste(const Arg *dummy)
{
	char buf[4096];
	const char *p, *end;
	(void)dummy;
	if (!primary_sel)
		return;
	if (IS_SET(MODE_BRCKTPASTE))
		ttywrite("\033[200~", 6, 0);
	p = primary_sel;
	end = p + strlen(p);
	while (p < end) {
		size_t chunk = MIN((size_t)(end - p), sizeof(buf));
		size_t i;
		for (i = 0; i < chunk; i++)
			buf[i] = (p[i] == '\n') ? '\r' : p[i];
		ttywrite(buf, chunk, 1);
		p += chunk;
	}
	if (IS_SET(MODE_BRCKTPASTE))
		ttywrite("\033[201~", 6, 0);
}

void
xsetsel(char *str)
{
	if (!str)
		return;
	free(primary_sel);
	primary_sel = str;
}
void
xclipcopy(void)
{
	clipcopy(NULL);
}
void
numlock(const Arg *dummy)
{
	(void)dummy;
	win.mode ^= MODE_NUMLOCK;
}

static void
cresize(int width, int height)
{
	static int last_col = 0, last_row = 0;
	int col, row;

	if (width > 0 && height > 0 && width == win.w && height == win.h && wl.pix)
		return;
	if (width > 0)
		win.w = width;
	if (height > 0)
		win.h = height;
	col = MAX(1, (win.w - 2 * borderpx) / win.cw);
	row = MAX(1, (win.h - 2 * borderpx) / win.ch);
	win.tw = col * win.cw;
	win.th = row * win.ch;
	alloc_shm(win.w, win.h);
	fill_rect(0, 0, win.w, win.h, dc.col[defaultbg]);
	if (wl.surf)
		wl_surface_set_buffer_scale(wl.surf, 1);
	if (col != last_col || row != last_row) {
		last_col = col;
		last_row = row;
		tresize(col, row);
		ttyresize(win.tw, win.th);
	}
}

void
zoomabs(const Arg *arg)
{
	xunloadfonts();
	xloadfonts(usedfont, arg->f);
	cresize(win.w, win.h);
	redraw();
}
void
zoom(const Arg *arg)
{
	Arg larg = { .f = usedfontsize + arg->f };
	zoomabs(&larg);
}
void
zoomreset(const Arg *arg)
{
	Arg larg;
	(void)arg;
	if (defaultfontsize > 0) {
		larg.f = defaultfontsize;
		zoomabs(&larg);
	}
}
void
ttysend(const Arg *arg)
{
	ttywrite(arg->s, strlen(arg->s), 1);
}
static int
match(uint mask, uint state)
{
	return mask == WL_ANY_MOD || mask == (state & ~ignoremod);
}
static char *
kmap(xkb_keysym_t k, uint state)
{
	size_t i;
	for (i = 0; i < LEN(mappedkeys); i++)
		if (mappedkeys[i] == k)
			break;
	if (i == LEN(mappedkeys) && (k & 0xFFFF) < 0xFD00)
		return NULL;
	for (i = 0; i < LEN(key); i++) {
		Key *kp = &key[i];
		if (kp->k != k || !match(kp->mask, state))
			continue;
		if (IS_SET(MODE_APPKEYPAD) ? kp->appkey < 0 : kp->appkey > 0)
			continue;
		if (IS_SET(MODE_NUMLOCK) && kp->appkey == 2)
			continue;
		if (IS_SET(MODE_APPCURSOR) ? kp->appcursor < 0 : kp->appcursor > 0)
			continue;
		return kp->s;
	}
	return NULL;
}
static void
kbd_keymap(void *data, struct wl_keyboard *kbd, uint32_t fmt, int32_t fd, uint32_t size)
{
	char *map;
	(void)data;
	(void)kbd;
	if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
		close(fd);
		return;
	}
	map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (map == MAP_FAILED)
		return;
	if (wl.xkb_map)
		xkb_keymap_unref(wl.xkb_map);
	if (wl.xkb_state)
		xkb_state_unref(wl.xkb_state);
	wl.xkb_map = xkb_keymap_new_from_string(wl.xkb_ctx, map,
											XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
	munmap(map, size);
	if (wl.xkb_map)
		wl.xkb_state = xkb_state_new(wl.xkb_map);
}
static void
kbd_enter(void *data, struct wl_keyboard *kbd, uint32_t serial,
		  struct wl_surface *surf, struct wl_array *keys)
{
	(void)data;
	(void)kbd;
	(void)surf;
	(void)keys;
	wl.serial = serial;
	win.mode |= MODE_FOCUSED;
	if (IS_SET(MODE_FOCUS))
		ttywrite("\033[I", 3, 0);
	redraw();
}
static void
add_ms(struct timespec *dst, const struct timespec *base, long ms)
{
	dst->tv_sec = base->tv_sec + ms / 1000;
	dst->tv_nsec = base->tv_nsec + (ms % 1000) * 1000000L;
	if (dst->tv_nsec >= 1000000000L) {
		dst->tv_sec += 1;
		dst->tv_nsec -= 1000000000L;
	}
}
static void
handle_key(uint32_t keycode)
{
	xkb_keysym_t sym;
	char buf[64], *customkey;
	size_t i;
	int len;
	if (!wl.xkb_state || IS_SET(MODE_KBDLOCK))
		return;
	sym = xkb_state_key_get_one_sym(wl.xkb_state, keycode + 8);
	for (i = 0; i < LEN(shortcuts); i++) {
		if (sym == shortcuts[i].keysym && match(shortcuts[i].mod, wl.mods)) {
			shortcuts[i].func(&shortcuts[i].arg);
			return;
		}
	}
	if ((customkey = kmap(sym, wl.mods))) {
		ttywrite(customkey, strlen(customkey), 1);
		return;
	}
	len = xkb_state_key_get_utf8(wl.xkb_state, keycode + 8, buf, sizeof(buf) - 1);
	if (len <= 0)
		return;
	if (len == 1 && (wl.mods & Mod1Mask)) {
		buf[1] = buf[0];
		buf[0] = '\033';
		len = 2;
	}
	ttywrite(buf, (size_t)len, 1);
}
static void
kbd_leave(void *data, struct wl_keyboard *kbd, uint32_t serial,
		  struct wl_surface *surf)
{
	(void)data;
	(void)kbd;
	(void)serial;
	(void)surf;
	wl.rep_active = 0;
	win.mode &= ~MODE_FOCUSED;
	if (IS_SET(MODE_FOCUS))
		ttywrite("\033[O", 3, 0);
	redraw();
}
static void
kbd_key(void *data, struct wl_keyboard *kbd, uint32_t serial, uint32_t time,
		uint32_t keycode, uint32_t state)
{
	(void)data;
	(void)kbd;
	(void)time;
	wl.serial = serial;
	if (state == WL_KEYBOARD_KEY_STATE_RELEASED) {
		if (wl.rep_active && wl.rep_key == keycode)
			wl.rep_active = 0;
		return;
	}
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED)
		return;
	handle_key(keycode);
	if (wl.rep_rate > 0 && wl.xkb_map &&
	    xkb_keymap_key_repeats(wl.xkb_map, keycode + 8)) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		wl.rep_key = keycode;
		wl.rep_active = 1;
		add_ms(&wl.rep_next, &now, wl.rep_delay > 0 ? wl.rep_delay : 400);
	} else {
		wl.rep_active = 0;
	}
}
static void
kbd_modifiers(void *data, struct wl_keyboard *kbd, uint32_t serial,
			  uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group)
{
	(void)data;
	(void)kbd;
	(void)serial;
	if (!wl.xkb_state)
		return;
	xkb_state_update_mask(wl.xkb_state, depressed, latched, locked, 0, 0, group);
	wl.mods = 0;
	if (xkb_state_mod_name_is_active(wl.xkb_state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0)
		wl.mods |= ShiftMask;
	if (xkb_state_mod_name_is_active(wl.xkb_state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0)
		wl.mods |= ControlMask;
	if (xkb_state_mod_name_is_active(wl.xkb_state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0)
		wl.mods |= Mod1Mask;
	if (xkb_state_mod_name_is_active(wl.xkb_state, XKB_MOD_NAME_NUM, XKB_STATE_MODS_EFFECTIVE) > 0)
		wl.mods |= Mod2Mask;
	if (xkb_state_mod_name_is_active(wl.xkb_state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0)
		wl.mods |= Mod4Mask;
}
static void
kbd_repeat_info(void *data, struct wl_keyboard *kbd, int32_t rate, int32_t delay)
{
	(void)data;
	(void)kbd;
	wl.rep_rate = rate;
	wl.rep_delay = delay;
}
static const struct wl_keyboard_listener kbd_listener = {
	.keymap = kbd_keymap,
	.enter = kbd_enter,
	.leave = kbd_leave,
	.key = kbd_key,
	.modifiers = kbd_modifiers,
	.repeat_info = kbd_repeat_info,
};
static int
evcol_px(int px)
{
	int x = px - borderpx;
	LIMIT(x, 0, win.tw - 1);
	return x / win.cw;
}
static int
evrow_px(int py)
{
	int y = py - borderpx;
	LIMIT(y, 0, win.th - 1);
	return y / win.ch;
}
static void
ptr_enter(void *data, struct wl_pointer *ptr, uint32_t serial,
		  struct wl_surface *surf, wl_fixed_t sx, wl_fixed_t sy)
{
	(void)data;
	(void)ptr;
	(void)surf;
	wl.serial = serial;
	wl.ptr_x = wl_fixed_to_int(sx);
	wl.ptr_y = wl_fixed_to_int(sy);
}

static void
mousereport(uint button, int rel)
{
	char buf[40];
	int len, code;
	int x = evcol_px(wl.ptr_x);
	int y = evrow_px(wl.ptr_y);

	if (!IS_SET(MODE_MOUSEX10)) {
		code = 0;
		if (wl.mods & ShiftMask)
			code |= 4;
		if (wl.mods & Mod1Mask)
			code |= 8;
		if (wl.mods & ControlMask)
			code |= 16;
	} else {
		if (rel)
			return;
		code = 0;
	}

	if (rel == 2) {
		code += 32;
		if (wl.buttons & 1)
			code += 0;
		else if (wl.buttons & 2)
			code += 1;
		else if (wl.buttons & 4)
			code += 2;
		else
			code += 3;
	} else if (button == BTN_LEFT) {
		code += 0;
	} else if (button == BTN_MIDDLE) {
		code += 1;
	} else if (button == BTN_RIGHT) {
		code += 2;
	} else if (button == WL_SCROLL_U) {
		code += 64;
	} else if (button == WL_SCROLL_D) {
		code += 65;
	} else {
		return;
	}

	if (IS_SET(MODE_MOUSESGR)) {
		len = snprintf(buf, sizeof(buf), "\033[<%d;%d;%d%c",
		               code, x + 1, y + 1, rel == 1 ? 'm' : 'M');
	} else if (x < 223 && y < 223) {
		if (rel == 1)
			code = (code & ~3) + 3;
		len = snprintf(buf, sizeof(buf), "\033[M%c%c%c",
		               32 + code, 32 + x + 1, 32 + y + 1);
	} else {
		return;
	}
	ttywrite(buf, (size_t)len, 0);
}

static void
ptr_leave(void *data, struct wl_pointer *ptr, uint32_t serial,
		  struct wl_surface *surf)
{
	(void)data;
	(void)ptr;
	(void)serial;
	(void)surf;
}

static void
ptr_motion(void *data, struct wl_pointer *ptr, uint32_t time,
		   wl_fixed_t sx, wl_fixed_t sy)
{
	(void)data;
	(void)ptr;
	(void)time;
	wl.ptr_x = wl_fixed_to_int(sx);
	wl.ptr_y = wl_fixed_to_int(sy);
	if (wl.buttons & 1) {
		if (wl.ptr_y < borderpx) {
			Arg a = { .i = 1 };
			kscrollup(&a);
		} else if (wl.ptr_y > win.h - borderpx) {
			Arg a = { .i = 1 };
			kscrolldown(&a);
		}
		selextend(evcol_px(wl.ptr_x), evrow_px(wl.ptr_y), SEL_REGULAR, 0);
	}
}

static void
ptr_button(void *data, struct wl_pointer *ptr, uint32_t serial, uint32_t time,
		   uint32_t button, uint32_t state)
{
	size_t i;
	uint rel = (state == WL_POINTER_BUTTON_STATE_RELEASED);
	(void)data;
	(void)ptr;
	(void)time;
	wl.serial = serial;
	if (button == BTN_LEFT) {
		if (!rel)
			wl.buttons |= 1;
		else
			wl.buttons &= ~1;
	} else if (button == BTN_MIDDLE) {
		if (!rel)
			wl.buttons |= 2;
		else
			wl.buttons &= ~2;
	} else if (button == BTN_RIGHT) {
		if (!rel)
			wl.buttons |= 4;
		else
			wl.buttons &= ~4;
	}
	if (IS_SET(MODE_MOUSE) && !(wl.mods & forcemousemod)) {
		mousereport(button, rel);
		return;
	}
	for (i = 0; i < LEN(mshortcuts); i++) {
		if (mshortcuts[i].release == rel && mshortcuts[i].button == button &&
			(match(mshortcuts[i].mod, wl.mods) ||
			match(mshortcuts[i].mod, wl.mods & ~forcemousemod))) {
			mshortcuts[i].func(&mshortcuts[i].arg);
			return;
		}
	}
	if (button == BTN_LEFT) {
		if (!rel) {
			struct timespec now;
			int snap = 0;
			clock_gettime(CLOCK_MONOTONIC, &now);
			if (TIMEDIFF(now, tclick2) <= tripleclicktimeout)
				snap = SNAP_LINE;
			else if (TIMEDIFF(now, tclick1) <= doubleclicktimeout)
				snap = SNAP_WORD;
			tclick2 = tclick1;
			tclick1 = now;
			selstart(evcol_px(wl.ptr_x), evrow_px(wl.ptr_y), snap);
		} else {
			selextend(evcol_px(wl.ptr_x), evrow_px(wl.ptr_y), SEL_REGULAR, 1);
			xsetsel(getsel());
		}
	}
}

static void
ptr_axis(void *data, struct wl_pointer *ptr, uint32_t time,
		 uint32_t axis, wl_fixed_t value)
{
	uint btn;
	size_t i;
	(void)data;
	(void)ptr;
	(void)time;
	if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL)
		return;
	btn = (value < 0) ? WL_SCROLL_U : WL_SCROLL_D;
	for (i = 0; i < LEN(mshortcuts); i++) {
		if (mshortcuts[i].button == btn && match(mshortcuts[i].mod, wl.mods)) {
			mshortcuts[i].func(&mshortcuts[i].arg);
			return;
		}
	}
}

static void
ptr_frame(void *data, struct wl_pointer *ptr)
{
	(void)data;
	(void)ptr;
}

static void
ptr_axis_source(void *data, struct wl_pointer *ptr, uint32_t source)
{
	(void)data;
	(void)ptr;
	(void)source;
}

static void
ptr_axis_stop(void *data, struct wl_pointer *ptr, uint32_t time, uint32_t axis)
{
	(void)data;
	(void)ptr;
	(void)time;
	(void)axis;
}

static void
ptr_axis_discrete(void *data, struct wl_pointer *ptr, uint32_t axis, int32_t discrete)
{
	(void)data;
	(void)ptr;
	(void)axis;
	(void)discrete;
}

static const struct wl_pointer_listener ptr_listener = {
	.enter = ptr_enter,
	.leave = ptr_leave,
	.motion = ptr_motion,
	.button = ptr_button,
	.axis = ptr_axis,
	.frame = ptr_frame,
	.axis_source = ptr_axis_source,
	.axis_stop = ptr_axis_stop,
	.axis_discrete = ptr_axis_discrete,
};
static void
seat_caps(void *data, struct wl_seat *seat, uint32_t caps)
{
	(void)data;
	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !wl.kbd) {
		wl.kbd = wl_seat_get_keyboard(seat);
		wl_keyboard_add_listener(wl.kbd, &kbd_listener, NULL);
	}
	if ((caps & WL_SEAT_CAPABILITY_POINTER) && !wl.ptr) {
		wl.ptr = wl_seat_get_pointer(seat);
		wl_pointer_add_listener(wl.ptr, &ptr_listener, NULL);
	}
}
static void
seat_name(void *data, struct wl_seat *seat, const char *name)
{
	(void)data;
	(void)seat;
	(void)name;
}
static const struct wl_seat_listener seat_listener = {
	.capabilities = seat_caps,
	.name = seat_name,
};

static struct wl_data_offer *dnd_offer = NULL;
static int dnd_has_uri = 0;

static void
offer_offer(void *data, struct wl_data_offer *offer, const char *mime)
{
  (void)data;
  if (offer == dnd_offer && mime && strcmp(mime, "text/uri-list") == 0)
    dnd_has_uri = 1;
}

static void
offer_source_actions(void *data, struct wl_data_offer *offer, uint32_t actions)
{
  (void)data;
  (void)offer;
  (void)actions;
}

static void
offer_action(void *data, struct wl_data_offer *offer, uint32_t action)
{
  (void)data;
  (void)offer;
  (void)action;
}

static const struct wl_data_offer_listener dnd_offer_listener = {
  .offer = offer_offer,
  .source_actions = offer_source_actions,
  .action = offer_action,
};

static int
hexval(int c)
{
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static void
emit_shell_path(const char *path, int first)
{
  const char *p;
  int need_quote = 0;

  if (!first)
    ttywrite(" ", 1, 1);
  for (p = path; *p; p++) {
    unsigned char c = (unsigned char)*p;
    if (c <= ' ' || strchr("'\"\\$`!*?()[]{}<>|&;#~", *p)) {
      need_quote = 1;
      break;
    }
  }
  if (!need_quote) {
    ttywrite(path, strlen(path), 1);
    return;
  }
  ttywrite("'", 1, 1);
  for (p = path; *p; p++) {
    if (*p == '\'')
      ttywrite("'\\''", 4, 1);
    else
      ttywrite(p, 1, 1);
  }
  ttywrite("'", 1, 1);
}

static void
paste_uri_list(char *raw)
{
  char *line, *saveptr = NULL;
  int first = 1;

  for (line = strtok_r(raw, "\r\n", &saveptr); line;
       line = strtok_r(NULL, "\r\n", &saveptr)) {
    char *src, *dst, *decoded;
    if (!*line || *line == '#')
      continue;
    if (strncmp(line, "file://localhost/", 17) == 0)
      src = line + 16;
    else if (strncmp(line, "file://", 7) == 0)
      src = line + 7;
    else
      src = line;
    decoded = xmalloc(strlen(src) + 1);
    dst = decoded;
    while (*src) {
      if (src[0] == '%' && hexval(src[1]) >= 0 && hexval(src[2]) >= 0) {
	*dst++ = (char)((hexval(src[1]) << 4) | hexval(src[2]));
	src += 3;
      } else {
	*dst++ = *src++;
      }
    }
    *dst = '\0';
    emit_shell_path(decoded, first);
    first = 0;
    free(decoded);
  }
}

static void
ddev_offer(void *data, struct wl_data_device *dd, struct wl_data_offer *offer)
{
  (void)data;
  (void)dd;
  if (dnd_offer && dnd_offer != wl.clip_offer)
    wl_data_offer_destroy(dnd_offer);
  dnd_offer = offer;
  dnd_has_uri = 0;
  if (offer)
    wl_data_offer_add_listener(offer, &dnd_offer_listener, NULL);
}

static void
ddev_enter(void *data, struct wl_data_device *dd, uint32_t serial,
	   struct wl_surface *surf, wl_fixed_t x, wl_fixed_t y,
	   struct wl_data_offer *offer)
{
  (void)data;
  (void)dd;
  (void)surf;
  (void)x;
  (void)y;
  if (offer != dnd_offer) {
    dnd_offer = offer;
    dnd_has_uri = 1;
  }
  if (offer) {
    wl_data_offer_accept(offer, serial, dnd_has_uri ? "text/uri-list" : NULL);
    wl_data_offer_set_actions(offer,
			      WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
			      WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  }
}

static void
ddev_leave(void *data, struct wl_data_device *dd)
{
  (void)data;
  (void)dd;
  if (dnd_offer && dnd_offer != wl.clip_offer)
    wl_data_offer_destroy(dnd_offer);
  dnd_offer = NULL;
  dnd_has_uri = 0;
}

static void
ddev_motion(void *data, struct wl_data_device *dd, uint32_t time,
	    wl_fixed_t x, wl_fixed_t y)
{
  (void)data;
  (void)dd;
  (void)time;
  (void)x;
  (void)y;
  if (dnd_offer)
    wl_data_offer_accept(dnd_offer, wl.serial,
			 dnd_has_uri ? "text/uri-list" : NULL);
}

static void
ddev_drop(void *data, struct wl_data_device *dd)
{
  int pfd[2];
  char chunk[4096], *buf = NULL;
  size_t len = 0;
  ssize_t n;
  (void)data;
  (void)dd;

  if (!dnd_offer || !dnd_has_uri || pipe(pfd) < 0)
    goto done;
  wl_data_offer_receive(dnd_offer, "text/uri-list", pfd[1]);
  wl_display_flush(wl.dpy);
  close(pfd[1]);
  while ((n = read(pfd[0], chunk, sizeof(chunk))) > 0) {
    buf = xrealloc(buf, len + (size_t)n + 1);
    memcpy(buf + len, chunk, (size_t)n);
    len += (size_t)n;
  }
  close(pfd[0]);
  if (buf) {
    buf[len] = '\0';
    paste_uri_list(buf);
    free(buf);
  }
  wl_data_offer_finish(dnd_offer);
 done:
  if (dnd_offer && dnd_offer != wl.clip_offer)
    wl_data_offer_destroy(dnd_offer);
  dnd_offer = NULL;
  dnd_has_uri = 0;
}

static void
ddev_selection(void *data, struct wl_data_device *dd, struct wl_data_offer *offer)
{
  (void)data;
  (void)dd;
  if (offer == dnd_offer) {
    dnd_offer = NULL;
    dnd_has_uri = 0;
  }
  if (wl.clip_offer && wl.clip_offer != offer)
    wl_data_offer_destroy(wl.clip_offer);
  wl.clip_offer = offer;
}

static const struct wl_data_device_listener ddev_listener = {
  .data_offer = ddev_offer,
  .enter = ddev_enter,
  .leave = ddev_leave,
  .motion = ddev_motion,
  .drop = ddev_drop,
  .selection = ddev_selection,
};

static void
wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial)
{
	(void)data;
	xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {
	.ping = wm_ping,
};
static void
xdgsurf_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
	int nw = wl.pending_w > 0 ? wl.pending_w : win.w;
	int nh = wl.pending_h > 0 ? wl.pending_h : win.h;
	(void)data;
	xdg_surface_ack_configure(s, serial);
	wl.pending_w = wl.pending_h = 0;
	if (!wl.pix || nw != win.w || nh != win.h)
		cresize(nw, nh);
	wl.configured = 1;
	redraw();
}
static const struct xdg_surface_listener xdgsurf_listener = {
	.configure = xdgsurf_configure,
};
static void
toplevel_configure(void *data, struct xdg_toplevel *tl,
				   int32_t w, int32_t h, struct wl_array *states)
{
	(void)data;
	(void)tl;
	(void)states;
	if (w > 0 && h > 0) {
		wl.pending_w = w;
		wl.pending_h = h;
	}
}
static void
toplevel_close(void *data, struct xdg_toplevel *tl)
{
	(void)data;
	(void)tl;
	wl.closed = 1;
}
static const struct xdg_toplevel_listener toplevel_listener = {
	.configure = toplevel_configure,
	.close = toplevel_close,
};
static void
reg_global(void *data, struct wl_registry *reg, uint32_t name,
		   const char *iface, uint32_t ver)
{
	(void)data;
	(void)ver;
	if (!strcmp(iface, wl_compositor_interface.name)) {
		wl.comp = wl_registry_bind(reg, name, &wl_compositor_interface, 4);
	} else if (!strcmp(iface, wl_shm_interface.name)) {
		wl.shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
	} else if (!strcmp(iface, wl_seat_interface.name)) {
		wl.seat = wl_registry_bind(reg, name, &wl_seat_interface, 5);
		wl_seat_add_listener(wl.seat, &seat_listener, NULL);
	} else if (!strcmp(iface, wl_data_device_manager_interface.name)) {
		wl.ddm = wl_registry_bind(reg, name, &wl_data_device_manager_interface, 3);
	} else if (!strcmp(iface, xdg_wm_base_interface.name)) {
		wl.wm = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
		xdg_wm_base_add_listener(wl.wm, &wm_listener, NULL);
	} else if (!strcmp(iface, zxdg_decoration_manager_v1_interface.name)) {
		wl.decomgr = wl_registry_bind(reg, name,
									  &zxdg_decoration_manager_v1_interface, 1);
	}
}
static void
reg_remove(void *data, struct wl_registry *reg, uint32_t name)
{
	(void)data;
	(void)reg;
	(void)name;
}
static const struct wl_registry_listener reg_listener = {
	.global = reg_global,
	.global_remove = reg_remove,
};
static void
wlinit(int c, int r)
{
	if (!(wl.dpy = wl_display_connect(NULL)))
		die("can't open Wayland display\n");
	wl.xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	wl.reg = wl_display_get_registry(wl.dpy);
	wl_registry_add_listener(wl.reg, &reg_listener, NULL);
	wl_display_roundtrip(wl.dpy);
	if (!wl.comp || !wl.shm || !wl.wm)
		die("compositor missing wl_compositor/wl_shm/xdg_wm_base\n");
	if (wl.ddm && wl.seat) {
		wl.ddev = wl_data_device_manager_get_data_device(wl.ddm, wl.seat);
		wl_data_device_add_listener(wl.ddev, &ddev_listener, NULL);
	}
	if (FT_Init_FreeType(&dc.ft))
		die("FT_Init_FreeType failed\n");
	if (!FcInit())
		die("FcInit failed\n");
	usedfont = opt_font ? opt_font : font;
	xloadfonts(usedfont, 0);
	xloadcols();
	win.w = 2 * borderpx + c * win.cw;
	win.h = 2 * borderpx + r * win.ch;
	win.mode = MODE_NUMLOCK | MODE_VISIBLE;
	wl.surf = wl_compositor_create_surface(wl.comp);
	wl.xdgsurf = xdg_wm_base_get_xdg_surface(wl.wm, wl.surf);
	xdg_surface_add_listener(wl.xdgsurf, &xdgsurf_listener, NULL);
	wl.toplevel = xdg_surface_get_toplevel(wl.xdgsurf);
	xdg_toplevel_add_listener(wl.toplevel, &toplevel_listener, NULL);
	xdg_toplevel_set_app_id(wl.toplevel, opt_class ? opt_class : "lt");
	xsettitle(opt_title);
	if (wl.decomgr) {
		wl.deco = zxdg_decoration_manager_v1_get_toplevel_decoration(
			wl.decomgr, wl.toplevel);
		zxdg_toplevel_decoration_v1_set_mode(
			wl.deco, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	}
	wl_surface_commit(wl.surf);
	while (!wl.configured && !wl.closed)
		wl_display_dispatch(wl.dpy);
}
static void
run(void)
{
	int wlfd = wl_display_get_fd(wl.dpy);
	int ttyfd = ttynew(opt_line, shell, opt_io, opt_cmd);
	struct timespec now, lastblink = {0}, trigger = {0}, tv;
	double timeout = -1;
	int drawing = 0;
	redraw();
	while (!wl.closed) {
		fd_set rfd;
		FD_ZERO(&rfd);
		FD_SET(wlfd, &rfd);
		FD_SET(ttyfd, &rfd);
		while (wl_display_prepare_read(wl.dpy) != 0)
			wl_display_dispatch_pending(wl.dpy);
		wl_display_flush(wl.dpy);
		if (wl.rep_active && wl.rep_rate > 0) {
			double rem;
			clock_gettime(CLOCK_MONOTONIC, &now);
			rem = TIMEDIFF(wl.rep_next, now);
			if (rem <= 0) {
				handle_key(wl.rep_key);
				add_ms(&wl.rep_next, &now, MAX(1, 1000 / wl.rep_rate));
				rem = TIMEDIFF(wl.rep_next, now);
			}
			if (timeout < 0 || rem < timeout)
				timeout = MAX(0, rem);
		}
		if (timeout >= 0) {
			tv.tv_sec = (time_t)(timeout / 1e3);
			tv.tv_nsec = (long)(1e6 * (timeout - 1e3 * tv.tv_sec));
		}
		if (pselect(MAX(wlfd, ttyfd) + 1, &rfd, NULL, NULL,
			timeout >= 0 ? &tv : NULL, NULL) < 0) {
			wl_display_cancel_read(wl.dpy);
		if (errno == EINTR)
			continue;
			die("pselect: %s\n", strerror(errno));
			}
			if (FD_ISSET(wlfd, &rfd))
				wl_display_read_events(wl.dpy);
		else
			wl_display_cancel_read(wl.dpy);
		wl_display_dispatch_pending(wl.dpy);
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (FD_ISSET(ttyfd, &rfd)) {
			ttyread();
			if (!drawing) {
				trigger = now;
				drawing = 1;
			}
			timeout = (maxlatency - TIMEDIFF(now, trigger)) /
			maxlatency * minlatency;
			if (timeout > 0)
				continue;
		}
		timeout = -1;
		if (blinktimeout && tattrset(ATTR_BLINK)) {
			timeout = blinktimeout - TIMEDIFF(now, lastblink);
			if (timeout <= 0) {
				if (-timeout > blinktimeout)
					win.mode |= MODE_BLINK;
				win.mode ^= MODE_BLINK;
				tsetdirtattr(ATTR_BLINK);
				lastblink = now;
				timeout = blinktimeout;
			}
		}
		draw();
		wl_display_flush(wl.dpy);
		drawing = 0;
	}
	ttyhangup();
}
static void
usage(void)
{
	die("usage: %s [-aiv] [-c class] [-f font] [-n name] [-o file]"
	" [-T title] [-t title] [[-e] command [args ...]]\n", argv0);
}

static void
sigterm(int sig)
{
	(void)sig;
	wl.closed = 1;
}

int
main(int argc, char *argv[])
{
	xsetcursor(cursorshape);
	ARGBEGIN {
		case 'a':
			allowaltscreen = 0;
			break;
		case 'c':
			opt_class = EARGF(usage());
			break;
		case 'e':
			if (argc > 0)
				--argc, ++argv;
		goto run;
		case 'f':
			opt_font = EARGF(usage());
			break;
		case 'i':
			break;
		case 'l':
			opt_line = EARGF(usage());
			break;
		case 'n':
			opt_name = EARGF(usage());
			break;
		case 'o':
			opt_io = EARGF(usage());
			break;
		case 't':
		case 'T':
			opt_title = EARGF(usage());
			break;
		case 'v':
			die("%s " VERSION "\n", argv0);
			break;
		default:
			usage();
	} ARGEND;
	run:
	if (argc > 0)
		opt_cmd = argv;
	if (!opt_title)
		opt_title = (opt_line || !opt_cmd) ? "lt" : opt_cmd[0];
	setlocale(LC_CTYPE, "");
	{
	  struct sigaction sa;
	  memset(&sa, 0, sizeof(sa));
	  sa.sa_handler = sigterm;
	  sigaction(SIGTERM, &sa, NULL);
	  sigaction(SIGHUP, &sa, NULL);
	}
	cols = MAX(cols, 1);
	rows = MAX(rows, 1);
	tnew(cols, rows);
	wlinit(cols, rows);
	selinit();
	run();
	return 0;
}
