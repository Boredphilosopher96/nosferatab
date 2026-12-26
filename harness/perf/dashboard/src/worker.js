import { answer } from './totals.js';

self.onmessage = ({ data }) => {
  const found = answer(data);
  if (found) self.postMessage(found);
};
