// Settings fixed at startup, read from the environment. server.mjs loads an
// env file first (cloud/dev.env in dev, gitignored), so secrets such as OAuth
// client secrets never live in the repository. Settings an admin can change
// while the service runs live in the database instead (store.mjs).

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
export const CLOUD_DIR = path.resolve(HERE, '..');
export const REPO_DIR = path.resolve(CLOUD_DIR, '..');

function envInt(env, name, fallback) {
  const n = Number.parseInt(env[name] ?? '', 10);
  return Number.isFinite(n) ? n : fallback;
}

/** OAuth providers known by name; each is enabled when its client id is set. */
const PROVIDERS = {
  google: {
    name: 'Google',
    kind: 'oidc',
    authorizeUrl: 'https://accounts.google.com/o/oauth2/v2/auth',
    tokenUrl: 'https://oauth2.googleapis.com/token',
    jwksUrl: 'https://www.googleapis.com/oauth2/v3/certs',
    issuers: ['https://accounts.google.com', 'accounts.google.com'],
    scope: 'openid email profile',
  },
  github: {
    name: 'GitHub',
    kind: 'github',
    authorizeUrl: 'https://github.com/login/oauth/authorize',
    tokenUrl: 'https://github.com/login/oauth/access_token',
    userUrl: 'https://api.github.com/user',
    emailsUrl: 'https://api.github.com/user/emails',
    scope: 'read:user user:email',
  },
};

/**
 * The service's configuration from `env`.
 * @param {Record<string, string|undefined>} env
 * @param {{ mode?: string }} [overrides]
 */
