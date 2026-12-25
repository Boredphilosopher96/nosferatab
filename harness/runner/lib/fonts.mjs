// Full Chrome takes hinting and anti-aliasing from fontconfig on Linux, and distributions differ. This gives
// every Linux machine what macOS does: no hinting, and grayscale edges. Fonts are still found as usual.
import fs from 'node:fs';
import path from 'node:path';
import { CACHE } from './paths.mjs';

const CONFIG = `<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <include>/etc/fonts/fonts.conf</include>
  <match target="pattern">
    <edit name="antialias" mode="assign" binding="strong"><bool>true</bool></edit>
    <edit name="hinting" mode="assign" binding="strong"><bool>false</bool></edit>
    <edit name="autohint" mode="assign" binding="strong"><bool>false</bool></edit>
    <edit name="hintstyle" mode="assign" binding="strong"><const>hintnone</const></edit>
    <edit name="rgba" mode="assign" binding="strong"><const>none</const></edit>
  </match>
</fontconfig>
`;

// Call before starting Chromium, which inherits the setting.
export function pinFontRendering() {
  if (process.platform !== 'linux') return;
  fs.mkdirSync(CACHE, { recursive: true });
  const file = path.join(CACHE, 'fonts.conf');
  if (!fs.existsSync(file) || fs.readFileSync(file, 'utf8') !== CONFIG) {
    const draft = `${file}.${process.pid}`; // captures run in parallel, so never show a half-written file
    fs.writeFileSync(draft, CONFIG);
    fs.renameSync(draft, file);
  }
  process.env.FONTCONFIG_FILE = file;
}
