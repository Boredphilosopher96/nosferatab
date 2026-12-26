// Asks Chromium for used values, which need layout, and writes engine/page/used_table.blood.
// Needs Playwright with Chromium.
//   node tools/css-used.js
const { launch } = require('./pinned.js');
const fs = require("fs");

const sides = ["width", "height", "inline-size", "block-size", "margin", "margin-inline", "margin-block", "margin-inline-start",
  "padding", "padding-inline", "padding-block-end", "inset", "inset-inline", "inset-block", "top", "right", "bottom", "left",
  "transform-origin", "perspective-origin"];
const lines = ["-webkit-text-decorations-in-effect"];
const tracks = ["grid-template-columns", "grid-template-rows"];

const plain = "position: relative; width: 400px; height: 200px";
const flex = "display: flex; width: 400px; height: 100px";
const grid = "display: grid; width: 400px; height: 100px; grid: 60px 40px / 300px 100px";

// A box, a div in it, and what follows the div. The div is asked for its sides, or the box for its tracks.
const cases = [
  [plain, "width: 50%; height: 40px; margin: 10% auto; padding: 5% 1em; border: 3px solid"],
  [plain, "position: absolute; inset: 10px 20% auto 5%; width: 50px; height: 20px"],
  [plain, "position: absolute; left: 0; right: 0; width: 100px; height: 10px; margin: 0 auto"],
  [plain, "position: relative; top: 10%; left: 5px; height: 10px"],
  [plain, "writing-mode: vertical-rl; width: 30px; height: 60px; margin: 1px 2px 3px 4px; padding: 5px 6px 7px 8px"],
  [plain, "direction: rtl; width: 80px; height: 10px; margin: 1px 2px 3px 4px; transform-origin: 25% 75%"],
  [plain, "box-sizing: border-box; width: 80px; height: 50px; padding: 5px; border: 1px solid; perspective-origin: 10px 50%; transform-origin: 0 100% 5px"],
  [plain, "display: inline; margin: 1px 2px; padding: 3px 4px; width: 50px; transform-origin: 50% 50%"],
  [plain, "display: none; width: 50%; margin: 10%; padding: 1em 2em; inset: 1px 2px; transform-origin: 50% 50%"],
  [plain, "font-size: 12px; padding: .35em .65em; margin: .35em .65em; top: .35em; position: relative; height: 10px"],
  [plain, "font-size: 12px; position: absolute; inset: .35em .65em; padding: 1.3%; margin: 1.3%"],
  [flex, "width: 7.7px; height: 3.3px; margin: .35px; padding: .35px"],
  [plain, "display: inline; margin: .35px; padding: .35px"],
  [plain, "-webkit-transform-origin-x: 10px; -webkit-perspective-origin-y: 20%; width: 50px; height: 40px"],
  [plain, "-webkit-transform-origin-x: 10px; transform-origin: left; -webkit-transform-origin-z: 3px; width: 50px; height: 40px"],
  ["position: relative; width: 400px", "position: relative; top: 10%; left: 10%; height: 10px"],
  ["position: relative; width: 400px", "position: relative; bottom: 3px; top: 10%; height: 10px"],
  [plain, "display: inline; padding: 10% 5%"],
  [plain, "writing-mode: tb-rl; margin-inline: 1px 2px; padding-block-start: 3px; width: 30px"],
  [flex, "width: 50px; height: 20px; margin-left: auto", "<p style='width: 30px; margin: 0 10px'></p>"],
  [flex, "width: 50px; height: 20px; margin: auto", "<p style='width: 30px; margin: 0 auto'></p>"],
  [flex + "; direction: rtl", "width: 50px; height: 20px; margin: auto 5% auto auto"],
  [flex + "; flex-direction: column", "width: 50px; height: 20px; margin: auto 0 0 auto", "<p style='height: 30px; margin: 0'></p>"],
  ["display: flex; width: 40px; height: 10px", "flex: none; width: 50px; height: 20px; margin: auto"],
  [flex + "; flex-wrap: wrap", "width: 350px; height: 20px; margin-left: auto", "<p style='width: 100px; margin: 0'></p>"],
  [grid, "grid-area: 1 / 2; width: 50px; height: 20px; margin: auto"],
  [grid, "grid-area: 1 / 2; width: 50px; height: 20px; margin: 10% auto 0 5%"],
  [grid + "; direction: rtl", "grid-area: 1 / 1; width: 50px; height: 20px; margin: 0 auto 0 10px"],
  ["display: grid; width: 40px; height: 10px; grid: 10px / 40px", "width: 50px; height: 20px; margin: auto"],
  [plain, "zoom: 1.5; position: relative; top: 3px; left: 5%; margin: 2em 1px; padding: 3.3px; width: 50%; height: 40px; transform-origin: 10px 20%"],
  ["zoom: .8; width: 300px; font-size: 20px; line-height: 30px", "zoom: 2; margin: 1em; padding: 10%; width: 2em; height: 1lh"],
].map(([box, own, more]) => [box, own, more, sides]).concat([
  ["text-decoration: underline", "text-decoration: line-through", "", lines],
  ["text-decoration: underline", "display: inline-block; text-decoration: overline", "", lines],
  ["text-decoration: underline", "float: left", "", lines],
  ["text-decoration: underline", "position: absolute", "", lines],
  ["text-decoration: underline overline", "display: flex", "", lines],
  ["text-decoration: underline; display: contents", "", "", lines],
  ["text-decoration: blink", "text-decoration: underline", "", lines],
  ["text-decoration: blink", "text-decoration: spelling-error", "", lines],
  ["", "text-decoration: grammar-error", "", lines],
  ["zoom: .25; border-left: solid", "border: solid; outline: solid; column-rule: thick solid;", "", ["border-left-width", "outline-width", "column-rule-width", "row-rule-width", "-webkit-text-stroke-width", "stroke-dashoffset", "stroke-width", "font-size"]],
  ["zoom: 1", "zoom: .25; border-left-style: solid; column-rule-style: solid; -webkit-text-stroke-width: thick; stroke-dashoffset: 1; stroke-width: 2px", "", ["border-left-width", "outline-width", "column-rule-width", "row-rule-width", "-webkit-text-stroke-width", "stroke-dashoffset", "stroke-width", "font-size"]],
  ["zoom: 700", "zoom: 1.5; border: thin solid; -webkit-text-stroke-width: medium; row-rule-width: thin;", "", ["border-left-width", "outline-width", "column-rule-width", "row-rule-width", "-webkit-text-stroke-width", "stroke-dashoffset", "stroke-width", "font-size"]],
  ["zoom: 1.5; font: 12px/20px Times; border: 1px solid; letter-spacing: 1px", "border: inherit; outline: 3px solid; transform: translate(5px, 1em); box-shadow: 1px 2px red; border-radius: 5px",
    "", ["font-size", "line-height", "border-top-width", "outline-width", "transform", "box-shadow", "border-top-left-radius", "letter-spacing", "column-rule-width", "zoom"]],
  ["zoom: 2; font-size: 10px; text-indent: 7px; border: 2px solid", "zoom: 50%; border-left: inherit; font-size: 80%; column-gap: 1rem; min-width: 10em", "",
    ["font-size", "text-indent", "border-left-width", "column-gap", "min-width", "row-rule-width", "stroke-width"]],
]).concat([
  ["zoom: 1.5; display: grid; width: 200px; grid-template-columns: 50px 1fr 2em"],
  ["display: grid; width: 400px; grid-template-columns: [a] 100px [b c] 1fr [d]"],
  ["display: grid; width: 400px; grid-template-columns: [a] repeat(auto-fill, [x] 100px [y z] 50px [w]) [e] 20px [f]; grid-gap: 5px"],
  ["display: grid; width: 60px; grid-template-columns: [a] repeat(auto-fit, [x] 100px [y]) [e]; grid-gap: 5px", "<p style='grid-column: 4; margin: 0'></p>"],
  ["display: grid; width: 600px; grid-template-columns: repeat(auto-fit, 100px)", "<p style='margin: 0'></p>"],
  ["display: grid; width: 300px; grid-template-columns: repeat(3, [s] 20px [t]); grid-auto-rows: 7px 9px",
    "<p style='grid-area: 5 / 5'></p><p style='grid-column: -6; grid-row: 1'></p>"],
  ["display: grid; width: 400px; grid-template-columns: 1fr 1fr 1fr; justify-content: space-between"],
  ["display: grid; width: 400px; grid-template-columns: 50px 50px 50px; justify-content: space-between; direction: rtl"],
  ["display: grid; width: 400px; grid-template-areas: 'a b' 'c d'"],
  ["display: grid; width: 400px; height: 100px; grid-template: none / 10px"],
  ["display: grid; width: 400px; grid-template-columns: repeat(2, 1fr 2fr); grid-column-gap: 10%"],
  ["display: block; grid-template-columns: [a] repeat(2, 1fr 10%) [b]"],
  ["display: none; grid-template-columns: 1fr repeat(auto-fill, 10px)"],
].map(([box, more]) => [box, "width: 10px; height: 5px", more, tracks]));

(async () => {
  const browser = await launch();
  const page = await browser.newPage({ viewport: { width: 800, height: 600 } });
  let out = "", count = 0;
  for (const [box, own, more, names] of cases) {
    await page.setContent(`<!doctype html><body style="margin: 0"><section style="${box}"><div style="${own}"></div>${more || ""}</section>`);
    const values = await page.evaluate(([tag, names]) => {
      const style = getComputedStyle(document.querySelector(tag));
      return names.map(n => n + "|" + style.getPropertyValue(n));
    }, [names == tracks ? "section" : "div", names]);
    out += `    ("${box}", "${own}", "${more || ""}", [\n${values.map(v => `        "${v}"\n`).join("")}    ])\n`;
    count++;
  }
  fs.writeFileSync("engine/page/used_table.blood", `/// Used values of a box or of a div in it, as Chromium ${browser.version()} prints them. Written by
/// tools/css-used.js. Do not edit.
namespace nt.page

/// The box's style, the div's, what follows the div, and \`property|value\` for each answer.
priv fn used_table() -> Vec<(str, str, str, Vec<str>)> {
    [
${out.replace(/^/gm, "    ").replace(/ +$/, "")}    ]
}
`);
  await browser.close();
})();
