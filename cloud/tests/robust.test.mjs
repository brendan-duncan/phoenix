// Requests that go wrong part way: a bad address, a disk that refuses, a
// visitor who leaves. Each is that request's problem, never the server's.

import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { PassThrough, Writable } from 'node:stream';
import { after, before, describe, it } from 'node:test';
import { saveBody, sendStream } from '../lib/http.mjs';
import { bundleUrl } from '../lib/renders.mjs';
import { makePhx, startServer } from './helpers.mjs';

let server;
before(async () => { server = await startServer(); });
after(() => server.close());

/** The status of a GET whose path is sent just as it is. */
function status(base, address) {
  const url = new URL(base);
  return new Promise((resolve, reject) => {
    http.get({ host: url.hostname, port: url.port, path: address }, (res) => {
      res.resume();
      resolve(res.statusCode);
    }).on('error', reject);
  });
}

describe('a bad address', () => {
  it('is refused by the player origin and the site, which stay up', async () => {
    const pass = new URL(bundleUrl(server.app, { id: 'abcdefghijkl', revision: 1 })).pathname.replace('index.html', '');
    assert.equal(await status(server.config.playUrl, `${pass}%FF`), 400);
    assert.equal(await status(server.config.playUrl, `${pass}index.html`), 404);
    assert.equal(await status(server.base, '/api/documents/%FF'), 400);
    assert.equal(await status(server.base, '/api/status-none'), 404);
  });
});

describe('an upload', () => {
  it('that cannot be written is an error of its own, and leaves no file', async () => {
    const req = new PassThrough();
    req.headers = {};
    req.end(Buffer.alloc(1000));
    await assert.rejects(saveBody(req, path.join(server.dir, 'missing', 'x'), 5000), /ENOENT/);
  });

  it('of an unknown length is refused past the limit', async () => {
    const req = new PassThrough();
    req.headers = {};
    const file = path.join(server.dir, 'large');
    const saved = saveBody(req, file, 5000);
    for (let i = 0; i < 10; i++) {
      req.write(Buffer.alloc(1000));
    }
    req.end();
    await assert.rejects(saved, (err) => err.status === 413);
    assert.equal(fs.existsSync(file), false);
  });
});

describe('a download', () => {
  it('left part way closes what it was reading', async () => {
    const file = path.join(server.dir, 'long');
    fs.writeFileSync(file, Buffer.alloc(4 * 1024 * 1024));
    const source = fs.createReadStream(file);
    let closed = false;
    source.on('close', () => { closed = true; });
    const visitor = new Writable({
      write(piece, encoding, done) {
        this.destroy();
        done();
      },
    });
    await sendStream(source, visitor);
    assert.equal(source.destroyed, true);
    await new Promise((resolve) => setTimeout(resolve, 50));
    assert.equal(closed, true);
  });

  it('that breaks on our side is an error', async () => {
    const broken = async function* () {
      yield Buffer.from('a');
      throw new Error('a chunk is missing');
    };
    await assert.rejects(sendStream(broken(), new PassThrough().resume()), /a chunk is missing/);
  });
});

describe('drafts', () => {
  it('together take no more room than the account has', async () => {
    const ann = server.client();
    await ann.signIn('ann');
    const bytes = await makePhx({ symbols: ['One'] });
    const { document: first } = await ann.upload('first.phx', bytes);
    const { document: second } = await ann.upload('second.phx', bytes);
    const put = (doc) => ann.request('PUT', `/api/documents/${doc.id}/draft`, { body: bytes, headers: { 'Content-Type': 'application/octet-stream' } });
    assert.equal((await put(first)).status, 200);
    server.store.run('UPDATE drafts SET size = ? WHERE document_id = ?', 1024 ** 4, first.id);
    assert.equal((await put(second)).status, 413);
    // Its own old draft is replaced, not counted.
    assert.equal((await put(first)).status, 200);
    assert.equal((await put(second)).status, 200);
    assert.deepEqual(fs.readdirSync(path.join(server.dir, 'blobs', 'tmp')), []);
  });
});
