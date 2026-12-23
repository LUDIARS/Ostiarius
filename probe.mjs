import net from 'node:net';
const s = net.createServer((c) => { c.end(c.remoteAddress); }).listen(0, '0.0.0.0', async () => {
  const port = s.address().port;
  for (const [from, to] of [['10.77.0.1', '10.78.0.1'], ['10.77.0.1', '10.78.0.2'], ['10.77.0.1', '10.77.0.1'], ['10.77.0.1', '10.77.0.2'], ['10.76.0.1', '10.78.0.1'], ['10.76.0.1', '10.76.0.1'], ['10.78.0.2', '10.78.0.1'], ['10.78.0.2', '10.77.0.1'], ['127.0.0.1', '10.78.0.1'], ['10.78.0.2','127.0.0.1']])
    console.log(process.argv[2], from, '->', to, await new Promise((r) => { const c = net.connect({ port, host: to, localAddress: from, timeout: 4000 }); let d = ''; c.on('data', (x) => { d += x; }); c.on('end', () => r('ok peer=' + d)); c.on('error', (e) => r(e.code)); c.on('timeout', () => { c.destroy(); r('timeout'); }); }));
  s.close();
});
