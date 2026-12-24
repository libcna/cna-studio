// SPDX-License-Identifier: MS-PL
// Called by tools/verify-example.mjs when the menu is there.
export const shows = 'the menu, the settings that stay, and a level';

export async function play({ page, until, said, kept, key, picture, problems }) {
    await page.waitForTimeout(1500);
    await picture('menu');
    for (const name of ['ArrowDown', 'Enter', 'ArrowLeft', 'ArrowDown', 'ArrowDown', 'ArrowDown']) { await key(name); }
    await page.keyboard.type('Ada', { delay: 120 });
    await picture('settings');
    for (const name of ['ArrowDown', 'Enter']) { await key(name); }
    const settings = JSON.stringify(await kept());
    if (!settings.includes('Ada') || !settings.includes('volume.Music')) { problems.push(`the browser keeps ${settings}`); }

    await page.reload();
    await until('the menu again', () => said("loaded scene 'Menu'") === 2);
    await page.waitForTimeout(1000);
    for (const name of ['ArrowDown', 'Enter']) { await key(name); }
    await picture('settings-again');
    for (const name of ['ArrowUp', 'ArrowDown', 'ArrowDown', 'ArrowDown', 'ArrowDown', 'Enter', 'ArrowUp', 'ArrowUp', 'Enter']) { await key(name); }
    if (JSON.stringify(await kept()) !== settings) { problems.push(`what was kept changed by itself: ${JSON.stringify(await kept())}`); }
    await until('the level', () => said("loaded scene 'Level1'") === 1, 15);
    await page.waitForTimeout(700);
    const before = await picture('level');
    await page.keyboard.down('ArrowRight');
    await page.waitForTimeout(1500);
    await page.keyboard.up('ArrowRight');
    await page.waitForTimeout(300);
    const after = await picture('walked');
    if (before.equals(after)) { problems.push('the picture of the level does not change'); }
}
