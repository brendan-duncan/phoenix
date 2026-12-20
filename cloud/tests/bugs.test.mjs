// Bug reports: anyone files one, the guards against spam, files on a report,
// and what admins do with them.

import assert from 'node:assert/strict';
import { after, before, describe, it } from 'node:test';
import { formToken } from '../lib/api/bugs.mjs';
import { startServer } from './helpers.mjs';

describe('bug reports', () => {
  let server;
  let admin;
  // A form fetched a minute ago, as a person filling it in would have.
  const token = () => formToken(server.store, Date.now() - 60 * 1000);
  const report = (extra = {}) => ({
    title: 'Crash on export',
    description: 'Phoenix closes when I export a movie.',
    steps: '1. Open a file\n2. Export',
    version: '0.25.1',
    platform: 'Windows 11',
    token: token(),
    ...extra,
  });
  const count = () => server.store.get('SELECT COUNT(*) AS n FROM bug_reports').n;

  before(async () => {
    server = await startServer({ env: { PHOENIX_CLOUD_BUGS_PER_ADDRESS_PER_HOUR: '100', PHOENIX_CLOUD_BUG_MAX_FILES: '2', PHOENIX_CLOUD_BUG_MAX_FILE_MB: '1' } });
    admin = server.client();
    await admin.signInWith('phoenix', 'animate');
  });

  after(() => server.close());

  it('are filed by anyone, and admins see them and are told', async () => {
    const form = await server.client().get('/api/bugs/form');
    assert.equal(form.who, 'anyone');
    assert.equal(form.maxFiles, 2);
    const made = await server.client().ok('POST', '/api/bugs', { json: report({ email: 'someone@example.com' }) }, 201);
    assert.ok(made.id);
    assert.ok(made.uploadToken);
    const { bugs, counts } = await admin.get('/api/admin/bugs');
    assert.equal(counts.new, 1);
    assert.equal(bugs[0].title, 'Crash on export');
    assert.equal(bugs[0].email, 'someone@example.com');
    assert.equal(bugs[0].reporter, null);
    const note = server.store.get("SELECT * FROM notifications WHERE kind = 'bug'");
    assert.match(note.text, /Crash on export/);
  });

  it('keep the signed-in reporter and their email', async () => {
    const someone = server.client();
    await someone.signIn('reporter');
    const made = await someone.ok('POST', '/api/bugs', { json: report({ title: 'Signed in report' }) }, 201);
    const row = server.store.get('SELECT * FROM bug_reports WHERE id = ?', made.id);
    assert.equal(row.reporter_id, someone.user.id);
    assert.equal(row.email, 'reporter@example.com');
  });

  it('refuse a form sent too soon, a forged or old one, and empty reports', async () => {
    const c = server.client();
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ token: formToken(server.store) }) }), 'too_fast');
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ token: `${Date.now() - 60000}.forged` }) }), 'form_expired');
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ token: formToken(server.store, Date.now() - 2 * 24 * 3600 * 1000) }) }), 'form_expired');
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ token: undefined }) }), 'form_expired');
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ title: 'x' }) }), 'bad_request');
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ description: 'broken' }) }), 'bad_request');
    assert.equal(await c.fails('POST', '/api/bugs', 400, { json: report({ email: 'not an address' }) }), 'bad_request');
  });

  it('refuse link spam', async () => {
    const links = Array.from({ length: 6 }, (_, i) => `https://spam.example/${i}`).join(' ');
    assert.equal(await server.client().fails('POST', '/api/bugs', 400, { json: report({ description: `Buy now ${links}` }) }), 'bad_request');
  });

  it('keep nothing from a bot that fills in the hidden field', async () => {
    const before = count();
    const answer = await server.client().ok('POST', '/api/bugs', { json: report({ website: 'http://spam.example' }) }, 201);
    assert.equal(answer.id, null);
    assert.equal(count(), before);
  });

  it('take files after the report, within the limits', async () => {
    const c = server.client();
    const { id, uploadToken } = await c.ok('POST', '/api/bugs', { json: report({ title: 'With files' }) }, 201);
    const send = (name, bytes, t = uploadToken) => c.request('POST', `/api/bugs/${id}/attachments?token=${encodeURIComponent(t)}&name=${encodeURIComponent(name)}`,
      { body: bytes, headers: { 'Content-Type': 'application/octet-stream' } });
    assert.equal((await send('scene.fla', Buffer.from('fla bytes'), 'wrong')).status, 404);
    assert.equal((await send('C:\\Users\\me\\scene.fla', Buffer.from('fla bytes'))).status, 201);
    assert.equal((await send('big.mov', Buffer.alloc(1024 * 1024 + 1))).status, 413);
    assert.equal((await send('shot.png', Buffer.from('png'))).status, 201);
    assert.equal((await send('third.png', Buffer.from('png'))).status, 400);
    const bug = (await admin.get('/api/admin/bugs')).bugs.find((b) => b.id === id);
    assert.deepEqual(bug.attachments.map((a) => a.name), ['scene.fla', 'shot.png']);
    const res = await admin.request('GET', `/api/admin/bugs/${id}/attachments/${bug.attachments[0].id}`);
    assert.equal(res.status, 200);
    assert.match(res.headers.get('content-disposition'), /^attachment;/);
    assert.equal(await res.text(), 'fla bytes');
    // Not for anyone but admins.
    await server.client().fails('GET', `/api/admin/bugs/${id}/attachments/${bug.attachments[0].id}`, 401);
  });

  it('are settled, blocked and deleted by admins', async () => {
    const c = server.client();
    const { id } = await c.ok('POST', '/api/bugs', { json: report({ title: 'Spammy one' }) }, 201);
    const settled = await admin.patch(`/api/admin/bugs/${id}`, { status: 'confirmed', note: 'Seen it' });
    assert.equal(settled.status, 'confirmed');
    assert.equal(settled.note, 'Seen it');
    const blocked = await admin.post(`/api/admin/bugs/${id}/block`, { blocked: true });
    assert.equal(blocked.status, 'spam');
    assert.equal(blocked.blocked, true);
    // From that address now, nothing is kept (every test client shares it).
    const before = count();
    const answer = await c.ok('POST', '/api/bugs', { json: report({ title: 'After the block' }) }, 201);
    assert.equal(answer.id, null);
    assert.equal(count(), before);
    await admin.post(`/api/admin/bugs/${id}/block`, { blocked: false });
    const { deleted } = await admin.del('/api/admin/bugs/spam');
    assert.equal(deleted, 1);
    await admin.fails('DELETE', `/api/admin/bugs/${id}`, 404);
    await c.fails('GET', '/api/admin/bugs', 401);
  });

  it('answer the reporter by email', async () => {
    const { id } = await server.client().ok('POST', '/api/bugs', { json: report({ title: 'Needs an answer', email: 'asker@example.com' }) }, 201);
    await admin.post(`/api/admin/bugs/${id}/reply`, { text: 'Fixed in the next version.' });
    const mail = server.app.mailer.find({ q: 'asker@example.com' });
    assert.equal(mail.total, 1);
    assert.match(mail.messages[0].subject, /bug report #/);
  });

  it('are so many an hour from one address', async () => {
    const fresh = await startServer({ env: { PHOENIX_CLOUD_BUGS_PER_ADDRESS_PER_HOUR: '2' } });
    try {
      const t = () => formToken(fresh.store, Date.now() - 60 * 1000);
      await fresh.client().ok('POST', '/api/bugs', { json: report({ token: t() }) }, 201);
      await fresh.client().ok('POST', '/api/bugs', { json: report({ token: t() }) }, 201);
      assert.equal(await fresh.client().fails('POST', '/api/bugs', 429, { json: report({ token: t() }) }), 'slow_down');
    } finally {
      await fresh.close();
    }
  });

  it('follow the setting: members only, or closed', async () => {
    await admin.patch('/api/admin/settings', { bugReports: 'members' });
    assert.equal(await server.client().fails('POST', '/api/bugs', 401, { json: report() }), 'signed_out');
    const member = server.client();
    await member.signIn('member');
    await member.ok('POST', '/api/bugs', { json: report({ title: 'From a member' }) }, 201);
    await admin.patch('/api/admin/settings', { bugReports: 'off' });
    assert.equal(await member.fails('POST', '/api/bugs', 403, { json: report() }), 'bugs_closed');
    await admin.fails('PATCH', '/api/admin/settings', 400, { json: { bugReports: 'everyone' } });
    await admin.patch('/api/admin/settings', { bugReports: 'anyone' });
  });

  it('still come in while the site is locked', async () => {
    await admin.patch('/api/admin/settings', { locked: true });
    try {
      await server.client().get('/api/bugs/form');
      await server.client().ok('POST', '/api/bugs', { json: report({ title: 'While locked' }) }, 201);
    } finally {
      await admin.patch('/api/admin/settings', { locked: false });
    }
  });
});
