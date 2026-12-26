// What `?slow=1` uses, with two common mistakes: it writes to the page and measures it again for every
// tenth row, and it builds a regular expression for each row.
export function slowFilter(rows, text) {
  const main = document.querySelector('main');
  const found = [];
  rows.forEach((row, i) => {
    if (i % 10 === 0) {
      main.style.paddingBottom = `${i % 20 ? 24 : 25}px`;
      row.width = main.offsetHeight;
    }
    const words = `${row.path} ${row.source}`.split('');
    if (words.some((_, at) => new RegExp(`^${text}`, 'i').test(words.slice(at).join('')))) found.push(row);
  });
  main.style.paddingBottom = '';
  return found;
}
