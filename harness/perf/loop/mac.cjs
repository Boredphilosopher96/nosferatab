// Nosferatab says that it runs on a Mac, also on Linux, where Playwright sends Control for `ControlOrMeta`.
// With this it sends Meta there. On a Mac nobody needs it.
const real = process.platform
Object.defineProperty(process, 'platform', { configurable: true, enumerable: true, get: () => (/resolveSmartModifier/.test(new Error().stack.split('\n')[2] ?? '') ? 'darwin' : real) })
