// Draws lines of text at the places where Chromium's reference has them, in every combination of
// Skia's text settings, and prints how far each is from the reference. Includes the shim to reach its fonts.
#include "nt_sk.cc"
#include <fstream>
#include <sstream>
#include <cstdio>
#include <map>
struct Line { std::string img; int w; float size, x, y; uint32_t c; float adv; std::vector<SkGlyphID> ids; std::vector<SkPoint> at; };
static std::vector<uint8_t> slurp(const std::string &p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
struct Set { int edge, hint, linear, sub; float con, gam; bool base; };
struct Score { long sum = 0, ink = 0; int max = 0, n = 0; };
int main(int, char **v) {
  std::string d = std::string(v[1]) + "/";
  std::map<int, uint32_t> font;
  for (int w : {400, 700}) { auto b = slurp(d + "inter-" + std::to_string(w) + ".ttf"); font[w] = nt_sk_font_add(b.data(), b.size()); }
  std::vector<Line> lines;
  std::ifstream in(d + "lines.txt");
  for (std::string s; std::getline(in, s);) {
    std::istringstream i(s); Line l; size_t n;
    i >> l.img >> l.w >> l.size >> l.x >> l.y >> l.c >> l.adv >> n;
    while (n--) { int g; float x; i >> g >> x; l.ids.push_back(SkGlyphID(g)); l.at.push_back({x, 0}); }
    lines.push_back(l);
  }
  std::map<std::string, std::vector<uint8_t>> ref;
  for (auto &l : lines) if (!ref.count(l.img)) ref[l.img] = slurp(d + l.img + ".rgb");
  auto score = [&](const Line &l, SkFont f, Set s, SkPaint paint, float dy, bool dump = false) {
    int x0 = std::max(0, int(l.x) - 1), x1 = std::min(800, int(l.x + l.adv) + 1), y0 = std::max(0, int(l.y - l.size)), y1 = std::min(600, int(l.y + l.size * .3f) + 1);
    int W = x1 - x0, H = y1 - y0;
    std::vector<uint8_t> px(size_t(W) * H * 4);
    SkSurfaceProps props(0, kUnknown_SkPixelGeometry, s.con, s.gam);
    auto c = SkCanvas::MakeRasterDirect(pixel_info(W, H), px.data(), W * 4, &props);
    c->clear(SK_ColorWHITE);
    c->translate(-x0, -y0);
    c->drawGlyphs({l.ids.data(), l.ids.size()}, {l.at.data(), l.at.size()}, {l.x, l.y + dy}, f, paint);
    Score r;
    auto &R = ref[l.img];
    std::map<int, std::map<int, int>> m;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 3; k++) {
      int a = px[(y * W + x) * 4 + k], b = R[((y + y0) * 800 + x + x0) * 3 + k], e = std::abs(a - b);
      r.sum += e; r.ink += b - a; r.max = std::max(r.max, e); r.n += e != 0;
      m[b][a]++;
    }
    if (dump) {
      // Which glyphs hold the differences, and where in them.
      for (size_t g = 0; g < l.ids.size(); g++) {
        float a = l.x + l.at[g].fX, z = g + 1 < l.ids.size() ? l.x + l.at[g + 1].fX : l.x + l.adv;
        std::string at;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (x + x0 + .5f >= a && x + x0 + .5f < z) {
          int o = px[(y * W + x) * 4], b = R[((y + y0) * 800 + x + x0) * 3];
          if (std::abs(o - b) > 1) { char q[60]; snprintf(q, sizeof q, " (%.0f,%.0f %d/%d)", x + x0 - a, y + y0 - l.y, o, b); at += q; }
        }
        if (!at.empty()) printf("    glyph %u #%zu:%s\n", l.ids[g], g, at.c_str());
      }
    }
    if (dump) for (auto &[b, q] : m) { if (b % 16 < 15 && b != 0) continue; printf("    ref %d:", b); for (auto &[a, n] : q) printf(" %d x%d", a, n); puts(""); }
    return r;
  };
  auto run = [&](const Line &l, Set s, float dy, bool dump = false) {
    auto f = fonts().get(font[l.w]);
    SkFont k = sized(*f, l.size);
    if (!s.base) { k.setEdging(SkFont::Edging(s.edge)); k.setHinting(SkFontHinting(s.hint)); k.setLinearMetrics(s.linear); k.setSubpixel(s.sub); }
    return score(l, k, s, ink(l.c), dy, dump);
  };
#ifdef __APPLE__
  Set now{0, 0, 0, 0, 0.f, 0.f, true};
#else
  Set now{0, 0, 0, 0, .2f, 1.2f, true};
#endif
  puts("as the shim draws now: line, best dy, sum of differences, ink, largest, how many");
  std::vector<float> dys;
  for (auto &l : lines) {
    float best = 0; Score b; b.sum = 1L << 60;
    for (float dy : {-2.f, -1.f, -.5f, 0.f, .5f, 1.f, 2.f}) { Score s = run(l, now, dy); if (s.sum < b.sum) b = s, best = dy; }
    dys.push_back(best);
    printf("%s w%d %gpx dy %g: %ld %ld %d %d\n", l.img.c_str(), l.w, l.size, best, b.sum, b.ink, b.max, b.n);
  }
  std::vector<std::pair<long, std::string>> all;
  for (int e : {1, 2}) for (int h : {0, 1, 2, 3}) for (int li : {0, 1}) for (int su : {0, 1})
    for (auto [c, g] : {std::pair{0.f, 0.f}, {0.f, 1.f}, {0.f, 1.4f}, {0.f, 1.8f}, {0.f, 2.f}, {0.f, 2.2f}, {.2f, 0.f}, {.2f, 1.2f}, {.5f, 0.f}, {.5f, 1.4f}, {.5f, 2.f}, {.5f, 2.2f}, {1.f, 0.f}}) {
      Set s{e, h, li, su, c, g, false};
      Score t;
      for (size_t i = 0; i < lines.size(); i++) { Score q = run(lines[i], s, dys[i]); t.sum += q.sum; t.ink += q.ink; t.max = std::max(t.max, q.max); t.n += q.n; }
      char b[200]; snprintf(b, sizeof b, "edge %d hint %d linear %d subpixel %d contrast %g gamma %g: %ld %ld %d %d", e, h, li, su, c, g, t.sum, t.ink, t.max, t.n);
      all.push_back({t.sum, b});
    }
  std::sort(all.begin(), all.end());
  puts("best settings:");
  for (size_t i = 0; i < 24; i++) puts(all[i].second.c_str());
  puts("reference level: our levels, for two lines");
  run(lines[0], now, dys[0], true);
  puts("  black 24px");
  for (size_t i = 0; i < lines.size(); i++) if (lines[i].size == 24 && lines[i].w == 400) run(lines[i], now, dys[i], true);
}
