'use strict';
/* What the tool bar and the keys do to a text. Changes go through the browser, so that it can undo them. */
{
    /** Puts @p text in the place of a part of the field and selects from @p select to @p end of it (in the whole text). */
    function replace(field, begin, end, text, select, until) {
        field.focus();
        field.setSelectionRange(begin, end);
        const isSame = field.value.slice(begin, end) === text;
        if (!isSame) {
            const worked = text === '' ? document.execCommand('delete') : document.execCommand('insertText', false, text);
            if (!worked || field.value.slice(begin, begin + text.length) !== text) {
                field.setRangeText(text, begin, end, 'end');
                field.dispatchEvent(new Event('input', {bubbles: true}));
            }
        }
        field.setSelectionRange(select === undefined ? begin + text.length : select, until === undefined ? (select === undefined ? begin + text.length : select) : until);
    }
    const lineStart = (text, at) => text.lastIndexOf('\n', at - 1) + 1;
    const lineEnd = (text, at) => { const end = text.indexOf('\n', at); return end < 0 ? text.length : end; };

    /** **bold** and the like, or away with it. */
    function wrap(field, mark) {
        const {value, selectionStart: from, selectionEnd: to} = field, size = mark.length;
        const isIt = (begin, end) => value.slice(begin - size, begin) === mark && value.slice(end, end + size) === mark && (mark !== '*' || (value[begin - 2] !== '*' && value[end + 1] !== '*') || value.slice(begin - 3, begin) === '***');
        if (isIt(from, to)) return replace(field, from - size, to + size, value.slice(from, to), from - size, to - size);
        const chosen = value.slice(from, to);
        if (chosen.length > 2 * size && chosen.startsWith(mark) && chosen.endsWith(mark) && !(mark === '*' && chosen.startsWith('**') && !chosen.startsWith('***')))
            return replace(field, from, to, chosen.slice(size, -size), from, to - 2 * size);
        replace(field, from, to, mark + chosen + mark, from + size, to + size);
    }

    /** Changes the lines of the selection. @p change gets each line and its number. */
    function lines(field, change) {
        const {value, selectionStart: from, selectionEnd: to} = field;
        const begin = lineStart(value, from), end = lineEnd(value, to > from && value[to - 1] === '\n' ? to - 1 : to);
        const before = value.slice(begin, end).split('\n'), after = change(before);
        const text = after.join('\n');
        if (from === to) {
            const at = Math.max(begin, from + after[0].length - before[0].length);
            replace(field, begin, end, text, at);
        } else replace(field, begin, end, text, begin, begin + text.length);
    }
    const LIST = /^(\s*)(?:[-*+] \[[ xX]\] |[-*+] |\d+[.)] )/;
    const without = line => line.replace(LIST, '$1');
    function list(field, isIt, mark) {
        lines(field, all => {
            const full = all.filter(line => line.trim());
            const off = full.length > 0 && full.every(line => isIt.test(line));
            let number = 0;
            return all.map(line => {
                if (!line.trim() && all.length > 1) return line;
                const bare = without(line), [indent] = /^\s*/.exec(bare);
                return off ? bare : indent + mark(++number) + bare.slice(indent.length);
            });
        });
    }
    function heading(field, wanted) {
        lines(field, all => all.map(line => {
            const [, signs = '', text = ''] = /^(#{0,6}) ?(.*)$/.exec(line) || [];
            const isHeading = /^#{1,6} /.test(line) || /^#{1,6}$/.test(line), present = isHeading ? signs.length : 0, rest = isHeading ? text : line;
            const level = wanted === 'next' ? (present + 1) % 7 : wanted === present ? 0 : wanted;
            return level ? '#'.repeat(level) + ' ' + rest : rest;
        }));
    }
    /** A block of its own, with empty lines around it. */
    function block(field, text, select, until) {
        const {value, selectionStart: from, selectionEnd: to} = field;
        const before = value.slice(0, from), after = value.slice(to);
        const lead = !before.trim() ? '' : before.endsWith('\n\n') ? '' : before.endsWith('\n') ? '\n' : '\n\n';
        const tail = after.startsWith('\n\n') ? '' : after.startsWith('\n') ? '\n' : '\n\n';
        const at = from + lead.length;
        replace(field, from, to, lead + text + tail, select === undefined ? at + text.length : at + select, until === undefined ? undefined : at + until);
    }

    // --- tables ---------------------------------------------------------------------------------------------------

    /** The cells of a line; "\|" ends none, and neither does one in code. */
    function cellsOf(line) {
        const cells = [];
        let cell = '', code = false;
        const text = line.trim();
        for (let i = text.startsWith('|') ? 1 : 0; i < text.length; ++i) {
            if (text[i] === '\\' && i + 1 < text.length) { cell += text[i] + text[++i]; continue; }
            if (text[i] === '`') code = !code && text.indexOf('`', i + 1) > 0;
            if (text[i] === '|') { cells.push(cell.trim()); cell = ''; } else cell += text[i];
        }
        if (cell.trim() || !text.endsWith('|')) cells.push(cell.trim());
        return cells;
    }
    const isDivision = line => /^\s*\|?\s*:?-+:?\s*(\|\s*:?-+:?\s*)*\|?\s*$/.test(line) && line.includes('-');
    /** The table around the caret: its rows of cells, how the columns are aligned, and where the caret is. */
    function tableAt(field) {
        const {value, selectionStart: caret} = field, all = value.split('\n');
        let line = value.slice(0, caret).split('\n').length - 1;
        const hasBar = i => i >= 0 && i < all.length && /(^|[^\\])\|/.test(all[i]);
        if (!hasBar(line)) return null;
        let first = line, last = line;
        while (hasBar(first - 1)) --first;
        while (hasBar(last + 1)) ++last;
        let head = -1;
        for (let i = first; i < last; ++i) if (isDivision(all[i + 1]) && !isDivision(all[i])) { head = i; break; }
        if (head < 0 || line < head || (value.slice(0, value.length).split('\n').slice(0, head).join('\n').match(/^```/gm) || []).length % 2) return null;
        const begin = all.slice(0, head).join('\n').length + (head ? 1 : 0);
        const division = cellsOf(all[head + 1]);
        const rows = all.slice(head, last + 1).filter((_, i) => i !== 1).map(cellsOf);
        const width = Math.max(division.length, ...rows.map(row => row.length));
        for (const row of rows) while (row.length < width) row.push('');
        const aligns = [...division.map(cell => (cell.startsWith(':') ? 1 : 0) + (cell.endsWith(':') ? 2 : 0))];
        while (aligns.length < width) aligns.push(0);
        const start = lineStart(value, caret);
        const column = Math.max(0, Math.min(width - 1, cellsOf(value.slice(start, caret) + '\u0001').length - 1));
        return {begin, end: begin + all.slice(head, last + 1).join('\n').length, rows, aligns, row: line === head ? 0 : Math.max(0, line - head - 1), column};
    }
    const widthOf = text => [...text].reduce((sum, letter) => sum + (/\p{Extended_Pictographic}|[\u1100-\u115f\u2e80-\ua4cf\uac00-\ud7a3\uf900-\ufaff\uff00-\uff60]/u.test(letter) ? 2 : /\p{M}/u.test(letter) ? 0 : 1), 0);
    /** Writes a table with its columns below each other and selects a cell. */
    function writeTable(field, table, row, column, whole = true) {
        const widths = table.aligns.map((_, i) => Math.max(3, ...table.rows.map(cells => widthOf(cells[i]))));
        const line = cells => '| ' + cells.map((cell, i) => {
            const room = widths[i] - widthOf(cell), left = table.aligns[i] === 2 ? room : table.aligns[i] === 3 ? Math.floor(room / 2) : 0;
            return ' '.repeat(left) + cell + ' '.repeat(room - left);
        }).join(' | ') + ' |';
        const division = '|' + table.aligns.map((align, i) => (align & 1 ? ':' : '-') + '-'.repeat(widths[i]) + (align & 2 ? ':' : '-')).join('|') + '|';
        const all = [line(table.rows[0]), division, ...table.rows.slice(1).map(line)];
        const text = all.join('\n');
        const wanted = Math.max(0, Math.min(row, table.rows.length - 1)), at = Math.max(0, Math.min(column, table.aligns.length - 1));
        const number = wanted === 0 ? 0 : wanted + 1;
        let place = table.begin + all.slice(0, number).join('\n').length + (number ? 1 : 0) + 2;
        for (let i = 0; i < at; ++i) place += table.rows[wanted][i].length + widths[i] - widthOf(table.rows[wanted][i]) + 3;
        const cell = table.rows[wanted][at], room = widths[at] - widthOf(cell);
        place += table.aligns[at] === 2 ? room : table.aligns[at] === 3 ? Math.floor(room / 2) : 0;
        replace(field, table.begin, table.end, text, place, whole ? place + cell.length : place);
    }
    TM.editTable = function (field, action) {
        const table = tableAt(field);
        if (!table) return false;
        let {rows, aligns, row, column} = table;
        const empty = () => aligns.map(() => '');
        const swap = (cells, a, b) => { [cells[a], cells[b]] = [cells[b], cells[a]]; };
        switch (action) {
        case 'align': break;
        case 'rowAbove': rows.splice(Math.max(1, row), 0, empty()); row = Math.max(1, row); break;
        case 'rowBelow': rows.splice(row + 1, 0, empty()); ++row; column = 0; break;
        case 'rowUp': if (row < 2) return true; swap(rows, row, row - 1); --row; break;
        case 'rowDown': if (row < 1 || row === rows.length - 1) return true; swap(rows, row, row + 1); ++row; break;
        case 'deleteRow': if (row < 1) return true; rows.splice(row, 1); row = Math.min(row, rows.length - 1); break;
        case 'columnLeft': case 'columnRight': column += action === 'columnRight' ? 1 : 0; rows.forEach(cells => cells.splice(column, 0, '')); aligns.splice(column, 0, 0); break;
        case 'moveLeft': if (!column) return true; [...rows, aligns].forEach(cells => swap(cells, column, column - 1)); --column; break;
        case 'moveRight': if (column === aligns.length - 1) return true; [...rows, aligns].forEach(cells => swap(cells, column, column + 1)); ++column; break;
        case 'deleteColumn': if (aligns.length < 2) return true; [...rows, aligns].forEach(cells => cells.splice(column, 1)); break;
        case 'left': aligns[column] = 1; break;
        case 'center': aligns[column] = 3; break;
        case 'right': aligns[column] = 2; break;
        case 'next':
            if (++column === aligns.length) { column = 0; if (++row === rows.length) rows.push(empty()); }
            break;
        case 'before':
            if (--column < 0) { if (!row) { column = 0; break; } column = aligns.length - 1; --row; }
            break;
        }
        writeTable(field, {...table, rows, aligns}, row, column);
        return true;
    };

    // --- the actions ----------------------------------------------------------------------------------------------

    TM.format = function (field, what) {
        const {value, selectionStart: from, selectionEnd: to} = field, chosen = value.slice(from, to);
        const level = /^heading(\d)$/.exec(what);
        if (level) return heading(field, Number(level[1]));
        switch (what) {
        case 'bold': return wrap(field, '**');
        case 'italic': return wrap(field, '*');
        case 'strike': return wrap(field, '~~');
        case 'code': return wrap(field, '`');
        case 'nextHeading': return heading(field, 'next');
        case 'bullets': return list(field, /^\s*[-*+] (?!\[[ xX]\] )/, () => '- ');
        case 'numbers': return list(field, /^\s*\d+[.)] /, number => number + '. ');
        case 'tasks': return list(field, /^\s*[-*+] \[[ xX]\] /, () => '- [ ] ');
        case 'quote': return lines(field, all => all.every(line => line.startsWith('>')) ? all.map(line => line.replace(/^> ?/, '')) : all.map(line => '> ' + line));
        case 'rule': return block(field, '---');
        case 'table': return block(field, '| Column | Column |\n|--------|--------|\n|        |        |', 2, 8);
        case 'codeBlock': return block(field, '```\n' + chosen + (chosen.endsWith('\n') || !chosen ? '' : '\n') + (chosen ? '' : '\n') + '```', 3);
        case 'link': {
            if (/^https?:\/\/\S+$/.test(chosen)) return replace(field, from, to, `[](${chosen})`, from + 1);
            const text = chosen || 'text';
            return replace(field, from, to, `[${text}](https://)`, from + text.length + 3, from + text.length + 11);
        }
        }
    };
    TM.insert = (field, text) => replace(field, field.selectionStart, field.selectionEnd, text);
    TM.replaceText = replace;

    /** Whether the caret is in a block of code or between backticks: nothing is suggested there. */
    TM.isInCode = function (text, at) {
        const before = text.slice(0, at), line = before.slice(before.lastIndexOf('\n') + 1);
        return (before.match(/^ {0,3}(```|~~~)/gm) || []).length % 2 === 1 || (line.match(/`/g) || []).length % 2 === 1;
    };

    /** Keys that do more in a text than to write a letter. True if it was one. */
    TM.editKey = function (field, event) {
        const {value, selectionStart: from, selectionEnd: to} = field;
        if (event.key === 'Tab' && !event.ctrlKey && !event.altKey && !event.metaKey) {
            if (TM.editTable(field, event.shiftKey ? 'before' : 'next')) return true;
            if (event.shiftKey) lines(field, all => all.map(line => line.replace(/^( {1,4}|\t)/, '')));
            else if (from !== to || LIST.test(value.slice(lineStart(value, from), from) + ' ')) lines(field, all => all.map(line => line ? '    ' + line : line));
            else replace(field, from, to, '    ');
            return true;
        }
        if (event.key === 'Enter' && (event.ctrlKey || event.metaKey)) return TM.editTable(field, 'rowBelow');
        if (event.key === 'Enter' && !event.shiftKey && !event.altKey && from === to && !TM.isInCode(value, from)) {
            const line = value.slice(lineStart(value, from), from);
            const item = /^(\s*)(?:([-*+]) |(\d+)([.)]) )(\[[ xX]\] )?/.exec(line), quote = /^(?:> ?)+/.exec(line);
            const mark = item ? item[0] : quote ? quote[0] : '';
            if (!mark) return false;
            if (line.length === mark.length && !value.slice(from, lineEnd(value, from)).trim()) {
                replace(field, from - mark.length, from, ''); // an empty item ends the list
                return true;
            }
            replace(field, from, to, '\n' + (item ? item[1] + (item[2] ? item[2] + ' ' : Number(item[3]) + 1 + item[4] + ' ') + (item[5] ? '[ ] ' : '') : mark));
            return true;
        }
        return false;
    };

    /** The rows of a text with values between commas, semicolons or tabs. */
    TM.csv = function (text) {
        const first = text.slice(0, text.indexOf('\n') < 0 ? undefined : text.indexOf('\n'));
        const separator = ['\t', ';', ','].map(each => [first.split(each).length, each]).sort((a, b) => b[0] - a[0])[0][1];
        const rows = [[]];
        let cell = '', quoted = false;
        for (let i = 0; i < text.length; ++i) {
            const letter = text[i];
            if (quoted) {
                if (letter === '"' && text[i + 1] === '"') { cell += '"'; ++i; } else if (letter === '"') quoted = false;
                else cell += letter;
            } else if (letter === '"' && !cell) quoted = true;
            else if (letter === separator) { rows[rows.length - 1].push(cell); cell = ''; }
            else if (letter === '\n') { rows[rows.length - 1].push(cell); cell = ''; rows.push([]); }
            else if (letter !== '\r') cell += letter;
        }
        rows[rows.length - 1].push(cell);
        return rows.filter(row => row.some(each => each.trim()));
    };
    TM.tableOf = function (rows) {
        const width = Math.max(...rows.map(row => row.length)), line = row => '| ' + Array.from({length: width}, (_, i) => (row[i] || '').trim().replace(/\|/g, '\\|').replace(/\s*\n\s*/g, ' ')).join(' | ') + ' |';
        return [line(rows[0]), '|' + ' --- |'.repeat(width), ...rows.slice(1).map(line)].join('\n');
    };
}
