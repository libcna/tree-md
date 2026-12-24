'use strict';
/* Buttons, menus and dialogs that look as those of the desktop application. */
{
    const {h} = TM;

    TM.tool = (text, tip, action, properties) => h('button.tool-button', {type: 'button', title: tip, onclick: action, ...properties}, text);
    TM.button = (text, action, properties) => h('button.button', {type: 'button', onclick: action, ...properties}, text);
    TM.spring = () => h('span.spring');
    TM.lock = () => h('span.lock-icon', {title: 'Protected'});
    TM.field = (value, placeholder, properties) => h('input.field', {type: 'text', value: value || '', placeholder: placeholder || '', autocomplete: 'off', spellcheck: false, ...properties});
    TM.check = (text, checked, action, properties) => h('label.check', h('input', {type: 'checkbox', checked, onchange: event => action && action(event.target.checked), ...properties}), text);
    TM.choice = (options, value, action) => h('select.field', {onchange: event => action && action(event.target.value)},
        options.map(([key, text]) => h('option', {value: key, selected: String(key) === String(value)}, text)));

    // --- menus ----------------------------------------------------------------------------------------------------

    let openMenus = [];
    TM.closeMenus = function (level = 0) {
        for (const menu of openMenus.splice(level)) {
            menu.element.remove();
            if (menu.closed) menu.closed();
        }
    };
    TM.isMenuOpen = () => openMenus.length > 0;
    /**
     * Shows a menu. An item is null (a line), or {text, keys, action, items, disabled, checked}.
     * @param place {x, y} or an element below which it stands
     */
    TM.menu = function (items, place, {level = 0, closed} = {}) {
        TM.closeMenus(level);
        const element = h('div.menu', {role: 'menu', oncontextmenu: event => event.preventDefault()});
        for (const item of items) {
            if (!item) { element.append(h('div.menu-line')); continue; }
            const row = h('button.menu-item', {type: 'button', role: 'menuitem', disabled: item.disabled, class: item.checked ? 'checked' : ''},
                h('span.menu-text', item.text), h('span.menu-keys', item.items ? '▸' : item.keys || ''));
            row.addEventListener('pointerenter', event => {
                if (event.pointerType !== 'touch') show(row, item);
            });
            row.addEventListener('click', () => {
                if (item.items) return show(row, item, true);
                TM.closeMenus();
                item.action();
            });
            element.append(row);
        }
        function show(row, item, touched) {
            if (item.items && (openMenus.length <= level + 1 || openMenus[level + 1].of !== row)) {
                const box = row.getBoundingClientRect();
                TM.menu(item.items, touched && innerWidth < 760 ? {x: 8, y: box.bottom} : {x: box.right - 3, y: box.top - 4, left: box.left + 3}, {level: level + 1});
                openMenus[level + 1].of = row;
            } else if (!item.items) TM.closeMenus(level + 1);
        }
        document.body.append(element);
        const box = place instanceof Element ? place.getBoundingClientRect() : null;
        let x = box ? box.left : place.x, y = box ? box.bottom : place.y;
        const own = element.getBoundingClientRect();
        if (x + own.width > innerWidth - 4) x = place.left !== undefined ? place.left - own.width : innerWidth - own.width - 4;
        if (y + own.height > innerHeight - 4) y = Math.max(4, box && box.top > own.height ? box.top - own.height : innerHeight - own.height - 4);
        element.style.left = Math.max(4, x) + 'px';
        element.style.top = y + 'px';
        openMenus.push({element, closed});
        return element;
    };
    document.addEventListener('pointerdown', event => {
        if (openMenus.length && !event.target.closest('.menu, .menu-button-open')) TM.closeMenus();
    }, true);
    addEventListener('blur', () => TM.closeMenus());
    addEventListener('resize', () => TM.closeMenus());
    document.addEventListener('keydown', event => {
        if (!openMenus.length) return;
        const {element} = openMenus[openMenus.length - 1], rows = [...element.querySelectorAll('.menu-item:not(:disabled)')], at = rows.indexOf(document.activeElement);
        if (event.key === 'Escape') TM.closeMenus(openMenus.length - 1);
        else if (event.key === 'ArrowDown') (rows[at + 1] || rows[0]).focus();
        else if (event.key === 'ArrowUp') (rows[at - 1] || rows[rows.length - 1]).focus();
        else if (event.key === 'ArrowRight' && at >= 0 && rows[at].querySelector('.menu-keys').textContent === '▸') {
            rows[at].click();
            openMenus[openMenus.length - 1].element.querySelector('.menu-item').focus();
        } else if (event.key === 'ArrowLeft' && openMenus.length > 1) TM.closeMenus(openMenus.length - 1);
        else if ((event.key === 'Enter' || event.key === ' ') && at >= 0) return; // the button does it
        else if (event.key === 'Tab') TM.closeMenus();
        else return;
        event.preventDefault();
        event.stopPropagation();
    }, true);

    /** A button with a menu. @p items is asked for each time. */
    TM.menuButton = function (text, tip, items, properties) {
        const button = h('button.button.menu-button', {type: 'button', title: tip, ...properties}, h('span', text), h('span.arrow', '▾'));
        button.addEventListener('click', () => {
            const isOpen = button.classList.contains('menu-button-open');
            TM.closeMenus();
            if (isOpen) return;
            button.classList.add('menu-button-open');
            TM.menu(items(), button, {closed: () => button.classList.remove('menu-button-open')});
        });
        return button;
    };

    // --- dialogs --------------------------------------------------------------------------------------------------

    let openDialogs = 0;
    TM.isDialogOpen = () => openDialogs > 0;
    /**
     * Shows a dialog and waits.
     * @param build gets done(result) and gives the content
     * @param buttons [text, result or function that gives one (undefined: stay)], the last one with "first" is for Enter
     */
    TM.dialog = function ({title, header, wide, className}, build, buttons) {
        return new Promise(resolve => {
            const before = document.activeElement;
            let over = false;
            const done = result => {
                if (over) return;
                over = true;
                --openDialogs;
                shade.remove();
                document.removeEventListener('keydown', elsewhere);
                if (before && before.isConnected) before.focus({preventScroll: true});
                resolve(result);
            };
            const box = h('div.dialog', {role: 'dialog', 'aria-modal': 'true', 'aria-label': title, class: (wide ? 'wide ' : '') + (className || '')});
            const shade = h('div.shade', box);
            const content = h('div.dialog-content');
            TM.fill(content, build(done));
            const press = result => {
                const value = typeof result === 'function' ? result() : result;
                if (value instanceof Promise) value.then(answer => { if (answer !== undefined) done(answer); });
                else if (value !== undefined) done(value);
            };
            const row = h('div.dialog-buttons');
            for (const [text, result, kind] of buttons || [['Close', null]])
                row.append(TM.button(text, () => press(result), {class: kind === 'first' ? 'first' : kind === 'left' ? 'left' : ''}));
            TM.fill(box, [h('div.dialog-title', h('span', title), h('button.dialog-close', {type: 'button', title: 'Close', onclick: () => done(null)}, '✕')), header && h('div.dialog-header', header), content, row]);
            const pressed = event => {
                if (event.key === 'Escape') { event.preventDefault(); done(null); }
                else if (event.key === 'Enter' && !event.isComposing && !event.defaultPrevented && !['TEXTAREA', 'BUTTON', 'A'].includes(event.target.tagName)) {
                    const first = row.querySelector('.first');
                    if (first && !first.disabled) { event.preventDefault(); first.click(); }
                } else if (event.key === 'Tab') {
                    // The focus stays in the dialog.
                    const all = [...box.querySelectorAll('button, input, select, textarea, [tabindex="0"]')].filter(each => !each.disabled && each.offsetParent);
                    const at = all.indexOf(document.activeElement);
                    if (all.length && (event.shiftKey ? at <= 0 : at === all.length - 1)) {
                        event.preventDefault();
                        all[event.shiftKey ? all.length - 1 : 0].focus();
                    }
                }
            };
            box.addEventListener('keydown', event => { event.stopPropagation(); pressed(event); });
            // What had the focus may be gone, as a row of a list that was filled anew.
            const elsewhere = event => { if (!event.defaultPrevented && !TM.isMenuOpen() && [...document.querySelectorAll('.shade')].pop() === shade) pressed(event); };
            document.addEventListener('keydown', elsewhere);
            ++openDialogs;
            document.body.append(shade);
            const focus = box.querySelector('[autofocus]') || content.querySelector('input:not([type=checkbox]), textarea, select') || row.querySelector('.first') || row.querySelector('button');
            if (focus) { focus.focus(); if (focus.select && focus.tagName === 'INPUT') focus.select(); }
        });
    };
    TM.confirm = (header, text, action) => TM.dialog({title: 'Tree MD', header}, () => h('p.message', text), [[action, true, 'first'], ['Cancel', null]]);
    TM.inform = (header, text) => TM.dialog({title: 'Tree MD', header}, () => h('p.message', text), [['OK', true, 'first']]);
    TM.askText = (header, label, initial) => TM.dialog({title: 'Tree MD', header}, () => h('label.line', label, h('input.field.grow', {type: 'text', id: 'asked', value: initial || '', autofocus: true})),
        [['OK', () => document.getElementById('asked').value.trim() || undefined, 'first'], ['Cancel', null]]);

    /**
     * Lets the user choose one of a list that follows what is typed.
     * @param find gives the rows {text, detail, value} for a text, at once or later
     */
    TM.pick = function (title, header, action, find, {choose = 0} = {}) {
        let rows = [], at = 0, last = 0;
        const list = h('div.pick-list', {role: 'listbox'});
        const show = () => {
            TM.set(list, rows.map((row, index) => h('div.pick-row', {role: 'option', class: index === at ? 'selected' : '', onclick: () => { at = index; mark(); }, ondblclick: () => finish(row.value),
                onpointerup: event => { if (event.pointerType === 'touch') finish(row.value); }}, h('div.hit-title', row.text), row.detail && h('div.dim.small', row.detail))));
            if (!rows.length) list.append(h('div.dim.empty', 'Nothing found.'));
        };
        const mark = () => {
            [...list.children].forEach((row, index) => row.classList.toggle('selected', index === at));
            const row = list.children[at];
            if (row) row.scrollIntoView({block: 'nearest'});
        };
        let finish = () => {};
        const update = async (text, first) => {
            const number = ++last;
            const found = await find(text);
            if (number !== last) return;
            rows = found;
            at = first ? Math.min(choose, Math.max(0, rows.length - 1)) : 0;
            show();
        };
        return TM.dialog({title, header, className: 'pick'}, done => {
            finish = value => done(value);
            const field = TM.field('', 'Type a part of the name', {autofocus: true, oninput: event => update(event.target.value)});
            field.addEventListener('keydown', event => {
                const step = {ArrowDown: 1, ArrowUp: -1, PageDown: 8, PageUp: -8}[event.key];
                if (!step || !rows.length) return;
                event.preventDefault();
                at = Math.max(0, Math.min(rows.length - 1, at + step));
                mark();
            });
            update('', true);
            return [field, list];
        }, [[action, () => rows[at] ? rows[at].value : undefined, 'first'], ['Cancel', null]]);
    };

    /** A line between two parts that can be dragged. @p change gets by how much. */
    TM.divider = function (start, change, end) {
        const line = h('div.divider', h('span'));
        line.addEventListener('pointerdown', event => {
            event.preventDefault();
            line.setPointerCapture(event.pointerId);
            const from = event.clientX, value = start();
            const move = moved => change(value, moved.clientX - from);
            const stop = () => {
                line.removeEventListener('pointermove', move);
                if (end) end();
            };
            line.addEventListener('pointermove', move);
            line.addEventListener('pointerup', stop, {once: true});
            line.addEventListener('pointercancel', stop, {once: true});
        });
        return line;
    };
}
