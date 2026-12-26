// Replaces WPT's own file of this name. Sends the results of a test page to the runner.
(() => {
  const scale = Number('%TIMEOUT_SCALE%');
  setup({ output: false, timeout_multiplier: scale });
  if (window !== window.top || window.opener) return;
  const started = [];
  add_test_state_callback((t) => { if (t.phase === t.phases.INITIAL || t.phase === t.phases.STARTED) started.push(t); });
  const pack = (tests, status) => JSON.stringify({
    status: status.status, message: status.message && String(status.message).slice(0, 500),
    tests: tests.map((t) => [t.name, t.status, t.status === 0 || !t.message ? '' : String(t.message).slice(0, 500)]),
  });
  // What is known when the runner gives up on a page that never completes.
  Object.defineProperty(window, '__wptPartial', { value: () => pack([...new Set(started)], { status: 2, message: 'stopped by the runner' }) });
  add_completion_callback((tests, status) => {
    const text = pack(tests, status);
    Object.defineProperty(window, '__wptResult', { value: text });
    if (typeof window.__wptReport === 'function') window.__wptReport(text);
  });
})();
