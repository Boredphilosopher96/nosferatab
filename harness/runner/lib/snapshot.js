// Evaluated inside the page. Returns { geometry, styles }, the contents of geometry.json and styles.json
// as CONTRACT.md defines them. Plain DOM APIs only, so an engine that implements them can run this file
// unchanged instead of producing the format natively.
(() => {
  const SKIP = new Set(['HEAD', 'SCRIPT', 'STYLE', 'TEMPLATE', 'NOSCRIPT']);
  const base = new URL('..', document.baseURI).href; // fixtures/
  const num = (n) => Math.round(n * 10000) / 10000 || 0;
  const rect = (r) => [num(r.left), num(r.top), num(r.width), num(r.height)];

  const readStyle = (el, pseudo) => {
    const cs = getComputedStyle(el, pseudo);
    const out = {};
    for (let i = 0; i < cs.length; i++) {
      const name = cs[i];
      if (name.startsWith('--')) continue;
      out[name] = cs.getPropertyValue(name).replaceAll(base, '{fixtures}/');
    }
    return out;
  };

  const defaults = readStyle(document.documentElement);
  const delta = (style) => {
    const out = {};
    for (const name in style) if (style[name] !== defaults[name]) out[name] = style[name];
    return out;
  };

  const geometry = [];
  const styles = [];
  const visit = (el, parentPath, index) => {
    const tag = el.localName;
    const path = parentPath ? `${parentPath}>${tag}[${index}]` : tag;
    const entry = { path };
    if (el.id) entry.id = el.id;
    if (typeof el.className === 'string' && el.className) entry.class = el.className;
    entry.box = rect(el.getBoundingClientRect());
    const rects = [...el.getClientRects()].map(rect);
    if (rects.length !== 1) entry.rects = rects; // fragmented inline box, or no box at all
    entry.client = [el.clientLeft, el.clientTop, el.clientWidth, el.clientHeight];
    entry.scroll = [num(el.scrollLeft), num(el.scrollTop), el.scrollWidth, el.scrollHeight];

    const text = [];
    for (const node of el.childNodes) {
      if (node.nodeType !== Node.TEXT_NODE || !node.data.trim()) continue;
      const range = document.createRange();
      range.selectNodeContents(node);
      text.push({ text: node.data.trim().slice(0, 40), rects: [...range.getClientRects()].map(rect) });
    }
    if (text.length) entry.text = text;

    geometry.push(entry);

    const styled = { path, style: delta(readStyle(el)) };
    for (const pseudo of ['::before', '::after', '::marker']) {
      const cs = getComputedStyle(el, pseudo);
      const shown = pseudo === '::marker'
        ? getComputedStyle(el).display === 'list-item'
        : !['none', 'normal', ''].includes(cs.content);
      if (shown) (styled.pseudo ??= {})[pseudo] = delta(readStyle(el, pseudo));
    }
    styles.push(styled);

    const children = (root, prefix) => {
      let i = 0;
      for (const child of root.children) {
        i++;
        if (!SKIP.has(child.tagName)) visit(child, prefix, i);
      }
    };
    if (el.shadowRoot) children(el.shadowRoot, `${path}>#shadow`);
    children(el, path);
  };

  visit(document.documentElement, '', 1);
  return {
    geometry: {
      format: 1,
      viewport: { width: innerWidth, height: innerHeight, dpr: devicePixelRatio },
      title: document.title,
      elements: geometry,
    },
    styles: { format: 1, defaults, elements: styles },
  };
})()
