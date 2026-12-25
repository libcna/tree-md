// Goes through tree-md-web in a real browser, against a Tree MD that runs without a window on a vault of its own.
//
//   node --experimental-websocket tools/test_web.mjs [directory for pictures]
//
// CHROME names the browser, else a Chromium of Playwright or an installed Chrome is taken. TREEMD is the program, else
// build/tree-md, and TREEMD_TESTS its tests, else build/treemd_tests. Needs sqlite3. Nothing of the user is touched: the vault, the configuration and the profile are in a new directory.
import {spawn, execFileSync} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, readdirSync, rmSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:net';
import {homedir, tmpdir} from 'node:os';
import {dirname, join, resolve} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..'), pictures = process.argv[2] && resolve(process.argv[2]);
const program = process.env.TREEMD || join(root, 'build/tree-md'), own = mkdtempSync(join(tmpdir(), 'tree-md-web-'));
const playwright = join(homedir(), '.cache/ms-playwright');
const chrome = process.env.CHROME || [...(existsSync(playwright) ? readdirSync(playwright) : []).filter(name => name.startsWith('chromium-')).map(name => join(playwright, name, 'chrome-linux64/chrome')), '/usr/bin/chromium', '/usr/bin/google-chrome'].find(existsSync);
const environment = {...process.env, HOME: own, XDG_CONFIG_HOME: join(own, 'config'), XDG_DATA_HOME: join(own, 'data'), XDG_CACHE_HOME: join(own, 'cache')};
const started = [];
const wait = milliseconds => new Promise(done => setTimeout(done, milliseconds));
const freePort = () => new Promise(done => { const server = createServer().listen(0, '127.0.0.1', () => { const {port} = server.address(); server.close(() => done(port)); }); });
let failed = 0, passed = 0;
function check(name, found, expected = true) {
    const isGood = JSON.stringify(found) === JSON.stringify(expected);
    if (isGood) ++passed; else { ++failed; console.log(`FAILED  ${name}\n        found    ${JSON.stringify(found)}\n        expected ${JSON.stringify(expected)}`); }
}

// --- the server ------------------------------------------------------------------------------------------------------

const vault = join(own, 'Garden vault'), port = await freePort();
mkdirSync(join(own, 'config'), {recursive: true});
mkdirSync(vault);
// --serve makes no vault by itself, and upgrades none: the tests can write one of this version.
execFileSync(process.env.TREEMD_TESTS || join(root, 'build/treemd_tests'), ['--gtest_also_run_disabled_tests', '--gtest_filter=*DISABLED_WriteOne'], {env: {...environment, TREEMD_NEW_VAULT: join(vault, 'tree-md.sqlite3')}, stdio: 'ignore'});
execFileSync('sqlite3', [join(vault, 'tree-md.sqlite3'), 'pragma foreign_keys = on; delete from tree; delete from tag; delete from setting;']);
const tokenOf = (...rights) => /treemd_\S+/.exec(execFileSync(program, ['--new-token', 'web', ...rights], {env: environment}).toString())[0];
const token = tokenOf('write'), reader = tokenOf();
started.push(spawn(program, ['--serve', vault, String(port)], {env: environment, stdio: 'ignore'}));
async function api(method, path, body, headers = {}) {
    const response = await fetch(`http://127.0.0.1:${port}/api/v1${path}`, {method, headers: {Authorization: 'Bearer ' + token, ...headers}, body: body && JSON.stringify(body)});
    if (!response.ok) throw new Error(`${method} ${path}: ${response.status} ${await response.text()}`);
    return response.status === 204 ? null : response.json();
}
for (let i = 0; i < 100; ++i) try { await api('GET', '/'); break; } catch { await wait(50); }

// --- its notes -------------------------------------------------------------------------------------------------------

const TOMATOES = `# Tomatoes

They want **sun, warmth and dry leaves**. Sow indoors in March, plant out *after the last frost* 🍅

## Varieties

| Variety | Height | Days to harvest |
|:---|---:|---:|
| Black Cherry | 180 cm | 65 |
| San Marzano | 150 cm | 80 |
| Tigerella | 160 cm | 70 |

## Good neighbours

[[Basil]] and [[Garlic]] grow well beside them, [[Potatoes]] do not: both catch [[Late blight]].

> Water the soil, never the leaves.

## This year

- [x] order the seeds
- [ ] mix the soil with [[Compost]]
- [ ] put up the strings
`;
const tree = await api('POST', '/trees', {name: 'Garden'});
const add = (title, content = '', parent = null, more = {}) => api('POST', `/trees/${tree.id}/notes`, {title, content, parent, ...more}).then(note => note.id);
const beds = await add('Beds'), tomatoes = await add('Tomatoes', TOMATOES, beds, {tags: ['greenhouse', 'vegetable'], properties: {sow: 'March', bed: 'north'}, favorite: true});
const basil = await add('Basil', 'Loves [[Tomatoes]].', beds, {tags: ['herb']});
for (const name of ['Beans', 'Garlic', 'Potatoes']) await add(name, `Grows near [[Tomatoes]].`, beds);
const soil = await add('Soil'), compost = await add('Compost', '```cpp\nint heap = 1; // warm\n```\n', soil);
await add('Mulch', '', soil);
const trouble = await add('Trouble', '', null, {properties: {icon: '🐛', color: 'orange'}});
await add('Late blight', '', trouble);
await add('Tools', '[[Seed drill]]');
const day = by => { const date = new Date(Date.now() + by * 86400000); return `${date.getFullYear()}-${String(date.getMonth() + 1).padStart(2, '0')}-${String(date.getDate()).padStart(2, '0')}`; };
await api('POST', '/tasks', {title: 'Order seeds of San Marzano', note: tomatoes, deadline: day(3), group: 'spring'});
await api('POST', '/tasks', {title: 'Sharpen the hoe', tree: tree.id, deadline: day(-2)});
await api('POST', '/tasks', {title: 'Water the seedlings', tree: tree.id, deadline: day(0), repeat_days: 7});

// --- the browser -----------------------------------------------------------------------------------------------------

