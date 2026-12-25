'use strict';
/* Tree MD in the browser. All parts hang on this one object. */
const TM = {};

/** Makes an element: h('div.note.small', {title: 'x', onclick: f}, 'text', other). Texts are never read as HTML. */
TM.h = function (what, properties, ...children) {
    const [tag, ...classes] = what.split('.');
    const element = document.createElement(tag || 'div');
    if (classes.length) element.className = classes.join(' ');
    if (properties && (properties instanceof Node || typeof properties !== 'object' || Array.isArray(properties))) {
        children.unshift(properties);
        properties = null;
    }
    for (const [name, value] of Object.entries(properties || {})) {
        if (value === undefined || value === null || value === false) continue;
        if (name.startsWith('on')) element.addEventListener(name.slice(2), value);
        else if (name === 'style') Object.assign(element.style, value);
        else if (name === 'data') Object.assign(element.dataset, value);
        else if (name === 'class') element.className += ' ' + value;
        else if (name in element && name !== 'list' && name !== 'form') element[name] = value;
        else element.setAttribute(name, value === true ? '' : value);
    }
    TM.fill(element, children);
    return element;
};
TM.fill = function (element, children) {
    for (const child of [children].flat(9))
        if (child !== null && child !== undefined && child !== false) element.append(child);
    return element;
};
/** Puts other children into an element. */
TM.set = function (element, ...children) {
    element.textContent = '';
    return TM.fill(element, children);
};

/**
 * What the vault compares names of tags and aliases by, as foldCase() in Util.cpp: only the case does not matter, 'rada' and 'řada'
 * are two names. For what is the same name; TM.key() is for finding.
 */
TM.fold = text => text.replace(/[A-Z\u00C0-\u00DE\u0100-\u012F\u0132-\u017E\u0391-\u03A9\u0400-\u042F]/g, letter => letter.toLowerCase());

/** For comparing without regard to case and accents. */
TM.key = text => text.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();

TM.pad = number => String(number).padStart(2, '0');
TM.dayOf = date => `${date.getFullYear()}-${TM.pad(date.getMonth() + 1)}-${TM.pad(date.getDate())}`;
TM.dateOf = day => { const [y, m, d] = day.split('-').map(Number); return new Date(y, m - 1, d, 12); };
TM.addDays = (day, days) => { const date = TM.dateOf(day); date.setDate(date.getDate() + days); return TM.dayOf(date); };
TM.addMonths = function (day, months) {
    const date = TM.dateOf(day), first = new Date(date.getFullYear(), date.getMonth() + months, 1, 12);
    const last = new Date(first.getFullYear(), first.getMonth() + 1, 0).getDate();
    first.setDate(Math.min(date.getDate(), last));
    return TM.dayOf(first);
};
TM.daysBetween = (from, to) => Math.round((TM.dateOf(to) - TM.dateOf(from)) / 86400000);
/** A time of the server as the user reads it. */
TM.time = function (iso) {
    if (!iso) return '';
    const date = new Date(iso);
    return `${TM.dayOf(date)} ${TM.pad(date.getHours())}:${TM.pad(date.getMinutes())}`;
};
TM.size = bytes => bytes < 1024 ? bytes + ' B' : bytes < 1048576 ? (bytes / 1024).toFixed(1) + ' KB' : (bytes / 1048576).toFixed(1) + ' MB';
TM.plural = (count, one, many) => `${count} ${count === 1 ? one : many || one + 's'}`;
TM.shortened = function (text, most) {
    const letters = [...text];
    return letters.length <= most ? text : letters.slice(0, most - 1).join('') + '…';
};
TM.isUuid = text => /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(text);

/** A function that waits until nobody has called it for a while. */
TM.delayed = function (milliseconds, action) {
    let timer = 0;
    const wait = (...values) => { clearTimeout(timer); timer = setTimeout(() => { timer = 0; action(...values); }, milliseconds); };
    wait.cancel = () => { clearTimeout(timer); timer = 0; };
    wait.waits = () => timer !== 0;
    return wait;
};

/** What the browser remembers. It may refuse to, in a private window for example. */
TM.memory = {
    get(key, fallback) {
        try {
            const text = localStorage.getItem('tree-md-web.' + key);
            return text === null ? fallback : JSON.parse(text);
        } catch { return fallback; }
    },
    set(key, value) {
        try {
            if (value === undefined) localStorage.removeItem('tree-md-web.' + key);
            else localStorage.setItem('tree-md-web.' + key, JSON.stringify(value));
        } catch { /* then it is only for now */ }
    }
};

TM.copy = async function (text) {
    try {
        await navigator.clipboard.writeText(text);
    } catch {
        // Without a safe connection there is no such clipboard.
        const field = TM.h('textarea', {value: text, style: {position: 'fixed', opacity: '0'}});
        document.body.append(field);
        field.select();
        document.execCommand('copy');
        field.remove();
    }
};

TM.isMac = /Mac|iPhone|iPad/.test(navigator.platform);