export function loadConfig(env = process.env, overrides = {}) {
  const mode = overrides.mode ?? env.PHOENIX_CLOUD_MODE ?? 'production';
  if (mode !== 'dev' && mode !== 'production') {
    throw new Error(`PHOENIX_CLOUD_MODE must be dev or production, not '${mode}'`);
  }
  const port = envInt(env, 'PHOENIX_CLOUD_PORT', 8792);
  const playPort = envInt(env, 'PHOENIX_CLOUD_PLAY_PORT', port + 1);
  const publicUrl = (env.PHOENIX_CLOUD_URL ?? `http://localhost:${port}`).replace(/\/+$/, '');
  const playUrl = (env.PHOENIX_CLOUD_PLAY_URL ?? `http://127.0.0.1:${playPort}`).replace(/\/+$/, '');
  if (mode === 'production' && !env.PHOENIX_CLOUD_DATA) {
    throw new Error('PHOENIX_CLOUD_DATA must name the data folder in production');
  }
  // In production, cookies must be Secure and the Origin check must know
  // the real address, so a forgotten URL stops the server rather than
  // quietly running as localhost.
  if (mode === 'production' && !overrides.commandLine) {
    for (const name of ['PHOENIX_CLOUD_URL', 'PHOENIX_CLOUD_PLAY_URL']) {
      if (!/^https:\/\//.test(env[name] ?? '')) {
        throw new Error(`${name} must be the https:// address of the service in production`);
      }
    }
  }
  const providers = {};
  for (const [id, provider] of Object.entries(PROVIDERS)) {
    const key = id.toUpperCase();
    const clientId = env[`PHOENIX_CLOUD_${key}_ID`];
    const clientSecret = env[`PHOENIX_CLOUD_${key}_SECRET`];
    if (clientId && clientSecret) {
      providers[id] = { ...provider, id, clientId, clientSecret };
    }
  }
  return {
    mode,
    bind: env.PHOENIX_CLOUD_BIND ?? '127.0.0.1',
    // The first admin's password on a new production server.
    adminPassword: env.PHOENIX_CLOUD_ADMIN_PASSWORD || null,
    port,
    playPort,
    publicUrl,
    playUrl,
    // Session cookies are Secure (and __Host-) only when served over https,
    // so the dev server works on plain http://localhost.
    secureCookies: publicUrl.startsWith('https:'),
    dataDir: path.resolve(env.PHOENIX_CLOUD_DATA ?? path.join(CLOUD_DIR, 'dev-data')),
    editorDir: path.resolve(env.PHOENIX_CLOUD_EDITOR ?? path.join(REPO_DIR, 'build-wasm32', 'webeditor')),
    // The font library the editor and the server's Phoenix use (lib/
    // fonts.mjs; `server.mjs fonts` fills it, admins add more).
    fontsDir: path.resolve(env.PHOENIX_CLOUD_FONTS ?? path.join(env.PHOENIX_CLOUD_DATA ?? path.join(CLOUD_DIR, 'dev-data'), 'fonts')),
    // Phoenix's resources: its starter templates and tutorials.
    resourcesDir: path.resolve(env.PHOENIX_CLOUD_RESOURCES ?? path.join(REPO_DIR, 'resources')),
    // Behind Apache in production, the client address is the last
    // X-Forwarded-For entry; in dev nothing forwards.
    trustProxy: env.PHOENIX_CLOUD_TRUST_PROXY ? env.PHOENIX_CLOUD_TRUST_PROXY === '1' : mode === 'production',
    providers,
    // Phoenix itself, run with no window to make new documents and to
    // convert uploads (FLA, SWF, SVG, EPS, AI) into .phx with a thumbnail.
    phoenix: findPhoenix(env.PHOENIX_CLOUD_PHOENIX),
    // Whether the adminsNeedTwoStep setting applies: always in production.
    twoStepForAdmins: mode === 'production' || env.PHOENIX_CLOUD_TWO_STEP_IN_DEV === '1',
    // Phoenix's sandbox for files people upload (lib/sandbox.mjs).
    sandbox: env.PHOENIX_CLOUD_SANDBOX ?? 'auto',
    sandboxBind: env.PHOENIX_CLOUD_SANDBOX_BIND ?? '',
    maxUploadBytes: envInt(env, 'PHOENIX_CLOUD_MAX_UPLOAD_MB', 1024) * 1024 * 1024,
    // Limits on Phoenix converting: what it takes in (as uploaded, and as
    // its archive or movie unpacks), the memory it may use for one job, and
    // how many documents each person may have it make in an hour.
    convertMaxUploadBytes: envInt(env, 'PHOENIX_CLOUD_CONVERT_MAX_UPLOAD_MB', 200) * 1024 * 1024,
    convertMaxExpandedBytes: envInt(env, 'PHOENIX_CLOUD_CONVERT_MAX_EXPANDED_MB', 2048) * 1024 * 1024,
    convertMaxMemoryMB: envInt(env, 'PHOENIX_CLOUD_CONVERT_MAX_MEMORY_MB', 2048),
    conversionsPerHour: envInt(env, 'PHOENIX_CLOUD_CONVERSIONS_PER_HOUR', 30),
    // Email: sent through an SMTP service (Amazon SES, say) when a host is
    // set; otherwise only written to the outbox (lib/mail.mjs).
    smtp: env.PHOENIX_CLOUD_SMTP_HOST ? {
      host: env.PHOENIX_CLOUD_SMTP_HOST,
      port: envInt(env, 'PHOENIX_CLOUD_SMTP_PORT', env.PHOENIX_CLOUD_SMTP_TLS === 'tls' ? 465 : 587),
      user: env.PHOENIX_CLOUD_SMTP_USER ?? '',
      password: env.PHOENIX_CLOUD_SMTP_PASSWORD ?? '',
      tls: ['starttls', 'tls', 'none'].includes(env.PHOENIX_CLOUD_SMTP_TLS) ? env.PHOENIX_CLOUD_SMTP_TLS : 'starttls',
    } : null,
    mailFrom: env.PHOENIX_CLOUD_MAIL_FROM || `Phoenix Cloud <no-reply@${new URL(publicUrl).hostname.replace(/^cloud\./, '')}>`,
    mailReplyTo: env.PHOENIX_CLOUD_MAIL_REPLY_TO || null,
    // Emails a mail service is given an hour: in all, and to any one address
    // (past them, mail waits in the outbox, marked held), so a bot can't
    // spend the service's quota or flood someone's inbox.
    mailPerHour: envInt(env, 'PHOENIX_CLOUD_MAIL_PER_HOUR', 100),
    mailPerAddressPerHour: envInt(env, 'PHOENIX_CLOUD_MAIL_PER_ADDRESS_PER_HOUR', 5),
    // Days the outbox keeps a copy of each email (0: until deleted).
    mailKeepDays: envInt(env, 'PHOENIX_CLOUD_MAIL_KEEP_DAYS', 30),
    // New accounts an hour: from one address, and on the whole site.
    signupsPerAddressPerHour: envInt(env, 'PHOENIX_CLOUD_SIGNUPS_PER_ADDRESS_PER_HOUR', 3),
    signupsPerHour: envInt(env, 'PHOENIX_CLOUD_SIGNUPS_PER_HOUR', 30),
    // Bug reports (lib/api/bugs.mjs), which anyone may file: so many an hour
    // from one address and on the whole site, and the files each may carry,
    // within a cap on what all reports' files take on disk.
    bugReportsPerAddressPerHour: envInt(env, 'PHOENIX_CLOUD_BUGS_PER_ADDRESS_PER_HOUR', 5),
    bugReportsPerHour: envInt(env, 'PHOENIX_CLOUD_BUGS_PER_HOUR', 60),
    bugMaxFiles: envInt(env, 'PHOENIX_CLOUD_BUG_MAX_FILES', 3),
    bugMaxFileBytes: envInt(env, 'PHOENIX_CLOUD_BUG_MAX_FILE_MB', 50) * 1024 * 1024,
    bugStorageBytes: envInt(env, 'PHOENIX_CLOUD_BUG_STORAGE_MB', 5000) * 1024 * 1024,
    maxJsonBytes: 256 * 1024,
    sessionDays: 30,
    loginStateMinutes: 10,
  };
}

/** PHOENIX_CLOUD_PHOENIX, or a build in this repository; null when there is none. */
function findPhoenix(given) {
  if (given) {
    return fs.existsSync(given) ? path.resolve(given) : null;
  }
  const name = process.platform === 'win32' ? 'Phoenix.exe' : 'Phoenix';
  for (const config of ['Release', 'RelWithDebInfo', '.']) {
    const candidate = path.join(REPO_DIR, 'build', config, name);
    if (fs.existsSync(candidate)) {
      return candidate;
    }
  }
  return null;
}

/** Whether a web editor build is there to serve. */
export function editorAvailable(config) {
  return fs.existsSync(path.join(config.editorDir, 'index.html'));
}
