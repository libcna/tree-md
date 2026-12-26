#!/usr/bin/env node
// Tries the page that tools/build_for_browser.sh has made, in Chromium without a window: a note is written, the page is loaded
// again, and the note has to be there; files go in and out, and Claude is asked. Its answers are made here: nothing is sent.
// Pictures of what was seen go into the directory that is named.
//
// usage: node tools/try_in_browser.js <directory of the page> <directory for pictures>
// Where Chromium needs a display for WebGL: xvfb-run -a node tools/try_in_browser.js ...
// Needs Playwright with its Chromium (npm install playwright; npx playwright install chromium).
'use strict';
const fs = require('fs');
const http = require('http');
const path = require('path');
const { chromium } = require('playwright');

const [page, pictures] = process.argv.slice(2);
if (!page || !pictures) {
    console.error('usage: node tools/try_in_browser.js <directory of the page> <directory for pictures>');
    process.exit(2);
}
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };
const server = http.createServer((request, response) => {
    const file = path.join(page, path.basename(new URL(request.url, 'http://localhost').pathname) || 'index.html');
    if (!fs.existsSync(file)) { response.writeHead(404); return response.end(); }
    response.writeHead(200, { 'Content-Type': types[path.extname(file)] || 'application/octet-stream' });
    fs.createReadStream(file).pipe(response);
});
let failed = 0;
const check = (what, holds) => { console.log(`${holds ? 'ok    ' : 'FAILED'} ${what}`); if (!holds) ++failed; };

