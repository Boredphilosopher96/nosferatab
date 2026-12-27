// Replaces WPT's own file of this name. Input and permissions go to the runner, which performs them over the
// Chrome DevTools Protocol, so that they are real input and not events made by script.
(() => {
  const waiting = new Map();
  window.__wptAsked = [];
  let next = 0;
  window.__wptDriverReply = (id, error, value) => {
    const w = waiting.get(id);
    waiting.delete(id);
    if (error) w.reject(new Error(error)); else w.resolve(value);
  };
  // The binding stands only in the page itself, so its frames ask through it.
  if (!window.__wptDriver && window !== top) return void Object.assign(window.test_driver_internal, top.test_driver_internal);
  const call = (method, args) => new Promise((resolve, reject) => {
    const id = ++next;
    waiting.set(id, { resolve, reject });
    window.__wptDriver(JSON.stringify({ id, method, args }));
  });
  // A point of a frame as a point of the top page.
  const offset = (win) => {
    let x = 0, y = 0;
    for (let w = win; w !== w.top; w = w.parent) {
      const f = w.frameElement, r = f.getBoundingClientRect();
      x += r.left + f.clientLeft; y += r.top + f.clientTop;
    }
    return { x, y };
  };
  const view = (element) => element.ownerDocument.defaultView;
  const center = (element) => {
    const w = view(element), r = element.getClientRects()[0] ?? element.getBoundingClientRect();
    const mid = (a, b, max) => (Math.max(0, Math.min(a, b)) + Math.min(max, Math.max(a, b))) / 2;
    const o = offset(w);
    return { x: Math.floor(mid(r.left, r.right, w.innerWidth) + o.x), y: Math.floor(mid(r.top, r.bottom, w.innerHeight) + o.y) };
  };
  const focus = (element) => {
    if (element.ownerDocument.activeElement === element) return;
    element.focus();
    if ('value' in element && typeof element.setSelectionRange === 'function') {
      try { element.setSelectionRange(element.value.length, element.value.length); } catch { /* not a text field */ }
    } else if (element.isContentEditable) {
      const s = view(element).getSelection();
      s.selectAllChildren(element); s.collapseToEnd();
    }
  };
  Object.assign(window.test_driver_internal, {
    in_automation: true,
    async click(element, at) {
      const o = offset(view(element));
      await call('click', { x: at.x + o.x, y: at.y + o.y });
    },
    async send_keys(element, keys) {
      if (element.localName === 'input' && element.type === 'file') throw new Error('files are not supported');
      focus(element);
      await call('keys', { keys });
    },
    async action_sequence(sources, context = null) {
      const base = offset(context ?? window);
      for (const s of sources) {
        for (const a of s.actions) {
          if (a.type !== 'pointerMove' && a.type !== 'scroll') continue;
          if (a.origin && typeof a.origin === 'object') {
            const c = center(a.origin);
            a.x = (a.x ?? 0) + c.x; a.y = (a.y ?? 0) + c.y; a.origin = 'viewport';
          } else if (a.origin !== 'pointer') { a.x = (a.x ?? 0) + base.x; a.y = (a.y ?? 0) + base.y; }
        }
      }
      await call('actions', { sources });
    },
    async delete_all_cookies() { await call('deleteCookies', {}); },
    async get_all_cookies() { return call('cookies', { url: location.href }); },
    async get_named_cookie(name) { return (await call('cookies', { url: location.href })).find((c) => c.name === name); },
    async set_permission({ descriptor, state }) { await call('permission', { descriptor, state, origin: location.origin }); },
    // The runner asks the accessibility tree about the element that it finds here.
    async get_computed_label(element) { window.__wptAsked.push(element); return call('computed', { index: window.__wptAsked.length - 1, field: 'name' }); },
    async get_computed_role(element) { window.__wptAsked.push(element); return call('computed', { index: window.__wptAsked.length - 1, field: 'role' }); },
    async get_window_rect() { return { x: screenX, y: screenY, width: outerWidth, height: outerHeight }; },
    async set_window_rect(rect) { await call('resize', rect); },
  });
})();
