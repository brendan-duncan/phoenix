// Bug reports: the form anyone can fill in at /report (Phoenix's Help menu
// and phoenixanimate.com link to it), and Admin > Bugs, where admins read and
// settle them. The server side is lib/api/bugs.mjs.

import { del, get, patch, post, send } from './api.js';
import { state } from './app.js';
import { bytes, clear, confirmDialog, dateTime, formDialog, h, icon, person, showError, timeAgo, toast } from './ui.js';

const STATUS_LABELS = { new: 'New', confirmed: 'Confirmed', fixed: 'Fixed', closed: 'Closed', spam: 'Spam' };

function field(label, input, hint = null) {
  return h('label', { class: 'field' }, h('span', {}, label), input, hint ? h('span', { class: 'muted small' }, hint) : null);
}

/** The system this browser runs on, as a first guess for the form. */
function guessPlatform() {
  const ua = navigator.userAgent;
  if (/Windows/.test(ua)) {
    return 'Windows';
  }
  if (/Mac OS X|Macintosh/.test(ua)) {
    return 'macOS';
  }
  if (/Linux/.test(ua)) {
    return 'Linux';
  }
  return '';
}

/**
 * The form. ?version= and ?os= fill in Phoenix's version and the system,
 * as Phoenix's Help > Report a Bug passes them; ?title= the title.
 */
