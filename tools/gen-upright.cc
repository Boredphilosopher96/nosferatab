// Writes engine/text/upright.blood: which characters stand upright in vertical text among Latin that is
// turned. From the ICU that the engine links, which has the Unicode version of Chromium's. Run from the
// repository root, after native/deps/build.sh:
//   c++ -std=c++20 -DU_DISABLE_RENAMING=1 -isystem native/deps/cache/icu-headers-*/icu4c/source/common \
//     tools/gen-upright.cc "$(find native/deps/cache -name libskunicode_icu.a | head -1)" -o /tmp/gen-upright
//   /tmp/gen-upright > engine/text/upright.blood
#include <cstdio>
#include <vector>

#include "unicode/uchar.h"

int main() {
  std::vector<int> edges;
  bool was = false;
  for (int c = 0; c <= 0x110000; c++) {
    bool is = c < 0x110000 && u_getIntPropertyValue(c, UCHAR_VERTICAL_ORIENTATION) != U_VO_ROTATED;
    if (is != was) edges.push_back(c);
    was = is;
  }
  printf(
      "/// Which characters stand upright in vertical text. Written by tools/gen-upright.cc; do not edit the table.\n"
      "namespace nt.text.unicode\n\n"
      "/// Where such characters begin and where they end, in turn.\n"
      "priv const UPRIGHT: [u32; %zu] = [", edges.size());
  for (size_t i = 0; i < edges.size(); i++) printf(i % 12 ? ", 0x%x" : "\n    0x%x", edges[i]);
  printf(
      "\n]\n\n"
      "/// `IsUprightInMixedVertical`: the property Vertical_Orientation is not `R`.\n"
      "pub fn is_upright(c: u32) -> bool {\n"
      "    let lo: u64 = 0\n"
      "    let hi = UPRIGHT.len()\n"
      "    while lo < hi {\n"
      "        let middle = (lo + hi) / 2\n"
      "        if UPRIGHT[middle] <= c { lo = middle + 1 } else { hi = middle }\n"
      "    }\n"
      "    lo & 1 == 1\n"
      "}\n");
}
