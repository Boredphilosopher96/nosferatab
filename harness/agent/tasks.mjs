// What an agent does for each task, call by call. Both sides get their tools' cheapest sensible path,
// for an agent that doesn't know the page yet: it looks first, then acts on the references it saw.
//
// A step is [tool, arguments, what the answer must show]. `@button "Save"` in an argument stands for
// the reference on the newest line that holds `button "Save"`.

export const TASKS = {
  todo: {
    goal: 'Add milk and eggs to a list, tick milk, and check the count.',
    page: 'todo.html',
    nosferatab: (url) => [
      ['open', { url }],
      ['snapshot', {}, 'textbox "New item"'],
      ['act', { do: 'fill', target: '@textbox "New item"', text: 'milk' }],
      ['act', { do: 'press', key: 'Enter' }, 'checkbox "milk"'],
      ['act', { do: 'fill', target: '@textbox "New item"', text: 'eggs' }],
      ['act', { do: 'press', key: 'Enter' }, 'checkbox "eggs"'],
      ['act', { do: 'click', target: '@checkbox "milk"' }, '1 left'],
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
      ['open', { url }],
      ['snapshot', {}, 'textbox "Email"'],
      ['act', { do: 'fill', target: '@textbox "Email"', text: 'ann@example.com' }],
      ['act', { do: 'fill', target: '@textbox "Password"', text: 'open sesame' }],
      ['act', { do: 'click', target: '@button "Sign in"' }],
      ['advance', { ms: 1000 }, 'Welcome back, Ann'],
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
      ['open', { url }],
      ['screenshot', {}],
      ['snapshot', {}, 'button "Save"'],
      ['layout', { target: '@button "Save"' }, '28'],
      ['style', { target: '@button "Save"', properties: ['margin-top'] }, ':last-child'],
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
      ['open', { url }],
      ['snapshot', {}, 'Order 1150'],
      ['act', { do: 'click', target: 'tr:has(a[href="#o1150"]) button' }, '1 shipped'],
    ],
    playwright: (url) => [
      ['browser_navigate', { url }],
      ['browser_find', { text: 'Order 1150' }, 'Order 1150'],
      ['browser_click', { target: 'tr:has-text("Order 1150") >> role=button' }],
      ['browser_find', { text: 'shipped' }, '1 shipped'],
    ],
  },
};
