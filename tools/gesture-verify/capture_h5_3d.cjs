/**
 * H5 3D 画布验证：用 Chrome DevTools Protocol 注入单指/双指触摸，
 * 记录每次手势后的 `camera3d` 日志，并截图交给 verify3d.py 断言。
 *
 * 依赖：puppeteer-core（用系统 Chrome，不下载浏览器）
 * 用法：node capture_h5_3d.cjs [--url=...] [--out=...]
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
const OUT = args.out || process.env.OUT_DIR || path.join(__dirname, 'out', 'h5-3d');
const CHROME =
  process.env.CHROME_PATH || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const point = (id, x, y) => ({ x, y, id, radiusX: 6, radiusY: 6, force: 1 });

const CAMERA3D_RE =
  /camera3d(?:\((?<label>[^)]+)\))?\s+yaw=(?<yaw>-?[\d.]+)\s+pitch=(?<pitch>-?[\d.]+)\s+zoom=(?<zoom>[\d.]+)\s+panX=(?<panx>-?[\d.]+)\s+panY=(?<pany>-?[\d.]+)/;

let lastCamera3D = { yaw: 35, pitch: 25, zoom: 1, panX: 0, panY: 0 };
const logLines = [];

async function waitReady(page) {
  await page.waitForFunction(() => document.querySelector('canvas') != null, { timeout: 20000 });
  // 等 CanvasKit 初始化 + 首帧（wasm 冷启动约 1~2s）
  await sleep(2500);
}

async function shot(page, name) {
  const file = path.join(OUT, name);
  await page.screenshot({ path: file });
  return name;
}

/** 单指拖动；pauseBeforeEnd > 0 时抬手前停住，速度归零 → 不触发惯性 */
async function drag(client, from, to, steps = 8, pauseBeforeEnd = 0) {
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
    if (text.includes('[CanvasGLView] camera')) {
      logLines.push(text);
      const match = CAMERA3D_RE.exec(text);
      if (match) {
        lastCamera3D = {
          yaw: Number(match.groups.yaw),
          pitch: Number(match.groups.pitch),
          zoom: Number(match.groups.zoom),
          panX: Number(match.groups.panx),
          panY: Number(match.groups.pany),
        };
      }
    }
  });
  page.on('pageerror', (error) => logLines.push('pageerror: ' + error.message));

  await page.goto(URL, { waitUntil: 'networkidle2' });
  await waitReady(page);
  let client = await page.createCDPSession();

  // 用「截图 → 当时相机状态」的配对写进 scenarios.json，供 verify3d.py 独立复算投影
  const scenarios = [];
  const record = async (name, label) => {
    await sleep(250);
    await shot(page, name);
    scenarios.push({ image: name, label, camera: { ...lastCamera3D } });
  };

  await record('base.png', 'base');

  // 1) 单指水平拖 +150px：yaw -= 60°，pitch/zoom/pan 不变（抬手前停 200ms，避免惯性）
  await drag(client, [200, 500], [350, 500], 8, 200);
  await sleep(300);
  await record('rotate_yaw.png', 'rotate_yaw');

  // 2) 再连续 3 次水平拖（每次 150px = 60°），覆盖 4 个侧面
  for (let i = 0; i < 3; i++) {
    await drag(client, [200, 500], [350, 500], 8, 200);
    await sleep(250);
    await record(`rotate_yaw_${i + 2}.png`, `rotate_yaw_${i + 2}`);
  }

  // 3) 双击复位，再单指竖直拖 +120px：pitch += 48°
  await tap(client, 215, 620);
  await sleep(120);
  await tap(client, 215, 620);
  await sleep(400);
  await record('doubletap_reset.png', 'doubletap_reset');

  await drag(client, [215, 450], [215, 570], 8, 200);
  await sleep(300);
  await record('pitch_up.png', 'pitch_up');

  // 4) 继续向上拖到俯视（看 +Y 面），然后向下拖到仰视（看 -Y 面）
  await drag(client, [215, 300], [215, 750], 10, 200);
  await sleep(300);
  await record('pitch_max.png', 'pitch_max');

  await drag(client, [215, 800], [215, 150], 10, 200);
  await sleep(300);
  await record('pitch_min.png', 'pitch_min');

  // 5) 双击复位 → 双指张开 100 → 200：zoom = 2
  await tap(client, 215, 620);
  await sleep(120);
  await tap(client, 215, 620);
  await sleep(400);
  await record('zoom_base.png', 'zoom_base');

  await pinch(client, [215, 620], 100, 200, 8);
  await sleep(400);
  await record('zoom_in.png', 'zoom_in');

  // 6) 双指整体平移 (+80, +60)
  {
    const p1 = point(1, 175, 620);
    const p2 = point(2, 255, 620);
    await client.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [p1, p2] });
    for (let i = 1; i <= 8; i++) {
      await sleep(12);
      await client.send('Input.dispatchTouchEvent', {
        type: 'touchMove',
        touchPoints: [point(1, 175 + 10 * i, 620 + 7.5 * i), point(2, 255 + 10 * i, 620 + 7.5 * i)],
      });
    }
    await sleep(200);
    await client.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  }
  await sleep(400);
  await record('pan.png', 'pan');

  // 7) 惯性：快速短拖后立即抬手，拍 release / 900ms 后两帧
  await page.reload({ waitUntil: 'networkidle2' });
  await waitReady(page);
  client = await page.createCDPSession();
  lastCamera3D = { yaw: 35, pitch: 25, zoom: 1, panX: 0, panY: 0 };
  await drag(client, [200, 500], [260, 500], 3);
  await sleep(80);
  await record('fling_release.png', 'fling_release');
  await sleep(900);
  await record('fling_end.png', 'fling_end');

  fs.writeFileSync(path.join(OUT, 'camera.log'), logLines.join('\n') + '\n');
  fs.writeFileSync(
    path.join(OUT, 'scenarios.json'),
    JSON.stringify(scenarios, null, 2) + '\n'
  );
  console.log(JSON.stringify({ out: OUT, scenarios }, null, 2));
  await browser.close();
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
