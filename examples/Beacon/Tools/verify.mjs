// SPDX-License-Identifier: MS-PL
// Called by tools/verify-example.mjs when the menu is there.
export const shows = 'the menu, the island, the mouse that looks about, and walking';

export async function play({ page, until, said, picture, problems }) {
    await page.waitForTimeout(1500);
    await picture('menu');
    // Held for longer than a picture takes: without a graphics card that can be a fifth of a second, and the game asks once a picture.
    await page.keyboard.press('Enter', { delay: 700 });
    await until('the island', () => said("loaded scene 'Island'") === 1, 30);
    await page.waitForTimeout(1500);
    const before = await picture('island');
    // The browser gives the mouse away only for a click.
    await page.mouse.move(480, 270);
    await page.mouse.down();
    await page.mouse.up();
    await until('the pointer to be held', () => page.evaluate(() => document.pointerLockElement !== null), 10);
    await page.mouse.move(700, 270, { steps: 8 });
    await page.waitForTimeout(500);
    const turned = await picture('turned');
    if (before.equals(turned)) { problems.push('the mouse does not turn the picture'); }
    await page.keyboard.down('w');
    await page.waitForTimeout(1500);
    await page.keyboard.up('w');
    const walked = await picture('walked');
    if (turned.equals(walked)) { problems.push('the explorer does not walk'); }
}
