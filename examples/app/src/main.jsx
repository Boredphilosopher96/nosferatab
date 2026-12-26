import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import App from './App.jsx';
import './app.css';

const query = new URLSearchParams(location.search);

// Version 2 of the page differs in one style sheet, and has a mistake in it.
if (query.get('v') === '2') await import('./toolbar-v2.css');
else await import('./toolbar.css');

createRoot(document.getElementById('root')).render(
  <StrictMode>
    <App slow={query.has('slow')} />
  </StrictMode>,
);
