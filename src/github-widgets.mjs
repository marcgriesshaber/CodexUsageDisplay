// Read-only provider. Credentials are verified and supplied by the coordinator.
const letters = 'ahmngctoldx';
const calendarQuery = 'query($login:String!){user(login:$login){contributionsCollection{contributionCalendar{weeks{contributionDays{date contributionCount contributionLevel}}}}}}';
const userOK = s => typeof s === 'string' && /^[a-z\d](?:[a-z\d-]{0,37}[a-z\d])?$/i.test(s) && !s.includes('--');
const repoOK = s => typeof s === 'string' && s.split('/').length === 2 && userOK(s.split('/')[0]) && /^[\w.-]{1,100}$/.test(s.split('/')[1]) && !['.', '..'].includes(s.split('/')[1]);
const num = n => { if (!Number.isSafeInteger(n) || n < 0) throw Error('Invalid data'); return n; };
const clean = (s, n) => String(s).replace(/[^\x20-\x7e]|[|~]/g, ' ').slice(0, n);
const field = (value, label, detail = '', note = '', extra = {}) => ({ value: clean(value, 12), label: clean(label, 26), detail: clean(detail, 28), note: clean(note, 28), ...extra });
const unavailable = reason => field('--', 'Unavailable', reason, 'No verified data');

