// What `?slow=1` uses, with two common mistakes: it writes to the page and measures it again for every
// tenth row, and it builds a regular expression for each letter.
export function slowFilter(rows, text) {
  const main = document.querySelector('main');
  const found = [];
  rows.forEach((row, i) => {
    if (i % 10 === 0) {
      main.style.paddingBottom = `${i % 20 ? 24 : 25}px`;
      row.width = main.offsetHeight;
    }
    if (matches(row, text)) found.push(row);
  });
  main.style.paddingBottom = '';
  return found;
}

function matches(row, text) {
  const words = `${row.path} ${row.source}`;
  for (let at = 0; at < words.length; at++) {
    if (new RegExp(`^${text}`, 'i').test(words.slice(at))) return true;
  }
  return false;
}
