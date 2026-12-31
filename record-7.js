// Records how the page is used, only after the visitor has said OK. What is recorded is listed under Details in the question.
// Before that the server is told only that the question was shown and which button was pressed, to add one to a total: no ID.
(() => {
	// The page has two addresses. On GitHub it sends to the server by number; at its own address the server is the one it came from.
	const SERVER = /(^|\.)github\.io$/.test(location.hostname) ? 'https://5.222.111.192' : location.origin;
	const $ = (s) => document.querySelector(s), ask = $('#ask'), rec = $('#rec');
	if (!/^https:/.test(SERVER) || !ask.showModal || !AbortSignal.timeout) return;
	const KEY = 'recording', HALF_YEAR = 180 * 864e5;
	const TEXT = 2; // raised when more is recorded than the question said before: whoever agreed to an older text is asked again
	const hex = () => [...crypto.getRandomValues(new Uint8Array(16))].map((b) => b.toString(16).padStart(2, '0')).join('');
	// Kept in this browser: id (while recording is on), at (when the question was answered), ok (that id and the text it was agreed to, so that an older version of this page cannot reuse it for a new id) and gone (IDs whose data is not yet deleted).
	// Every tab reads it again before acting, so that an answer in one tab holds in all of them.
	const read = () => { try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch { return {}; } };
	const write = (c) => { try { localStorage.setItem(KEY, JSON.stringify(c)); return true; } catch { return false; } };
	const answered = (c) => Date.now() - (c.at || 0) < HALF_YEAR;
	const agreed = (c) => !!c.ok && c.ok.id === c.id && c.ok.text === TEXT;
	const on = (c) => !!c.id && agreed(c) && answered(c);
	const old = (c) => !!c.id && !agreed(c) && answered(c); // nothing is recorded until the new text is answered
	const post = (path, body, more) => fetch(SERVER + path, { method: 'POST', body: JSON.stringify(body), credentials: 'omit', referrerPolicy: 'no-referrer', ...more });

	let stop = null, deleting = false, paused = false, asked = null;
	const count = (what) => { if (asked !== null) post('/count', { what: what + asked }, { keepalive: true }).catch(() => {}); if (what !== 'shown') asked = null; };
	const label = () => {
		const c = read(), left = (c.gone || []).length;
		rec.textContent = on(c) ? (paused ? 'Recording: paused' : 'Recording: on') : old(c) ? 'Recording: paused, please answer again' : left ? (deleting ? 'Deleting...' : 'Recording: off, deletion pending') : 'Recording: off';
		$('#ask-id').textContent = c.id || (left ? c.gone.join(', ') + ' (deletion pending)' : 'None. Nothing is being recorded.');
		$('#ask-copy').hidden = !c.id && !left;
	};
	const open = () => {
		if (ask.open) return;
		const c = on(read());
		ask.classList.toggle('on', c);
		const changed = old(read());
		$('#ask-new').hidden = !changed;
		ask.setAttribute('aria-describedby', changed ? 'ask-new ask-more' : 'ask-more');
		$('#ask-yes').textContent = c ? 'Keep recording' : 'OK';
		$('#ask-no').textContent = c ? 'Stop and delete' : 'No thanks';
		label(); ask.showModal(); ask.focus();
	};
	const sync = () => { const c = read(); if (on(c)) start(c.id); else if (stop) stop(); label(); };

	$('#ask-yes').onclick = () => {
		ask.close(); count('ok');
		const c = read();
		if (!on(c)) { c.id = c.id || hex(); c.at = Date.now(); c.ok = { id: c.id, text: TEXT }; if (!write(c)) { rec.textContent = 'Recording: off, this browser cannot save your answer'; return; } }
		sync();
	};
	const no = () => {
		ask.close(); count('no');
		const c = read();
		if (c.id) c.gone = [...(c.gone || []), c.id];
		delete c.id; delete c.ok; c.at = Date.now();
		if (!write(c) && c.gone) { try { localStorage.removeItem(KEY); } catch {} }
		sync(); erase(c.gone);
	};
	// Tried again on every visit until the server has confirmed it
	const erase = async (ids) => {
		if (deleting || !(ids && ids.length)) return;
		deleting = true; label();
		for (const id of ids) {
			try {
				if (!(await post('/delete', { id }, { keepalive: true, signal: AbortSignal.timeout(10000) })).ok) continue;
				const c = read(); c.gone = (c.gone || []).filter((x) => x !== id); write(c);
			} catch {}
		}
		deleting = false; label();
	};
	$('#ask-no').onclick = no;
	ask.addEventListener('cancel', (e) => { e.preventDefault(); if (answered(read()) && !old(read())) ask.close(); else no(); }); // Escape: no, or no change
	addEventListener('keydown', (e) => { if (e.key === 'Escape' && ask.open) e.stopPropagation(); }, true); // not also Back in the menu
	addEventListener('storage', (e) => { if (e.key === KEY || e.key === null) { if (ask.open && answered(read()) && !old(read())) { ask.close(); asked = null; } sync(); } });
	rec.onclick = open;
	rec.hidden = false;
	$('#ask-copy').onclick = async () => {
		const c = read(), b = $('#ask-copy');
		try { await navigator.clipboard.writeText(c.id || (c.gone || []).join(', ')); b.textContent = 'Copied'; setTimeout(() => { b.textContent = 'Copy'; }, 2000); }
		catch { getSelection().selectAllChildren($('#ask-id')); } // the browser refused: select it, ready to be copied by hand
	};
	$('#details').onclick = () => { ask.querySelector('details').open = true; open(); };
	$('#details').hidden = false;

	function start(id) {
		if (stop) { if (stop.id === id) return; stop(); }
		const page = hex(), off = new AbortController(), opt = { capture: true, passive: true, signal: off.signal };
		let events = [], seq = 0, total = 0, waiting = [], sending = false;
		const leaving = new Set();
		const add = (k, e, more) => {
			if (++total > 20000) { if (total === 20001) events.push({ k: 'end', t: Math.round(performance.now()) }); return; }
			const x = { k, t: Math.round((e ? e.timeStamp : performance.now()) * 10) / 10, ...more };
			if (e && !e.isTrusted) x.u = true;
			events.push(x);
			if (events.length >= 400) send();
		};
		const at = (e) => ({ x: Math.round(e.clientX * 10) / 10, y: Math.round(e.clientY * 10) / 10, p: e.pointerType || '' });
		// Size in pixels and pressure of a touch or pen, as far as the browser tells them; a mouse has neither
		const press = (e) => e.pointerType === 'mouse' ? {} : { w: Math.round(e.width), h: Math.round(e.height), f: Math.round(e.pressure * 100) / 100 };
		const name = (e) => {
			const a = e.target.closest && e.target.closest('a,button');
			if (!a) return '';
			if (a.id === 'dl-mac' || a.id === 'dl-win' || a.id === 'dl-linux' || a.id === 'motion') return a.id;
			return a.dataset.open || (a.classList.contains('back') ? 'back' : /github\.com\/dhaap/.test(a.href) ? 'source' : /moddb\.com/.test(a.href) ? 'moddb' : /discord\.gg/.test(a.href) ? 'discord' : 'other');
		};
		let shown = null;
		const view = () => { const n = (document.querySelector('.panel:not([hidden])') || {}).id || 'menu'; if (n !== shown) add('view', null, { n: shown = n }); };
		const pack = () => { if (events.length) { waiting.push({ id, page, v: TEXT, seq, events, ...(seq++ ? {} : { env: environment() }) }); events = []; } };
		// One batch at a time; a failed one is tried again. If the server stays away, the oldest are dropped: the gap in seq shows it.
		const send = async () => {
			pack();
			while (waiting.length > 6) waiting.splice(waiting[0].env ? 1 : 0, 1);
			if (sending) return;
			sending = true;
			while (waiting.length && !off.signal.aborted) {
				if (read().id !== id) { end(); sync(); break; }
				const b = waiting[0];
				try {
					const r = await post('/record', b, { signal: AbortSignal.timeout(15000) });
					if (r.status >= 400 && r.status < 500) { end(); if (stop === null) paused = true; label(); break; } // full, or not wanted
					if (!r.ok) break;
					waiting = waiting.filter((x) => x !== b);
				} catch { break; }
			}
			sending = false;
		};
		// The page may not come back, so what is left goes at once. A browser takes at most 64 KB this way.
		const last = () => {
			pack();
			if (read().id !== id) return;
			let room = 60000;
			for (const b of waiting) {
				if (leaving.has(b)) continue; // already sent when the tab was hidden
				if ((room -= JSON.stringify(b).length) < 0) break;
				leaving.add(b);
				post('/record', b, { keepalive: true }).then((r) => { if (r.ok) waiting = waiting.filter((x) => x !== b); }).catch(() => {}).finally(() => leaving.delete(b));
			}
		};
		for (const [type, k] of [['pointermove', 'move'], ['pointerdown', 'down'], ['pointerup', 'up'], ['pointercancel', 'cancel']])
			document.addEventListener(type, (e) => add(k, e, k === 'down' ? { ...at(e), ...press(e), n: name(e) } : at(e)), opt);
		document.addEventListener('click', (e) => { add('click', e, { ...at(e), n: name(e), ...(e.isTrusted && e.detail === 0 ? { a: true } : {}) }); setTimeout(() => { if (!off.signal.aborted) view(); }); }, opt);
		document.addEventListener('scroll', (e) => add('scroll', e, { y: Math.round(scrollY) }), opt);
		addEventListener('resize', (e) => add('size', e, { x: innerWidth, y: innerHeight }), { signal: off.signal });
		addEventListener('hashchange', view, { signal: off.signal });
		addEventListener('popstate', view, { signal: off.signal });
		document.addEventListener('visibilitychange', (e) => { add(document.hidden ? 'hide' : 'show', e); if (document.hidden) last(); }, { signal: off.signal });
		addEventListener('pagehide', last, { signal: off.signal });
		const timer = setInterval(send, 5000);
		const early = setTimeout(send, 1000);
		const end = () => { off.abort(); clearInterval(timer); clearTimeout(early); events = []; waiting = []; if (stop === end) stop = null; };
		end.id = id; stop = end; paused = false;
		view();
	}

	// Which site the link was on: from ?from=reddit in the link, or else from what the browser tells. Only one of these words is sent, never the address.
	function from() {
		const sites = { reddit: /(^|\.)(reddit\.com|redd\.it)$|^com\.reddit\./, linkedin: /(^|\.)(linkedin\.com|lnkd\.in)$|^com\.linkedin\./, moddb: /(^|\.)moddb\.com$/, github: /(^|\.)github\.com$/,
			search: /^(www\.)?google\.[a-z.]+$|(^|\.)(bing\.com|duckduckgo\.com|ecosia\.org|qwant\.com|startpage\.com|yahoo\.com|yandex\.[a-z.]+)$|^com\.google\.android\.googlequicksearchbox$/ };
		const said = new URLSearchParams(location.search).get('from');
		if (Object.hasOwn(sites, said)) return said;
		let host = '';
		try { host = new URL(document.referrer).hostname; } catch {}
		if (!host || host === location.hostname) return 'none';
		return Object.keys(sites).find((s) => sites[s].test(host)) || 'other';
	}

	function environment() {
		const n = navigator, traces = [], chrome = /Chrome\//.test(n.userAgent) && !/Mobile/.test(n.userAgent);
		if ([...Object.getOwnPropertyNames(window), ...Object.getOwnPropertyNames(document)].some((k) => /^\$?cdc_|^\$chrome_async|^__(playwright|pw_|puppeteer|webdriver|selenium)|^_(selenium|phantom)$/.test(k))) traces.push('variable');
		if (/Headless/.test(n.userAgent)) traces.push('headless');
		if (chrome && !n.plugins.length) traces.push('no-plugins');
		if (chrome && !window.chrome) traces.push('no-chrome');
		if (!outerWidth) traces.push('no-window');
		if (!n.languages || !n.languages.length) traces.push('no-languages');
		return { webdriver: n.webdriver === true, traces, platform: n.platform || '', language: n.language || '', touch: n.maxTouchPoints || 0,
			width: innerWidth, height: innerHeight, ratio: devicePixelRatio, from: from() };
	}

	const first = read();
	sync(); erase(first.gone);
	if ((!answered(first) || old(first)) && !navigator.globalPrivacyControl) { open(); asked = old(first) ? '-again' : ''; count('shown'); } // a browser that already says no is not asked
})();