const debugging = await freePort();
const browser = spawn(chrome, ['--headless=new', `--remote-debugging-port=${debugging}`, '--user-data-dir=' + join(own, 'profile'), '--no-first-run', '--no-default-browser-check', '--hide-scrollbars=false', '--force-color-profile=srgb', 'about:blank'], {env: environment, stdio: 'ignore'});
started.push(browser);
let pages;
for (let i = 0; i < 200 && !pages; ++i) try { pages = await (await fetch(`http://127.0.0.1:${debugging}/json`)).json(); } catch { await wait(50); }
const socket = new WebSocket(pages.find(page => page.type === 'page').webSocketDebuggerUrl);
await new Promise(done => { socket.onopen = done; });
let last = 0;
const waiting = new Map(), problems = [];
socket.onmessage = ({data}) => {
    const message = JSON.parse(data);
    if (message.id) { waiting.get(message.id)(message); waiting.delete(message.id); }
    else if (message.method === 'Runtime.exceptionThrown') problems.push(message.params.exceptionDetails.exception?.description || message.params.exceptionDetails.text);
    else if (message.method === 'Runtime.consoleAPICalled' && message.params.type === 'error') problems.push(message.params.args.map(each => each.description || each.value).join(' '));
    else if (message.method === 'Log.entryAdded' && message.params.entry.source === 'security') problems.push(message.params.entry.text);
};
const call = (method, params = {}) => new Promise((done, fail) => { const id = ++last; setTimeout(() => fail(new Error(`${method}: no answer\n in ${params.expression || ''}`)), 15000).unref(); waiting.set(id, answer => answer.error ? fail(new Error(method + ': ' + answer.error.message)) : done(answer.result)); socket.send(JSON.stringify({id, method, params})); });
async function run(code) {
    const {result, exceptionDetails} = await call('Runtime.evaluate', {expression: `(async () => { ${code.includes('return') ? code : 'return ' + code} })()`, awaitPromise: true, returnByValue: true, userGesture: true});
    if (exceptionDetails) throw new Error((exceptionDetails.exception?.description || exceptionDetails.text) + '\n in ' + code);
    return result.value;
}
/** Waits until something is so. */
async function until(name, code, longest = 4000) {
    for (const end = Date.now() + longest; Date.now() < end; await wait(40)) if (await run(code).catch(() => false)) return check(name, true); // a page that is being loaded knows nothing yet
    check(name, false);
}
async function size(width, height, isPhone, scale = 1) { await call('Emulation.setDeviceMetricsOverride', {width, height, deviceScaleFactor: scale, mobile: isPhone}); await call('Emulation.setTouchEmulationEnabled', {enabled: isPhone}); }
async function picture(name) { if (pictures) { await wait(250); writeFileSync(join(pictures, name + '.png'), Buffer.from((await call('Page.captureScreenshot', {format: 'png'})).data, 'base64')); } }
async function clickAt(x, y, options = {}) { for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await call('Input.dispatchMouseEvent', {type, x, y, button: type === 'mouseMoved' ? 'none' : options.button || 'left', clickCount: 1, modifiers: options.modifiers || 0}); }
/** Clicks what a selector and, if given, its text mean. */
async function click(selector, text, options) {
    const find = `const all = [...document.querySelectorAll(${JSON.stringify(selector)})].filter(each => each.checkVisibility()${text === undefined ? '' : ` && each.textContent.trim() === ${JSON.stringify(text)}`}); const it = all[${selector.startsWith('.dialog') ? 'all.length - 1' : 0}]; if (!it) return null; it.scrollIntoView({block: 'nearest'}); const box = it.getBoundingClientRect(); return [box.x + box.width / 2, box.y + box.height / 2];`;
    let place = null;
    for (let i = 0; i < 60 && !place; ++i) { place = await run(find); if (!place) await wait(50); }
    if (!place) { check(`there is ${selector} ${text ?? ''}`, false); return; }
    await clickAt(...place, options);
    await wait(60);
}
const type = text => call('Input.insertText', {text});
async function key(name, {ctrl, shift, alt} = {}) {
    const code = name.length === 1 ? (/\d/.test(name) ? 'Digit' + name : 'Key' + name.toUpperCase()) : name, virtual = {Enter: 13, Tab: 9, Escape: 27, Backspace: 8, ArrowDown: 40, ArrowUp: 38, ArrowLeft: 37, ArrowRight: 39, F8: 119, Delete: 46, End: 35, Home: 36}[name] || name.toUpperCase().charCodeAt(0);
    const event = {key: name, code, windowsVirtualKeyCode: virtual, modifiers: (alt ? 1 : 0) + (ctrl ? 2 : 0) + (shift ? 8 : 0)};
    await call('Input.dispatchKeyEvent', {type: 'keyDown', ...event, ...(name === 'Enter' ? {text: '\r'} : {})});
    await call('Input.dispatchKeyEvent', {type: 'keyUp', ...event});
    await wait(40);
}
const text = id => api('GET', '/notes/' + id).then(note => note.content);
async function eventually(name, find, expected) {
    let found;
    for (const end = Date.now() + 4000; Date.now() < end; await wait(60)) if (JSON.stringify(found = await find()) === JSON.stringify(expected)) break;
    check(name, found, expected);
}
const PAGE = `TM.app.current()`;

async function signIn(secret) {
    await until('the page asks for the token', `!!document.querySelector('.sign-in')`);
    await run(`const [host, port, token] = document.querySelectorAll('.sign-in .field'); host.value = '127.0.0.1'; port.value = '${port}'; token.value = '${secret}'; document.querySelector('.sign-in .first').click(); return true`);
}

// --- the tests -------------------------------------------------------------------------------------------------------