(async () => {
    await new Promise(done => server.listen(0, '127.0.0.1', done));
    const address = `http://localhost:${server.address().port}/index.html`;
    fs.mkdirSync(pictures, { recursive: true });
    // SwiftShader gives WebGL 2 without a graphics card.
    const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'] });
    const context = await browser.newContext({ viewport: { width: 1280, height: 800 }, acceptDownloads: true, permissions: ['clipboard-read', 'clipboard-write'] });
    const problems = [];
    const open = async () => {
        const tab = await context.newPage();
        tab.on('console', message => { console.log(`  [${message.type()}] ${message.text()}`); });
        tab.on('pageerror', error => { problems.push(String(error)); console.log(`  [error] ${error.stack || error}`); });
        tab.on('dialog', dialog => dialog.accept());
        await tab.goto(address);
        return tab;
    };
    const status = tab => tab.evaluate(() => { const at = document.getElementById('status'); return at.style.display === 'block' ? at.textContent : ''; });
    // The vault is one database; what is stored can be found in its bytes.
    const inVault = (tab, text) => tab.evaluate(text => {
        const file = '/home/web_user/.local/share/tree-md/vault/tree-md.sqlite3';
        try { return new TextDecoder('latin1').decode(Module.FS.readFile(file)).includes(text); } catch (error) { return false; }
    }, text);
    const until = async (what, test, seconds = 60) => {
        for (const end = Date.now() + seconds * 1000; Date.now() < end; await new Promise(done => setTimeout(done, 200)))
            if (await test()) { check(what, true); return true; }
        check(what, false);
        return false;
    };
    // All files of the page are in its memory, so none may stay that nobody needs any more.
    const noCopies = (tab, when) => until(`no copies are left after ${when}`, () => tab.evaluate(() => {
        const count = folder => !Module.FS.analyzePath(folder).exists ? 0 : Module.FS.readdir(folder).filter(name => name !== '.' && name !== '..').length;
        return ['/tmp/upload', '/tmp/download', '/tmp/filedrop'].every(folder => count(folder) === 0);
    }), 10);
    let shots = 0;
    const shot = (tab, name) => tab.screenshot({ path: path.join(pictures, `${++shots}-${name}.png`) });
    const stored = tab => until('it is stored', () => tab.evaluate(() => !keeper.busy));

    const first = await open();
    await until('the vault is made', () => inVault(first, 'SQLite format 3'), 120);
    await first.waitForTimeout(3000);
    await shot(first, 'start');
    check('nothing is wrong', await status(first) === '');
    const size = await first.evaluate(() => [Module.canvas.clientWidth, Module.canvas.clientHeight, Module.canvas.width, Module.canvas.height]);
    check(`the canvas fills the window (${size})`, size[0] === 1280 && size[1] === 800 && size[2] >= 1280 && size[3] >= 800);

    // A new note: its title is asked for in the title field, then the text. Ctrl+N belongs to the browser only in a real window.
    await first.mouse.click(640, 400);
    await first.keyboard.press('Control+n');
    await first.waitForTimeout(1500);
    await shot(first, 'new-note');
    await first.keyboard.type('Written in Chromium', { delay: 20 });
    await first.keyboard.press('Enter');
    await first.waitForTimeout(1000);
    await first.keyboard.type('The text of the page, zebra-4711.', { delay: 20 });
    await first.keyboard.press('Control+s');
    await until('the text is in the vault', () => inVault(first, 'zebra-4711'), 20);
    await first.evaluate(() => navigator.clipboard.writeText(' Pasted-815 from the system.'));
    await first.keyboard.press('Control+v');
    await first.waitForTimeout(500);
    await first.keyboard.press('Control+s');
    await until('the clipboard of the system can be pasted', () => inVault(first, 'Pasted-815'), 20);
    await first.keyboard.press('Control+a');
    await first.keyboard.press('Control+c');
    await until('what is copied is in the clipboard of the system', async () => (await first.evaluate(() => navigator.clipboard.readText())).includes('zebra-4711'), 10);
    await shot(first, 'written');
    await stored(first);

    const second = await open();
    await until('a second tab does not open the vault', async () => (await status(second)).includes('another tab'), 60);
    await second.close();

    await first.setViewportSize({ width: 1000, height: 700 });
    await first.waitForTimeout(1500);
    await shot(first, 'smaller');
    await stored(first);
    await first.close();
    const again = await open();
    await until('the note is there after loading the page again', () => inVault(again, 'zebra-4711'), 120);
    await again.waitForTimeout(4000);
    await shot(again, 'again');
    check('nothing is wrong after it', await status(again) === '');

    // Files.
    await again.mouse.click(400, 400);
    let chooser = again.waitForEvent('filechooser', { timeout: 15000 });
    await again.mouse.click(1230, 438); // Attach…
    await (await chooser).setFiles({ name: 'řeka 1.txt', mimeType: 'text/plain', buffer: Buffer.from('a river') });
    await until('a file is attached', () => again.evaluate(() => {
        const look = folder => Module.FS.readdir(folder).filter(name => name[0] !== '.').some(name => {
            const path = folder + '/' + name;
            return Module.FS.isDir(Module.FS.stat(path).mode) ? look(path) : Module.FS.stat(path).size === 7;
        });
        return look('/home/web_user/.local/share/tree-md/vault');
    }), 15);
    await shot(again, 'attached');
    await noCopies(again, 'attaching a file');
    // Files that are pasted or dropped, as the browser tells of them.
    const attached = text => until(`${text} is attached`, () => again.evaluate(text => {
        const look = folder => Module.FS.readdir(folder).filter(name => name[0] !== '.').some(name => {
            const path = folder + '/' + name;
            return Module.FS.isDir(Module.FS.stat(path).mode) ? look(path) : name.endsWith('.txt') && Module.FS.readFile(path, { encoding: 'utf8' }) === text;
        });
        return look('/home/web_user/.local/share/tree-md/vault');
    }, text), 15);
    const give = (kind, text) => again.evaluate(([kind, text]) => {
        const data = new DataTransfer();
        data.items.add(new File([text], kind + '.txt', { type: 'text/plain' }));
        const at = { bubbles: true, cancelable: true, clientX: 400, clientY: 400 };
        if (kind === 'paste') return void window.dispatchEvent(new ClipboardEvent('paste', { ...at, clipboardData: data }));
        for (const type of ['dragover', 'drop']) Module.canvas.dispatchEvent(new DragEvent(type, { ...at, dataTransfer: data }));
    }, [kind, text]);
    await again.mouse.click(400, 400);
    await again.keyboard.down('Control'); // the page sends the V itself when it has read what is pasted
    await give('paste', 'a pasted file');
    await again.waitForTimeout(500);
    await again.keyboard.up('Control');
    await attached('a pasted file');
    await noCopies(again, 'pasting a file');
    await give('drop', 'a dropped file');
    await attached('a dropped file');
    await noCopies(again, 'dropping a file');
    const saved = async (name, action) => {
        const waits = again.waitForEvent('download', { timeout: 30000 });
        await action();
        const download = await waits.catch(() => null);
        const file = download && await download.path();
        const bytes = file ? fs.readFileSync(file) : Buffer.alloc(0);
        check(`${name}: ${download ? download.suggestedFilename() : 'nothing'}, ${bytes.length} bytes`, bytes.subarray(0, 2).toString() === 'PK' && bytes.includes('zebra-4711'));
        await again.waitForTimeout(1500);
        await shot(again, 'download');
        await again.keyboard.press('Enter'); // the message
        await again.waitForTimeout(500);
        await noCopies(again, 'saving');
        return bytes;
    };
    await saved('the web pages are saved', () => again.keyboard.press('Control+Shift+e'));
    const archive = await saved('the whole vault is saved', async () => {
        await again.mouse.click(29, 14);
        await again.waitForTimeout(600);
        await shot(again, 'menu');
        await again.mouse.click(110, 265);
    });

    // The archive becomes a vault beside the first one. It is not opened: the answer to the question is Escape.
    await again.mouse.click(29, 14);
    await again.waitForTimeout(600);
    chooser = again.waitForEvent('filechooser', { timeout: 15000 });
    await again.mouse.click(110, 289);
    await (await chooser).setFiles({ name: 'backup.zip', mimeType: 'application/zip', buffer: archive });
    await again.waitForTimeout(2000);
    await shot(again, 'restore');
    await again.keyboard.press('Enter');
    await until('the archive is made a vault', () => again.evaluate(() => {
        const vaults = '/home/web_user/.local/share/tree-md';
        return Module.FS.readdir(vaults).filter(name => Module.FS.analyzePath(`${vaults}/${name}/tree-md.sqlite3`).exists).length === 2;
    }), 20);
    await again.waitForTimeout(1500);
    await shot(again, 'restored');
    await again.keyboard.press('Escape');
    await again.waitForTimeout(500);
    await noCopies(again, 'restoring');

    // Claude, with a key that is none. The first answer looks something up, so that the second request has to have it.
    await again.evaluate(() => {
        const file = '/home/web_user/.config/tree-md/config';
        Module.FS.writeFile(file, Module.FS.readFile(file, { encoding: 'utf8' }) + '\nai.key=sk-ant-none\n');
    });
    await stored(again);
    await again.close();
    const requests = [];
    const stream = events => events.map(event => `event: ${event.type}\ndata: ${JSON.stringify(event)}\n\n`).join('');
    const answer = (block, delta, reason) => stream([
        { type: 'message_start', message: { id: 'm', type: 'message', role: 'assistant', model: 'claude-opus-5-6', content: [], usage: { input_tokens: 10, output_tokens: 1 } } },
        { type: 'content_block_start', index: 0, content_block: block },
        { type: 'content_block_delta', index: 0, delta },
        { type: 'content_block_stop', index: 0 },
        { type: 'message_delta', delta: { stop_reason: reason }, usage: { output_tokens: 5 } },
        { type: 'message_stop' }]);
    await context.route('https://api.anthropic.com/**', route => {
        requests.push({ headers: route.request().headers(), body: JSON.parse(route.request().postData()) });
        route.fulfill({
            status: 200, headers: { 'access-control-allow-origin': '*', 'content-type': 'text/event-stream' },
            body: requests.length === 1 ? answer({ type: 'tool_use', id: 't1', name: 'find_notes', input: {} }, { type: 'input_json_delta', partial_json: '{"query":"zebra"}' }, 'tool_use')
                                        : answer({ type: 'text', text: '' }, { type: 'text_delta', text: 'It is about a zebra.' }, 'end_turn')
        });
    });
    const asking = await open();
    await until('the page is there with a key', () => inVault(asking, 'zebra-4711'), 60);
    await asking.waitForTimeout(4000);
    await asking.mouse.click(400, 400);
    await asking.keyboard.press('F12');
    await asking.waitForTimeout(1500);
    await asking.keyboard.type('What about animals?', { delay: 20 });
    await asking.keyboard.press('Enter');
    await until('Claude is asked twice', () => requests.length === 2, 20);
    check('the browser is allowed to ask', requests.length > 0 && requests[0].headers['anthropic-dangerous-direct-browser-access'] === 'true' && requests[0].headers['x-api-key'] === 'sk-ant-none');
    check('what was looked up is in the second request', requests.length > 1 && JSON.stringify(requests[1].body.messages).includes('Written in Chromium'));
    await asking.waitForTimeout(1500);
    await shot(asking, 'claude');
    await asking.keyboard.press('Escape');
    await asking.waitForTimeout(1000);
    await asking.keyboard.press('Control+q');
    await until('the page says that the program has ended', async () => (await status(asking)).includes('Reload the page'), 20);
    await stored(asking);
    check(`the page had no errors (${problems.length})`, problems.length === 0);
    await browser.close();
    server.close();
    console.log(failed === 0 ? 'all is well' : `${failed} failed`);
    process.exit(failed === 0 ? 0 : 1);
})().catch(error => { console.error(error); process.exit(1); });
