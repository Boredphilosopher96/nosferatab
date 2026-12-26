// Pairs the answers of a browser with the commands that asked for them, over any way to send a message.
// Whoever extends it gives `tell(message)`, calls `take(message)` for each one that arrives, and `fail`.
export class Peer {
  pending = new Map();
  waiters = new Map(); // An event's name, and what to call each time it arrives.
  nextId = 0;

  send(method, params = {}, more = {}) {
    const id = ++this.nextId;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject, method });
      this.tell({ id, method, params, ...more });
    });
  }

  take(m) {
    const p = m.id === undefined ? undefined : this.pending.get(m.id);
    if (!p) { this.waiters.get(m.method)?.(m.params); return; }
    this.pending.delete(m.id);
    if (m.error) p.reject(new Error(`${p.method}: ${m.error.message}`)); else p.resolve(m.result);
  }

  fail(why) { for (const p of this.pending.values()) p.reject(why); this.pending.clear(); }
}
