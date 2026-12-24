'use strict';
/* The notes and their links as a picture. The arrangement is that of src/core/Graph.cpp. */
{
    const {h} = TM, DISTANCE = 90;

    class GraphView {
        constructor(choose) {
            this.choose = choose;
            this.canvas = h('canvas.graph');
            this.graph = {nodes: [], edges: []};
            this.pointed = -1;
            this.fingers = new Map();
            this.scale = 1;
            this.left = this.top = 0;
            this.watch = new ResizeObserver(() => this.show());
            this.watch.observe(this.canvas);
            const place = event => { const box = this.canvas.getBoundingClientRect(); return [event.clientX - box.left, event.clientY - box.top]; };
            this.canvas.addEventListener('pointerdown', event => {
                this.canvas.setPointerCapture(event.pointerId);
                this.fingers.set(event.pointerId, place(event));
                if (this.fingers.size === 1) { this.moved = false; this.from = place(event); }
            });
            this.canvas.addEventListener('pointermove', event => {
                const [x, y] = place(event), before = this.fingers.get(event.pointerId);
                if (!before) {
                    const found = this.at(x, y);
                    if (found !== this.pointed) { this.pointed = found; this.canvas.style.cursor = found >= 0 && this.graph.nodes[found].note ? 'pointer' : ''; this.draw(); }
                    return;
                }
                if (this.fingers.size === 2) {
                    const [other] = [...this.fingers].filter(([id]) => id !== event.pointerId).map(([, at]) => at);
                    this.zoom(Math.hypot(x - other[0], y - other[1]) / Math.max(1, Math.hypot(before[0] - other[0], before[1] - other[1])), other[0], other[1]);
                    this.moved = true;
                } else if (this.moved || Math.hypot(x - this.from[0], y - this.from[1]) >= 4) {
                    this.moved = this.fixed = true;
                    this.left += x - before[0];
                    this.top += y - before[1];
                    this.draw();
                }
                this.fingers.set(event.pointerId, [x, y]);
            });
            const up = event => {
                const isLast = this.fingers.delete(event.pointerId) && !this.fingers.size, found = this.at(...place(event));
                if (event.type === 'pointerup' && isLast && !this.moved && event.button === 0 && found >= 0 && this.graph.nodes[found].note) this.choose(this.graph.nodes[found].note);
            };
            this.canvas.addEventListener('pointerup', up);
            this.canvas.addEventListener('pointercancel', up);
            this.canvas.addEventListener('wheel', event => { event.preventDefault(); if (event.deltaY) this.zoom(event.deltaY < 0 ? 1.2 : 1 / 1.2, ...place(event)); }, {passive: false});
        }
        zoom(by, x, y) {
            const before = this.scale;
            this.scale = Math.max(0.05, Math.min(5, before * by));
            this.left = x - (x - this.left) * this.scale / before; // what is under the mouse stays there
            this.top = y - (y - this.top) * this.scale / before;
            this.fixed = true;
            this.draw();
        }
        set(graph, middle) {
            this.graph = graph;
            this.middle = middle;
            this.pointed = -1;
            this.fixed = false;
            this.heat = 1;
            this.move();
        }
        fit() { this.fixed = false; this.show(); }
        step() {
            const {nodes, edges} = this.graph;
            if (this.heat <= 0 || nodes.length < 2) return false;
            const fx = new Float64Array(nodes.length), fy = new Float64Array(nodes.length);
            for (let i = 0; i < nodes.length; ++i)
                for (let j = i + 1; j < nodes.length; ++j) {
                    let dx = nodes[i].x - nodes[j].x, dy = nodes[i].y - nodes[j].y;
                    const push = DISTANCE * DISTANCE / Math.max(1, dx * dx + dy * dy);
                    dx *= push; dy *= push;
                    fx[i] += dx; fy[i] += dy; fx[j] -= dx; fy[j] -= dy;
                }
            for (const {from, to, kind} of edges) {
                const dx = nodes[from].x - nodes[to].x, dy = nodes[from].y - nodes[to].y, pull = Math.hypot(dx, dy) / DISTANCE * (kind === 'link' ? 1 : 0.6);
                fx[from] -= dx * pull; fy[from] -= dy * pull; fx[to] += dx * pull; fy[to] += dy * pull;
            }
            const most = DISTANCE * this.heat * 0.5;
            nodes.forEach((node, i) => {
                const x = fx[i] - node.x * 0.6, y = fy[i] - node.y * 0.6, length = Math.hypot(x, y);
                if (length < 1e-9) return;
                node.x += x * Math.min(length, most) / length;
                node.y += y * Math.min(length, most) / length;
            });
            this.heat -= 1 / 220;
            return this.heat > 0;
        }
        move() {
            cancelAnimationFrame(this.frame);
            const end = performance.now() + 10;
            let more = true;
            do more = this.step(); while (more && performance.now() < end);
            this.show();
            if (more) this.frame = requestAnimationFrame(() => this.move());
        }
        show() {
            const {nodes} = this.graph, width = this.canvas.clientWidth, height = this.canvas.clientHeight;
            if (!width || !height) return;
            const ratio = devicePixelRatio || 1;
            if (this.canvas.width !== Math.round(width * ratio) || this.canvas.height !== Math.round(height * ratio)) { this.canvas.width = Math.round(width * ratio); this.canvas.height = Math.round(height * ratio); }
            if (!this.fixed && nodes.length) {
                let [x1, y1, x2, y2] = [1e9, 1e9, -1e9, -1e9];
                for (const {x, y} of nodes) { x1 = Math.min(x1, x); x2 = Math.max(x2, x); y1 = Math.min(y1, y); y2 = Math.max(y2, y); }
                const margin = Math.min(50, width / 8);
                this.scale = Math.max(0.05, Math.min(1.4, (width - 2 * margin) / Math.max(1, x2 - x1), (height - 2 * margin) / Math.max(1, y2 - y1)));
                this.left = width / 2 - (x1 + x2) / 2 * this.scale;
                this.top = height / 2 - (y1 + y2) / 2 * this.scale;
            }
            this.draw();
        }
        radius(node) { return node.note ? 3.5 + Math.min(6, Math.sqrt(node.links) * 1.6) : 7; }
        at(x, y) {
            let found = -1, nearest = 1e9;
            this.graph.nodes.forEach((node, i) => {
                const away = Math.hypot(this.left + node.x * this.scale - x, this.top + node.y * this.scale - y);
                if (away < nearest && away < this.radius(node) + 6) { nearest = away; found = i; }
            });
            return found;
        }
        draw() {
            const {nodes, edges} = this.graph, context = this.canvas.getContext('2d'), width = this.canvas.clientWidth, height = this.canvas.clientHeight, ratio = devicePixelRatio || 1;
            const style = getComputedStyle(this.canvas), text = style.getPropertyValue('--md-text'), link = style.getPropertyValue('--md-link'), missing = style.getPropertyValue('--md-missing');
            const px = node => this.left + node.x * this.scale, py = node => this.top + node.y * this.scale, pointed = this.pointed;
            context.setTransform(ratio, 0, 0, ratio, 0, 0);
            context.clearRect(0, 0, width, height);
            // The one under the mouse stands out with its neighbours.
            const bright = nodes.map((_, i) => pointed < 0 || i === pointed);
            if (pointed >= 0) for (const {from, to} of edges) if (from === pointed || to === pointed) bright[from] = bright[to] = true;
            for (const {from, to, kind} of edges) {
                const here = from === pointed || to === pointed;
                context.strokeStyle = here ? link : text;
                context.globalAlpha = here ? 0.9 : pointed >= 0 ? 0.1 : kind === 'link' ? 0.35 : 0.2;
                context.lineWidth = here ? 1.6 : 1;
                context.setLineDash(kind === 'link' ? [] : [3, 3]);
                context.beginPath();
                context.moveTo(px(nodes[from]), py(nodes[from]));
                context.lineTo(px(nodes[to]), py(nodes[to]));
                context.stroke();
            }
            context.setLineDash([]);
            nodes.forEach((node, i) => {
                context.globalAlpha = bright[i] ? 1 : 0.25;
                context.fillStyle = !node.note ? text : node.note === this.middle ? missing : link;
                context.beginPath();
                context.arc(px(node), py(node), this.radius(node), 0, 2 * Math.PI);
                context.fill();
            });
            // Names, those with many links first, as long as they do not lie on each other.
            const taken = [], size = 11.5;
            context.font = `${size}px ${style.fontFamily}`;
            context.textAlign = 'center';
            context.fillStyle = text;
            context.globalAlpha = 1;
            const name = (node, always) => {
                const x = px(node), y = py(node) + this.radius(node) + size;
                if (x < 0 || x > width || y < 0 || y > height + size) return;
                const title = TM.shortened(node.title, 32), half = context.measureText(title).width / 2, box = [x - half, y - size, x + half, y + size * 0.3];
                if (!always && taken.some(each => box[0] < each[2] && box[2] > each[0] && box[1] < each[3] && box[3] > each[1])) return;
                taken.push(box);
                context.fillText(title, x, y);
            };
            if (pointed >= 0) name(nodes[pointed], true);
            nodes.forEach((node, i) => { if (i !== pointed && bright[i]) name(node, !node.note || node.note === this.middle); });
        }
        close() {
            cancelAnimationFrame(this.frame);
            this.watch.disconnect();
        }
    }

    /** Gives the note that was clicked, or null. */
    TM.showGraph = async function (note) {
        const {app} = TM;
        let view, scope = 'tree', parents = false;
        const counts = h('span.dim');
        const update = async () => {
            const found = await app.attempt(() => TM.api.get('/graph', {scope, note: scope === 'around' ? note : '', tree: scope === 'tree' ? app.treeId : '', parents: parents ? 'true' : ''}));
            if (!found) return;
            const notes = found.nodes.filter(node => node.note).length, links = found.edges.filter(edge => edge.kind === 'link').length;
            counts.textContent = `${TM.plural(notes, 'note')}, ${TM.plural(links, 'link')}` + (found.left_out ? `, ${found.left_out} more are left out` : '');
            view.set(found, note);
        };
        const chosen = await TM.dialog({title: 'Graph of notes', wide: true, className: 'graph-dialog'}, done => {
            view = new GraphView(done);
            update();
            return [h('div.line.wrap', TM.choice([['tree', 'This tree'], ['all', 'All trees'], ...(note ? [['around', 'Around this note']] : [])], scope, value => { scope = value; update(); }), TM.check('Parents and children', parents, value => { parents = value; update(); }),
                TM.tool('Show all of it', 'Fits the graph into the window', () => view.fit()), TM.spring(), counts), view.canvas, h('div.dim.small', 'The wheel or two fingers make it larger or smaller, dragging moves it, a click on a note opens it.')];
        });
        view.close();
        return chosen;
    };
}
