//go:build darwin && cgo

package main

/*
#cgo LDFLAGS: -framework CoreText -framework CoreGraphics -framework CoreFoundation
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include "../../include/emoji_sequence.h"

enum { side = 34, pixels = side * side };

// Only accept a single color glyph from the local system face. Do not
// silently break an unsupported family, lose a modifier or use text fallback.
static int renderEmoji(const char *key, size_t n, uint8_t *out) {
  int ok = 0;
  uint8_t rgba[pixels * 4] = {0};
  CFStringRef string = CFStringCreateWithBytes(NULL, (const UInt8*)key, n, kCFStringEncodingUTF8, false);
  CTFontRef font = CTFontCreateWithName(CFSTR("AppleColorEmoji"), side * 0.92, NULL);
  CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context = cs ? CGBitmapContextCreate(rgba, side, side, 8, 4 * side, cs,
      kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big) : NULL;
  CFAttributedStringRef text = NULL;
  CFDictionaryRef attrs = NULL;
  CTLineRef line = NULL;
  CFStringRef name = NULL;
  if (!string || !font || !context) goto done;
  const void *keys[] = {kCTFontAttributeName}, *values[] = {font};
  attrs = CFDictionaryCreate(NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                             &kCFTypeDictionaryValueCallBacks);
  if (!attrs) goto done;
  text = CFAttributedStringCreate(NULL, string, attrs);
  if (!text) goto done;
  line = CTLineCreateWithAttributedString(text);
  if (!line || CTLineGetGlyphCount(line) != 1) goto done;
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  if (CFArrayGetCount(runs) != 1) goto done;
  CTRunRef run = CFArrayGetValueAtIndex(runs, 0);
  CTFontRef face = CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
  if (!face || !(CTFontGetSymbolicTraits(face) & kCTFontColorGlyphsTrait)) goto done;
  name = CTFontCopyPostScriptName(face);
  if (!name || !CFEqual(name, CFSTR("AppleColorEmoji"))) goto done;
  CGGlyph glyph = 0;
  CTRunGetGlyphs(run, CFRangeMake(0,1), &glyph);
  if (!glyph) goto done;
  CGRect box = CTLineGetImageBounds(line, context);
  if (CGRectIsEmpty(box) || CGRectIsInfinite(box)) goto done;
  CGFloat extent = fmax(box.size.width, box.size.height);
  CGFloat scale = fmin(1.0, (side - 1.0)/extent);
  CGContextScaleCTM(context, scale, scale);
  CGContextSetTextPosition(context, side/(2*scale) - CGRectGetMidX(box), side/(2*scale) - CGRectGetMidY(box));
  CTLineDraw(line, context);
  CGContextFlush(context);
  for (int i = 0; i < pixels; ++i) {
    const uint8_t *p = rgba + i*4;
    const uint16_t c = ((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3);
    out[i*3] = c;
    out[i*3+1] = c >> 8;
    out[i*3+2] = p[3];
    if (p[3] > 64) ok = 1;
  }
done:
  if (name) CFRelease(name);
  if (line) CFRelease(line);
  if (text) CFRelease(text);
  if (attrs) CFRelease(attrs);
  if (context) CGContextRelease(context);
  if (cs) CGColorSpaceRelease(cs);
  if (font) CFRelease(font);
  if (string) CFRelease(string);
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
		return len(out) == emojiPixels && checkEmoji(s) && C.renderEmoji((*C.char)(unsafe.Pointer(&s[0])), C.size_t(len(s)), (*C.uint8_t)(&out[0])) != 0
	}
}
