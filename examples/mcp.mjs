// Talks to `nosferatab mcp` the way an agent's program does.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';

export class Mcp {
  constructor(browser, cwd, args = ['mcp']) {
    this.child = spawn(browser, args, { cwd, env: { ...process.env, PWD: cwd }, stdio: ['pipe', 'pipe', 'pipe'] });
    this.words = '';
    this.child.stderr.on('data', (d) => { this.words += d; });
    this.waiting = new Map();
    this.id = 0;
    const end = (why) => {
      this.ended = why;
      for (const { fail } of this.waiting.values()) fail(new Error(`${why}\n${this.words}`));
    };
    this.child.on('error', (e) => end(`can't start ${browser}: ${e.message}`));
    this.exited = new Promise((r) => this.child.on('exit', (code, signal) => { end(`nosferatab mcp ended with ${signal ?? code}`); r(); }));
    this.child.stdin.on('error', () => {});
    createInterface({ input: this.child.stdout }).on('line', (line) => {
      const m = JSON.parse(line);
      const w = this.waiting.get(m.id);
      this.waiting.delete(m.id);
      if (m.error) w?.fail(new Error(m.error.message));
      else w?.done(m.result);
    });
  }

  ask(method, params) {
    if (this.ended) return Promise.reject(new Error(this.ended));
    const id = ++this.id;
    const answer = new Promise((done, fail) => this.waiting.set(id, { done, fail }));
    this.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`);
    return answer;
  }

  async start() {
    await this.ask('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'examples', version: '1' } });
    this.child.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');
  }

  /// Answers { text, pictures, failed }.
  async call(name, args = {}) {
    const { content, isError } = await this.ask('tools/call', { name, arguments: args });
    return { text: content.map((c) => c.text ?? '').join('\n'), pictures: content.filter((c) => c.type === 'image').length, failed: !!isError };
  }

  async stop() {
    this.child.stdin.end();
    const late = setTimeout(() => this.child.kill('SIGKILL'), 3000);
    await this.exited;
    clearTimeout(late);
  }
}
