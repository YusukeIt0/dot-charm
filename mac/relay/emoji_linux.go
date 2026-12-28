//go:build linux && cgo

package main

/*
#cgo pkg-config: freetype2 harfbuzz
#include <hb-ft.h>
#include <string.h>
#include "../../include/emoji_sequence.h"

// Noto's fixed-size BGRA strike is already premultiplied. Average whole
// source pixels before reducing to RGB565, keeping the glyph centered.
static int emojiTile(const FT_Bitmap *bitmap, int side, uint8_t *out) {
  if (bitmap->pixel_mode != FT_PIXEL_MODE_BGRA || !bitmap->buffer ||
      !bitmap->width || !bitmap->rows || bitmap->width > 512 || bitmap->rows > 512 ||
      bitmap->pitch < (int)bitmap->width * 4) return 0;
  int w = bitmap->width, h = bitmap->rows;
  int extent = w > h ? w : h;
  int width = (w * side + extent / 2) / extent;
  int height = (h * side + extent / 2) / extent;
  if (!width || !height || width > w || height > h) return 0;
  memset(out, 0, side * side * 3);
  int visible = 0;
  for (int y = 0; y < height; ++y) {
    int top = y * h / height, bottom = (y + 1) * h / height;
    for (int x = 0; x < width; ++x) {
      int left = x * w / width, right = (x + 1) * w / width;
      unsigned b = 0, g = 0, r = 0, a = 0;
      for (int row = top; row < bottom; ++row) {
        const uint8_t *p = bitmap->buffer + (size_t)row * bitmap->pitch + 4 * left;
        for (int col = left; col < right; ++col, p += 4) {
          b += p[0]; g += p[1]; r += p[2]; a += p[3];
        }
      }
      unsigned count = (right - left) * (bottom - top);
      uint16_t rgb = ((r / count >> 3) << 11) | ((g / count >> 2) << 5) | (b / count >> 3);
      int i = ((y + (side - height) / 2) * side + x + (side - width) / 2) * 3;
      out[i] = rgb;
      out[i+1] = rgb >> 8;
      out[i+2] = a / count;
      if (out[i+2] > 64) visible = 1;
    }
  }
  return visible;
}

// Use only the system package's color face. No display, user font search,
// fallback runs or persistent cache of the watch's requests.
static int renderEmoji(const char *key, int n, int side, uint8_t *out) {
  FT_Library library;
  FT_Face face;
  if (FT_Init_FreeType(&library)) return 0;
  if (FT_New_Face(library, "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf", 0, &face)) {
    FT_Done_FreeType(library);
    return 0;
  }
  int ok = 0;
  if (FT_HAS_COLOR(face) && face->family_name && !strcmp(face->family_name, "Noto Color Emoji") &&
      face->num_fixed_sizes > 0 && !FT_Select_Size(face, 0)) {
    hb_font_t *font = hb_ft_font_create_referenced(face);
    hb_buffer_t *buffer = hb_buffer_create();
    hb_buffer_add_utf8(buffer, key, n, 0, n);
    hb_buffer_guess_segment_properties(buffer);
    hb_shape(font, buffer, NULL, 0);
    unsigned count = 0;
    const hb_glyph_info_t *glyphs = hb_buffer_get_glyph_infos(buffer, &count);
    if (hb_buffer_allocation_successful(buffer) && count == 1 && glyphs && glyphs[0].codepoint &&
        !FT_Load_Glyph(face, glyphs[0].codepoint, FT_LOAD_COLOR) &&
        face->glyph->format == FT_GLYPH_FORMAT_BITMAP) {
      ok = emojiTile(&face->glyph->bitmap, side, out);
    }
    hb_buffer_destroy(buffer);
    hb_font_destroy(font);
  }
  FT_Done_Face(face);
  FT_Done_FreeType(library);
  return ok;
}
*/
import "C"
import "unsafe"

func init() {
	checkEmoji = func(s []byte) bool {
		return len(s) > 0 && len(s) <= C.CHARM_EMOJI_BYTES && int(C.charmEmojiLength((*C.char)(unsafe.Pointer(&s[0])), C.size_t(len(s)))) == len(s)
	}
	drawEmoji = func(s, out []byte) bool {
		return len(out) == emojiPixels && checkEmoji(s) && C.renderEmoji((*C.char)(unsafe.Pointer(&s[0])), C.int(len(s)), emojiSize, (*C.uint8_t)(&out[0])) != 0
	}
}
