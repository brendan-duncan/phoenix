# Site analytics (self-hosted collector)

This optional Node.js collector stores page views, guide reading statistics and
download counts in SQLite. The dashboard requires a password. Review your
[privacy notice](../website/privacy.html) and retention settings before enabling collection.

| Path | Role |
| --- | --- |
| `phoenix_analytics.js` | Client script. Batches events and sends them with `sendBeacon` to `/a/collect`. |
| `../website/assets/site.js` | Loads the client (`assets/analytics.js`) after it builds the page, only on configured hosts. |
| `../tools/deploy_site.py` | Publishes the client as `assets/analytics.js` with the site, stamped with the commit. |
| `collector/server.mjs` | The collector: ingest, safeguards, dashboard API, maintenance, CLI. |
| `collector/lib/` | Storage (`store.mjs`), dashboard queries, validation and rate limits (`ingest.mjs`), UA parsing, geo lookup, auth. |
| `collector/dashboard/` | The dashboard page (plain JS + inline SVG, jsPDF vendored for PDF export). |
| `collector/phoenix-analytics.service` | systemd unit with memory and CPU limits. |
| `collector/apache.conf` | Apache lines that proxy `/a/` to the collector. |
| `../tools/deploy_analytics.py` | Uploads the collector to the server and restarts it. |
| `tests/` | Unit tests, a client test in a fake page, and an end-to-end test that runs the real server. |

The client only sends from hosts in its allowlist.
`site.js` doesn't even load it anywhere else, so the guide opened from disk
(`file://`), from a local server or from a mirror sends nothing. Visitors with
Do Not Track or Global Privacy Control are skipped, and so are automated
browsers (`navigator.webdriver`). `?notrack` opts a browser out (remembered in
`localStorage` as `phoenix.analytics.off`) and `?track` opts it back in.

## Privacy model

- There's no cookie and no persistent identifier. A visit ("session") is a
  random id in `sessionStorage` (`phoenix.sid`), so it ends when the tab closes.
- A **visitor** is `sha256(daily salt | IP | user agent | host)`, cut to 16 hex
  characters. The salt is random, rotates at UTC midnight and the old one is
  discarded, so visitors can't be linked across days. As a result, "visitors"
  over a multi-day range is the sum of each day's unique visitors.
- IPs are never stored. They're used in memory for the location lookup, the
  hash and rate limiting, then dropped.
