Production builds of web frameworks, as pages ship them. `native/v8_tests/frameworks_tests.blood` runs them.

- `vue.global.prod.js`: Vue 3.5.48 from npm, unchanged. MIT, see `LICENSE.vue`.
- `react-app.js`: React and React DOM 19.3.1 from npm, bundled with `native/v8/frameworks/react.jsx`.
  MIT, see `LICENSE.react`. To make it again, install `react`, `react-dom` and `esbuild` beside a copy
  of `react.jsx` and run:

      npx esbuild react.jsx --bundle --minify --define:process.env.NODE_ENV=\"production\" --outfile=react-app.js
