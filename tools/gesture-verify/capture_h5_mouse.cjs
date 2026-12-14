/**
 * H5 桌面鼠标验证：用 CDP 注入真实鼠标事件（mousePressed/mouseMoved/wheel），
 * 断言「鼠标拖动 = 旋转、滚轮 = 缩放」在桌面浏览器里生效。
 *
 * 背景：先前只注册了 touchstart/touchmove，鼠标在浏览器里不会派发触摸事件，
 * 所以桌面端手感全无（自动化脚本注入的是触摸，所以没暴露）。
 *
 * 用法：node capture_h5_mouse.cjs [--url=...] [--out=...]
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
const OUT = args.out || process.env.OUT_DIR || path.join(__dirname, 'out', 'h5-mouse');
const CHROME =
  process.env.CHROME_PATH || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const CAMERA3D_RE =
  /camera3d(?:\((?<label>[^)]+)\))?\s+yaw=(?<yaw>-?[\d.]+)\s+pitch=(?<pitch>-?[\d.]+)\s+zoom=(?<zoom>[\d.]+)\s+panX=(?<panx>-?[\d.]+)\s+panY=(?<pany>-?[\d.]+)/;

let lastCamera3D = { yaw: 35, pitch: 25, zoom: 1, panX: 0, panY: 0 };
const logLines = [];

/** 按住左键从 from 拖到 to */
async function mouseDrag(client, from, to, steps = 10, pauseBeforeUp = 0) {
  await client.send('Input.dispatchMouseEvent', {
    type: 'mousePressed',
    x: from[0],
    y: from[1],
    button: 'left',
    buttons: 1,
    clickCount: 1,
  });
  for (let i = 1; i <= steps; i++) {
    const x = from[0] + ((to[0] - from[0]) * i) / steps;
    const y = from[1] + ((to[1] - from[1]) * i) / steps;
    await sleep(12);
    await client.send('Input.dispatchMouseEvent', {
      type: 'mouseMoved',
      x,
      y,
      button: 'left',
      buttons: 1,
    });
  }
  if (pauseBeforeUp > 0) await sleep(pauseBeforeUp);
  await client.send('Input.dispatchMouseEvent', {
    type: 'mouseReleased',
    x: to[0],
    y: to[1],
    button: 'left',
    buttons: 0,
    clickCount: 1,
  });
}

/** 在 (x, y) 处滚动 deltaY（正=缩小，负=放大，与浏览器习惯一致） */
async function mouseWheel(client, x, y, deltaY) {
  await client.send('Input.dispatchMouseEvent', {
    type: 'mouseWheel',
    x,
    y,
    deltaX: 0,
    deltaY,
    buttons: 0,
  });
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
  // 注意：hasTouch=false，模拟真实桌面浏览器（鼠标可用、无触摸屏）
  await page.setViewport({ width: 430, height: 932, deviceScaleFactor: 2, hasTouch: false });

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
  await page.waitForFunction(() => document.querySelector('canvas') != null, { timeout: 20000 });
  await sleep(2500);

  const client = await page.createCDPSession();
  const steps = [];
  const record = (label, extra = {}) =>
    steps.push({ label, camera: { ...lastCamera3D }, ...extra });

  record('base');

  // 1) 鼠标左键水平拖动 +150px：yaw -= 60°，pitch/zoom 不变
  await mouseDrag(client, [200, 500], [350, 500], 10, 250);
  await sleep(300);
  record('mouse_drag_yaw');

  // 2) 鼠标左键竖直拖 +120px：pitch += 48°
  await mouseDrag(client, [215, 450], [215, 570], 10, 250);
  await sleep(300);
  record('mouse_drag_pitch');

  // 3) 滚轮放大（deltaY < 0）：zoom 应 > 1
  await mouseWheel(client, 215, 620, -240);
  await sleep(350);
  record('mouse_wheel_zoom_in');

  // 4) 滚轮缩小（deltaY > 0）：zoom 应回落
  await mouseWheel(client, 215, 620, 480);
  await sleep(350);
  record('mouse_wheel_zoom_out');

  // 5) 连续放大到上限：zoom 必须被夹紧在 4
  for (let i = 0; i < 24; i++) {
    await mouseWheel(client, 215, 620, -240);
    await sleep(80);
  }
  await sleep(300);
  record('mouse_wheel_zoom_max');

  // 6) 连续缩小到下上限：zoom 必须被夹紧在 0.5
  for (let i = 0; i < 40; i++) {
    await mouseWheel(client, 215, 620, 240);
    await sleep(80);
  }
  await sleep(300);
  record('mouse_wheel_zoom_min');

  // 7) 鼠标双击复位：相机回到默认视角
  const click = async (x, y) => {
    await client.send('Input.dispatchMouseEvent', {
      type: 'mousePressed', x, y, button: 'left', buttons: 1, clickCount: 1,
    });
    await client.send('Input.dispatchMouseEvent', {
      type: 'mouseReleased', x, y, button: 'left', buttons: 0, clickCount: 1,
    });
  };
  await click(215, 620);
  await sleep(80);
  await click(215, 620);
  await sleep(400);
  record('mouse_double_click_reset');

  fs.writeFileSync(path.join(OUT, 'camera.log'), logLines.join('\n') + '\n');
  fs.writeFileSync(path.join(OUT, 'mouse.json'), JSON.stringify(steps, null, 2) + '\n');
  console.log(JSON.stringify({ out: OUT, steps }, null, 2));
  await browser.close();
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