- Location (country, region/state, city) comes from DB-IP's free "IP to City
  Lite" database (CC BY 4.0), looked up in memory at ingest. City-level lite
  data is approximate (often the ISP's nearest hub). The dashboard footer and
  the privacy page carry the attribution.
- The search box's query text is never sent, only its length, word count,
  result count and whether a result was chosen. Mail links record only that a
  mail link was clicked.

Your reverse proxy may separately log IP addresses. Configure retention for those logs too.

## One-time server setup

The collector requires Node.js 22.13 or newer at `/usr/bin/node`. The following
example uses Linux, systemd and Apache. Choose your own names and SSH identity.
Keep website deployment access separate from Cloud administration.

1. Copy [deploy_site.ini.example](../tools/deploy_site.ini.example) to
   `tools/deploy_site.ini`. Enter the SSH connection details, web root and
   public HTTPS URL. Use a dedicated site publisher with write access to the
   web root and collector code. Run the following on the server as an
   administrator, replacing `site-publisher` with that existing account.

   ```sh
   sudo useradd --system --user-group --no-create-home --home /var/lib/phoenix-analytics --shell /usr/sbin/nologin phoenix-analytics
   sudo install -d -m 755 -o site-publisher /opt/phoenix-analytics
   sudo install -d -m 700 -o phoenix-analytics -g phoenix-analytics /var/lib/phoenix-analytics
   ```

2. Run `python tools/deploy_analytics.py --no-restart` from the checkout.
   On the server, initialize the dashboard password and optional location database
   as the service user. Keep the data outside the published folders.

   ```sh
   cd /opt/phoenix-analytics
   sudo -u phoenix-analytics env ANALYTICS_DATA_DIR=/var/lib/phoenix-analytics node server.mjs set-password
   sudo -u phoenix-analytics env ANALYTICS_DATA_DIR=/var/lib/phoenix-analytics node server.mjs update-geo
   ```

3. Put `ANALYTICS_HOSTS=example.org,www.example.org` in a root-owned
   `/etc/phoenix-analytics.env`, using your own domains. Keep the listener on
   loopback. Install the [service unit](collector/phoenix-analytics.service)
   from a trusted checkout after reviewing it.

   ```sh
   sudo install -m 644 phoenix-analytics.service /etc/systemd/system/
   sudo systemctl daemon-reload
   sudo systemctl enable --now phoenix-analytics
   curl -fsS http://127.0.0.1:8791/health
   ```

4. Enable Apache's `proxy` and `proxy_http` modules. Add the
   [proxy configuration](collector/apache.conf) to the HTTPS virtual host,
   check it with `sudo apache2ctl configtest` and reload Apache. Confirm an
   unauthenticated request to `https://example.org/a/dashboard/` returns 401.
5. Change `ANALYTICS_HOSTS` in [site.js](../website/assets/site.js) and
   `hosts` in [the client](phoenix_analytics.js) to match the collector.
   Deploy with `python tools/deploy_site.py` and check the dashboard.

For updates, `python tools/deploy_analytics.py --dry-run` lists the upload.
The default deploy restarts the service. Allow the publisher to restart only
that unit or use `--no-restart` and have an administrator restart it.
Run `update-geo` monthly as the service user if you use location reports.

### Existing installations and recovery

Before changing accounts or paths, stop the collector and back up its unit,
settings and complete data directory. Copy the data (including any SQLite
sidecars) into the private state directory, set ownership to the service
account and restrict access to that account. Set `[analytics] dir` in the
ignored INI to the new **code** directory. Start the service and verify
health, dashboard authentication and existing statistics. Keep the old copy
private. If verification fails, stop the service and restore the original unit,
paths and data before restarting. Keep regular backups outside the web root.

## Safeguards

The collector limits resource use at several stages.

| Layer | Limit | Adjustable in Admin |
| --- | --- | --- |
| Apache | `LimitRequestBody 64 KB` on `/a/` | no |
| Global request rate | 200 requests/s (burst 400); excess gets `429` without the body being read | yes |
| Request size | 16 KB, at most 30 events per request, 16 properties per event | no |
| Bots | UA patterns (crawlers, headless, curl, …) are dropped and counted | no |
| Origin | the payload host and `Origin` header must match allowed hosts | no |
| Per-IP rate | 120 events/min; an IP that keeps hitting the limit is ignored for 15 min | yes |
| Global event rate | 3000 events/min across all IPs, which bounds a rotating-IP flood | yes |
| Daily cap | 200,000 stored events per UTC day | yes |
| Database size | stop storing past 1024 MB | yes |
| Write queue | at most 5000 pending events, written once a second in one transaction | no |
| Connections | 256 max; 5 s header and 10 s request timeouts | no |
| Dashboard login | 10 failures per IP per 15 min, then locked out | no |
| systemd | `MemoryHigh=128M`, `MemoryMax=160M`, `CPUQuota=50%`, `Nice=10`, auto-restart | edit the unit |

Every dropped event is counted by reason under **Admin → Ingestion health**,
and **Pause ingestion** drops everything at once.

## Retention and cleanup

Raw events are kept for **396 days (13 months)** by default. Change this under
**Admin → Settings** (and update the privacy page if you do). Once a UTC day,
the collector rolls each finished day up into daily totals (views, visitors,
visits, bounces, duration, plus pageview breakdowns by page, referrer, country,
browser, OS, device, screen, language and section, and per-event counts), then
deletes raw events older than the retention window. Daily totals are kept
forever, so the Overview's long-range charts, tables and download count survive
retention. Filters, the Reading and Downloads tabs and custom-event details only
cover the raw window.

**Admin → Cleanup** can delete raw events older than a date, by event name, by
path prefix, or within a date range (optionally with that range's daily totals).
It can also run maintenance immediately, compact the file (`VACUUM`) and export
the current range as CSV. Deletes run in chunks so collection keeps going, and
freed space is reused automatically.

## Dashboard

- **Overview:** views, visitors, visits, bounce rate, visit duration and app
  downloads against the previous period; views and visitors over time; pages
  (plus entry, exit and with query), referrers, locations (countries / regions /
  cities), browsers and their versions, OS and OS versions, devices, screens /
  languages and guide sections. Click a row to filter everything by it.
- **Realtime:** the last 30 minutes, refreshing every 10 s: views per minute,
  active pages, countries and a live event feed.
- **Events:** every custom event with counts. Pick one to see it over time and
  how each property's values are distributed; numeric properties also show
  median / p95 / min / max.
- **Reading:** per guide page, scroll depth (50% / end), completion, average
  depth, time on page and code copies; the headings reached on a page, as a
  funnel (pick the page, or filter by it); the search box (uses, how often a
  result is chosen or nothing is found, average position chosen); tutorials
  opened and where from; theme toggles.
- **Downloads:** app downloads over time next to lesson files; by file, by the
  platform the file is for, by kind (installer / portable / AppImage); the
  visitor's OS against the file's platform; the pages the links were clicked on;
  lesson files; outbound links by target and URL.
- **Admin:** storage, settings, ingestion health, cleanup and changing the password.

State lives in the URL hash, so any view can be bookmarked. The ⤓ button
downloads the current view (every tab except Admin) as a PDF, a standalone HTML
page or Markdown. The PDF is real text drawn with jsPDF 4.2.1 and
jsPDF-AutoTable 5.0.8 (MIT), vendored as `dashboard/jspdf.umd.min.js` and
`dashboard/jspdf.plugin.autotable.min.js` and loaded only on the first PDF
download. Their built-in fonts cover Windows-1252 only, so flags and arrows are
dropped or spelled out in the PDF.

## What gets recorded

Every beacon carries the visit id, screen size, language, touch-point count and,
on Chromium browsers, User-Agent Client Hints (brand, full version and platform
version). The collector adds the page path (with `index.html` / `.html`
stripped), query string, guide section, external referrer (landing page only),
country / region / city, browser and major version, OS and version, and device
class.

Sections (`kind`): `home` (`/`), `install` (`/get-started`), `tutorials` (the
Interactive tutorials index), `tutorial` (`/first-animation` and
`/tutorial-*`), `about` (`/privacy`) and `guide` (everything else). The client's
`pageKind()` and the collector's `classifyPath()` must agree.

| Event | Where | Data |
| --- | --- | --- |
| `pageview` | all pages | — |
| `vitals` | all pages | `lcp`, `fcp`, `cls`, `inp`, `ttfb`; sent once when the page is first hidden |
| `time-on-page` | all pages | visible `seconds` and `bucket`; `depth` (furthest % of the article seen, in steps of 5; 100 for a page that fits on one screen), `sections` reached of `of` headings |
| `read-depth` | all pages | `depth` 25 / 50 / 75 / 100 of the article text (from the top of `.content` to the pager), sent while scrolling; pages that hardly scroll send none |
| `read-complete` | all pages | reached 75% after at least 30 s of visible time; `seconds` |
| `section` | all pages | a heading (`h2`/`h3` with an id, outside cards) came into the top two thirds of the window: `id`, `n` (its position), `of`, `level`; once per heading, at most 40 per page |
| `search` | all pages | one per use of the search box: `len` (characters), `words`, `results` (shown; -1 if none rendered yet), `chosen`, `rank` (position of the chosen result). Ends on a chosen result, Enter, Escape, clearing the box, leaving it or leaving the page. Never the query text |
| `download` | all pages | an app download link: `file`, `os` (`windows` / `macos` / `linux`), `package` (`installer` / `portable` / `appimage`), `via` (`site` for `/download/…`, `github` for a release asset link), `where` (`page` / `header` / `footer` / `sidebar`) |
| `lesson-download` | tutorials | a tutorial's prepared FLA: `file`, `where` |
| `outbound` | all pages | a link off the site: `target` (`github-releases`, `github-issues`, `changelog`, `github`, `linkedin`, `mastodon`, `mail`, `other`), `host`, `url` (no query; none for mail), `where` |
| `tutorial-open` | tutorial pages | `tutorial` (page name), `from` (the previous guide page, `external` or `direct`) |
| `theme` | all pages | the theme button: `to` (`dark` / `light`) |
| `code-copy` | all pages | a copy made from inside `pre` / `code` (the text isn't sent) |
| `js-error` / `js-rejection` | all pages | `message`, `source`, `stack` (own frames only), `seq`, `build`, `thirdParty`; de-duplicated, at most 5 per page load |

Events are sent in batches of up to 20, every 5 s and whenever the page is
hidden or closed. Page code can send its own events with
`window.phoenixAnalytics?.track(name, data)`.

## Local development and tests

```sh
cd analytics/collector
ANALYTICS_DATA_DIR=./data node server.mjs set-password
ANALYTICS_DATA_DIR=./data ANALYTICS_PORT=8791 node --disable-warning=ExperimentalWarning server.mjs
# dashboard: http://127.0.0.1:8791/dashboard/
```

```sh
node --test "analytics/tests/*.test.mjs"     # from the repo root; Node 22.13+
```

The tests use only Node's built-in test runner. `client.test.mjs` runs the real
client in a small fake page (`fake_page.mjs`); `server.test.mjs` starts the
collector on a random port with a temporary data folder.

Collector environment variables: `ANALYTICS_BIND` (default `127.0.0.1`),
`ANALYTICS_PORT` (default `8791`), `ANALYTICS_DATA_DIR` (default
`collector/data`, ignored by git), `ANALYTICS_HOSTS` (comma-separated hostnames) and `ANALYTICS_TRUST_PROXY` (`0`
to ignore X-Forwarded-For).
