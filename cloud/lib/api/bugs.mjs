// Bug reports: anyone may file one from /report, with or without an account,
// and admins read and settle them in Admin > Bugs.
//
// What keeps a public form from filling with spam:
//  - a form token the page fetches first, signed by the server: a report must
//    come between 3 seconds and a day after it, so a script that posts
//    straight away, or replays an old form, gets nowhere;
//  - a field people never see (`website`), which form-filling bots fill in:
//    answered as if it worked, with nothing kept;
//  - so many reports an hour from one address, and on the whole site;
//  - at most a few links in a report, as link spam is what bots post;
//  - addresses an admin blocks (Spam and block): answered as if it worked,
//    with nothing kept;
//  - the bugReports setting, which can ask for an account, or close the form.
// Addresses are kept only as a keyed hash, enough to count and block by.
// Files come after the report, each under a size limit, a few to a report,
// within a cap on all reports' files, and only for an hour after it.

import crypto from 'node:crypto';
import fs from 'node:fs';
import fsp from 'node:fs/promises';
import path from 'node:path';
import { publicUser, validEmail } from '../accounts.mjs';
import { badRequest, HttpError, notFound, saveBody } from '../http.mjs';
import { hashToken, newToken, sameSecret } from '../ids.mjs';
import { Budget, clientAddress } from '../limits.mjs';
import { adminIds, notify } from '../notify.mjs';

export const BUG_STATUSES = ['new', 'confirmed', 'fixed', 'closed', 'spam'];
const OPEN = ['new', 'confirmed'];
export const BUG_REPORTS = ['anyone', 'members', 'off'];

const FORM_MIN_MS = 3 * 1000;
const FORM_MAX_MS = 24 * 60 * 60 * 1000;
const UPLOAD_MS = 60 * 60 * 1000;
const MAX_LINKS = 5;
const LIMITS = { title: 150, description: 20000, steps: 20000, version: 60, platform: 120, email: 200, note: 5000, reply: 20000 };

function anonymous(handler) {
  handler.anonymous = true;
  return handler;
}

/** The server's secret for form tokens and address hashes, made once and kept in the database. */
function secret(store) {
  const row = store.get("SELECT value FROM settings WHERE key = 'bugSecret'");
  if (row) {
    return JSON.parse(row.value);
  }
  const made = crypto.randomBytes(32).toString('base64url');
  store.run("INSERT INTO settings (key, value) VALUES ('bugSecret', ?) ON CONFLICT (key) DO NOTHING", JSON.stringify(made));
  return JSON.parse(store.get("SELECT value FROM settings WHERE key = 'bugSecret'").value);
}

function sign(key, text) {
  return crypto.createHmac('sha256', key).update(text).digest('base64url');
}

export function formToken(store, now = Date.now()) {
  return `${now}.${sign(secret(store), `bug-form|${now}`)}`;
}

/** Why `token` is no good for a report sent at `now`, or null when it is. */
export function formTokenProblem(store, token, now = Date.now()) {
  const [issued, mac] = String(token ?? '').split('.');
  const at = Number(issued);
  if (!Number.isSafeInteger(at) || !mac || !sameSecret(mac, sign(secret(store), `bug-form|${at}`))) {
    return 'expired';
  }
  if (now - at < FORM_MIN_MS) {
    return 'too_fast';
  }
  return now - at > FORM_MAX_MS ? 'expired' : null;
}

function addressHash(store, address) {
  return sign(secret(store), `bug-address|${address}`).slice(0, 32);
}

function text(value, limit) {
  return String(value ?? '').replace(/\r\n?/g, '\n').replace(/[\u0000-\u0008\u000b\u000c\u000e-\u001f\u007f]/g, '').trim().slice(0, limit);
}

