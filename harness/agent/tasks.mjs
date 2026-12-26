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
};
