// Asks Chromium how it stores every declaration in tools/css-golden.txt, and what it reads back for
// the shorthands there and in tools/css-joined.txt. Writes the answers to
// engine/css/golden_table.blood, which the tests compare with. Needs Playwright with Chromium.
// CHROMIUM is the path of the pinned one, which harness.mjs fetch downloads.
//   node tools/css-golden.js
const { chromium } = require("playwright");
const fs = require("fs");

const linesOf = file => fs.readFileSync(file, "utf8").split("\n").filter(l => l && l[0] != "#");
const cases = linesOf("tools/css-golden.txt"), joined = linesOf("tools/css-joined.txt");

(async () => {
  const browser = await chromium.launch(process.env.CHROMIUM ? { executablePath: process.env.CHROMIUM } : {});
  const page = await browser.newPage();
  await page.setContent("<!doctype html><div id=a>");
  const lines = await page.evaluate(cases => cases.map(c => {
    const bar = c.indexOf("|"), style = document.getElementById("a").style;
    style.cssText = "";
    style.setProperty(c.slice(0, bar), c.slice(bar + 1));
    return c + " => " + [...style].map(n => n + ": " + style.getPropertyValue(n)).join("; ");
  }), cases);
  // A shorthand is a property that sets something else than itself, not only under another name.
  const read = await page.evaluate(([cases, joined]) => {
    const style = document.getElementById("a").style;
    const own = cases.flatMap(c => {
      const bar = c.indexOf("|"), name = c.slice(0, bar);
      style.cssText = `${name}:${c.slice(bar + 1)}`;
      return !style.length || style.length == 1 && !/-break-/.test(name) ? [] : [`${name}:${c.slice(bar + 1)}|${name}`];
    });
    return [...own, ...joined].map(c => {
      const bar = c.lastIndexOf("|");
      style.cssText = c.slice(0, bar);
      return c + " => " + style.getPropertyValue(c.slice(bar + 1));
    });
  }, [cases, joined]);
  const table = (name, lines) => `priv const ${name}: [str; ${lines.length}] = [
${lines.map(l => `    "${l.replace(/[\\"$]/g, "\\$&")}"`).join("\n")}
]`;
  fs.writeFileSync("engine/css/golden_table.blood", `/// Declarations and the longhands that Chromium ${browser.version()} stores for them, as
/// \`property|value => longhand: value; …\`. Nothing after \`=>\` means that it drops the declaration.
/// Written by tools/css-golden.js. Do not edit.
namespace nt.css

${table("GOLDEN", lines)}

/// Declarations, a shorthand, and its value then. Empty when it can't say what the longhands hold.
${table("JOINED", read)}
`);
  await browser.close();
})();
