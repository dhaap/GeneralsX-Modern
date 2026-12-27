const $ = (s) => document.querySelector(s), bg = $('#bg'), motion = $('#motion'), tv = $('#tv');

// Background: the full HD AV1 film where the device decodes it well, else the lighter H.264 one
(async () => {
	const c = navigator.connection || {}, small = innerWidth * devicePixelRatio < 1400 || c.saveData;
	let av1 = false;
	try { const r = await navigator.mediaCapabilities.decodingInfo({ type: 'file', video: { contentType: 'video/mp4; codecs="av01.0.08M.08"', width: 1920, height: 1080, bitrate: 3e6, framerate: 30 } }); av1 = r.supported && r.smooth && r.powerEfficient; } catch {}
	bg.src = !small && av1 ? 'media/menu-1080.av1.mp4' : 'media/menu-720.mp4';
	if (matchMedia('(prefers-reduced-motion: reduce)').matches || c.saveData) { bg.autoplay = false; bg.preload = 'none'; } else bg.play().catch(label);
	label();
})();
const label = () => { motion.textContent = bg.paused ? 'Play video' : 'Pause video'; };
bg.addEventListener('play', label); bg.addEventListener('pause', label);
let wanted = true;
motion.onclick = () => { wanted = bg.paused; wanted ? bg.play() : bg.pause(); };

// Submenus, as in the game: a button swaps the panel, Back returns
let last;
const show = (focus) => {
	const id = location.hash.slice(1), page = id && document.getElementById(id), sub = page && page.matches('section');
	document.querySelectorAll('.panel').forEach((p) => { p.hidden = sub ? p !== page : p.id !== 'menu'; });
	if (id !== 'trailer') tv.pause(); else if (!bg.paused) bg.pause();
	if (id !== 'trailer' && wanted && bg.paused && bg.autoplay) bg.play().catch(() => {});
	if (focus) (sub ? page.querySelector('.b') : last || $('#menu .b:not([hidden])')).focus({ preventScroll: true });
	if (focus) scrollTo(0, 0);
};
document.querySelectorAll('[data-open]').forEach((a) => a.addEventListener('click', () => { last = a; if (a.dataset.open === 'trailer') tv.play().catch(() => {}); }));
document.querySelectorAll('.back').forEach((a) => a.addEventListener('click', (e) => { e.preventDefault(); history.pushState(null, '', location.pathname + location.search); show(true); }));
addEventListener('hashchange', () => show(true)); addEventListener('popstate', () => show(false));
addEventListener('keydown', (e) => { if (e.key === 'Escape' && location.hash) document.querySelector('.panel:not([hidden]) .back')?.click(); });
show(false);

// The visitor's own system first
if (/Windows/.test(navigator.userAgent)) $('#menu').prepend($('[data-os=win]'));
else if (/Linux/.test(navigator.userAgent) && !/Android/.test(navigator.userAgent)) $('#menu').prepend($('[data-os=linux]'));

// A phone cannot install the mod, so offer to send the page to a computer
if (matchMedia('(hover: none) and (pointer: coarse)').matches) {
	const send = $('#send'), url = location.origin + location.pathname, title = 'GeneralsX Modern';
	$('#menu').prepend(send); send.hidden = false;
	send.onclick = async () => {
		if (navigator.share) { try { await navigator.share({ title, url }); return; } catch (e) { if (e.name === 'AbortError') return; } }
		try { await navigator.clipboard.writeText(url); send.textContent = 'Link copied'; setTimeout(() => { send.textContent = 'Send link to my computer'; }, 3000); }
		catch { location.href = 'mailto:?subject=' + encodeURIComponent(title) + '&body=' + encodeURIComponent(url); }
	};
}
