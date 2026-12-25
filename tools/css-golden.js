// Asks Chromium how it stores every declaration in tools/css-golden.txt and writes the answers to
// engine/css/golden_table.blood, which the tests compare with. Needs Playwright with Chromium.
//   node tools/css-golden.js
const { chromium } = require("playwright");
const fs = require("fs");

const cases = fs.readFileSync("tools/css-golden.txt", "utf8").split("\n").filter(l => l && l[0] != "#");

(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage();
  await page.setContent("<!doctype html><div id=a>");
  const lines = await page.evaluate(cases => cases.map(c => {
    const bar = c.indexOf("|"), style = document.getElementById("a").style;
    style.cssText = "";
    style.setProperty(c.slice(0, bar), c.slice(bar + 1));
    return c + " => " + [...style].map(n => n + ": " + style.getPropertyValue(n)).join("; ");
  }), cases);
  const quoted = lines.map(l => `    "${l.replace(/[\\"$]/g, "\\$&")}"`);
  fs.writeFileSync("engine/css/golden_table.blood", `/// Declarations and the longhands that Chromium ${browser.version()} stores for them, as
/// \`property|value => longhand: value; …\`. Nothing after \`=>\` means that it drops the declaration.
/// Written by tools/css-golden.js. Do not edit.
namespace nt.css

priv const GOLDEN: [str; ${lines.length}] = [
${quoted.join("\n")}
]
`);
  await browser.close();
})();
