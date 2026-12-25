// The fixed cost of asking macOS for fonts, stage by stage.
//   cc -O2 -o coretext coretext.c -framework CoreText -framework CoreGraphics -framework CoreFoundation
#include <CoreText/CoreText.h>
#include <mach/mach.h>
#include <stdio.h>
#include <time.h>
static double now(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e6; }
static double mb(void) {
  task_vm_info_data_t i;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&i, &n);
  return (double)i.phys_footprint / 1048576;
}
static double last_time, last_mb;
static void mark(const char *stage) {
  double t = now(), m = mb();
  printf("  %-36s %7.2f ms %7.2f MB\n", stage, t - last_time, m - last_mb);
  last_mb = m;
  last_time = now();
}
static CTFontRef font(const char *name) {
  CFStringRef s = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
  CTFontRef f = CTFontCreateWithName(s, 16, NULL);
  CFRelease(s);
  return f;
}
static void measure(CTFontRef f) {
  UniChar c[] = {'H', 'e', 'l', 'o'};
  CGGlyph g[4];
  CGSize a[4];
  CTFontGetGlyphsForCharacters(f, c, g, 4);
  CTFontGetAdvancesForGlyphs(f, kCTFontOrientationDefault, g, a, 4);
}
int main(int argc, char **argv) {
  last_time = now(), last_mb = mb();
  printf("  at main: %.2f MB\n", last_mb);
  if (argc > 1) { // a font from a file, as a web page brings one, without any system font
    CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)argv[1], (CFIndex)strlen(argv[1]), false);
    CGDataProviderRef p = CGDataProviderCreateWithURL(u);
    CGFontRef g = p ? CGFontCreateWithDataProvider(p) : NULL;
    if (!g) { puts("cannot read the font"); return 1; }
    mark("CGFont from a file");
    CTFontRef f = CTFontCreateWithGraphicsFont(g, 16, NULL, NULL);
    measure(f);
    mark("CTFont and 4 advances from it");
  }
  CTFontRef times = font("Times");
  mark("first system font by name (Times)");
  measure(times);
  mark("4 glyphs and advances");
  measure(font("Helvetica"));
  mark("second font (Helvetica)");
  CFStringRef s = CFSTR("\u6f22");
  CTFontRef other = CTFontCreateForString(times, s, CFRangeMake(0, 1));
  mark("fallback font for a CJK character");
  uint32_t pixels[64 * 64] = {0};
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef cx = CGBitmapContextCreate(pixels, 64, 64, 8, 256, space, kCGImageAlphaPremultipliedFirst);
  CGGlyph g;
  UniChar c = 'H';
  CTFontGetGlyphsForCharacters(times, &c, &g, 1);
  CGPoint at = {10, 10};
  CTFontDrawGlyphs(times, &g, &at, 1, cx);
  mark("draw one glyph");
  CFArrayRef names = CTFontManagerCopyAvailableFontFamilyNames();
  printf("  (%ld families)\n", CFArrayGetCount(names));
  mark("list all families");
  (void)other;
  return 0;
}
