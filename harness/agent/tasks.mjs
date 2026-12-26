// What an agent does for each task, call by call. Both sides get their tools' cheapest sensible path,
// for an agent that doesn't know the page yet: it looks first, then acts on the references it saw.
//
// A step is [tool, arguments, what the answer must show]. `@button "Save"` in an argument stands for
// the reference on the newest line that holds `button "Save"`.
//
// `limits` are for Nosferatab, and checked with `cost.mjs --limits`.

export const TASKS = {
  todo: {
    goal: 'Add milk and eggs to a list, tick milk, and check the count.',
    page: 'todo.html',
    nosferatab: (url) => [
      ['open', { url }, 'textbox "New item"'],
      ['act', { steps: [
        { do: 'fill', target: '@textbox "New item"', text: 'milk' }, { do: 'press', key: 'Enter' },
        { do: 'fill', target: '@textbox "New item"', text: 'eggs' }, { do: 'press', key: 'Enter' },
      ] }, 'checkbox "eggs"'],
      ['act', { steps: [{ do: 'click', target: '@checkbox "milk"' }] }, '1 left'],
    ],
    playwright: (url) => [
      ['browser_navigate', { url }],
      ['browser_snapshot', {}, 'textbox "New item"'],
      ['browser_type', { target: '@textbox "New item"', text: 'milk', submit: true }],
      ['browser_type', { target: '@textbox "New item"', text: 'eggs', submit: true }],
      ['browser_snapshot', {}, 'checkbox "milk"'],
      ['browser_click', { target: '@checkbox "milk"' }],
      ['browser_snapshot', {}, '1 left'],
    ],
  },
  login: {
    goal: 'Sign in, where the server takes 300 ms to answer.',
    page: 'login.html',
    nosferatab: (url) => [
      ['open', { url }, 'textbox "Email"'],
      ['act', { steps: [
        { do: 'fill', target: '@textbox "Email"', text: 'ann@example.com' },
        { do: 'fill', target: '@textbox "Password"', text: 'open sesame' },
        { do: 'click', target: '@button "Sign in"' },
      ] }, 'Welcome back, Ann'],
    ],
    playwright: (url) => [
      ['browser_navigate', { url }],
      ['browser_snapshot', {}, 'textbox "Email"'],
      ['browser_fill_form', { fields: [
        { target: '@textbox "Email"', name: 'Email', type: 'textbox', value: 'ann@example.com' },
        { target: '@textbox "Password"', name: 'Password', type: 'textbox', value: 'open sesame' },
      ] }],
      ['browser_click', { target: '@button "Sign in"' }],
      ['browser_wait_for', { textGone: 'Signing in' }],
      ['browser_snapshot', {}, 'Welcome back, Ann'],
    ],
  },
  misplaced: {
    goal: 'Find out why the Save button sits lower than the others, down to the CSS rule.',
    page: 'misplaced.html',
    nosferatab: (url) => [
      ['open', { url }, 'button "Save"'],
      ['screenshot', {}],
      ['layout', { target: '@button "Save"' }, ':last-child'],
    ],
    playwright: (url) => [
      ['browser_navigate', { url }],
      ['browser_take_screenshot', {}],
      ['browser_snapshot', {}, 'button "Save"'],
      ['browser_evaluate', { target: '@button "Save"', function: "(el) => { const s = getComputedStyle(el), p = getComputedStyle(el.parentElement); return { box: el.getBoundingClientRect(), margin: s.margin, padding: s.padding, position: s.position, top: s.top, transform: s.transform, alignSelf: s.alignSelf, parent: { display: p.display, alignItems: p.alignItems, box: el.parentElement.getBoundingClientRect() } } }" }, '28px'],
      ['browser_evaluate', { target: '@button "Save"', function: "(el) => [...document.styleSheets].flatMap(s => [...s.cssRules]).filter(r => r.selectorText && el.matches(r.selectorText) && /margin/.test(r.cssText)).map(r => r.parentStyleSheet.href + ' ' + r.cssText)" }, ':last-child'],
    ],
  },
  table: {
    goal: 'Ship order 1150 in a table of 200 orders.',
    page: 'orders.html',
    nosferatab: (url) => [
      ['open', { url }, 'All orders'],
      ['snapshot', { find: 'Order 1150' }, 'button "Ship"'],
      ['act', { steps: [{ do: 'click', target: '@button "Ship"' }] }, '1 shipped'],
    ],
    playwright: (url) => [
      ['browser_navigate', { url }],
      ['browser_find', { text: 'Order 1150' }, 'Order 1150'],
      ['browser_click', { target: 'tr:has-text("Order 1150") >> role=button' }],
      ['browser_find', { text: 'shipped' }, '1 shipped'],
    ],
  },
  dashboard: {
    goal: 'In an analytics app with 100,000 rows: filter, find a row far down, sort a grid, switch views and the theme, and find what makes typing slow.',
    page: 'dashboard',
    // About a third above what a build of tools/build.sh took on Linux when they were set. CPU time has
    // twice the room, because machines differ.
    limits: { context: 8000, peakMB: 1200, cpuMs: 15_000 },
    nosferatab: (url) => [
      ['open', { url }, 'Pages 100,000 rows'],
      ['act', { steps: [{ do: 'click', target: 'button "google"' }, { do: 'click', target: 'button "bing"' }, { do: 'click', target: 'button "mobile"' }] }, '34,269 rows'],
      ['act', { steps: [{ do: 'click', target: 'button "Explorer"' }] }, 'of 13 columns'],
      ['act', { steps: [{ do: 'click', target: 'columnheader "Views"' }] }, 'ascending'],
      ['act', { steps: [{ do: 'click', target: 'button "Realtime"' }, { do: 'click', target: 'button "Next second"' }] }, 'Pages now'],
      ['act', { steps: [{ do: 'click', target: 'button "Overview"' }, { do: 'click', target: 'button "Dark"' }] }],
      ['perf', { profile: true }],
      ['act', { steps: [{ do: 'fill', target: 'textbox "Search pages"', text: 'docs' }] }, 'rows'],
      ['perf', {}, 'app.js'],
    ],
    playwright: (url) => [
      ['browser_navigate', { url }],
      ['browser_wait_for', { text: 'Pages 100,000 rows' }],
      ['browser_snapshot', {}, 'Pages 100,000 rows'],
      ['browser_click', { target: '@button "google"' }],
      ['browser_click', { target: '@button "bing"' }],
      ['browser_click', { target: '@button "mobile"' }],
      ['browser_find', { text: ' rows, ' }, '34,269 rows'],
      ['browser_click', { target: '@button "Explorer"' }],
      ['browser_snapshot', {}, 'columnheader "Views"'],
      ['browser_click', { target: '@columnheader "Views"' }],
      ['browser_snapshot', {}],
      ['browser_click', { target: '@button "Realtime"' }],
      ['browser_click', { target: 'role=button[name="Next second"]' }],
      ['browser_snapshot', {}, 'Pages now'],
      ['browser_click', { target: '@button "Overview"' }],
      ['browser_click', { target: 'role=button[name="Dark"]' }],
      ['browser_type', { target: 'role=textbox[name="Search pages"]', text: 'docs' }],
      ['browser_find', { text: ' rows, ' }, 'rows'],
    ],
  },
};