export function renderReport(params) {
  const me = state.me;
  const body = h('div', { class: 'stack' });
  const page = h('div', { class: 'center' }, h('div', { class: 'signin report-card' },
    h('img', { class: 'logo', src: '/ui/logo.png', alt: '' }), h('h1', {}, 'Report a bug'), body));
  const who = me.settings.bugReports ?? 'anyone';
  if (who === 'off') {
    clear(body, h('p', {}, 'Bug reports are closed for now. Try again later.'));
    return page;
  }
  if (who === 'members' && !me.user) {
    clear(body, h('p', {}, 'Sign in to Phoenix Cloud to report a bug.'),
      h('a', { class: 'btn primary wide', href: `/signin?return=${encodeURIComponent(`/report${location.search}`)}` }, 'Sign in'));
    return page;
  }

  let form = null;
  const formReady = get('/api/bugs/form').then((f) => {
    form = f;
    files.disabled = false;
    fileHint.textContent = `Up to ${f.maxFiles} files, ${bytes(f.maxFileBytes)} each: a screenshot, or the file that shows the problem.`;
    if (f.email && !email.value) {
      email.value = f.email;
    }
  }, showError);

  const title = h('input', { type: 'text', maxlength: 150, required: true, value: params.get('title') ?? '', placeholder: 'Crash when exporting a movie' });
  const description = h('textarea', { rows: 5, maxlength: 20000, required: true, placeholder: 'What did you do, what happened, and what did you expect to happen?' });
  const steps = h('textarea', { rows: 4, maxlength: 20000, placeholder: '1. Open the file\n2. Choose File > Export > Movie\n3. …' });
  const version = h('input', { type: 'text', maxlength: 60, value: params.get('version') ?? '', placeholder: 'Help > About Phoenix' });
  const platform = h('input', { type: 'text', maxlength: 120, value: params.get('os') ?? guessPlatform() });
  const email = h('input', { type: 'email', maxlength: 200, autocomplete: 'email', value: me.user?.email ?? '' });
  const files = h('input', { type: 'file', multiple: true, disabled: true });
  const fileHint = h('span', { class: 'muted small' });
  // A field people never see, which form-filling bots do fill in.
  const website = h('input', { type: 'text', name: 'website', tabindex: '-1', autocomplete: 'off' });
  const submit = h('button', { type: 'submit', class: 'btn primary wide' }, 'Send the report');
  const progress = h('div', { class: 'muted small', role: 'status' });

  const sendReport = async () => {
    await formReady;
    const fields = {
      title: title.value, description: description.value, steps: steps.value, version: version.value, platform: platform.value,
      email: email.value.trim(), website: website.value,
    };
    try {
      return await post('/api/bugs', { ...fields, token: form?.token });
    } catch (err) {
      // A form left open past its day, or the server restarted with another secret: a new token, once.
      if (err.code !== 'form_expired') {
        throw err;
      }
      form = { ...form, ...(await get('/api/bugs/form')) };
      await new Promise((resolve) => setTimeout(resolve, 3200));
      return post('/api/bugs', { ...fields, token: form.token });
    }
  };

  const el = h('form', { class: 'stack' },
    h('p', { class: 'flush' }, 'Tell us what went wrong. You do not need an account. Only Phoenix\'s developers see your report.'),
    field('Title', title),
    field('What happened?', description),
    field('Steps to make it happen (if you know them)', steps),
    h('div', { class: 'row wrap report-pair' }, field('Phoenix version', version), field('System', platform)),
    field('Your email (optional)', email, 'Only to ask you more about this report or tell you when it is fixed. Never shown or shared.'),
    h('label', { class: 'field' }, h('span', {}, 'Files (optional)'), files, fileHint),
    h('label', { class: 'trap', 'aria-hidden': 'true' }, 'Website', website),
    submit, progress);
  el.addEventListener('submit', async (e) => {
    e.preventDefault();
    const chosen = [...files.files];
    if (form && chosen.length > form.maxFiles) {
      showError(new Error(`Choose at most ${form.maxFiles} files.`));
      return;
    }
    const big = form ? chosen.find((f) => f.size > form.maxFileBytes) : null;
    if (big) {
      showError(new Error(`${big.name} is larger than ${bytes(form.maxFileBytes)}. Leave it out, or send a smaller one.`));
      return;
    }
    submit.disabled = true;
    try {
      const made = await sendReport();
      const failed = [];
      for (const [i, f] of chosen.entries()) {
        if (!made.id) {
          break;
        }
        try {
          await send('POST', `/api/bugs/${made.id}/attachments?token=${encodeURIComponent(made.uploadToken)}&name=${encodeURIComponent(f.name)}`, f,
            (p) => { progress.textContent = `Sending ${f.name} (${i + 1} of ${chosen.length}): ${Math.round(p * 100)}%`; });
        } catch (err) {
          failed.push(`${f.name}: ${err.message}`);
        }
      }
      clear(body,
        h('div', { class: 'note' }, made.id ? `Thank you. Your report is number ${made.id}.` : 'Thank you. Your report is in.'),
        failed.length ? h('div', { class: 'error' }, 'Some files did not go: ', failed.join('; ')) : null,
        h('p', {}, email.value.trim() ? 'We will email you if we need to know more.' : 'We read every report.'),
        h('a', { class: 'btn wide', href: '/report' }, 'Report another bug'),
        h('a', { class: 'btn ghost wide', href: 'https://phoenixanimate.com/' }, 'Back to phoenixanimate.com'));
    } catch (err) {
      showError(err);
      submit.disabled = false;
      progress.textContent = '';
    }
  });
  clear(body, el);
  return page;
}

// ── Admin > Bugs ─────────────────────────────────────────────────────────

function replyDialog(bug) {
  return formDialog({
    title: `Email the reporter of #${bug.id}`,
    note: `To ${bug.email}. Their answer comes to your own address.`,
    fields: [h('label', { class: 'field' }, h('span', {}, 'Message'), h('textarea', { name: 'text', rows: 8, required: true }))],
    submit: 'Send',
    onSubmit: (data) => post(`/api/admin/bugs/${bug.id}/reply`, { text: data.text }),
  });
}

