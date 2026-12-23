// Validate the generated single-file web UI without a browser.
// Usage: node tests/check_web.cjs   (run from openwrt-port/)
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..');
const htmlPath = path.join(root, 'web', 'index.html');
const html = fs.readFileSync(htmlPath, 'utf8');

const script = html.match(/<script>([\s\S]*?)<\/script>/);
if (!script) throw new Error('no inline <script> in web/index.html');
new vm.Script(script[1]);

const ids = new Set(Array.from(html.matchAll(/\bid="([^"]+)"/g), (m) => m[1]));
for (const m of script[1].matchAll(/\$\('([^']+)'\)/g)) {
  if (!ids.has(m[1])) throw new Error('missing DOM id: ' + m[1]);
}
if (!script[1].includes('ui.chosen&&ui.hasDl')) {
  throw new Error('manual upload patch missing');
}
if (!script[1].includes("location.origin+'/#k='")) {
  throw new Error('OpenWrt QR patch missing');
}
if (html.includes('ESP32-S3　')) {
  throw new Error('ESP32 subtitle still present');
}
if (!html.includes('OpenWrt')) {
  throw new Error('OpenWrt title/status text missing');
}

const wxIds = ['wxGuide', 'wxGuideText', 'wxKeyWarn', 'wxLink', 'wxCopy', 'wxClose', 'wxCopyMsg'];
for (const id of wxIds) {
  if (!ids.has(id)) throw new Error('missing WeChat guide DOM id: ' + id);
}
const scriptText = script[1];
for (const marker of ['MicroMessenger', '用其它应用打开', '在 Safari 中打开', "execCommand('copy')", '链接已复制']) {
  if (!scriptText.includes(marker)) throw new Error('missing WeChat guide patch: ' + marker);
}
const wxPos = scriptText.indexOf('MicroMessenger');
const hashPos = scriptText.indexOf('location.hash.replace');
if (wxPos < 0 || hashPos < 0 || wxPos > hashPos) {
  throw new Error('WeChat guide must capture location.href before hash stripping');
}
if (!html.includes('微信内打开时如无法打印')) {
  throw new Error('missing WeChat QR hint');
}

for (const name of ['pdf.gz', 'worker.gz', 'assets/bingo-wechat.jpg']) {
  const p = path.join(root, 'web', name);
  if (!fs.existsSync(p) || fs.statSync(p).size === 0) {
    throw new Error('missing web asset: ' + name);
  }
}
console.log('Generated web UI syntax, DOM ids, assets and OpenWrt patches OK');
