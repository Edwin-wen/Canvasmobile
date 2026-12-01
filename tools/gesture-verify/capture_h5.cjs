/**
 * H5 手势验证：用 Chrome DevTools Protocol 注入单指/双指触摸，
 * 截图 + 收集相机日志，交给 check_h5.py 断言。
 *
 * 依赖：puppeteer-core（用系统 Chrome，不下载浏览器）
 * 用法：node capture_h5.cjs [--url=...] [--out=...]
 */
const puppeteer = require('puppeteer-core');
const fs = require('fs');
const path = require('path');

const args = process.argv.slice(2).reduce((acc, arg) => {
  const match = /^--([^=]+)=(.*)$/.exec(arg);
  if (match) acc[match[1]] = match[2];
  return acc;
}, {});

const DEFAULT_URL = 'http://127.0.0.1:8124/index.html?page_name=canvas';
const URL = args.url || process.env.H5_URL || DEFAULT_URL;
const OUT = args.out || process.env.OUT_DIR || path.join(__dirname, 'out', 'h5');
const CHROME =
  process.env.CHROME_PATH || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const point = (id, x, y) => ({ x, y, id, radiusX: 6, radiusY: 6, force: 1 });

const cameraLog = [];

async function waitReady(page) {
  await page.waitForFunction(() => document.querySelector('canvas') != null, { timeout: 20000 });
  // 等 CanvasKit 初始化 + 首帧
  await sleep(2000);
}

async function shot(page, name) {
  const file = path.join(OUT, name);
  await page.screenshot({ path: file });
  return file;
}

/** 单指拖动；pauseBeforeEnd > 0 时抬手前停住，速度归零 → 不触发惯性 */
async function drag(client, from, to, steps, pauseBeforeEnd = 0) {
  await client.send('Input.dispatchTouchEvent', {
    type: 'touchStart',
    touchPoints: [point(1, from[0], from[1])],
  });
  for (let i = 1; i <= steps; i++) {
    const x = from[0] + ((to[0] - from[0]) * i) / steps;
    const y = from[1] + ((to[1] - from[1]) * i) / steps;
    await sleep(12);
    await client.send('Input.dispatchTouchEvent', {
      type: 'touchMove',
      touchPoints: [point(1, x, y)],
    });
  }
  if (pauseBeforeEnd > 0) await sleep(pauseBeforeEnd);
  await client.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
}

/** 双指对称捏合：间距 fromGap → toGap，中心固定在 center */
async function pinch(client, center, fromGap, toGap, steps = 8) {
  let t1 = point(1, center[0] - fromGap / 2, center[1]);
  let t2 = point(2, center[0] + fromGap / 2, center[1]);
  await client.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [t1, t2] });
  for (let i = 1; i <= steps; i++) {
    const gap = fromGap + ((toGap - fromGap) * i) / steps;
    t1 = point(1, center[0] - gap / 2, center[1]);
    t2 = point(2, center[0] + gap / 2, center[1]);
    await sleep(12);
    await client.send('Input.dispatchTouchEvent', { type: 'touchMove', touchPoints: [t1, t2] });
  }
  await client.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
}

async function tap(client, x, y) {
  await client.send('Input.dispatchTouchEvent', {
    type: 'touchStart',
    touchPoints: [point(1, x, y)],
  });
  await sleep(30);
  await client.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
}

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  if (!fs.existsSync(CHROME)) {
    throw new Error(`Chrome not found: ${CHROME}（可用 CHROME_PATH 指定）`);
  }
  const browser = await puppeteer.launch({
    executablePath: CHROME,
    headless: 'new',
    args: ['--no-sandbox', '--enable-unsafe-swiftshader', '--window-size=430,932'],
  });
  const page = await browser.newPage();
  await page.setViewport({
    width: 430,
    height: 932,
    deviceScaleFactor: 2,
    isMobile: true,
    hasTouch: true,
  });

  page.on('console', (message) => {
    const text = message.text();
    if (text.includes('[CanvasGLView] camera')) cameraLog.push(text);
  });
  page.on('pageerror', (error) => cameraLog.push('pageerror: ' + error.message));

  await page.goto(URL, { waitUntil: 'networkidle2' });
  await waitReady(page);
  let client = await page.createCDPSession();
  await shot(page, 'base.png');

  // 1) 单指平移：+120, +180（抬手前停 200ms，避免惯性，位移必须 1:1）
  await drag(client, [200, 400], [320, 580], 8, 200);
  await sleep(300);
  await shot(page, 'pan.png');

  // 2) 双指张开：间距 200 → 400（关于画布中心对称，scale 应为 2）
  await page.reload({ waitUntil: 'networkidle2' });
  await waitReady(page);
  client = await page.createCDPSession();
  await pinch(client, [215, 466], 200, 400);
  await sleep(300);
  await shot(page, 'pinch_in.png');

  // 3) 双指收拢回 1x，再双击复位
  await pinch(client, [215, 466], 400, 200);
  await sleep(300);
  await tap(client, 215, 466);
  await sleep(120);
  await tap(client, 215, 466);
  await sleep(400);
  await shot(page, 'doubletap.png');

  // 4) 惯性：快速短拖，松手瞬间 + 800ms 各一张，同时记录相机日志
  await page.reload({ waitUntil: 'networkidle2' });
  await waitReady(page);
  client = await page.createCDPSession();
  await drag(client, [200, 420], [260, 480], 3);
  await sleep(60);
  await shot(page, 'fling_release.png');
  await sleep(900);
  await shot(page, 'fling_end.png');

  fs.writeFileSync(path.join(OUT, 'camera.log'), cameraLog.join('\n') + '\n');
  console.log(JSON.stringify({ out: OUT, cameraLog }, null, 2));
  await browser.close();
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
