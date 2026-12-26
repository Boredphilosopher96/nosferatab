// Writes the part of ICU's data that native/text needs to standard output: the rules and dictionaries
// that break text into lines, words and characters, the normalization tables, which host names and Chinese
// and Japanese words need, and which characters are emoji. The rest, 8 MB, is for dates, numbers and sorting, which scripts get
// from V8's own copy. Linked with the archive that has the whole data, and used by build_text in
// ../build.sh.
//
// The format is ICU's "common data": a header, then a list of names and places sorted by name, then the names,
// then the items. Places count from the list, and its first number is its length.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" const uint8_t icudt78_dat[];

static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void put(std::string &to, uint32_t v) { to.append(reinterpret_cast<const char *>(&v), 4); }

int main() {
  const uint8_t *all = icudt78_dat;
  uint16_t header;
  memcpy(&header, all, 2);
  if (memcmp(all + 2, "\xda\x27", 2) != 0 || memcmp(all + 12, "CmnD", 4) != 0) {
    fputs("native/deps/icu: not ICU's common data\n", stderr);
    return 1;
  }
  const uint8_t *list = all + header;
  uint32_t n = u32(list);
  struct Item { const char *name; const uint8_t *from; uint32_t size; };
  std::vector<Item> kept;
  // The size of the very last item isn't known, and it is none of these.
  for (uint32_t i = 0; i + 1 < n; i++) {
    const uint8_t *e = list + 4 + 8 * size_t(i);
    const char *name = reinterpret_cast<const char *>(list) + u32(e), *item = strchr(name, '/');
    if (item && (strncmp(item, "/brkitr/", 8) == 0 || strcmp(item, "/uemoji.icu") == 0 || (strlen(item) > 4 && strcmp(item + strlen(item) - 4, ".nrm") == 0))) kept.push_back({name, list + u32(e + 4), u32(e + 12) - u32(e + 4)});
  }
  if (kept.size() < 30) {
    fputs("native/deps/icu: the data has no rules for breaking text\n", stderr);
    return 1;
  }
  std::string places, names, items;
  put(places, uint32_t(kept.size()));
  uint32_t names_at = uint32_t(4 + 8 * kept.size()), items_at = names_at;
  for (const Item &k : kept) items_at += uint32_t(strlen(k.name) + 1);
  items_at = (items_at + 15) & ~15u;
  for (const Item &k : kept) {
    put(places, names_at + uint32_t(names.size()));
    put(places, items_at + uint32_t(items.size()));
    names.append(k.name, strlen(k.name) + 1);
    items.append(reinterpret_cast<const char *>(k.from), k.size);
    items.resize((items.size() + 15) & ~size_t(15));
  }
  names.resize(items_at - names_at);
  std::string out(reinterpret_cast<const char *>(all), header);
  out += places + names + items;
  return fwrite(out.data(), 1, out.size(), stdout) == out.size() ? 0 : 1;
}
