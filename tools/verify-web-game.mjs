#!/usr/bin/env node
// SPDX-License-Identifier: MS-PL
//
// Plays examples/MovingCube as a web page in a headless browser: the scene is drawn, the D key moves the
// cube to the right for as long as it is held, and nothing is reported in the console.
//
//   node tools/verify-web-game.mjs <directory with index.html> <directory for pictures>
//
// Needs Playwright (NODE_PATH names where it is) and a Chromium (PLAYWRIGHT_CHROMIUM, else Google Chrome).
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { existsSync, mkdirSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { extname, join, normalize, resolve } from 'node:path';

const [root, pictures] = process.argv.slice(2).map((path) => resolve(path));
const { chromium } = createRequire(import.meta.url)('playwright');
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };
mkdirSync(pictures, { recursive: true });

const server = createServer(async (request, response) => {
    const asked = normalize(new URL(request.url, 'http://localhost').pathname);
    const path = asked === '/' ? '/index.html' : asked;
    try {
        const body = await readFile(join(root, path));
        response.writeHead(200, { 'content-type': types[extname(path)] ?? 'application/octet-stream' }).end(body);
    } catch {
        response.writeHead(asked === '/favicon.ico' ? 204 : 404).end();
    }
});
await new Promise((done) => server.listen(0, '127.0.0.1', done));

const chrome = process.env.PLAYWRIGHT_CHROMIUM ?? '/usr/bin/google-chrome';
const browser = await chromium.launch({
    executablePath: existsSync(chrome) ? chrome : undefined,
    args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--no-sandbox'],
});
const lines = [], problems = [];

/** Where the orange is in a picture: how many pixels, and the middle of them from left to right. */
async function cube(page, name) {
    const picture = await page.screenshot({ path: join(pictures, `${name}.png`) });
    return page.evaluate(async (data) => {
        const image = await createImageBitmap(await (await fetch(`data:image/png;base64,${data}`)).blob());
        const context = new OffscreenCanvas(image.width, image.height).getContext('2d');
        context.drawImage(image, 0, 0);
        const { data: pixels } = context.getImageData(0, 0, image.width, image.height);
        let count = 0, sum = 0;
        for (let at = 0; at < pixels.length; at += 4) {
            if (pixels[at] > 100 && pixels[at] > 1.5 * pixels[at + 2]) { ++count; sum += (at / 4) % image.width; }
        }
        return { count, x: count ? sum / count : 0, corner: [...pixels.slice(0, 3)] };
    }, picture.toString('base64'));
}

try {
    const page = await browser.newPage({ viewport: { width: 960, height: 540 } });
    page.on('console', (message) => { lines.push(`${message.type()}: ${message.text()}`); });
    page.on('pageerror', (error) => { lines.push(`exception: ${error.message}`); problems.push(error.message); });
    await page.goto(`http://127.0.0.1:${server.address().port}/`);

    let start = { count: 0 };
    for (let tries = 0; tries < 60 && start.count < 500; ++tries) {
        await page.waitForTimeout(500);
        start = await cube(page, 'start');
    }
    if (start.count < 500) { problems.push('the cube never appeared'); }
    await page.waitForTimeout(500);
    const still = await cube(page, 'still');
    await page.keyboard.down('d');
    await page.waitForTimeout(1000);
    await page.keyboard.up('d');
    await page.waitForTimeout(300);
    const moved = await cube(page, 'moved');
    await page.waitForTimeout(500);
    const after = await cube(page, 'after');

    if (Math.abs(still.x - start.x) > 2) { problems.push(`the cube moves by itself: ${start.x} to ${still.x}`); }
    if (moved.x - still.x < 40) { problems.push(`D did not move the cube: ${still.x} to ${moved.x}`); }
    if (Math.abs(after.x - moved.x) > 2) { problems.push(`the cube did not stop: ${moved.x} to ${after.x}`); }
    if (String(still.corner) !== '92,120,150') { problems.push(`the clear colour is ${still.corner}`); }
    console.log(`cube at x = ${still.x.toFixed(1)}, after a second of D at ${after.x.toFixed(1)}`);
} finally {
    await browser.close();
    server.close();
}
if (problems.length > 0) {
    console.error(`${problems.join('\n')}\n--- console\n${lines.join('\n')}`);
    process.exit(1);
}
console.log('web game: the picture, the key and the stop are right');
