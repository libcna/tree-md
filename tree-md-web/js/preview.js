'use strict';
/* The preview: what Tree MD has read out of a markdown text, as elements. It is Tree MD that reads it, so both show the same. */
TM.Preview = class {
    /**
     * @param page gives: note, openLink(address), openNote(target, notes, newTab), toggle(mark), attachment(name)
     */
    constructor(page) {
        this.page = page;
        this.element = TM.h('div.md-view');
        this.notes = {};
        this.last = 0;
        this.shown = null;
    }

    async show(text) {
        const number = ++this.last;
        if (!text.trim()) {
            this.shown = text;
            return TM.set(this.element, TM.h('div.dim', 'This note has no text yet.'));
        }
        const {blocks, notes} = await TM.api.post('/markdown', {text, from: this.page.note.id});
        if (number !== this.last) return; // a newer text is on its way
        this.shown = text;
        this.notes = notes;
        TM.set(this.element, this.blocks(blocks));
    }

    blocks(list) { return (list || []).map(block => this.block(block)); }

    block(block) {
        const {h} = TM;
        const element = (() => {
            switch (block.kind) {
            case 'paragraph': return h('p', this.spans(block.spans));
            case 'heading': return h('h' + block.level, this.spans(block.spans));
            case 'quote': return h('blockquote', this.blocks(block.blocks));
            case 'rule': return h('hr');
            case 'bullets': case 'numbers':
                return h(block.kind === 'bullets' ? 'ul' : 'ol', {class: block.tight ? 'tight' : '', start: block.start}, (block.blocks || []).map(item => {
                    const isTask = item.checked !== undefined;
                    return h('li', {class: isTask ? 'task' : ''},
                        isTask && h('input', {type: 'checkbox', checked: item.checked, disabled: !this.page.mayWrite(), onclick: event => { event.preventDefault(); this.page.toggle(item.mark); }}),
                        h('div.item', this.blocks(item.blocks)));
                }));
            case 'code': return this.code(block);
            case 'table': {
                const cell = one => h(one.header ? 'th' : 'td', {class: one.align ? 'align-' + one.align : ''}, this.spans(one.spans));
                return h('div.table-holder', h('table', (block.blocks || []).map(row => h('tr', (row.blocks || []).map(cell)))));
            }
            default: return h('div', this.blocks(block.blocks));
            }
        })();
        if (block.offset !== undefined) element.dataset.offset = block.offset;
        return element;
    }

    code(block) {
        const {h} = TM, code = block.pieces.map(([, text]) => text).join('');
        const copy = TM.button('Copy', async () => {
            await TM.copy(code);
            TM.app.status('The code is in the clipboard.');
        }, {class: 'md-copy'});
        return h('div.md-code', h('pre', h('code', block.pieces.map(([kind, text]) => kind ? h('span.c-' + kind, text) : text))), copy);
    }

    spans(list) { return (list || []).map(span => this.span(span)); }

    plain(list) { return (list || []).map(span => span.text || this.plain(span.spans)).join(''); }

    span(span) {
        const {h} = TM;
        switch (span.kind) {
        case 'code': return h('code', span.text);
        case 'emphasis': return h('em', this.spans(span.spans));
        case 'strong': return h('strong', this.spans(span.spans));
        case 'strike': return h('s', this.spans(span.spans));
        case 'break': return h('br');
        case 'softbreak': return ' ';
        case 'link': return this.link(span.target, span.spans ? this.spans(span.spans) : span.target, span.title);
        case 'image': return this.picture(span);
        case 'note': return span.embed ? this.embedded(span) : this.noteLink(span);
        default: return span.text || '';
        }
    }

    /** An address of the web opens in a tab of the browser; "attachment:" is a file of the note. Others do nothing: "javascript:" for example. */
    link(address, content, title) {
        const {h} = TM;
        if (/^(https?|mailto):/i.test(address))
            return h('a', {href: address, target: '_blank', rel: 'noopener noreferrer', title: title || address}, content);
        if (/^attachment:/i.test(address))
            return h('a', {href: '#', title: address, onclick: event => { event.preventDefault(); this.page.openAttachment(TM.decoded(address.slice(11))); }}, content);
        return h('span.md-link', {title: address}, content);
    }

    noteLink(span) {
        const {h} = TM, notes = this.notes[span.target] || [], label = this.plain(span.spans);
        const text = (!label || label === span.target) && TM.isUuid(span.target) && notes[0] ? notes[0].title : label || span.target;
        const open = event => {
            event.preventDefault();
            this.page.openNote(span.target, notes, event.ctrlKey || event.metaKey || event.button === 1);
        };
        return h('a', {href: '#', class: notes.length ? '' : 'missing', onclick: open, onauxclick: event => { if (event.button === 1) open(event); },
            title: notes.length === 0 ? 'No note of this title yet; click to create it' : notes.length > 1 ? 'Several notes have this title' : notes[0].path}, text);
    }

    embedded(span) {
        const file = this.page.attachment(span.target), label = this.plain(span.spans) || span.target;
        if (file && TM.isPicture(file.name)) return this.attached(file, span.width);
        return TM.h('a', {href: '#', class: file ? '' : 'missing', title: file ? file.name : 'No attachment of this name', onclick: event => { event.preventDefault(); this.page.openAttachment(span.target); }}, label);
    }

    attached(file, width) {
        const image = TM.h('img', {alt: file.name, class: 'picture'});
        if (width) image.width = width;
        image.addEventListener('click', () => image.src && TM.showPicture(image.src));
        TM.api.picture(file.id, file.name).then(address => { if (address) image.src = address; }).catch(error => image.replaceWith(TM.h('span.dim', `The picture ${file.name} cannot be shown. ${error.message}`)));
        return image;
    }

    picture(span) {
        const alt = this.plain(span.spans);
        if (/^https?:/i.test(span.target)) {
            if (!TM.app.settings.webPictures) return this.link(span.target, alt || span.target);
            const image = TM.h('img', {src: span.target, alt, title: span.title || '', class: 'picture', loading: 'lazy', referrerPolicy: 'no-referrer'});
            if (span.width) image.width = span.width;
            image.addEventListener('click', () => TM.showPicture(image.src));
            image.addEventListener('error', () => image.replaceWith(this.link(span.target, alt || span.target), TM.h('span.dim', ' The picture cannot be shown.')));
            return image;
        }
        const file = this.page.attachment(TM.decoded(span.target.replace(/^attachment:/i, '')));
        return file && TM.isPicture(file.name) ? this.attached(file, span.width) : this.link(span.target, alt || span.target);
    }
};
TM.decoded = text => { try { return decodeURIComponent(text); } catch { return text; } };
TM.isPicture = name => /\.(png|jpe?g|gif|bmp|webp|svg)$/i.test(name);

/** A picture over the whole window, until a click or a key. */
TM.showPicture = function (address) {
    const close = () => {
        shade.remove();
        removeEventListener('keydown', key, true);
    };
    const key = event => { event.stopPropagation(); event.preventDefault(); close(); };
    const shade = TM.h('div.picture-viewer', {onclick: close}, TM.h('img', {src: address, alt: ''}));
    document.body.append(shade);
    addEventListener('keydown', key, true);
};
