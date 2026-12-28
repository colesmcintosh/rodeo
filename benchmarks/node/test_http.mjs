import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import { createServer } from 'node:http';
import { test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { promisify } from 'node:util';

const script = fileURLToPath(new URL('./workloads.mjs', import.meta.url));

for (const status of [200, 302, 206]) {
  test(`HTTP workload with status ${status} on request 499`, async () => {
    const requests = [];
    const server = createServer((req, res) => {
      requests.push(req.url);
      const n = Number(req.url.split('/').pop());
      if (req.url === '/499') {
        res.statusCode = status;
        if (status === 302) res.setHeader('Location', '/extra/499');
      }
      res.end(String(3 * n + 7));
    });
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    try {
      const url = `http://127.0.0.1:${server.address().port}`;
      const result = promisify(execFile)(process.execPath, [script, 'http', url], { timeout: 30000 });
      if (status === 200) {
        assert.equal((await result).stdout, '377750\n');
        assert.deepEqual(requests.sort(), Array.from({ length: 500 }, (_, i) => '/' + i).sort());
      } else {
        await assert.rejects(result, err => err.code === 1 && err.stdout === '' && err.stderr.includes(`HTTP ${status}`));
        assert.ok(requests.includes('/499'));
        assert.ok(!requests.includes('/extra/499'));
      }
    } finally {
      server.close();
    }
  });
}
