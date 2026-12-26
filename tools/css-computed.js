// Asks Chromium for computed values. Writes the initial ones to tools/css-initial.txt, which
// tools/gen-css.py reads, and those of the declarations in tools/css-golden.txt and
// tools/css-computed.txt to engine/style/computed_table.blood, which the tests compare with.
// Needs Playwright with Chromium.
//   node tools/css-computed.js && python3 tools/gen-css.py
const { launch } = require('./pinned.js');
const fs = require("fs");

const linesOf = file => fs.readFileSync(file, "utf8").split("\n").filter(l => l && l[0] != "#");
// `transform` prints a matrix, which needs a box.
const later = /^(-webkit-)?transform\|/;
// Chromium 161 itself crashes when it computes these.
const crashes = /^position-try-fallbacks\|flip-start flip-inline flip-y|^background\|.*(border-area text|text border-area)/;
const cases = [...linesOf("tools/css-golden.txt"), ...linesOf("tools/css-computed.txt")].filter(l => !later.test(l) && !crashes.test(l));

// Shorthands where nothing is set.
const names = linesOf("tools/css-grammar.txt").filter(l => /^-?[a-z]/.test(l)).flatMap(l => l.split(":")[0].split(/, */));

(async () => {
  const browser = await launch();
  const page = await browser.newPage({ viewport: { width: 800, height: 600 } });
  // Without a box, nothing answers with a used value.
  await page.setContent("<!doctype html><div style='display:none'><span></span><div id=a>");
  const [initial, lines] = await page.evaluate(([cases, names]) => {
    const bare = getComputedStyle(document.querySelector("span"));
    const element = document.getElementById("a"), computed = getComputedStyle(element);
    const plain = names.filter(n => {
      element.style.cssText = n + ": initial";
      return element.style.length > 1;
    }).map(n => n + "|initial");
    const lines = [...cases, ...plain].flatMap(c => {
      const bar = c.indexOf("|"), name = c.slice(0, bar);
      const text = c.slice(bar + 1);
      // Some cases bring other declarations along.
      if (text.includes(";")) element.style.cssText = `${name}: ${text}`;
      else {
        element.style.cssText = "";
        element.style.setProperty(name, text);
      }
      return element.style.length ? [c + " => " + computed.getPropertyValue(name)] : [];
    });
    // Some that aren't listed answer too, such as background-position-x.
    const known = [...new Set([...bare, ...names.filter(n => bare.getPropertyValue(n) != "" && (element.style.cssText = n + ": initial", element.style.length == 1))])];
    return [known.map(n => n + ": " + bare.getPropertyValue(n)), lines];
  }, [cases, names]);
  fs.writeFileSync("tools/css-initial.txt", `# Computed values where nothing is set, from Chromium ${browser.version()}. Written by tools/css-computed.js.
${initial.join("\n")}
`);
  const quoted = lines.map(l => `    "${l.replace(/[\\"$]/g, "\\$&")}"`);
  fs.writeFileSync("engine/style/computed_table.blood", `/// Declarations and the computed value that Chromium ${browser.version()} has for them, as
/// \`property|value => computed\`. Written by tools/css-computed.js. Do not edit.
namespace nt.style

priv const COMPUTED: [str; ${lines.length}] = [
${quoted.join("\n")}
]
`);
  await browser.close();
})();
