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

const scriptText = script[1];
const fileInput = html.match(/<input\b[^>]*\bid="file"[^>]*>/);
if (!fileInput) throw new Error('missing file input');
if (/\baccept\s*=/.test(fileInput[0])) {
  throw new Error('file input must not restrict accept (blocks WeChat file picker)');
}
for (const marker of ['fileKind', 'normalizeImage', 'MicroMessenger', "removeAttribute('multiple')"]) {
  if (!scriptText.includes(marker)) throw new Error('missing WeChat file picker patch: ' + marker);
}
if (!html.includes('可直接选择微信或手机中的文件')) throw new Error('missing WeChat file hint');
if (!ids.has('fileHint')) throw new Error('missing fileHint DOM id');
if (html.includes('wxGuide') || scriptText.includes("execCommand('copy')")) {
  throw new Error('old WeChat browser guidance should be removed');
}
for (const marker of ['ota_online', 'otaMask', 'otaCheck', 'otaSrc', 'id="upgrade"', '固件升级']) {
  if (html.includes(marker)) throw new Error('OTA upgrade UI/API should be removed: ' + marker);
}

// Batch page selection: all/none presets + clickable page grid (old free-text range and odd/even presets removed).
for (const marker of ['id="range"', 'rangeWrap', 'parseRange', '页码范围格式有误', '留空=全部']) {
  if (html.includes(marker) || scriptText.includes(marker)) {
    throw new Error('old range input should be removed: ' + marker);
  }
}
for (const id of ['pageTop', 'batchWrap', 'batchHead', 'pageSummary', 'pagePresets', 'pageList']) {
  if (!ids.has(id)) throw new Error('missing page selection DOM id: ' + id);
}
for (const preset of ['all', 'none']) {
  if (!html.includes('data-preset="' + preset + '"')) {
    throw new Error('missing page preset button: ' + preset);
  }
}
for (const removed of ['odd', 'even']) {
  if (html.includes('data-preset="' + removed + '"')) {
    throw new Error('odd/even page preset should be removed: ' + removed);
  }
}
for (const marker of ['selectedPages', 'pageSet', 'buildPageList', 'syncPageControls', 'applyPagePreset',
  "selectedPages=pageSet('all',totalPages)", "document.createElement('button')"]) {
  if (!scriptText.includes(marker)) {
    throw new Error('missing page selection script marker: ' + marker);
  }
}
const goAll = html.match(/<button\b[^>]*\bid="goAll"[^>]*>([^<]*)<\/button>/);
if (!goAll || !goAll[1].includes('批量打印')) {
  throw new Error('goAll batch print button missing');
}

// Manual duplex assistant: two-pass odd/even split, flip guide, blank back and 180° back rotation (default on).
for (const id of ['duplexBox', 'duplexSummary', 'duplexSteps', 'duplexFront', 'duplexBack',
  'duplexFlip', 'flipGraphic', 'duplexRotateWrap', 'duplexRotate', 'duplexStatus', 'duplexCancel']) {
  if (!ids.has(id)) throw new Error('missing manual duplex DOM id: ' + id);
}
for (const marker of ['buildDuplexPlan', 'updateDuplexUI', 'rotatePreview', 'duplexStage',
  '空白页', 'opts.rotate', "duplexFront').onclick", "duplexBack').onclick"]) {
  if (!scriptText.includes(marker)) {
    throw new Error('missing manual duplex script marker: ' + marker);
  }
}
for (const marker of ['手动双面打印', '印有内容的一面朝下', '空白反面', '旋转 180°', '反面自动旋转 180° 校正']) {
  if (!html.includes(marker)) throw new Error('missing manual duplex text: ' + marker);
}
if (!/<input type="checkbox" id="duplexRotate" checked>/.test(html)) {
  throw new Error('duplexRotate should be checked by default for HP LaserJet manual duplex');
}

// Support-author footer, dialog, script and donation image endpoint are removed.
for (const marker of ['supportFoot', 'supportOpen', 'supportBox', 'supportTitle', '支持作者',
  '喝杯咖啡', 'bingo-wechat.jpg', '/bingo-wechat']) {
  if (html.includes(marker) || scriptText.includes(marker)) {
    throw new Error('support-author UI/script should be removed: ' + marker);
  }
}
if (fs.existsSync(path.join(root, 'web', 'assets', 'bingo-wechat.jpg'))) {
  throw new Error('support author image should be removed from web output');
}

for (const name of ['pdf.gz', 'worker.gz']) {
  const p = path.join(root, 'web', name);
  if (!fs.existsSync(p) || fs.statSync(p).size === 0) {
    throw new Error('missing web asset: ' + name);
  }
}
console.log('Generated web UI syntax, DOM ids, assets and OpenWrt patches OK');