try {
    await call('Runtime.enable');
    await call('Page.enable');
    await call('Log.enable');
    await size(1280, 800, false);
    await call('Page.navigate', {url: pathToFileURL(join(root, 'tree-md-web/index.html')).href});
    await signIn('treemd_wrong');
    await until('a wrong token is refused', `/token/.test(document.querySelector('.sign-in .error').textContent)`);
    await picture('sign-in');
    await signIn(token);
    await until('the tree is shown', `document.querySelectorAll('.tree-row').length >= 4`);
    check('all of the first level is there', await run(`[...document.querySelectorAll('.tree-row .name')].map(each => each.textContent)`), ['Beds', 'Soil', 'Trouble', 'Tools']);

    // The tree and a note.
    await click('.tree-row .closed');
    await until('it opens', `[...document.querySelectorAll('.tree-row .name')].some(each => each.textContent === '★ Tomatoes')`);
    await click('.tree-row .name', '★ Tomatoes');
    await until('the note is shown', `${PAGE} && ${PAGE}.title.value === 'Tomatoes' && document.querySelectorAll('.md-view h2').length === 3`);
    check('the table', await run(`[...document.querySelectorAll('.md-view tr')].length`), 4);
    check('the path', await run(`document.querySelector('.breadcrumbs').textContent`), 'Garden›Beds›Tomatoes');
    check('linked from', await run(`[...document.querySelectorAll('.details .link-button.block')].map(each => each.textContent).sort()`), ['Basil', 'Beans', 'Garlic', 'Potatoes']);
    check('one is overdue', await run(`document.querySelector('.overdue-badge').textContent`), '1 task overdue');
    await run(`TM.app.expanded = new Set(TM.app.notes.map(note => note.id)); TM.app.shell.refresh(); return true`);
    await picture('main');
    await key('F8');
    await picture('dark');
    await key('F8');

    // A box is ticked in the preview.
    await click('.md-view li.task:nth-child(2) > input');
    await eventually('a tick is stored', async () => (await text(tomatoes)).includes('- [x] mix the soil'), true);

    // Writing, and what the browser can undo.
    await run(`const {editor} = ${PAGE}; editor.focus(); editor.setSelectionRange(editor.value.length, editor.value.length); return true`);
    await type('- [ ] tie them');
    await key('Enter');
    await type('last');
    await eventually('typed text is stored', async () => (await text(tomatoes)).endsWith('- [ ] tie them\n- [ ] last'), true);
    await key('Enter');
    await key('Enter');
    check('an empty item ends the list', await run(`${PAGE}.editor.value.endsWith('- [ ] last\\n')`));
    await type('word');
    await key('ArrowLeft', {ctrl: true, shift: true});
    await key('b', {ctrl: true});
    check('bold', await run(`${PAGE}.editor.value.endsWith('**word**')`));
    await key('b', {ctrl: true});
    check('and not any more', await run(`${PAGE}.editor.value.endsWith('\\nword')`));
    await key('b', {ctrl: true});
    await key('z', {ctrl: true});
    check('undo', await run(`${PAGE}.editor.value.endsWith('\\nword')`));
    await key('2', {ctrl: true});
    check('heading', await run(`${PAGE}.editor.value.endsWith('\\n## word')`));
    await key('0', {ctrl: true});

    // A link is suggested.
    await key('End');
    await type(' [[Bas');
    await until('notes are suggested', `[...document.querySelectorAll('.completion-row')].some(each => each.textContent.startsWith('Basil'))`);
    await key('Enter');
    if (process.env.SHOW) console.log(JSON.stringify(await run(`${PAGE}.editor.value.slice(-60)`)));
    check('and written', await run(`${PAGE}.editor.value.includes('word [[Basil]]') || ${PAGE}.editor.value.includes('word [[${basil}|Basil]]')`));
    await eventually('stored', async () => (await text(tomatoes)).includes('Basil]]\n') || (await text(tomatoes)).endsWith('Basil]]'), true);

    // A table: the next cell, a row below.
    await run(`const {editor} = ${PAGE}; editor.focus(); const at = editor.value.indexOf('Black Cherry'); editor.setSelectionRange(at, at); return true`);
    await key('Tab');
    check('the next cell is chosen', await run(`const {editor} = ${PAGE}; return editor.value.slice(editor.selectionStart, editor.selectionEnd)`), '180 cm');
    check('the columns are below each other', await run(`${PAGE}.editor.value.includes('| Variety      | Height | Days to harvest |\\n|:-------------|-------:|----------------:|\\n| Black Cherry | 180 cm |              65 |')`));
    await key('Enter', {ctrl: true});
    check('a row below', await run(`${PAGE}.editor.value.split('\\n').filter(line => line.startsWith('|')).length`), 6);
    await key('z', {ctrl: true});
    await run(`${PAGE}.save()`);

    // Another program changes the note: it is seen at once, and typed text is not lost.
    await api('POST', `/notes/${tomatoes}/append`, {text: 'From elsewhere.'});
    await until('a change of another program is shown', `${PAGE}.editor.value.endsWith('From elsewhere.')`);
    await run(`const {editor} = ${PAGE}; editor.focus(); editor.setSelectionRange(0, 0); return true`);
    await run(`${PAGE}.saveSoon.cancel(); TM.app.about.paused = clearInterval(TM.app.polling); return true`);
    await type('Mine. ');
    await api('PATCH', '/notes/' + tomatoes, {content: 'Theirs'}, {'If-Match': '*'});
    await until('the user is asked which text stays', `document.querySelector('.dialog-header')?.textContent.includes('changed elsewhere')`);
    await picture('conflict');
    await click('.dialog .button', 'Mine');
    await eventually('it is the own one', async () => (await text(tomatoes)).startsWith('Mine. # Tomatoes'), true);
    await run(`TM.app.polling = setInterval(() => TM.app.poll(), 500); return true`);
    await api('PATCH', '/notes/' + tomatoes, {content: TOMATOES}, {'If-Match': '*'});
    await until('and the other again', `${PAGE}.editor.value.startsWith('# Tomatoes')`);

    // Two write in one note, each in another part of it: nothing of either is lost.
    const shared = await add('Shared', 'before'), neighbour = await add('Neighbour', 'quiet');
    const now = async () => { const {title, content} = await api('GET', '/notes/' + shared); return [title, content]; };
    const open = async id => { await run(`await TM.app.refresh(); await TM.app.openNote('${id}'); return true`); await until('it is shown', `${PAGE}.noteId === '${id}'`); };
    const quiet = () => run(`clearInterval(TM.app.polling); ${PAGE}.saveSoon.cancel(); return true`), loud = () => run(`TM.app.polling = setInterval(() => TM.app.poll(), 500); return true`);
    const writes = (part, text) => run(`const field = ${PAGE}.${part}; field.focus(); field.value = ${JSON.stringify(text)}; ${PAGE}.edited(); ${PAGE}.saveSoon.cancel(); return true`);
    const theirs = change => api('PATCH', '/notes/' + shared, change, {'If-Match': '*'});
    await open(shared);
    await quiet();
    await theirs({content: 'their new text'});
    await writes('title', 'Renamed here');
    check('a title is stored', await run(`${PAGE}.save()`));
    check('the text that was written elsewhere comes with it', await run(`[${PAGE}.editor.value, ${PAGE}.isDirty()]`), ['their new text', false]);
    await wait(1100);
    check('and stays', await now(), ['Renamed here', 'their new text']);

    // The same, and the text is typed while the title is on its way: that is for the user to say.
    await theirs({content: 'their second text'});
    await writes('title', 'Renamed twice');
    await run(`const saving = ${PAGE}.saveOnce(); ${PAGE}.editor.value = 'typed meanwhile'; await saving; ${PAGE}.saveSoon.cancel(); return true`);
    check('what is typed while something is stored stays', await run(`${PAGE}.editor.value`), 'typed meanwhile');
    check('and nothing is written over', await now(), ['Renamed twice', 'their second text']);
    await run(`window.kept = ${PAGE}.save(); return true`);
    await until('the user is asked', `document.querySelector('.dialog-header')?.textContent.includes('changed elsewhere')`);
    await click('.dialog .button', 'The other one');
    check('the other text is taken', await run(`[await window.kept, ${PAGE}.editor.value]`), [true, 'their second text']);

    // Closing the question answers nothing, so the note stays with what is written in it.
    await theirs({content: 'their third text'});
    await writes('editor', 'my draft');
    for (const [name, way] of [['another note', `TM.app.openNote('${neighbour}')`], ['the note before', `TM.app.history(-1)`]]) {
        await run(`window.left = ${way}; return true`);
        await until('asked before ' + name, `document.querySelector('.dialog-header')?.textContent.includes('changed elsewhere')`);
        await key('Escape');
        await run(`await window.left; return true`);
        check('the draft is not left for ' + name, await run(`[${PAGE}.noteId === '${shared}', ${PAGE}.editor.value, !document.querySelector('.dialog')]`), [true, 'my draft', true]);
    }
    check('nor is the other text written over', (await now())[1], 'their third text');
    await run(`window.kept = ${PAGE}.save(); return true`);
    await click('.dialog .button', 'Mine');
    await eventually('until it is said that it counts', now, ['Renamed twice', 'my draft']);
    check('the other text is in the history', (await api('GET', `/notes/${shared}/versions`)).versions.length > 0);

    // The server does not answer for a while.
    await writes('editor', 'written without a server');
    await run(`const {patch} = TM.api; TM.api.patch = async () => { TM.api.patch = patch; throw new TM.ApiError(0, 'away', 'Tree MD does not answer.'); }; return true`);
    check('it is not stored', await run(`${PAGE}.save()`), false);
    check('and that is said', await run(`document.querySelector('.message-text').textContent.startsWith('Not saved yet')`));
    await wait(5000);
    await eventually('but a little later', async () => (await now())[1], 'written without a server');
    await until('that is said, too', `document.querySelector('.message-text').textContent === 'Saved now.'`);

    // The note goes away while something is written in it.
    await loud();
    await writes('editor', 'still being written');
    await api('DELETE', '/notes/' + shared);
    await until('that is said, and the tab stays', `${PAGE}.noteId === '${shared}' && !${PAGE}.lostBar.hidden && ${PAGE}.lostBar.textContent.includes('moved to the trash')`);
    await picture('lost');
    await run(`await TM.app.openNote('${neighbour}'); return true`);
    check('it is not left', await run(`${PAGE}.editor.value`), 'still being written');
    await click('.lost .button', 'Restore the note');
    await eventually('it is back with the text', now, ['Renamed twice', 'still being written']);
    await until('nothing is said any more', `${PAGE}.lostBar.hidden && !${PAGE}.isDirty()`);
    await quiet();
    const pretend = change => run(`const {get} = TM.api; window.restoreGet = () => { TM.api.get = get; }; TM.api.get = async function (path, query) { const answer = await get.call(this, path, query); if (path === '/notes/${shared}') { ${change} } return answer; }; return true`);
    await pretend(`answer.protected = true;`);
    await writes('editor', 'too late');
    await run(`await ${PAGE}.refresh(); return true`);
    check('a protected note says so, too', await run(`[${PAGE}.lostBar.textContent.includes('protected elsewhere'), ${PAGE}.editor.value]`), [true, 'too late']);
    await run(`window.restoreGet(); return true`);
    await click('.lost .button', 'Drop what I wrote');
    await until('and the text of the note is shown', `${PAGE}.editor.value === 'still being written' && ${PAGE}.lostBar.hidden`);
    await pretend(`throw new TM.ApiError(404, 'not_found', 'There is no such note.');`);
    await writes('editor', 'saved from nothing');
    await run(`await ${PAGE}.refresh(); return true`);
    await run(`window.restoreGet(); return true`);
    await click('.lost .button', 'Make a new note of it');
    await until('another note has the text', `${PAGE}.noteId !== '${shared}' && ${PAGE}.title.value === 'Renamed twice' && !${PAGE}.isDirty()`);
    check('in the vault, too', await text(await run(`${PAGE}.noteId`)), 'saved from nothing');

    // A note gets a wanted name, which shall stay in the list.
    const wishes = async () => (await api('GET', `/trees/${tree.id}/wanted`)).wanted.filter(each => each.title === 'Wished').map(each => each.by_link);
    await api('PATCH', '/notes/' + neighbour, {content: '[[Wished]]'}, {'If-Match': '*'});
    check('a link wants it', await wishes(), [true]);
    await writes('title', 'Wished');
    await run(`window.kept = ${PAGE}.save(); return true`);
    await until('that is asked', `document.querySelector('.dialog-header')?.textContent.includes('was a wanted note')`);
    await click('.dialog .button', 'Keep it there');
    await run(`await window.kept; return true`);
    await api('PATCH', '/notes/' + neighbour, {content: ''}, {'If-Match': '*'});
    check('it stays without a link', await wishes(), [false]);
    const [{id: wish}] = (await api('GET', `/trees/${tree.id}/wanted`)).wanted.filter(each => each.title === 'Wished');
    await api('DELETE', '/wanted/' + wish);
    for (const id of [await run(`${PAGE}.noteId`), shared, neighbour]) await api('DELETE', '/notes/' + id);
    await loud();
    await until('their tabs are closed', `!TM.app.pages().some(page => ['Wished', 'Neighbour'].includes(page.note.title))`);
    await run(`await TM.app.openNote('${tomatoes}'); return true`);

    // The server takes its time, and the user goes on: every answer belongs to the note that it was asked for.
    const slow = await add('Slow'), next = await add('Next'), full = id => api('GET', '/notes/' + id);
    const hold = (name, part) => run(`const real = TM.api.${name}; window.letGo = null; TM.api.${name} = async function (...values) { const answer = await real.apply(this, values); if (!window.letGo && JSON.stringify(values).includes('${part}')) { TM.api.${name} = real; await new Promise(go => { window.letGo = go; }); } return answer; }; return true`);
    const held = () => until('the server has it', `!!window.letGo`), letGo = () => run(`window.letGo(); return true`);
    const into = (selector, text) => run(`const field = ${PAGE}.details.querySelector(${JSON.stringify(selector)}); field.focus(); field.select(); return true`).then(() => type(text));
    await open(slow);
    await hold('patch', slow);
    await into('[placeholder="Add another name"]', 'slow one');
    await key('Enter');
    await held();
    await run(`TM.app.openNote('${next}'); return true`);
    await until('the next note is there', `${PAGE}.noteId === '${next}'`);
    await run(`${PAGE}.editor.focus(); return true`);
    await type('text of the next');
    await letGo();
    await eventually('a late answer leaves the text where it was written', async () => [(await full(slow)).content, (await full(next)).content], ['', 'text of the next']);
    await wait(1100);
    check('and the page, too', await run(`[${PAGE}.noteId === '${next}', ${PAGE}.title.value, ${PAGE}.editor.value]`), [true, 'Next', 'text of the next']);
    check('the alias is where it belongs', [(await full(slow)).aliases, (await full(next)).aliases], [['slow one'], []]);

    // The same if somebody else has changed the note, so that the change has to be made anew.
    await open(slow);
    await quiet();
    await api('PATCH', '/notes/' + slow, {properties: {by: 'them'}}, {'If-Match': '*'});
    await hold('get', '/notes/' + slow);
    await into('[placeholder="Add another name"]', 'slower one');
    await key('Enter');
    await held();
    await run(`TM.app.openNote('${next}'); return true`);
    await until('the next note is there again', `${PAGE}.noteId === '${next}'`);
    await letGo();
    await eventually('made anew', async () => { const note = await full(slow); return [note.aliases, note.properties, (await full(next)).aliases]; }, [['slow one', 'slower one'], {by: 'them'}, []]);
    await loud();

    // A tab is closed, and the last words are typed while the first are stored.
    await open(slow);
    await run(`${PAGE}.setMode('split'); ${PAGE}.editor.focus(); return true`);
    await type('first');
    await hold('patch', slow);
    await key('w', {alt: true});
    await held();
    await type(' second');
    await letGo();
    await until('the tab is closed', `!TM.app.pages().some(page => page.noteId === '${slow}')`);
    check('with all that was written', (await full(slow)).content, 'first second');
    await open(slow);
    await run(`${PAGE}.editor.focus(); ${PAGE}.editor.setSelectionRange(99, 99); return true`);
    await type(' third');
    await hold('patch', slow);
    await run(`TM.app.openNote('${next}'); return true`);
    await held();
    await type(' fourth');
    await letGo();
    await until('another note is shown', `${PAGE}.noteId === '${next}'`);
    check('the same when another note is opened', [(await full(slow)).content, (await full(next)).content], ['first second third fourth', 'text of the next']);

    // A tab that shows another note by then is not the one that was to be closed.
    await open(slow);
    await run(`${PAGE}.editor.focus(); return true`);
    await type('0 ');
    await hold('patch', slow);
    await run(`const page = ${PAGE}; window.kept = Promise.all([TM.app.openNote('${next}'), TM.app.openNote('${soil}')]); return true`);
    await held();
    await letGo();
    await run(`await window.kept; return true`);
    check('the last note that was asked for is shown', await run(`${PAGE}.noteId`), soil);

    // A file, and text of a web page.
    await open(slow);
    await hold('raw', '/attachments');
    await run(`window.kept = ${PAGE}.attach([new File(['x'], 'late.txt')], true); return true`);
    await held();
    await run(`await TM.app.openNote('${next}'); return true`);
    await letGo();
    await run(`await window.kept; return true`);
    check('a file is attached to the note it was meant for', [(await full(slow)).attachments.length, (await full(next)).attachments.length, await run(`${PAGE}.editor.value`)], [1, 0, 'text of the next']);
    check('and that is said', await run(`document.querySelector('.message-text').textContent.startsWith("late.txt: attached to 'Slow', but not written")`));
    await open(slow);
    await hold('post', 'html":');
    await run(`const data = new DataTransfer(); data.setData('text/html', '<b>bold</b>'); data.setData('text/plain', 'bold'); window.kept = ${PAGE}.paste({clipboardData: data, preventDefault() {}}); return true`);
    await held();
    await run(`TM.app.openNote('${next}'); return true`);
    await until('gone on', `${PAGE}.noteId === '${next}'`);
    await letGo();
    await run(`await window.kept; return true`);
    check('nothing is pasted into another note', await run(`${PAGE}.editor.value`), 'text of the next');

    // What is typed in the details stays there, and belongs to its note.
    await open(slow);
    await into('[placeholder="Add a tag"]', 'unfin');
    await into('[placeholder="Key"][data-draft]', 'auth');
    await run(`${PAGE}.editor.focus(); return true`);
    await api('POST', `/notes/${slow}/append`, {text: 'More.'});
    await until('a change from elsewhere', `${PAGE}.editor.value.endsWith('More.')`);
    check('what is typed there stays', await run(`['tag', 'key', 'alias'].map(name => ${PAGE}.details.querySelector('[data-draft=' + name + ']').value)`), ['unfin', 'auth', '']);
    await into('[placeholder="Add a tag"]', 'finished');
    await run(`await TM.app.openNote('${next}'); return true`);
    check('another note has its own details', await run(`[${PAGE}.details.querySelector('[data-draft=tag]').value, ${PAGE}.details.querySelector('.uuid').textContent]`), ['', next]);
    await into('[placeholder="Key"][data-draft]', 'by');
    await into('[placeholder="Value"][data-draft]', 'me');
    await key('Enter');
    await eventually('a property', async () => (await full(next)).properties, {by: 'me'});
    await until('it is shown', `!!${PAGE}.details.querySelector('[data-key=by]')`);
    await into('[data-key=by]', 'writer');
    await key('Tab');
    await type('you');
    await run(`TM.app.openNote('${slow}'); return true`);
    await eventually('its name and its value are changed one after the other', async () => (await full(next)).properties, {writer: 'you'});
    check('not those of the note that is shown then', (await full(slow)).properties, {by: 'them'});

    // Nothing is lost if the server does not take it.
    await until('the other note is shown', `${PAGE}.noteId === '${slow}'`);
    await run(`const {patch} = TM.api; TM.api.patch = async () => { TM.api.patch = patch; throw new TM.ApiError(0, 'away', 'Tree MD does not answer.'); }; return true`);
    await into('[placeholder="Add a tag"]', 'kept');
    await key('Enter');
    const bar = `TM.changes.element.textContent`;
    await until('it is said that the tag is not stored', `${bar}.includes("the tag 'kept'") && !TM.changes.element.hidden`);
    await wait(5000);
    await eventually('a little later it is', async () => (await full(slow)).tags, ['kept']);
    await until('and nothing is said any more', `TM.changes.element.hidden && !TM.app.isUnsaved()`);

    // The server refuses a property while the next one is typed: the two are not mixed.
    const refuse = () => run(`const {patch} = TM.api; window.letGo = null; TM.api.patch = async () => { await new Promise(go => { window.letGo = go; }); TM.api.patch = patch; throw new TM.ApiError(503, 'busy', 'Tree MD is busy.'); }; return true`);
    await into('[placeholder="Key"][data-draft]', 'city');
    await into('[placeholder="Value"][data-draft]', 'Prague');
    await refuse();
    await key('Enter');
    await held();
    await into('[placeholder="Key"][data-draft]', 'country');
    await letGo();
    await until('the first one is not stored', `${bar}.includes("the property 'city' = 'Prague'")`);
    check('the next one is as it was typed', await run(`['key', 'value'].map(name => ${PAGE}.details.querySelector('[data-draft=' + name + ']').value)`), ['country', '']);
    await picture('not-saved');
    await into('[placeholder="Value"][data-draft]', 'Bohemia');
    await key('Enter');
    await click('.lost .button', 'Try again');
    await eventually('both are stored as they were meant', async () => Object.fromEntries(Object.entries((await full(slow)).properties).sort()), {by: 'them', city: 'Prague', country: 'Bohemia'});

    // A name that another property has.
    const properties = async () => Object.fromEntries(Object.entries((await full(slow)).properties).sort()), put = values => api('PATCH', '/notes/' + slow, {properties: values}, {'If-Match': '*'});
    const value = '.property input:nth-child(2)[data-key=color]', shows = key => until(key + ' is shown', `!!${PAGE}.details.querySelector('[data-key=${key}]') && TM.changes.list.length === 0`);
    await run(`${PAGE}.editor.focus(); return true`);
    await put({author: 'Eve', color: 'red'});
    await shows('author');
    await into('[data-key=author]', 'color');
    await key('Enter');
    await wait(300);
    check('is not taken', [await properties(), await run(`${PAGE}.details.querySelector('[data-key=author]').value`)], [{author: 'Eve', color: 'red'}, 'author']);
    await run(`${PAGE}.editor.focus(); return true`);
    await quiet();
    await put({author: 'Eve', color: 'red', writer: 'Bob'}); // it is not known here yet
    await into('[data-key=author]', 'writer');
    await key('Enter');
    await until('nor if it was made elsewhere', `${bar}.includes("There is a property 'writer' already.")`);
    check('and nothing is lost', await properties(), {author: 'Eve', color: 'red', writer: 'Bob'});
    await click('.lost .button', 'Drop');
    check('what is dropped is gone', await run(`[TM.changes.element.hidden, TM.app.isUnsaved()]`), [true, false]);
    const fresh = async values => { await run(`document.activeElement.blur(); return true`); await put(values); await run(`await TM.app.refresh(); return true`); };

    // Two change the same property.
    const header = text => until('asked: ' + text, `[...document.querySelectorAll('.dialog-header')].pop()?.textContent.includes(${JSON.stringify(text)})`);
    for (const [button, expected] of [['The other one', 'blue'], ['Mine', 'green']]) {
        await fresh({color: 'red', size: '1'});
        await put({color: 'blue', size: '1'});
        await into(value, 'green');
        await key('Enter');
        await header("The property 'color' of 'Slow' was changed elsewhere.");
        check('nothing is written over before', (await properties()).color, 'blue');
        await click('.dialog .button', button);
        await eventually(button, properties, {color: expected, size: '1'});
        await until('done', `!TM.app.isUnsaved()`);
        await until('the field shows it, too', `${PAGE}.details.querySelector('${value}').value === '${expected}'`);
    }
    await fresh({color: 'red', size: '1'});
    await put({color: 'red', size: '2'});
    await into(value, 'green');
    await key('Enter');
    await eventually('another property does not matter', properties, {color: 'green', size: '2'});
    for (const [button, expected] of [['Drop my change', {colour: 'red'}], ['Add it again', {color: 'yellow', colour: 'red'}]]) {
        await fresh({color: 'red'});
        await put({colour: 'red'});
        await into(value, 'yellow');
        await key('Enter');
        await header("was renamed or removed elsewhere");
        await click('.dialog .button', button);
        await eventually(button, properties, expected);
        await until('done', `!TM.app.isUnsaved()`);
    }
    await fresh({color: 'red'});
    await put({color: 'blue'});
    await into(value, 'green');
    await key('Enter');
    await header('was changed elsewhere');
    await key('Escape');
    await until('an answer that is not given keeps the change', `${bar}.includes("the property 'color' = 'green'")`);
    await click('.lost .button', 'Drop');
    await until('what was dropped is not in the field any more', `${PAGE}.details.querySelector('${value}').value === 'blue' && !TM.app.isUnsaved()`);
    await into(value, 'black');
    await key('Enter');
    await eventually('and nobody is asked about it again', properties, {color: 'black'});
    await until('stored', `!TM.app.isUnsaved()`);
    const addColor = async value => { await into('[placeholder="Key"][data-draft]', 'color'); await into('[placeholder="Value"][data-draft]', value); await key('Enter'); };
    await fresh({color: 'red'});
    await addColor('green');
    await eventually('a property that is there gets another value', properties, {color: 'green'});
    await until('stored', `!TM.app.isUnsaved()`);
    await fresh({});
    await put({color: 'red'});
    await addColor('green');
    await header("There is a property 'color' of 'Slow' already.");
    await click('.dialog .button', 'Leave it as it is');
    await until('answered', `!TM.app.isUnsaved()`);
    check('but not if somebody else has just made it', await properties(), {color: 'red'});
    await fresh({});
    await into('[placeholder="Key"][data-draft]', 'color');
    await into('[placeholder="Value"][data-draft]', 'green');
    await put({color: 'red'});
    await run(`await TM.app.refresh(); return true`); // the page knows it, but the user has not seen it
    check('what is typed stays there', await run(`${PAGE}.details.querySelector('[data-draft=value]').value`), 'green');
    await key('Enter');
    await header("There is a property 'color' of 'Slow' already.");
    await click('.dialog .button', 'Leave it as it is');
    await until('answered', `!TM.app.isUnsaved()`);
    check('nor if the page has heard of it meanwhile', await properties(), {color: 'red'});

    // The tab is closed while an alias is on its way.
    await refuse();
    await into('[placeholder="Add another name"]', 'late name');
    await key('Enter');
    await held();
    await key('w', {alt: true});
    await letGo();
    await until('it is kept though the tab is closed', `!TM.app.pages().some(page => page.noteId === '${slow}') && ${bar}.includes("Not saved yet in 'Slow': the alias 'late name'")`);
    check('nothing is stored yet', (await full(slow)).aliases.includes('late name'), false);
    await click('.lost .button', 'Try again');
    await eventually('it is stored without a tab', async () => (await full(slow)).aliases.includes('late name'), true);
    await until('and nothing is said any more', `TM.changes.element.hidden`);

    // What waits for one note does not go when another one is thrown away.
    const other = (await api('POST', '/trees/' + (await full(slow)).tree + '/notes', {title: 'Other', content: 'contents B'})).id;
    await run(`await TM.app.refresh(); return true`);
    await open(slow);
    await refuse();
    await into('[placeholder="Add another name"]', 'pending');
    await key('Enter');
    await held();
    await letGo();
    await until('not stored', `${bar}.includes("the alias 'pending'")`);
    await open(other);
    await api('DELETE', '/notes/' + other);
    await run(`await TM.app.refresh(); return true`);
    check('the tab of the note in the trash is closed', await run(`[TM.app.pages().some(page => page.noteId === '${other}'), TM.changes.list.length, TM.changes.element.hidden]`), [false, 1, false]);
    await wait(5000);
    await eventually('a little later it is stored', async () => (await full(slow)).aliases.includes('pending'), true);
    await api('POST', `/notes/${other}/restore`);
    await run(`await TM.app.refresh(); return true`);

    // A note that is made anew does not take over what is shown by then.
    for (const isTyped of [false, true]) {
        const tree = (await full(slow)).tree, gone = (await api('POST', `/trees/${tree}/notes`, {title: 'Gone', content: 'original A'})).id;
        await run(`await TM.app.refresh(); return true`);
        await open(gone);
        await refuse();
        await into('[placeholder="Add another name"]', 'of the lost one');
        await key('Enter');
        await held();
        await letGo();
        await until('its alias waits', `${bar}.includes("of the lost one")`);
        await run(`TM.changes.later.cancel(); const {get, patch} = TM.api, isGone = path => path.startsWith('/notes/${gone}');
            const no = () => { throw new TM.ApiError(404, 'not_found', 'There is no such note.'); };
            TM.api.get = async (path, ...more) => isGone(path) ? no() : get.call(TM.api, path, ...more);
            TM.api.patch = async (path, ...more) => isGone(path) ? no() : patch.call(TM.api, path, ...more);
            window.asBefore = () => { TM.api.get = get; TM.api.patch = patch; }; await ${PAGE}.refresh(); return true`);
        await until('it was removed', `!${PAGE}.lostBar.hidden`);
        await hold('post', '/trees/');
        await click('.lost .button', 'Make a new note of it');
        await held();
        if (isTyped) {
            await run(`${PAGE}.editor.focus(); ${PAGE}.editor.setSelectionRange(99, 99); return true`);
            await type(' and more');
            await into('[placeholder="Key"][data-draft]', 'late');
            await into('[placeholder="Value"][data-draft]', 'yes');
        } else {
            await run(`TM.app.openNote('${other}'); return true`);
            await until('the other one is shown', `${PAGE}.noteId === '${other}'`);
        }
        await letGo();
        const again = async () => (await api('GET', '/trees/' + tree + '/notes')).notes.find(note => note.title === 'Gone' && note.id !== gone);
        await eventually('there is a new one', async () => Boolean(await again()), true);
        const made = (await again()).id;
        await eventually('with its own text and what waited', async () => { const {title, content, aliases, properties} = await full(made); return [title, content, aliases, properties]; }, ['Gone', isTyped ? 'original A and more' : 'original A', ['of the lost one'], isTyped ? {late: 'yes'} : {}]);
        await until('all is stored', `!TM.app.isUnsaved()`);
        check(isTyped ? 'it is shown' : 'the other note stays', await run(`[${PAGE}.noteId, ${PAGE}.title.value, ${PAGE}.editor.value]`), isTyped ? [made, 'Gone', 'original A and more'] : [other, 'Other', 'contents B']);
        check('and as it was', (await full(other)).content, 'contents B');
        await run(`window.asBefore(); await TM.app.closePage(TM.app.pages().find(page => page.noteId === '${made}'), true); return true`);
        for (const id of [made, gone]) await api('DELETE', '/notes/' + id);
        await run(`await TM.app.refresh(); return true`);
    }
    await api('DELETE', '/notes/' + other);

    // What was written last counts, not what failed before it.
    const settled = name => until(name, `!TM.app.isUnsaved() && !TM.changes.running`), again = () => run(`await TM.changes.retry(); return true`);
    const field = () => run(`${PAGE}.details.querySelector('${value}')?.value`);
    await open(slow);
    await quiet();
    await fresh({color: 'red'});
    await refuse();
    await into(value, 'green');
    await key('Enter');
    await held();
    await into(value, 'blue');
    await key('Enter');
    await letGo();
    await eventually('the newer value is stored', properties, {color: 'blue'});
    await settled('and the older one is forgotten');
    await again();
    check('it does not come back', [await properties(), await field()], [{color: 'blue'}, 'blue']);
    await refuse();
    await into(value, 'green');
    await key('Enter');
    await held();
    await letGo();
    await until('it waits', `${bar}.includes("= 'green'")`);
    await into('[data-key=color]', 'tint');
    await key('Enter');
    await eventually('the property gets another name meanwhile', async () => Object.keys(await properties()), ['tint']);
    await until('it is shown', `!!${PAGE}.details.querySelector('[data-key=tint]') && !TM.changes.running`);
    await into('.property input:nth-child(2)[data-key=tint]', 'black');
    await key('Enter');
    await eventually('and another value', properties, {tint: 'black'});
    await settled('nothing waits');
    await again();
    check('which stays', await properties(), {tint: 'black'});
    await run(`const {patch} = TM.api; window.asBefore = () => { TM.api.patch = patch; }; TM.api.patch = async () => { throw new TM.ApiError(503, 'busy', 'Tree MD is busy.'); }; return true`);
    await click('.tag-chip:has([title="Show the notes with this tag"]) .chip-remove');
    await until('a tag that could not be removed', `${bar}.includes("the tag 'kept' is to be removed")`);
    await run(`window.asBefore(); return true`);
    await into('[placeholder="Add a tag"]', 'kept');
    await key('Enter');
    await settled('is wanted again');
    await again();
    check('and stays', (await full(slow)).tags, ['kept']);

    /** Ctrl+S; what it says is not what was said before. */
    const store = async () => { await run(`document.querySelector('.message-text').textContent = ''; return true`); await key('s', {ctrl: true}); };

    // Two names are the same if they are for the vault: the accents matter, the case does not.
    const away = () => run(`const {patch} = TM.api; window.asBefore = () => { TM.api.patch = patch; }; TM.api.patch = async () => { throw new TM.ApiError(503, 'busy', 'Tree MD is busy.'); }; return true`);
    const waiting = () => run(`TM.changes.list.map(each => each.name)`), back = () => run(`window.asBefore(); await TM.changes.retry(); return true`);
    const letters = Array.from({length: 0x530 - 0xA1}, (_, at) => String.fromCodePoint(0xA1 + at)).concat([...'AZaz']).map(letter => `x${letter}x`);
    const some = (await api('POST', '/trees/' + tree.id + '/notes', {title: 'Letters', tags: letters})).id, kept = new Set((await full(some)).tags);
    check('as the vault does it', await run(`const seen = new Set(); return ${JSON.stringify(letters)}.filter(each => !seen.has(TM.fold(each)) && seen.add(TM.fold(each))).sort()`), [...kept].sort());
    await api('DELETE', '/notes/' + some);
    await run(`${PAGE}.editor.focus(); await TM.app.refresh(); return true`);
    await away();
    for (const [place, names] of [['Add another name', ['rada', 'řada', 'Řada']], ['Add a tag', ['byt', 'být']]]) for (const name of names) {
        await into(`[placeholder="${place}"]`, name);
        await key('Enter');
        await until(name + ' waits', `!TM.changes.running && ${bar}.includes("'${name}'")`);
    }
    check('each of them', await waiting(), ["the alias 'rada'", "the alias 'Řada'", "the tag 'byt'", "the tag 'být'"]);
    await back();
    const names = async () => { const {aliases, tags} = await full(slow); return [aliases.filter(each => /ada$/.test(each)).sort(), tags.filter(each => /^b/.test(each)).sort()]; };
    check('and all are stored', await names(), [['rada', 'Řada'], ['byt', 'být']]);

    // A property that gets another name has nothing to do with an alias.
    await fresh({color: 'red'});
    await away();
    await into('[placeholder="Add another name"]', 'color');
    await key('Enter');
    await until('the alias waits', `!TM.changes.running && ${bar}.includes("the alias 'color'")`);
    await run(`window.asBefore(); TM.changes.later.cancel(); return true`);
    await into('[data-key=color]', 'shade');
    await key('Enter');
    await eventually('the property has another name', properties, {shade: 'red'});
    await into('[placeholder="Add another name"]', 'shade');
    await key('Enter');
    await until('one alias is stored', `!TM.changes.running && ${PAGE}.note.aliases.includes('shade')`);
    check('the other one waits still', await waiting(), ["the alias 'color'"]);
    await again();
    check('and is stored', (await full(slow)).aliases.filter(each => ['color', 'shade'].includes(each)).sort(), ['color', 'shade']);

    // The value of before is written again while another one is on its way, or is stored.
    for (const isLate of [true, false]) {
        await fresh({color: 'red'});
        await into(value, 'green');
        if (isLate) await hold('patch', slow);
        await (isLate ? key('Enter') : store());
        if (isLate) await held();
        else await until('stored', `document.querySelector('.message-text').textContent === 'Saved.'`);
        await into(value, 'red');
        await run(`${PAGE}.buildDetails(); return true`);
        if (isLate) await letGo();
        await eventually('the first one is stored', properties, {color: 'green'});
        await until('and known', `!TM.changes.running && ${PAGE}.note.properties.color === 'green'`);
        check('what is typed stays', [await field(), await run(`TM.app.isUnsaved()`)], ['red', true]);
        if (isLate) await key('s', {ctrl: true});
        else await run(`${PAGE}.editor.focus(); return true`);
        await eventually('and is stored', properties, {color: 'red'});
        await settled('nothing waits');
        check('the field shows it', await field(), 'red');
    }

    // What the user has dropped is not sent once more, whatever the server says.
    for (const status of [412, 503]) {
        await open(slow);
        await fresh({color: 'red'});
        if (status === 412) await api('PATCH', '/notes/' + slow, {favorite: !(await full(slow)).favorite}, {'If-Match': '*'});
        await run(`const real = window.fetch; window.letGo = null; window.sent = 0; window.asBefore = () => { window.fetch = real; };
            window.fetch = async (address, options) => {
                if (options.method !== 'PATCH') return real(address, options);
                if (++window.sent > 1) return real(address, options);
                const answer = ${status} === 503 ? new Response('{}', {status: 503}) : await real(address, options);
                window.answered = answer.status;
                await new Promise(go => { window.letGo = go; });
                return answer;
            }; return true`);
        await into(value, 'green');
        await key('Enter');
        await held();
        await api('DELETE', '/notes/' + slow);
        await run(`await TM.app.refresh(); return true`);
        await click('.lost .button', 'Close without saving');
        await until('it is closed', `!TM.app.pages().some(page => page.noteId === '${slow}')`);
        await api('POST', `/notes/${slow}/restore`);
        await letGo();
        await settled('it is forgotten');
        await wait(1000);
        check('it was sent once', [await run(`[window.answered, window.sent]`), await properties()], [[status, 1], {color: 'red'}]);
        await run(`window.asBefore(); return true`);
    }
    await open(slow);
    await api('PATCH', '/notes/' + slow, {aliases: [], tags: ['kept']}, {'If-Match': '*'});

    // Ctrl+S stores the field in which the caret is, too.
    const state = () => run(`document.querySelector('.status-bar').children[1].textContent`), said = text => until(text, `document.querySelector('.message-text').textContent === ${JSON.stringify(text)}`);
    await fresh({color: 'red', size: '1'});
    await into(value, 'orange');
    check('it is not called saved before', [await state(), await run(`TM.app.isUnsaved()`)], ['Writing…', true]);
    await store();
    await said('Saved.');
    check('it is stored', [await properties(), await state()], [{color: 'orange', size: '1'}, 'Saved']);
    check('and the caret stays there', await run(`document.activeElement.matches('${value}')`));
    await into('[data-key=color]', 'size');
    await store();
    await said("There is a property 'size' already.");
    check('a name that is refused changes nothing', await properties(), {color: 'orange', size: '1'});
    await into('[placeholder="Key"][data-draft]', 'new');
    await store();
    await said('Saved. What is only begun in the details counts with Enter.');
    await into('[placeholder="Value"][data-draft]', 'one');
    await store();
    await said('Saved.');
    check('a new property is stored', await properties(), {color: 'orange', new: 'one', size: '1'});

    // What is written there while another note is on its way.
    await fresh({color: 'red'});
    await hold('get', '/notes/' + next);
    await run(`TM.app.openNote('${next}'); return true`);
    await held();
    await into(value, 'pink');
    await into('[placeholder="Key"][data-draft]', 'city');
    await into('[placeholder="Value"][data-draft]', 'Prague');
    await letGo();
    await until('the other one comes', `${PAGE}.noteId === '${next}'`);
    await eventually('nothing of it is lost', properties, {city: 'Prague', color: 'pink'});
    await open(slow);
    await hold('patch', slow);
    await run(`${PAGE}.editor.focus(); return true`);
    await type('9');
    await run(`window.kept = TM.app.closePage(${PAGE}); return true`);
    await held();
    await into(value, 'gold');
    await letGo();
    await run(`await window.kept; return true`);
    await eventually('nor while the tab is being closed', properties, {city: 'Prague', color: 'gold'});

    // The fields are made anew while a new name is on its way: they show the one of before, which nobody has written.
    await open(slow);
    await fresh({color: 'red'});
    await hold('patch', slow);
    await into('[data-key=color]', 'tint');
    await key('Tab');
    await held();
    await run(`${PAGE}.buildDetails(); return true`);
    await type('gold');
    await run(`TM.app.saveAll(); return true`);
    await letGo();
    await eventually('the name and the value are as they were written', properties, {tint: 'gold'});
    await settled('and nothing else');
    check('the fields, too', await run(`[...${PAGE}.details.querySelectorAll('[data-key]')].map(each => each.value)`), ['tint', 'gold']);

    // Or when the note is thrown away elsewhere.
    for (const button of ['Restore the note', 'Close without saving']) {
        await open(slow);
        await fresh({color: 'red'});
        await into(value, 'grey');
        await api('DELETE', '/notes/' + slow);
        await run(`await TM.app.refresh(); return true`);
        await until('the tab stays with what is typed', `${PAGE}.noteId === '${slow}' && !${PAGE}.lostBar.hidden`);
        await click('.lost .button', button);
        await settled(button);
        if (button !== 'Restore the note') await api('POST', `/notes/${slow}/restore`);
        await eventually('as the user wants it', properties, {color: button === 'Restore the note' ? 'grey' : 'red'});
    }
    await open(slow);
    await into('[placeholder="Key"][data-draft]', 'without');
    await into('[placeholder="Value"][data-draft]', 'Enter');
    await run(`await TM.app.closePage(${PAGE}); return true`);
    await eventually('a new property counts when the tab is closed', properties, {color: 'red', without: 'Enter'});

    // The note goes into the trash, and a change of it has no place any more.
    await open(slow);
    await quiet();
    await refuse();
    await into('[placeholder="Add another name"]', 'of the trash');
    await key('Enter');
    await held();
    await api('DELETE', '/notes/' + slow);
    await letGo();
    await run(`await TM.app.refresh(); return true`);
    await until('the tab stays', `!${PAGE}.lostBar.hidden && ${PAGE}.noteId === '${slow}'`);
    await click('.lost .button', 'Restore the note');
    await eventually('the note comes back with it', async () => { const {trashed, aliases} = await full(slow); return [trashed, aliases.includes('of the trash')]; }, [false, true]);
    await until('all is well', `${PAGE}.lostBar.hidden && TM.changes.element.hidden && !TM.app.isUnsaved()`);
    await loud();
    await run(`await TM.app.openNote('${next}', {newTab: true}); return true`);
    for (const id of [slow, next]) await api('DELETE', '/notes/' + id);
    await until('both are closed', `!TM.app.pages().some(page => ['${slow}', '${next}'].includes(page.noteId))`);
    await run(`await TM.app.openNote('${tomatoes}'); return true`);

    // Details.
    await run(`const field = document.querySelector('.details [placeholder="Add a tag"]'); field.focus(); return true`);
    await type('red');
    await key('Enter');
    await eventually('a tag', async () => (await api('GET', '/notes/' + tomatoes)).tags.includes('red'), true);
    await run(`const file = new File(['a,b\\n1,2'], 'values.csv'); await ${PAGE}.attach([file], false); return true`);
    check('an attachment', (await api('GET', '/notes/' + tomatoes)).attachments.map(each => [each.name, each.size]), [['values.csv', 7]]);
    await until('it is listed', `[...document.querySelectorAll('.details .link-button')].some(each => each.textContent === 'values.csv')`);

    // Notes: a new one, its name, its place, the trash.
    await click('.tree-row .name', 'Soil');
    await until('Soil is shown', `${PAGE}.title.value === 'Soil'`);
    await click('.side-tools .tool-button', '+↳');
    await until('a new note', `${PAGE}.title.value === 'Untitled' && document.activeElement === ${PAGE}.title`);
    await type('Lime');
    await key('Enter');
    const lime = () => api('GET', `/notes?find=Lime`).then(({notes}) => notes[0] || {});
    await eventually('its title', async () => (await lime()).title, 'Lime');
    await eventually('below the other', async () => (await lime()).parent, soil);
    const order = async () => (await api('GET', `/trees/${tree.id}/notes`)).notes.filter(note => note.parent === soil).map(note => note.title);
    await until('it is in the tree', `[...document.querySelectorAll('.tree-row.selected .name')].some(each => each.textContent === 'Lime')`);
    await click('.side-tools .tool-button', '▲');
    await eventually('moved up', order, ['Compost', 'Lime', 'Mulch']);
    await click('.side-tools .tool-button', '▶');
    await eventually('below the one before', async () => (await lime()).parent, compost);
    await until('the tree follows', `TM.app.byId.get(${PAGE}.noteId).parent === '${compost}'`);
    await click('.side-tools .tool-button', '◀');
    await eventually('and back', order, ['Compost', 'Lime', 'Mulch']);
    await click('.side-tools .tool-button', 'Delete');
    await click('.dialog .button', 'Move to the trash');
    await eventually('in the trash', async () => (await api('GET', '/trash')).notes.some(note => note.title === 'Lime'), true);
    await until('its tab is closed', `!TM.app.pages().some(page => page.note.title === 'Lime')`);

    // A link to nothing, wanted notes.
    await click('.tree-row .name', 'Tools');
    await click('.md-view a.missing', 'Seed drill');
    await click('.dialog .button', 'Create the note');
    await until('the note that a link wants', `${PAGE}.title.value === 'Seed drill'`);
    await click('.left .tab', 'Wanted');
    await until('nothing is wanted now', `TM.app.shell.panels.wanted.list.textContent === 'No note is wanted in this tree.'`);

    // Search, tags, tasks.
    await key('f', {ctrl: true, shift: true});
    await type('frost');
    await until('found', `[...document.querySelectorAll('.hit .hit-title')].map(each => each.textContent).join() === 'Tomatoes' && document.querySelector('.snippet b').textContent === 'frost'`);
    await click('.left .tab', 'Tags');
    await until('all tags', `document.querySelectorAll('.tag-button').length === 4`);
    await click('.overdue-badge');
    await until('the tasks', `document.querySelectorAll('.tasks-list .task-row').length === 3`);
    await click('.tasks-list .task-row input');
    await eventually('done', async () => (await api('GET', '/tasks')).tasks.some(task => task.title === 'Sharpen the hoe'), false);
    await click('.side-tools .tool-button', '+ Task');
    await until('the dialog of a task', `document.activeElement.matches('.dialog input')`);
    await type('Mend the fence');
    await picture('task');
    await key('Enter');
    await eventually('a new task', async () => (await api('GET', '/tasks')).tasks.some(task => task.title === 'Mend the fence' && task.tree === tree.id), true);
    await api('POST', `/notes/${basil}/reminders`, {days: 1, text: 'pinch it'});
    const [reminder] = (await api('GET', '/reminders')).reminders;
    await api('PATCH', '/reminders/' + reminder.id, {due: '2026-01-01T00:00:00Z'});
    await until('a reminder comes', `document.querySelector('.reminder-line')?.textContent.includes('pinch it')`);
    await click('.reminder-line .button', 'Done');
    await until('and goes', `document.querySelector('.reminder-bar').hidden`);

    // Dialogs.
    await run(`TM.command('calendar'); return true`);
    await until('the calendar', `document.querySelectorAll('.calendar-day').length === 42 && document.querySelector('.calendar-list').textContent.includes('Water the seedlings')`);
    await picture('calendar');
    await key('Escape');
    await run(`TM.command('graph'); return true`);
    await until('the graph', `/\\d+ notes, \\d+ links/.test(document.querySelector('.graph-dialog')?.textContent || '')`);
    await wait(1200);
    await picture('graph');
    await key('Escape');
    await click('.left .tab', 'Notes');
    await click('.tree-row .name', '★ Tomatoes');
    await run(`TM.command('history'); return true`);
    await until('the history', `document.querySelectorAll('.versions .pick-row').length > 0 && document.querySelectorAll('.diff-line').length > 0`);
    await picture('history');
    await key('Escape');
    await click('.menubar button', 'Format');
    await until('a menu', `document.querySelector('.menu')?.textContent.includes('Quotation')`);
    await picture('menu');
    await key('Escape');

    // Two notes beside each other.
    await run(`await TM.app.openNote('${basil}', {newTab: true}); await TM.command('openBeside'); return true`);
    await until('two sides', `document.querySelectorAll('.notes-side').length === 2 && document.querySelectorAll('.page').length === 2`);
    await picture('beside');
    await run(`await TM.app.closePage(TM.app.current()); return true`);
    check('one side', await run(`document.querySelectorAll('.notes-side').length`), 1);

    // What was open is open again. The help is a tree.
    await wait(500);
    await run(`window.isOfBefore = true; return true`);
    await call('Page.reload');
    await until('the same note after a new start', `!window.isOfBefore && ${PAGE}?.title.value === 'Tomatoes' && document.querySelectorAll('.tree-row').length > 0`);
    await run(`TM.command('helpTree'); return true`);
    await until('the help', `${PAGE}?.title.value === 'Start here'`, 10000);
    await until('its tree is there', `document.querySelectorAll('.tree-row').length > 10`);
    check('no strange letters', await run(`document.querySelector('.md-view').textContent.includes('undefined')`), false);
    await picture('help');
    await run(`TM.command('helpTree'); return true`);
    await until('it is not written over', `document.querySelector('.dialog-header')?.textContent.includes("There is a tree 'Tree MD' already")`);
    await key('Escape');
    await run(`await TM.app.showTree('${tree.id}'); await TM.app.openNote('${tomatoes}'); return true`);

    // What a text brings with it is only text.
    const evil = await add('Evil', '[x](javascript:alert(1)) <img src=x onerror="window.hit=1"> [[<b>t</b>]]\n\n![y](http://127.0.0.1:1/x.png)');
    await run(`await TM.app.openNote('${evil}'); return true`);
    await until('shown', `document.querySelector('.md-view:not([hidden])') && ${PAGE}.preview.shown?.includes('javascript')`);
    check('nothing of it runs', await run(`[window.hit === undefined, ${PAGE}.preview.element.querySelectorAll('b, [href^=javascript]').length]`), [true, 0]);
    await api('DELETE', '/notes/' + evil);

    // --- a small screen ----------------------------------------------------------------------------------------------

    await size(390, 844, true, 2);
    await until('the other look', `!!document.querySelector('.bottom-nav') && document.querySelectorAll('.card').length >= 4`);
    await picture('phone-notes');
    await click('.card .inside');
    await until('one level down', `document.querySelectorAll('.card').length === 6`);
    await picture('phone-level');
    await click('.card .name', '★ Tomatoes');
    await until('the note to be read', `document.querySelector('.page')?.dataset.mode === 'preview' && document.querySelectorAll('.md-view h2').length === 3`);
    check('nothing is wider than the screen', await run(`document.documentElement.scrollWidth <= innerWidth && [...document.querySelectorAll('.mobile-head > *')].every(each => each.getBoundingClientRect().right <= innerWidth + 1)`));
    await picture('phone-note');
    await click('.action', 'Edit');
    await until('and to be written', `document.querySelector('.page').dataset.mode === 'source' && document.activeElement === ${PAGE}.editor`);
    await run(`const {editor} = ${PAGE}; editor.setSelectionRange(0, 0); return true`);
    await type('Phone. ');
    await picture('phone-edit');
    await click('.action', 'Done');
    await eventually('stored from the phone', async () => (await text(tomatoes)).startsWith('Phone. # Tomatoes'), true);
    await click('.mobile-head .round', 'ℹ');
    await until('the details', `document.querySelector('.sheet')?.textContent.includes('greenhouse')`);
    await picture('phone-details');
    await run(`TM.mobile.closeSheet(); history.back(); return true`);
    await until('back to the list', `document.querySelectorAll('.card').length === 6`);
    await click('.bottom-nav button:nth-child(3)');
    await until('the tasks of the phone', `document.querySelectorAll('.tasks-list .task-row').length >= 2`);
    await picture('phone-tasks');
    await click('.bottom-nav button:nth-child(4)');
    await picture('phone-more');
    await click('.bottom-nav button:nth-child(1)');
    await click('.fab');
    await until('a new note', `${PAGE}.title.value === 'Untitled' && document.activeElement === ${PAGE}.title`);
    await type('From the phone');
    await click('.action', 'Done');
    await eventually('it is there', async () => (await api('GET', '/notes?find=From the phone')).notes.length, 1);
    await key('F8');
    await run(`history.back(); return true`);
    await picture('phone-dark');
    await key('F8');
    await size(1280, 800, false);
    await until('and the look of the window again', `!!document.querySelector('.menubar') && !document.querySelector('.bottom-nav')`);

    // The token is taken away while something is written.
    await run(`clearInterval(TM.app.polling); await TM.app.openNote('${tomatoes}'); ${PAGE}.editor.value = 'last words'; window.leaving = TM.app.signOut('The token is not known any more.'); return true`);
    await until('what is not stored can be copied', `document.querySelector('.dialog textarea')?.value === 'last words'`);
    await click('.dialog .button', 'Go on');
    await signIn(token);
    await until('it comes in again', `!!document.querySelector('.tree-row')`);

    // A token that only reads.
    await run(`TM.command('signOut'); return true`);
    await signIn(reader);
    await until('it comes in', `!!document.querySelector('.tree-row')`);
    await run(`await TM.app.openNote('${tomatoes}'); return true`);
    check('and can write nothing', await run(`[${PAGE}.editor.readOnly, ${PAGE}.title.readOnly, document.querySelector('.badge').textContent]`), [true, true, 'Reads only']);

    // Tree MD ends, and says so here.
    started[0].kill();
    await until('nobody answers', `/does not answer/.test(document.querySelector('.message-text').textContent)`);
    check('nothing went wrong on the way', problems.filter(text => !/net::ERR/.test(text)), []);
} catch (error) {
    ++failed;
    console.log('FAILED  ' + error.stack);
    await picture('failed').catch(() => {});
    if (problems.length) console.log(problems.join('\n'));
} finally {
    socket.close();
    for (const each of started) each.kill();
    await wait(600);
    rmSync(own, {recursive: true, force: true, maxRetries: 5, retryDelay: 200});
}
console.log(`${passed} passed, ${failed} failed`);
process.exit(failed ? 1 : 0);
