// Takes ICU's data out of the object file or library that holds it, and writes it as a .dat file
// without what nothing here reads: the tables of legacy text encodings and of look-alike characters.
// ICU's functions for both are not in the program, and engine/html decodes the encodings it knows.
//
// Usage: icu_data IN OUT
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void die(const char *why) {
  fprintf(stderr, "icu_data: %s\n", why);
  exit(1);
}
static uint32_t u32(const uint8_t *p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}
static void put32(FILE *f, uint32_t v) { fwrite(&v, 4, 1, f); }
static size_t up16(size_t n) { return (n + 15) & ~(size_t)15; }
static int ends(const char *s, const char *with) {
  size_t n = strlen(s), k = strlen(with);
  return n >= k && !strcmp(s + n - k, with);
}
static int unused(const char *name) { return ends(name, ".cnv") || ends(name, "/cnvalias.icu") || ends(name, "/confusables.cfu"); }

int main(int argc, char **argv) {
  if (argc != 3) die("usage: icu_data IN OUT");
  FILE *f = fopen(argv[1], "rb");
  if (!f || fseek(f, 0, SEEK_END)) die("cannot read the input");
  size_t len = (size_t)ftell(f);
  rewind(f);
  uint8_t *in = malloc(len);
  if (!in || fread(in, 1, len, f) != len) die("cannot read the input");
  fclose(f);

  // MappedData and UDataInfo of ucmndata.h and udata.h: the sizes, little-endian, ASCII, and the format.
  static const uint8_t kMagic[] = {0xda, 0x27, 20, 0, 0, 0, 0, 0, 2, 0, 'C', 'm', 'n', 'D', 1};
  const uint8_t *data = NULL;
  for (size_t i = 2; i + sizeof kMagic < len; i++) {
    if (in[i] != 0xda || memcmp(in + i, kMagic, sizeof kMagic)) continue;
    if (data) die("two sets of data in the input");
    data = in + i - 2;
  }
  if (!data) die("no data in the input");
  size_t header = data[0] | (size_t)data[1] << 8, left = len - (size_t)(data - in);
  // A count, then the offsets of each name and item, from here. They are sorted by name.
  const uint8_t *toc = data + header;
  uint32_t n = left > header + 4 ? u32(toc) : 0;
  if (!n || n > 100000 || header + 4 + 8 * (size_t)n > left) die("a damaged table of contents");
  left -= header;

  uint32_t *kept = malloc(n * sizeof *kept), *size = malloc(n * sizeof *size);
  if (!kept || !size) die("out of memory");
  uint32_t count = 0;
  size_t names = 0, bytes = 0;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t name = u32(toc + 4 + 8 * i), at = u32(toc + 8 + 8 * i);
    if (name >= left || (size_t)at + 32 >= left || !memchr(toc + name, 0, left - name)) die("a damaged table of contents");
    if (i + 1 < n) {
      uint32_t next = u32(toc + 16 + 8 * i);
      if (next <= at || next > left) die("the items are not in order");
      size[i] = next - at;
    } else {
      // Only the last item needs to tell its own size. It is a resource bundle, whose third index
      // after the root is where it ends (uresdata.h: URES_INDEX_BUNDLE_TOP).
      const uint8_t *item = toc + at;
      size_t head = item[0] | (size_t)item[1] << 8;
      if (memcmp(item + 12, "ResB", 4) || (size_t)at + head + 20 > left) die("the last item is not a resource bundle");
      size[i] = (uint32_t)up16(head + 4 * (size_t)u32(item + head + 16));
      if (size[i] > left - at) die("a damaged last item");
    }
    if (unused((const char *)toc + name)) continue;
    kept[count++] = i;
    names += strlen((const char *)toc + name) + 1;
    bytes += up16(size[i]);
  }

  FILE *out = fopen(argv[2], "wb");
  if (!out) die("cannot write the output");
  fwrite(data, 1, header, out);
  put32(out, count);
  size_t name_at = 4 + 8 * (size_t)count, first = up16(header + name_at + names) - header, at = first;
  for (uint32_t k = 0; k < count; k++) {
    put32(out, (uint32_t)name_at);
    put32(out, (uint32_t)at);
    name_at += strlen((const char *)toc + u32(toc + 4 + 8 * kept[k])) + 1;
    at += up16(size[kept[k]]);
  }
  for (uint32_t k = 0; k < count; k++) {
    const char *name = (const char *)toc + u32(toc + 4 + 8 * kept[k]);
    fwrite(name, 1, strlen(name) + 1, out);
  }
  static const uint8_t kZero[16];
  fwrite(kZero, 1, first - name_at, out);
  for (uint32_t k = 0; k < count; k++) {
    uint32_t i = kept[k];
    fwrite(toc + u32(toc + 8 + 8 * i), 1, size[i], out);
    fwrite(kZero, 1, up16(size[i]) - size[i], out);
  }
  if (ferror(out) || fclose(out)) die("cannot write the output");
  fprintf(stderr, "ICU data: %u of %u items, %zu bytes\n", count, n, header + first + bytes);
  return 0;
}
