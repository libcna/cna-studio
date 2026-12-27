#!/usr/bin/env node
// SPDX-License-Identifier: MS-PL
//
// Plays an example as a web page in a headless browser, as its Tools/verify.mjs says.
//
//   node tools/verify-example.mjs <example> <directory with index.html> <directory for pictures>
//
// Needs the same as verify-web-game.mjs. tools/verify-example.sh calls it.
import { createServer } from 'node:http';
import { createRequire } from 'node:module';
import { existsSync, mkdirSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { extname, join, normalize, resolve } from 'node:path';

const example = process.argv[2];
const [root, pictures] = process.argv.slice(3).map((path) => resolve(path));
const { play, shows } = await import(new URL(`../examples/${example}/Tools/verify.mjs`, import.meta.url));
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

try {
    const page = await browser.newPage({ viewport: { width: 960, height: 540 } });
    page.on('console', (message) => { lines.push(`${message.type()}: ${message.text()}`); });
    page.on('pageerror', (error) => { lines.push(`exception: ${error.message}`); problems.push(error.message); });
    const said = (words) => lines.filter((line) => line.includes(words)).length;
    const until = async (what, test, seconds = 60) => {
        for (let tries = 0; tries < seconds * 10; ++tries) { if (await test()) { return; } await page.waitForTimeout(100); }
        throw new Error(`waited in vain for ${what}`);
    };
    const kept = () => page.evaluate(() => Object.fromEntries(Object.entries(localStorage)));
    const key = async (name) => { await page.keyboard.press(name, { delay: 120 }); await page.waitForTimeout(150); };
    const picture = (name) => page.screenshot({ path: join(pictures, `${name}.png`) });
    // The game says every other picture how far the mouse has gone while it held it: see `reportScreen` in GameHost.cpp.
    // Asked of the game before it starts, by a line put before its own script.
    await page.route('**/index.js', async (route) => {
        const script = await readFile(join(root, 'index.js'), 'utf8');
        await route.fulfill({ contentType: types['.js'], body: `Module.preRun = [].concat(Module.preRun ?? [], () => { ENV.CNA_GAME_SCREEN_STATS = '2'; });\n${script}` });
    });
    const moved = () => {
        const told = lines.findLast((line) => line.includes('held mouse moved'))?.match(/window (\d+)x\d+.*held mouse moved (-?\d+),(-?\d+)/);
        return told ? { window: Number(told[1]), x: Number(told[2]), y: Number(told[3]) } : null;
    };

    await page.goto(`http://127.0.0.1:${server.address().port}/`);
    await until('the menu', () => said("loaded scene 'Menu'") === 1);
    await play({ page, until, said, kept, key, picture, moved, problems });
} catch (error) {
    problems.push(error.message);
} finally {
    await browser.close();
    server.close();
}
if (problems.length > 0) {
    console.error(`${problems.join('\n')}\n--- console\n${lines.join('\n')}`);
    process.exit(1);
}
console.log(`${example} in a browser: ${shows} are right`);