function countLinks(...texts) {
  return texts.reduce((n, t) => n + (t.match(/https?:\/\/|www\.|\[url/gi)?.length ?? 0), 0);
}

/** A file name safe to keep and show: its last part, printable, not too long. */
function fileName(name) {
  const base = String(name ?? '').split(/[\\/]/).pop().replace(/[\u0000-\u001f\u007f"]/g, '').trim();
  return base.slice(-120) || 'file';
}

function folder(config, id) {
  return path.join(config.dataDir, 'bugs', String(id));
}

function attachmentsBytes(store) {
  return store.get('SELECT COALESCE(SUM(size), 0) AS n FROM bug_attachments').n;
}

function view(store, r) {
  const reporter = r.reporter_id ? store.get('SELECT * FROM users WHERE id = ?', r.reporter_id) : null;
  return {
    id: r.id,
    title: r.title,
    description: r.description,
    steps: r.steps,
    version: r.version,
    platform: r.platform,
    email: r.email,
    reporter: reporter ? publicUser(reporter) : null,
    userAgent: r.user_agent,
    status: r.status,
    note: r.note,
    createdAt: r.created_at,
    updatedAt: r.updated_at,
    blocked: Boolean(r.address_hash && store.get('SELECT 1 FROM bug_blocks WHERE address_hash = ?', r.address_hash)),
    // Others from the same address, to spot one sender filing many.
    sameAddress: r.address_hash ? store.get('SELECT COUNT(*) AS n FROM bug_reports WHERE address_hash = ? AND id != ?', r.address_hash, r.id).n : 0,
    attachments: store.all('SELECT id, name, size FROM bug_attachments WHERE report_id = ? ORDER BY id', r.id),
  };
}

export function registerBugs(router, app) {
  const { store, config } = app;
  const byAddress = new Budget(config.bugReportsPerAddressPerHour, 60 * 60 * 1000);
  const all = new Budget(config.bugReportsPerHour, 60 * 60 * 1000);

  const allowed = (ctx) => {
    const who = ctx.settings.bugReports;
    if (who === 'off') {
      throw new HttpError(403, 'bugs_closed', 'Bug reports are closed for now.');
    }
    if (who === 'members' && !ctx.user) {
      throw new HttpError(401, 'signed_out', 'Sign in to report a bug.');
    }
  };

  // What the form needs: its token, and the limits on files.
  router.get('/api/bugs/form', anonymous((ctx) => ({
    token: formToken(store),
    who: ctx.settings.bugReports,
    maxFiles: config.bugMaxFiles,
    maxFileBytes: config.bugMaxFileBytes,
    email: ctx.user?.email ?? null,
  })));

  router.post('/api/bugs', anonymous(async (ctx) => {
    allowed(ctx);
    const body = await ctx.json();
    const address = clientAddress(ctx.req, config.trustProxy);
    const hashed = addressHash(store, address);
    const pretend = () => {
      ctx.status = 201;
      return { id: null, uploadToken: null };
    };
    // Bots fill in the field people never see.
    if (String(body.website ?? '').trim()) {
      store.audit(null, 'bug.honeypot', 'address', hashed);
      return pretend();
    }
    const problem = formTokenProblem(store, body.token);
    if (problem === 'too_fast') {
      throw new HttpError(400, 'too_fast', 'That was quick. Wait a few seconds and send it again.');
    }
    if (problem) {
      throw new HttpError(400, 'form_expired', 'This form has run out. Send it again.');
    }
    const title = text(body.title, LIMITS.title);
    const description = text(body.description, LIMITS.description);
    const steps = text(body.steps, LIMITS.steps);
    if (title.length < 5) {
      throw badRequest('Give the report a title of a few words.');
    }
    if (description.length < 10) {
      throw badRequest('Say a little more about what went wrong.');
    }
    if (countLinks(title, description, steps) > MAX_LINKS) {
      throw badRequest(`A bug report can have at most ${MAX_LINKS} links.`);
    }
    const email = text(body.email, LIMITS.email) || ctx.user?.email || null;
    if (email && !validEmail(email)) {
      throw badRequest('That is not an email address. Leave it empty if you would rather not give one.');
    }
    if (store.get('SELECT 1 FROM bug_blocks WHERE address_hash = ?', hashed)) {
      return pretend();
    }
    if (!byAddress.has(address)) {
      throw new HttpError(429, 'slow_down', 'Too many reports from here. Try again in an hour.');
    }
    if (!all.has('all')) {
      throw new HttpError(429, 'slow_down', 'We are getting a lot of reports right now. Try again in an hour.');
    }
    byAddress.take(address);
    all.take('all');
    const now = Date.now();
    const uploadToken = newToken();
    const { lastInsertRowid } = store.run(`INSERT INTO bug_reports
      (title, description, steps, version, platform, email, reporter_id, address_hash, user_agent, upload_token_hash, upload_until, created_at, updated_at)
      VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
    title, description, steps, text(body.version, LIMITS.version), text(body.platform, LIMITS.platform), email, ctx.user?.id ?? null, hashed,
    String(ctx.req.headers['user-agent'] ?? '').slice(0, 300), hashToken(uploadToken), now + UPLOAD_MS, now, now);
    const id = Number(lastInsertRowid);
    notify(app, adminIds(store), { kind: 'bug', text: `Bug report #${id}: ${title}`, link: '/admin/bugs', actorId: ctx.user?.id ?? null });
    ctx.status = 201;
    return { id, uploadToken };
  }));

  // A file for a report just sent (?token= from it, ?name=); the body is the file.
  router.post('/api/bugs/:id/attachments', anonymous(async (ctx) => {
    try {
      return await attach(ctx);
    } catch (err) {
      // Whatever is still coming is read and dropped, so the answer can be sent.
      ctx.req.resume();
      throw err;
    }
  }));

  const attach = async (ctx) => {
    const report = store.get('SELECT * FROM bug_reports WHERE id = ?', Number(ctx.params.id));
    const token = ctx.query('token') ?? '';
    if (!report || !report.upload_token_hash || !sameSecret(hashToken(token), report.upload_token_hash) || Date.now() > report.upload_until) {
      throw notFound('No such report, or it is too late to add files to it.');
    }
    if (store.get('SELECT COUNT(*) AS n FROM bug_attachments WHERE report_id = ?', report.id).n >= config.bugMaxFiles) {
      throw badRequest(`A report can have at most ${config.bugMaxFiles} files.`);
    }
    const declared = Number(ctx.req.headers['content-length']);
    if (declared > config.bugMaxFileBytes) {
      throw new HttpError(413, 'too_large', `A file can be at most ${Math.round(config.bugMaxFileBytes / 1024 / 1024)} MB.`);
    }
    if (attachmentsBytes(store) + (declared || 0) > config.bugStorageBytes) {
      throw new HttpError(507, 'full', 'There is no room for more files right now. Send the report without them.');
    }
    const dir = folder(config, report.id);
    await fsp.mkdir(dir, { recursive: true });
    const { lastInsertRowid } = store.run('INSERT INTO bug_attachments (report_id, name, size, created_at) VALUES (?, ?, 0, ?)', report.id, fileName(ctx.query('name')), Date.now());
    const file = path.join(dir, String(lastInsertRowid));
    try {
      const size = await saveBody(ctx.req, file, config.bugMaxFileBytes);
      store.run('UPDATE bug_attachments SET size = ? WHERE id = ?', size, lastInsertRowid);
    } catch (err) {
      store.run('DELETE FROM bug_attachments WHERE id = ?', lastInsertRowid);
      await fsp.rm(file, { force: true });
      throw err;
    }
    ctx.status = 201;
    return { ok: true };
  };

  // ── Admins ─────────────────────────────────────────────────────────────

  // ?status=open (new and confirmed, the default), all, or one status.
  router.get('/api/admin/bugs', (ctx) => {
    ctx.requireAdmin();
    const status = ctx.query('status') || 'open';
    const before = Number(ctx.query('before')) || Number.MAX_SAFE_INTEGER;
    const statuses = status === 'all' ? BUG_STATUSES : status === 'open' ? OPEN : [status];
    const rows = store.all(`SELECT * FROM bug_reports WHERE status IN (${statuses.map(() => '?').join(', ')}) AND id < ? ORDER BY id DESC LIMIT 100`, ...statuses, before);
    const counts = Object.fromEntries(BUG_STATUSES.map((s) => [s, 0]));
    for (const row of store.all('SELECT status, COUNT(*) AS n FROM bug_reports GROUP BY status')) {
      counts[row.status] = row.n;
    }
    return { bugs: rows.map((r) => view(store, r)), counts, storage: { bytes: attachmentsBytes(store), limit: config.bugStorageBytes } };
  });

  const find = (ctx) => {
    const report = store.get('SELECT * FROM bug_reports WHERE id = ?', Number(ctx.params.id));
    if (!report) {
      throw notFound('No such bug report.');
    }
    return report;
  };

  // { status, note }
  router.patch('/api/admin/bugs/:id', async (ctx) => {
    const me = ctx.requireAdmin();
    const report = find(ctx);
    const body = await ctx.json();
    const status = body.status ?? report.status;
    if (!BUG_STATUSES.includes(status)) {
      throw badRequest(`A report is one of ${BUG_STATUSES.join(', ')}.`);
    }
    const note = body.note === undefined ? report.note : text(body.note, LIMITS.note);
    store.run('UPDATE bug_reports SET status = ?, note = ?, updated_at = ? WHERE id = ?', status, note, Date.now(), report.id);
    if (status !== report.status) {
      store.audit(me.id, 'bug.status', 'bug', String(report.id), { from: report.status, to: status });
    }
    return view(store, find(ctx));
  });

  // { blocked }: blocking marks the report spam, and reports from its address are dropped from then on.
  router.post('/api/admin/bugs/:id/block', async (ctx) => {
    const me = ctx.requireAdmin();
    const report = find(ctx);
    const { blocked = true } = await ctx.json();
    if (!report.address_hash) {
      throw badRequest('That report has no address to block.');
    }
    if (blocked) {
      store.run('INSERT INTO bug_blocks (address_hash, blocked_by, created_at) VALUES (?, ?, ?) ON CONFLICT DO NOTHING', report.address_hash, me.id, Date.now());
      store.run("UPDATE bug_reports SET status = 'spam', updated_at = ? WHERE id = ?", Date.now(), report.id);
    } else {
      store.run('DELETE FROM bug_blocks WHERE address_hash = ?', report.address_hash);
    }
    store.audit(me.id, blocked ? 'bug.block' : 'bug.unblock', 'bug', String(report.id));
    return view(store, find(ctx));
  });

  // Deletes every report marked spam, with their files.
  router.delete('/api/admin/bugs/spam', async (ctx) => {
    const me = ctx.requireAdmin();
    const ids = store.all("SELECT id FROM bug_reports WHERE status = 'spam'").map((r) => r.id);
    store.run("DELETE FROM bug_reports WHERE status = 'spam'");
    await Promise.all(ids.map((id) => fsp.rm(folder(config, id), { recursive: true, force: true })));
    store.audit(me.id, 'bug.delete_spam', 'bug', '', { deleted: ids.length });
    return { deleted: ids.length };
  });

  router.delete('/api/admin/bugs/:id', async (ctx) => {
    const me = ctx.requireAdmin();
    const report = find(ctx);
    store.run('DELETE FROM bug_reports WHERE id = ?', report.id);
    await fsp.rm(folder(config, report.id), { recursive: true, force: true });
    store.audit(me.id, 'bug.delete', 'bug', String(report.id), { title: report.title });
    return { ok: true };
  });

  // Emails the person who reported it ({ text }); their answer goes to the admin.
  router.post('/api/admin/bugs/:id/reply', async (ctx) => {
    const me = ctx.requireAdmin();
    const report = find(ctx);
    if (!report.email) {
      throw badRequest('Whoever sent this report gave no email address.');
    }
    const reply = text((await ctx.json()).text, LIMITS.reply);
    if (!reply) {
      throw badRequest('Write something to send.');
    }
    const result = await app.mailer.send({
      to: report.email,
      subject: `Re: your Phoenix bug report #${report.id}: ${report.title}`,
      text: `${reply}\n\n${me.name}, Phoenix\n\n> ${report.title}\n> ${report.description.split('\n').slice(0, 10).join('\n> ')}`,
      replyTo: me.email || config.mailReplyTo,
    });
    store.audit(me.id, 'bug.reply', 'bug', String(report.id), { status: result.status });
    return result;
  });

  router.get('/api/admin/bugs/:id/attachments/:file', async (ctx) => {
    ctx.requireAdmin();
    const report = find(ctx);
    const a = store.get('SELECT * FROM bug_attachments WHERE id = ? AND report_id = ?', Number(ctx.params.file), report.id);
    const file = a ? path.join(folder(config, report.id), String(a.id)) : null;
    if (!file || !fs.existsSync(file)) {
      throw notFound('No such file.');
    }
    // Always a download, never shown as a page: what people send is not ours.
    ctx.res.writeHead(200, {
      'Content-Type': 'application/octet-stream',
      'Content-Length': a.size,
      'Content-Disposition': `attachment; filename*=UTF-8''${encodeURIComponent(a.name)}`,
      'Cache-Control': 'private, no-store',
    });
    fs.createReadStream(file).pipe(ctx.res);
    await new Promise((resolve) => ctx.res.on('close', resolve));
  });
}
