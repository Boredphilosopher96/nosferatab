import React, {useState, useEffect, useRef, useMemo, useId, createContext, useContext, Suspense, startTransition} from 'react';
import {createRoot} from 'react-dom/client';
import {createPortal, flushSync} from 'react-dom';
const Theme = createContext('light');
function Row({item, onRemove}) { return <li key={item} data-item={item}>{item} <button onClick={() => onRemove(item)}>x</button></li>; }
function App() {
  const [items, setItems] = useState(['a', 'b', 'c']);
  const [n, setN] = useState(0);
  const [text, setText] = useState('');
  const ref = useRef(null);
  useEffect(() => { log.push('effect ' + ref.current.tagName); return () => log.push('clean'); }, []);
  const total = useMemo(() => items.length * 2, [items]);
  return <Theme.Provider value="dark"><div id="app" ref={ref} className={n > 1 ? 'hot' : 'cold'} style={{color: 'red', marginTop: 4, '--x': 1}}>
    <button id="inc" onClick={() => setN(v => v + 1)}>n={n}</button>
    <button id="rev" onClick={() => setItems(i => [...i].reverse())}>rev</button>
    <input id="in" value={text} onChange={e => setText(e.target.value)} />
    <p id="echo">{text}</p>
    <ul>{items.map(i => <Row key={i} item={i} onRemove={x => setItems(l => l.filter(y => y !== x))} />)}</ul>
    <em>{total}</em><Themed/><svg viewBox="0 0 1 1"><circle r="1"/></svg>
    <span dangerouslySetInnerHTML={{__html: '<i>raw</i>'}} />
    {createPortal(<b id="portal">p</b>, document.body)}
  </div></Theme.Provider>;
}
function Themed() { return <u>{useContext(Theme)}</u>; }
window.log = [];
createRoot(document.getElementById('root')).render(<App/>);
