// Replaces WPT's own file of this name. Sends the results of a test page to the runner.
(() => {
  setup({ output: false, timeout_multiplier: window.__wptScale ?? 1 });
  if (window !== window.top || window.opener) return;
  const started = [];
  add_test_state_callback((t) => { if (t.phase === t.phases.INITIAL || t.phase === t.phases.STARTED) started.push(t); });
  // The end of a long message is where check-layout-th.js puts the numbers.
  const short = (s) => (s.length > 600 ? `${s.slice(0, 200)} … ${s.slice(-400)}` : s);
  const pack = (tests, status) => JSON.stringify({
    status: status.status, message: status.message && short(String(status.message)),
    tests: tests.map((t) => [t.name, t.status, t.status === 0 || !t.message ? '' : short(String(t.message))]),
  });
  // What is known when the runner gives up on a page that never completes.
  Object.defineProperty(window, '__wptPartial', { value: () => pack([...new Set(started)], { status: 2, message: 'stopped by the runner' }) });
  add_completion_callback((tests, status) => {
    const text = pack(tests, status);
    Object.defineProperty(window, '__wptResult', { value: text });
    if (typeof window.__wptReport === 'function') window.__wptReport(text);
  });
})();
