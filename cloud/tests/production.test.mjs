// What keeps a production server safe when its source is public: the first
// admin's password is not the one in the README, and the service won't run
// without knowing its own https address.

import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { after, describe, it } from 'node:test';
import { fileURLToPath } from 'node:url';
import { DEFAULT_ADMIN, ensureDefaultAdmin, findAccount } from '../lib/accounts.mjs';
import { loadConfig } from '../lib/config.mjs';
import { verifyPassword } from '../lib/passwords.mjs';
import { Store } from '../lib/store.mjs';

const made = [];
function freshStore() {
  const dir = fs.mkdtempSync(path.join(process.env.PHOENIX_TEST_TEMP ?? os.tmpdir(), 'phoenix-prod-'));
  const store = new Store(path.join(dir, 'cloud.db'));
  made.push({ dir, store });
  return store;
}
after(() => made.forEach(({ dir, store }) => {
  store.close();
  fs.rmSync(dir, { recursive: true, force: true });
}));

describe('production', () => {
  const urls = { PHOENIX_CLOUD_DATA: '.', PHOENIX_CLOUD_URL: 'https://cloud.example.com', PHOENIX_CLOUD_PLAY_URL: 'https://play.example.com' };

  it('refuses to serve without https addresses', () => {
    assert.throws(() => loadConfig({ PHOENIX_CLOUD_DATA: '.' }, { mode: 'production' }), /PHOENIX_CLOUD_URL/);
    assert.throws(() => loadConfig({ ...urls, PHOENIX_CLOUD_PLAY_URL: 'http://play.example.com' }, { mode: 'production' }), /PHOENIX_CLOUD_PLAY_URL/);
    assert.equal(loadConfig(urls, { mode: 'production' }).secureCookies, true);
    // Commands from a shell don't serve, so they need not know.
    assert.doesNotThrow(() => loadConfig({ PHOENIX_CLOUD_DATA: '.' }, { mode: 'production', commandLine: true }));
  });

  it('requires a private initial password on an empty production store', async () => {
    const store = freshStore();
    for (const password of ['', DEFAULT_ADMIN.password]) {
      const cfg = loadConfig({ ...urls, PHOENIX_CLOUD_ADMIN_PASSWORD: password }, { mode: 'production' });
      await assert.rejects(ensureDefaultAdmin(store, cfg), /PHOENIX_CLOUD_ADMIN_PASSWORD/);
      assert.equal(findAccount(store, DEFAULT_ADMIN.name), null);
    }
  });

  it('makes the admin with PHOENIX_CLOUD_ADMIN_PASSWORD when given', async (t) => {
    const store = freshStore();
    const log = t.mock.method(console, 'log', () => {});
    const cfg = loadConfig({ ...urls, PHOENIX_CLOUD_ADMIN_PASSWORD: 'a long chosen one' }, { mode: 'production' });
    await ensureDefaultAdmin(store, cfg);
    assert.doesNotMatch(JSON.stringify(log.mock.calls), /a long chosen one/);
    assert.equal(await ensureDefaultAdmin(store, loadConfig(urls, { mode: 'production' })), null);
    const admin = findAccount(store, DEFAULT_ADMIN.name);
    assert.equal(admin.is_admin, 1);
    assert.equal(await verifyPassword('a long chosen one', admin.password_hash), true);
    assert.equal(admin.password_is_default, 1);
  });

  it('resets the first password from a pipe without printing either value', async () => {
    const store = freshStore();
    const initial = 'temporary test phrase';
    const replacement = 'new private test phrase';
    const env = {
      PHOENIX_CLOUD_MODE: 'production',
      PHOENIX_CLOUD_ENV: 'none',
      PHOENIX_CLOUD_DATA: made.at(-1).dir,
      PHOENIX_CLOUD_ADMIN_PASSWORD: initial,
    };
    const script = fileURLToPath(new URL('../server.mjs', import.meta.url));
    const result = spawnSync(process.execPath, [script, 'set-password', '--handle', DEFAULT_ADMIN.name, '--password-stdin'],
      { env, input: replacement + '\r\n', encoding: 'utf8', timeout: 10000 });
    assert.equal(result.status, 0);
    for (const secret of [initial, replacement]) {
      assert.equal((result.stdout + result.stderr).includes(secret), false);
    }
    const user = findAccount(store, DEFAULT_ADMIN.name);
    assert.equal(await verifyPassword(replacement, user.password_hash), true);
    assert.equal(user.password_is_default, 0);
  });
});