export function createGitHubWidgets({ fetchImpl = globalThis.fetch, now = Date.now,
  env = process.env, refreshMs = 300000, timeoutMs = 8000,
  setTimeoutImpl = setTimeout, clearTimeoutImpl = clearTimeout } = {}) {
  const override = env.METER_GITHUB_REPO;
  refreshMs = Math.max(60000, Math.min(3600000, Number(refreshMs) || 300000));
  timeoutMs = Math.max(100, Math.min(30000, Number(timeoutMs) || 8000));
  let credentialKey = '', denied = false;
  let identity = '', selection = '', generation = 0, running = false, expires = 0, blockedUntil = 0, values = {};
  const active = new Set();
  let budgetStart = now(), budgetUsed = 0, priorStars;
  function reset() { generation++; for (const c of active) c.abort(); active.clear(); running = false; values = {}; expires = 0; priorStars = undefined; }
  async function refresh(g, login, keys, credential) {
    const token = credential?.token;
    let requests = 0;
    const check = () => { if (g !== generation) throw Error('Cancelled'); };
    async function get(path, auth = !!token, html = false) {
      check();
      if (now() - budgetStart >= 3600000) { budgetStart = now(); budgetUsed = 0; }
      if (++requests > (token ? 128 : 48) || now() < blockedUntil) throw Error('Rate limited');
      if (budgetUsed >= (token ? 4000 : 50)) { blockedUntil = Math.max(blockedUntil, budgetStart + 3600000); throw Error('Local hourly request limit'); }
      budgetUsed++;
      const url = html ? `https://github.com/users/${login}/contributions` : `https://api.github.com${path}`;
      const controller = new AbortController(); active.add(controller); let timer;
      try {
        return await Promise.race([(async () => {
          const graphql = path === '/graphql' && auth && !html;
          const response = await fetchImpl(url, { method: graphql ? 'POST' : 'GET', redirect: 'error', signal: controller.signal,
            ...(graphql ? {body:JSON.stringify({query:calendarQuery,variables:{login}})} : {}),
            headers: { Accept: html ? 'text/html' : 'application/vnd.github+json', ...(graphql ? {'Content-Type':'application/json'} : {}), ...(auth ? { Authorization: `Bearer ${token}` } : {}) } });
          check();
          if (response.redirected) throw Error('Redirect rejected');
          const limited = response.status === 429 || response.headers?.get('retry-after') || response.headers?.get('x-ratelimit-remaining') === '0';
          if (limited || (!token && response.status === 403)) {
            const retry = Number(response.headers?.get('retry-after'));
            const resetAt = Number(response.headers?.get('x-ratelimit-reset')) * 1000;
            blockedUntil = Math.max(blockedUntil, now() + 60000, Number.isFinite(retry) ? now() + Math.min(retry, 86400) * 1000 : 0,
              Number.isFinite(resetAt) ? Math.min(resetAt, now() + 86400000) : 0);
          }
          // A missing release or lack of Dependabot permission must not disable every widget.
          if (token && (response.status === 401 || (!limited && [403,404].includes(response.status) &&
              (path.startsWith('/user/repos?') || /^\/repos\/[^/]+\/[^/]+$/.test(path))))) {
            denied = true; values = {}; priorStars = undefined; throw Error('Access lost');
          }
          if (!limited && response.status === 404 && path.endsWith('/releases/latest')) return null;
          const alertsForbidden = !limited && response.status === 403 && path.includes('/dependabot/alerts?');
          if (!response.ok && !alertsForbidden) throw Error(response.status === 403 ? 'Permission or rate limit' : response.status === 404 ? 'Not available' : 'GitHub request failed');
          if (Number(response.headers?.get('content-length')) > 1048576) throw Error('Response too large');
          if (!response.body?.getReader) throw Error('Invalid response');
          const reader = response.body.getReader(); let size = 0, text = ''; const decoder = new TextDecoder();
          try { for (;;) { const r = await reader.read(); check(); if (r.done) break; size += r.value.byteLength; if (size > 1048576) throw Error('Response too large'); text += decoder.decode(r.value, { stream: true }); } text += decoder.decode(); }
          finally { void reader.cancel().catch(() => {}); }
          check();
          if (alertsForbidden) return /dependabot alerts are disabled/i.test(text) ? 'disabled' : 'denied';
          return html ? text : JSON.parse(text);
        })(), new Promise((_, reject) => { timer = setTimeoutImpl(() => { controller.abort(); reject(Error('Request timed out')); }, timeoutMs); timer?.unref?.(); })]);
      } finally { clearTimeoutImpl(timer); active.delete(controller); }
    }
    const memo = new Map();
    const once = (key, fn) => { if (!memo.has(key)) memo.set(key, fn()); return memo.get(key); };
    const owner = async () => { if (!token) throw Error('Credential required'); };
    const repository = () => once('repo', async () => {
      let name = override;
      if (name !== undefined && !repoOK(name)) throw Error('Invalid repository override');
      if (!name) {
        const list = await get(token ? '/user/repos?affiliation=owner,collaborator,organization_member&sort=pushed&direction=desc&per_page=100' : `/users/${login}/repos?type=owner&sort=pushed&direction=desc&per_page=100`);
        if (!Array.isArray(list)) throw Error('Invalid repositories');
        name = list.find(r => r.fork === false && (token || r.private === false && r.owner?.login?.toLowerCase() === login.toLowerCase()))?.full_name;
      }
      if (!repoOK(name)) throw Error('No repository');
      // Verify the exact selected repository through the same authorization context.
      const r = await get(`/repos/${name}`);
      if (!validRepo(r, name)) throw Error('Invalid repository metadata');
      return { ...r, path: `/repos/${name}` };
    });
    const validRepo = (r, name) => r && typeof r.private === 'boolean' && repoOK(r.full_name) &&
      r.full_name.toLowerCase() === name.toLowerCase() && userOK(r.owner?.login) &&
      r.owner.login.toLowerCase() === name.split('/')[0].toLowerCase() &&
      (!r.visibility || r.visibility === (r.private ? 'private' : 'public') || token && r.private && r.visibility === 'internal') && (token || r.private === false);
    const pulls = () => once('pulls', async () => { const r = await repository(); const list = await get(`${r.path}/pulls?state=open&per_page=20`); if (!Array.isArray(list)) throw Error('Invalid pull requests'); return { r, list }; });
    const calendar = () => once('calendar', async () => {
      const days = new Map();
      if (token) {
        const result = await get('/graphql');
        const weeks = result.data?.user?.contributionsCollection?.contributionCalendar?.weeks;
        if (result.errors || !Array.isArray(weeks)) throw Error('Calendar unavailable');
        const levels = ['NONE', 'FIRST_QUARTILE', 'SECOND_QUARTILE', 'THIRD_QUARTILE', 'FOURTH_QUARTILE'];
        for (const week of weeks) {
          if (!Array.isArray(week.contributionDays)) throw Error('Invalid calendar');
          for (const d of week.contributionDays) {
            if (!/^\d{4}-\d{2}-\d{2}$/.test(d.date) || !levels.includes(d.contributionLevel)) throw Error('Invalid calendar');
            num(d.contributionCount);
            if (d.date <= new Date(now()).toISOString().slice(0, 10)) days.set(d.date, levels.indexOf(d.contributionLevel));
          }
        }
      }
      const html = token ? '' : await get('', false, true);
      for (const tag of html.matchAll(/<[^>]+\bdata-date="\d{4}-\d{2}-\d{2}"[^>]*>/g)) {
        const date = /data-date="([^"]+)"/.exec(tag[0])[1], level = /data-level="([0-4])"/.exec(tag[0]);
        if (level && date <= new Date(now()).toISOString().slice(0, 10)) days.set(date, +level[1]);
      }
      const sorted = [...days].sort(([a], [b]) => a.localeCompare(b));
      if (sorted.length < 84) throw Error('Calendar unavailable'); return sorted;
    });
    async function load(key) {
      if (key === 'n') {
        if (!token) return unavailable('Needs notifications access');
        await owner();
        const threads = await get('/notifications?all=false&per_page=100');
        if (!Array.isArray(threads)) throw Error('Invalid notifications');
        if (threads.some(t => !repoOK(t.repository?.full_name) || typeof t.repository?.private !== 'boolean')) throw Error('Invalid notifications');
        const unread = threads.filter(t => t.unread === true);
        const mentions = unread.filter(t => ['mention','team_mention'].includes(t.reason)).length;
        const reviews = unread.filter(t => t.reason === 'review_requested').length;
        return field(unread.length, 'Unread notifications', `${mentions} mentions ${reviews} reviews`, 'All repos; first 100');
      }
      if (key === 'g' || key === 'c') {
        const days = await calendar();
        if (key === 'g') {
          // End on Saturday: Sunday-to-Saturday columns, never fabricate future days.
          let end = days.length - 1; while (end >= 0 && new Date(`${days[end][0]}T00:00:00Z`).getUTCDay() !== 6) end--;
          const window = days.slice(end - 83, end + 1);
          if (window.length !== 84 || window.some((d, i) => i && Date.parse(d[0]) - Date.parse(window[i - 1][0]) !== 86400000)) throw Error('Calendar incomplete');
          return field('12 weeks', 'Contributions', 'Sun-Sat weekly columns', 'Completed weeks; levels 0-4', { chart: window.map(d => d[1]).join('') });
        }
        let record = 0, run = 0; for (let i = 0; i < days.length; i++) { run = days[i][1] ? (i && Date.parse(days[i][0]) - Date.parse(days[i-1][0]) === 86400000 ? run : 0) + 1 : 0; record = Math.max(record, run); }
        let end = days.length - 1; const today = new Date(now()).toISOString().slice(0, 10);
        if (days[end][0] !== today) throw Error('Calendar not current');
        if (!days[end][1]) end--; let current = 0;
        while (end >= 0 && days[end][1]) { current++; if (end && Date.parse(days[end][0]) - Date.parse(days[end-1][0]) !== 86400000) break; end--; }
        return field(current, 'Current streak', `Record ${record} days`, 'Record in calendar window');
      }
      if (key === 't') {
        const day = new Date(now());
        const start = day.setHours(0, 0, 0, 0);
        const end = day.setDate(day.getDate() + 1);
        const stamp = ms => new Date(ms).toISOString().replace('.000Z', 'Z');
        const q = `author:${login} author-date:${stamp(start)}..${stamp(end - 1000)}`;
        const search = await get(`/search/commits?${new URLSearchParams({q, per_page:'1'})}`);
        if (search.incomplete_results !== false) throw Error('Incomplete commit search');
        const commits = num(search.total_count);
        const events = await get(`/users/${login}/events${token ? '' : '/public'}?per_page=100`); if (!Array.isArray(events)) throw Error('Invalid events');
        let prs = 0, merged = 0, reviews = 0;
        for (const e of events) {
          const at = Date.parse(e.created_at);
          if (!(at >= start && at < end) || e.actor?.login?.toLowerCase() !== login) continue;
          if (e.type === 'PullRequestEvent') {
            if (e.payload?.action === 'opened') prs++;
            if (e.payload?.action === 'merged' || (e.payload?.action === 'closed' && e.payload.pull_request?.merged === true)) merged++;
          }
          if (e.type === 'PullRequestReviewEvent' && e.payload?.action === 'created') reviews++;
        }
        return field(commits, token ? 'Commits today' : 'Public commits today', `${prs} opened  ${merged} merged`, `${reviews} reviews / last 100 events`);
      }
      const r = await repository();
      if (key === 'o') {
        const stars = num(r.stargazers_count);
        const trend = priorStars === undefined ? 'Trend needs another refresh' : `Stars ${stars - priorStars >= 0 ? '+' : ''}${stars - priorStars} since refresh`;
        priorStars = stars;
        return field(stars, 'Repository stars', `${num(r.forks_count)} forks ${num(r.subscribers_count)} watch`, trend);
      }
      if (key === 'a') {
        const runs = await get(`${r.path}/actions/runs?per_page=30`); num(runs.total_count); if (!Array.isArray(runs.workflow_runs)) throw Error('Invalid runs');
        const list = runs.workflow_runs;
        const chart = list.slice(0,20).reverse().map(run => run.status !== 'completed' ? '5' : run.conclusion === 'success' ? '9' : '1').join('');
        return field(runs.total_count, 'Workflow runs', `${list.filter(x => x.status !== 'completed').length} active ${list.filter(x => x.conclusion === 'failure').length} failed`, 'Last 30 / high = success', {chart});
      }
      if (key === 'l') {
        const release = await get(`${r.path}/releases/latest`);
        if (release === null) return field('--', 'No visible release', 'Latest stable release');
        if (!Array.isArray(release.assets)) throw Error('Invalid release');
        return field(release.assets.reduce((n, a) => n + num(a.download_count), 0), 'Release asset downloads', release.tag_name, 'Latest stable; assets only');
      }
      if (key === 'd') {
        await owner(); const alerts = await get(`${r.path}/dependabot/alerts?state=open&per_page=100`, true);
        if (alerts === 'disabled') return field('--', 'Dependabot', 'Alerts disabled for repo');
        if (alerts === 'denied') return field('--', 'Dependabot', 'No access to alerts');
        if (!Array.isArray(alerts)) throw Error('Invalid alerts'); const counts = { critical: 0, high: 0, medium: 0, low: 0 };
        for (const alert of alerts) { const severity = alert.security_advisory?.severity; if (!(severity in counts)) throw Error('Unknown severity'); counts[severity]++; }
        return field(alerts.length, 'Open Dependabot alerts', `C${counts.critical} H${counts.high} M${counts.medium} L${counts.low}`, 'First 100; security permission');
      }
      if (key === 'h' || key === 'm') {
        const { list } = await pulls(); let ready = 0, conflicts = 0, pass = 0, reviews = 0;
        for (const p of list.slice(0, 8)) {
          const number = num(p.number); if (!number) throw Error('Invalid PR');
          const pr = await once(`pr:${number}`, () => get(`${r.path}/pulls/${number}`));
          if (!validRepo(pr.base?.repo, r.full_name) || pr.base.repo.private !== r.private) throw Error('Invalid PR base');
          if (pr.mergeable === false || pr.mergeable_state === 'dirty') conflicts++;
          if (key === 'm') { if (pr.state === 'open' && pr.draft === false && pr.mergeable === true && pr.mergeable_state === 'clean') ready++; }
          else {
            if (!/^[a-f\d]{40}$/i.test(pr.head?.sha)) throw Error('Invalid commit');
            const checks = await get(`${r.path}/commits/${pr.head.sha}/check-runs?per_page=100`);
            const status = await get(`${r.path}/commits/${pr.head.sha}/status?per_page=100`);
            const rs = await get(`${r.path}/pulls/${number}/reviews?per_page=100`);
            if (!Array.isArray(checks.check_runs) || !Array.isArray(rs)) throw Error('Invalid checks');
            if (checks.total_count <= 100 && checks.check_runs.length === checks.total_count && checks.check_runs.every(c => c.status === 'completed' && ['success', 'neutral', 'skipped'].includes(c.conclusion)) && (status.total_count === 0 || status.state === 'success') && checks.total_count + num(status.total_count) > 0) pass++;
            reviews += rs.length;
          }
        }
        return key === 'm' ? field(ready, 'Verified merge ready', `${list.slice(0,8).length} PRs checked`, 'REST clean; first 8 open PRs') : field(pass, 'PRs passing CI', `${conflicts} conflicts ${reviews} reviews`, 'First 8 PRs; reviews max 100');
      }
      if (key === 'x') {
        const since = new Date(now() - 7 * 86400000).toISOString();
        const commits = await get(`${r.path}/commits?since=${encodeURIComponent(since)}&per_page=20`);
        if (!Array.isArray(commits)) throw Error('Invalid commits'); let added = 0, deleted = 0;
        for (const c of commits) {
          if (!/^[a-f\d]{40}$/i.test(c.sha)) throw Error('Invalid commit');
          // GitHub returns whole-commit stats even when the file list is paginated.
          const d = await get(`${r.path}/commits/${c.sha}?per_page=1`);
          added += num(d.stats?.additions);
          deleted += num(d.stats?.deletions);
        }
        return field(`+${added}`, 'Code changes last 7 days', `-${deleted} deleted`, 'Default branch, 20 max');
      }
      return unavailable('Unsupported widget');
    }
    try {
      // Sequential widgets bound concurrent load; shared prerequisites are memoized.
      for (const key of keys) {
        check();
        try { if (denied) throw Error('Access lost'); const result = await load(key); check(); if (denied) throw Error('Access lost'); values[key] = result; }
        catch (e) {
          check();
          // Never send exception strings containing private paths, response fragments or headers.
          const hint = token ? (denied ? 'Access lost' : 'Check access or data') : e.message;
          values[key] = !token && values[key] && values[key].value !== '--' ? { ...values[key], stale: true, note: clean(hint, 28) } : unavailable(hint);
        }
      }
    } catch { /* Cancelled generations never publish. */ }
    finally { if (g === generation) { running = false; expires = now() + refreshMs; } }
  }
  return { snapshot(login, pages, credential) {
    const auth = credential && typeof credential.token === 'string' && /^[\x21-\x7e]{1,2048}$/.test(credential.token) && Number.isSafeInteger(credential.generation) && credential.generation >= 0 ? { token: credential.token, generation: credential.generation } : undefined;
    const nextCredentialKey = auth ? `${auth.generation}:${auth.token}` : '';
    if (credentialKey !== nextCredentialKey) { reset(); credentialKey = nextCredentialKey; denied = false; blockedUntil = 0; }
    const valid = userOK(login) ? login.toLowerCase() : '';
    const keys = [...new Set((Array.isArray(pages) ? pages : typeof pages === 'string' ? [...pages] : []).filter(k => letters.includes(k) && k.length === 1))].sort();
    const selected = keys.join('');
    if (identity !== valid || selection !== selected) { reset(); identity = valid; selection = selected; }
    if (!valid || !keys.length) return {};
    if (!denied && !running && now() >= expires && now() >= blockedUntil) { running = true; void refresh(generation, valid, keys, auth); }
    return Object.fromEntries(keys.map(k => [k, values[k] ? { ...values[k], ...(now() >= expires ? { stale: true } : {}) } : unavailable(now() < blockedUntil ? 'Rate limited' : denied ? 'Access lost' : auth ? 'Loading data' : 'Loading public data')]));
  } };
}