function bugPanel(bug, change) {
  const status = h('select', { 'aria-label': 'Status' },
    Object.entries(STATUS_LABELS).map(([value, label]) => h('option', { value, selected: bug.status === value }, label)));
  status.addEventListener('change', change(() => patch(`/api/admin/bugs/${bug.id}`, { status: status.value })));
  const note = h('textarea', { rows: 2, maxlength: 5000, placeholder: 'A note for admins' }, bug.note);
  note.addEventListener('change', async () => {
    try {
      await patch(`/api/admin/bugs/${bug.id}`, { note: note.value });
      toast('Note saved.');
    } catch (err) {
      showError(err);
    }
  });
  const from = bug.reporter ? person(bug.reporter) : h('span', {}, bug.email ? bug.email : 'Anonymous');
  return h('div', { class: 'panel stack bug' },
    h('div', { class: 'row wrap' },
      h('div', { class: 'grow' }, h('strong', {}, `#${bug.id} ${bug.title}`),
        h('div', { class: 'muted small' }, timeAgo(bug.createdAt), ' · ', h('span', { title: dateTime(bug.createdAt) }, dateTime(bug.createdAt)),
          bug.version ? ` · Phoenix ${bug.version}` : '', bug.platform ? ` · ${bug.platform}` : '',
          bug.sameAddress ? ` · ${bug.sameAddress} more from the same address` : '', bug.blocked ? ' · address blocked' : '')),
      status),
    h('div', { class: 'row wrap muted small' }, 'From ', from, bug.reporter && bug.email ? ` (${bug.email})` : null),
    h('div', { class: 'bug-text' }, bug.description),
    bug.steps ? [h('div', { class: 'muted small' }, 'Steps'), h('div', { class: 'bug-text' }, bug.steps)] : null,
    bug.attachments.length ? h('div', { class: 'row wrap' }, bug.attachments.map((a) => h('a', {
      class: 'btn ghost', href: `/api/admin/bugs/${bug.id}/attachments/${a.id}`, download: a.name,
    }, icon('download'), `${a.name} (${bytes(a.size)})`))) : null,
    note,
    h('div', { class: 'row wrap' },
      bug.email ? h('button', { type: 'button', class: 'btn', onclick: () => replyDialog(bug) }, 'Email the reporter') : null,
      h('div', { class: 'grow' }),
      bug.blocked
        ? h('button', { type: 'button', class: 'btn', onclick: change(() => post(`/api/admin/bugs/${bug.id}/block`, { blocked: false })) }, 'Unblock the address')
        : h('button', { type: 'button', class: 'btn', title: 'Marks it spam; reports from its address are dropped from now on', onclick: change(() => post(`/api/admin/bugs/${bug.id}/block`, { blocked: true })) }, 'Spam and block'),
      h('button', {
        type: 'button', class: 'btn danger', onclick: change(async () => {
          if (!(await confirmDialog({ title: `Delete report #${bug.id}?`, message: 'The report and its files are deleted for good.', confirm: 'Delete', danger: true }))) {
            return false;
          }
          return del(`/api/admin/bugs/${bug.id}`);
        }),
      }, 'Delete')));
}

export async function adminBugs(change) {
  const status = new URLSearchParams(location.search).get('status') || 'open';
  const { bugs, counts, storage } = await get(`/api/admin/bugs?status=${encodeURIComponent(status)}`);
  const filters = [['open', `Open (${counts.new + counts.confirmed})`], ...Object.entries(STATUS_LABELS).map(([s, label]) => [s, `${label} (${counts[s]})`]), ['all', 'All']];
  return [
    h('div', { class: 'row wrap' },
      h('div', { class: 'tabs grow' }, filters.map(([s, label]) => h('a', { href: `/admin/bugs?status=${s}`, class: status === s ? 'active' : null }, label))),
      counts.spam ? h('button', {
        type: 'button', class: 'btn ghost', onclick: change(async () => {
          if (!(await confirmDialog({ title: `Delete ${counts.spam} spam reports?`, message: 'They and their files are deleted for good.', confirm: 'Delete them', danger: true }))) {
            return false;
          }
          return del('/api/admin/bugs/spam');
        }),
      }, 'Delete spam') : null),
    h('p', { class: 'muted small' }, 'Reports anyone sends from ', h('a', { class: 'link', href: '/report' }, '/report'),
      `. Their files take ${bytes(storage.bytes)} of ${bytes(storage.limit)}. Who may send them is under Settings.`),
    bugs.length ? bugs.map((b) => bugPanel(b, change)) : h('div', { class: 'empty' }, icon('shield'), h('h2', {}, 'No reports here')),
  ];
}
