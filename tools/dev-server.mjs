import http from 'node:http';
import { readFile, stat } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../docs/', import.meta.url));
const args = process.argv.slice(2);
let host = '127.0.0.1';
let port = 7100;
for (let i = 0; i < args.length; i++) {
  const arg = args[i];
  if (arg === '--host' || arg === '-H') host = args[++i] || host;
  else if (arg.startsWith('--host=')) host = arg.slice(7) || host;
  else if (arg === '--port' || arg === '-p') port = Number(args[++i]);
  else if (arg.startsWith('--port=')) port = Number(arg.slice(7));
}
if (!Number.isInteger(port) || port < 0 || port > 65535) throw new Error('Invalid port');

const types = {
  '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8',
  '.json': 'application/json; charset=utf-8', '.wasm': 'application/wasm',
  '.bin': 'application/octet-stream', '.elf': 'application/octet-stream',
  '.png': 'image/png', '.svg': 'image/svg+xml', '.txt': 'text/plain; charset=utf-8',
};

const server = http.createServer(async (req, res) => {
  try {
    if (req.method !== 'GET' && req.method !== 'HEAD') {
      res.writeHead(405, { Allow: 'GET, HEAD' }); res.end(); return;
    }
    const pathname = decodeURIComponent(new URL(req.url, 'http://localhost').pathname);
    let file = path.resolve(root, '.' + pathname);
    if (file !== root.slice(0, -1) && !file.startsWith(root)) {
      res.writeHead(403); res.end('Forbidden'); return;
    }
    let info = await stat(file).catch(() => null);
    if (info?.isDirectory()) { file = path.join(file, 'index.html'); info = await stat(file).catch(() => null); }
    if (!info?.isFile()) { res.writeHead(404); res.end('Not found'); return; }
    const data = await readFile(file);
    res.writeHead(200, {
      'Content-Type': types[path.extname(file)] || 'application/octet-stream',
      'Content-Length': data.length,
      'Cache-Control': 'no-cache',
      'X-Content-Type-Options': 'nosniff',
    });
    res.end(req.method === 'HEAD' ? undefined : data);
  } catch (error) {
    res.writeHead(error instanceof URIError ? 400 : 500);
    res.end(error instanceof URIError ? 'Bad URL' : 'Server error');
  }
});
server.listen(port, host, () => {
  const address = server.address();
  console.log(`Ink Trail: http://${host}:${address.port}/`);
});
