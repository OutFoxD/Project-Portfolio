// Renders the link-preview images (assets/og/*.png, 1200x630) and the app icons.
// Run from the repo root after _tools/printed.py:   node _tools/og.js
// Only some cards (and no icons):                  node _tools/og.js brompton-colours
// Needs Playwright with Chromium (npm i playwright && npx playwright install chromium).
const { chromium } = require('playwright');
const path = require('path');
const fs = require('fs');

const root = path.resolve(__dirname, '..');
const asset = p => 'file://' + path.join(root, 'assets', p);
const CARDS = [
  ['home', 'Hardware, embedded and software projects', 'protofox.at'],
  ['now', "What I'm doing now", 'protofox.at/now'],
  ['bench', "What's on my workbench", 'protofox.at/bench'],
  ['brompton', 'Custom Brompton build', 'protofox.at/brompton'],
  ['brompton-colours', 'Brompton colour scheme', 'protofox.at/brompton-colours'],
  ['skitour', 'Skitour: Neuschnee, Schneefallgrenze und Wind', 'protofox.at/skitour'],
  ['community', 'Community ideas', 'protofox.at/community'],
  ['micarray', 'MicArray: Firmware und Einstellungen direkt im Browser', 'protofox.at/micarray'],
];
const esc = t => t.replace(/&/g, '&amp;').replace(/</g, '&lt;');

function card(sub, domain) {
  return `<!doctype html><html><head><meta charset="utf-8"><style>
@font-face { font-family: Archivo; src: url("${asset('fonts/archivo-latin-var.woff2')}"); font-weight: 100 900; font-stretch: 62% 125%; }
html, body { margin: 0; width: 1200px; height: 630px; background: #fff; overflow: hidden; }
.green { position: absolute; inset: 0 0 auto 0; height: 528px; background: #587246;
  clip-path: polygon(0 0, 100% 0, 100% calc(100% - 8px), 96% calc(100% - 13px), 90% calc(100% - 3px), 85% calc(100% - 10px), 80% calc(100% - 3px), 75% calc(100% - 10px), 69% calc(100% - 7px), 64% calc(100% - 13px), 58% 100%, 50% calc(100% - 7px), 47% calc(100% - 3px), 42% calc(100% - 4px), 34% calc(100% - 17px), 28% 100%, 25% calc(100% - 10px), 22% calc(100% - 4px), 16% calc(100% - 22px), 12% calc(100% - 7px), 7% calc(100% - 22px), 0 calc(100% - 22px)); }
.lock { position: absolute; left: 70px; top: 104px; width: 840px; }
.sub { position: absolute; left: 76px; top: 318px; width: 1050px; margin: 0; color: #fff;
  font: 700 52px/1.12 Archivo, sans-serif; font-stretch: 112%; letter-spacing: -.015em; }
.dom { position: absolute; left: 76px; bottom: 26px; margin: 0; color: #000; font: 700 34px/1 Archivo, sans-serif; font-stretch: 112%; }
</style></head><body><div class="green"></div><img class="lock" src="${asset('protofox-lockup.svg')}" alt="">
<p class="sub">${esc(sub)}</p><p class="dom">${esc(domain)}</p></body></html>`;
}

(async () => {
  const b = await chromium.launch();
  const p = await b.newPage({ viewport: { width: 1200, height: 630 } });
  fs.mkdirSync(path.join(root, 'assets', 'og'), { recursive: true });
  fs.mkdirSync(path.join(root, '_tools', 'out'), { recursive: true });
  const only = process.argv.slice(2);
  for (const [slug, sub, dom] of CARDS.filter(c => !only.length || only.includes(c[0]))) {
    const tmp = path.join(root, '_tools', 'out', 'card.html');
    fs.writeFileSync(tmp, card(sub, dom));
    await p.goto('file://' + tmp, { waitUntil: 'load' });
    await p.evaluate(() => document.fonts.ready);
    await p.waitForTimeout(150);
    await p.screenshot({ path: path.join(root, 'assets', 'og', slug + '.png') });
  }
  async function icon(src, size, out, bg) {
    await p.setViewportSize({ width: size, height: size });
    const tmp = path.join(root, '_tools', 'out', 'icon.html');
    fs.writeFileSync(tmp, `<html><body style="margin:0;background:${bg}"><img src="${src}" style="display:block;width:${size}px;height:${size}px"></body></html>`);
    await p.goto('file://' + tmp, { waitUntil: 'load' });
    await p.screenshot({ path: path.join(root, 'assets', out), omitBackground: bg === 'transparent' });
  }
  if (only.length) { await b.close(); return; }
  await icon('file://' + path.join(root, '_tools', 'out', 'avatar.svg'), 180, 'icon-180.png', '#587246');
  await icon(asset('fox.svg'), 32, 'icon-32.png', 'transparent');
  await b.close();
})();
