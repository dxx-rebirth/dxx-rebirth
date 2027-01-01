// The browser's side of the web version: start, messages, size of the picture and sound.
// Part of DXX-Rebirth's web version, based on those of No Gravity and Aquaria.

'use strict';

const byId = (id) => document.getElementById(id);	// (one letter could clash with the game's minified names)
const canvas = byId('canvas');
const body = document.body.classList;

// Filled in by build.sh
const PACK_HASHES = { 1: '@PACK1_HASH@', 2: '@PACK2_HASH@' };
const GAME_HASHES = { 1: '@GAME1_HASH@', 2: '@GAME2_HASH@' };
const MAX_PIXEL_RATIO = 2;			// more costs a lot of battery, and can't be seen
const SAVE_INTERVAL = 1000;			// ms

let running = false, ended = false;


// ---------------------------------------------------------------- Messages

function showLoading(text) {
	byId('progress').textContent = text;
	body.add('loading');
}

// Shows a message with a button. The game's picture stays visible behind it.
function showMessage(text, buttonText, onClick) {
	if (document.pointerLockElement)
		document.exitPointerLock();
	byId('messagetext').textContent = text;
	byId('retry').textContent = buttonText;
	byId('retry').onclick = () => {
		body.remove('message');
		onClick();
	};
	body.add('message');
	byId('retry').focus();
}

// Only the first message matters
function end(text) {
	if (ended)
		return;
	if (running)
		storeSaves();
	ended = true;
	running = false;
	allAudioContexts().forEach((context) => context.suspend());
	showMessage(text, 'Back to the start', () => location.reload());
}


// ---------------------------------------------------------------- Download

// Kept in the Cache API under its hash, as browsers don't like to keep large files in their own cache.
async function fetchPack(which) {
	const url = `d${which}.pack?${PACK_HASHES[which]}`;
	let cache = null;
	try {
		cache = await caches.open('dxx-rebirth');
		const cached = await cache.match(url);
		if (cached)
			return cached;
		for (const old of await cache.keys())
			if (old.url.includes(`/d${which}.pack`))
				await cache.delete(old);
	} catch (error) {					// private windows, and pages without https
		console.warn(`Can't use the cache: ${error}`);
		cache = null;
	}
	const response = await fetch(url);
	if (!response.ok)
		throw new Error(`${response.status} ${response.statusText}`);
	cache?.put(url, response.clone()).catch((error) => console.warn(`Couldn't cache the data: ${error}`));
	return response;
}

// Returns [[path, bytes], ...], see pack.mjs
async function loadPack(which) {
	const response = await fetchPack(which);
	const total = Number(response.headers.get('Content-Length'));
	let received = 0;
	const counted = response.body.pipeThrough(new TransformStream({
		transform(chunk, controller) {
			received += chunk.length;
			showLoading(`Loading… ${total ? `${Math.min(100, Math.floor(100 * received / total))}%` : ''}`);
			controller.enqueue(chunk);
		},
	}));
	const data = new Uint8Array(await new Response(counted.pipeThrough(new DecompressionStream('gzip'))).arrayBuffer());
	const length = new DataView(data.buffer).getUint32(0, true);
	let at = 4 + length;
	return JSON.parse(new TextDecoder().decode(data.subarray(4, at))).map(([path, size]) =>
		[path, data.subarray(at, at += size)]);
}


// ---------------------------------------------------------------- Sound

// The game's audio context isn't reachable from outside, so remember it when it's made.
const audioContexts = [];
for (const name of ['AudioContext', 'webkitAudioContext']) {
	const Original = window[name];
	if (Original)
		window[name] = class extends Original {
			constructor(options) {
				// The game's own rate, so that the browser converts it, and not the game
				super({ ...options, sampleRate: 44100 });
				audioContexts.push(this);
			}
		};
}

function allAudioContexts() {
	return audioContexts.filter((context) => context.state !== 'closed');
}

function resumeAudio() {
	if (running && !document.hidden)
		allAudioContexts().forEach((context) => context.resume());
}

// iOS suspends audio after a phone call or when Siri comes up, and wants a touch to resume it.
window.addEventListener('pointerdown', resumeAudio);


// ---------------------------------------------------------------- Saved games

function storeSaves() {
	if (!running)
		return;
	if (Saves.sync(Module.FS).length)
		showMessage("This couldn't be saved! The browser doesn't let this page store anything, or there's no space left.\n\n" +
			'You can play on. But when you leave this page, everything since the last saved game is lost. ' +
			'Deleting saved games in the game makes space.', 'Continue', () => canvas.focus());
}
setInterval(storeSaves, SAVE_INTERVAL);
window.addEventListener('pagehide', storeSaves);

document.addEventListener('visibilitychange', () => {
	if (!running)
		return;
	if (document.hidden) {
		Module._web_pause();			// opens as soon as the game goes on
		storeSaves();
		allAudioContexts().forEach((context) => context.suspend());
	} else
		resumeAudio();
});

function showSaves(text = '') {
	byId('export').hidden = !Saves.count();
	byId('savestatus').textContent = text;
}
byId('export').onclick = () => {
	const link = document.createElement('a');
	link.href = URL.createObjectURL(Saves.exportFile());
	link.download = `descent-saves-${new Date().toISOString().slice(0, 10)}.json`;
	link.click();
	setTimeout(() => URL.revokeObjectURL(link.href), 60000);
};
byId('import').onclick = () => byId('importfile').click();
byId('importfile').onchange = async () => {
	try {
		Saves.importFile(await byId('importfile').files[0].text());
		showSaves('Imported.');
	} catch (error) {
		// Everything but the lack of space means that it's some other file
		showSaves(/space/.test(error.message) ? error.message : "This isn't a file with saved games from here.");
	}
	byId('importfile').value = '';
};
showSaves();


// ---------------------------------------------------------------- Picture

const Page = {
	width: 0,
	height: 0,
	setScreen: (...args) => Touch.setScreen(...args),
};

function updateSize() {
	const box = byId('view').getBoundingClientRect();
	const ratio = Math.min(window.devicePixelRatio || 1, MAX_PIXEL_RATIO);
	// Smaller ones make no sense, and the game doesn't support them
	const scale = Math.max(ratio, 320 / box.width, 200 / box.height);
	const width = Math.round(box.width * scale), height = Math.round(box.height * scale);
	if (!box.width || !box.height || (width === Page.width && height === Page.height))
		return;
	Page.width = width;
	Page.height = height;
	if (running)
		Module._web_resize(width, height);
}

canvas.addEventListener('webglcontextlost', (event) => {
	event.preventDefault();
	end('The browser has reset the graphics.');
});

// Browsers refuse this for many reasons, for example for a moment after Escape. SDL tries again with the next click.
canvas.requestPointerLock = async () => {
	if (body.contains('touch'))
		return;
	try {
		await HTMLCanvasElement.prototype.requestPointerLock.call(canvas);
	} catch (error) {
		console.warn(`Can't lock the mouse: ${error}`);
	}
};

// The browser releases the mouse with Escape, and the game never hears about that key.
document.addEventListener('pointerlockchange', () => {
	if (running && !document.pointerLockElement && !document.hidden && !body.contains('touch') && Touch.getScreen() === 'game')
		Module._web_key(0);
});
byId('view').addEventListener('pointerdown', () => running && canvas.focus());


// ---------------------------------------------------------------- Start

function checkBrowser() {
	if (typeof WebAssembly === 'undefined' || !document.createElement('canvas').getContext('webgl'))
		return 'This browser is too old to run the game, or its graphics are disabled: it needs WebGL.';
	if (!('Suspending' in WebAssembly) || typeof DecompressionStream === 'undefined')
		return 'This browser is too old to run the game: it needs "JavaScript Promise Integration".\n\n' +
			'Chrome and Edge have it since version 137, Firefox since 153, and Safari and all browsers on iPhones since iOS 27.';
	return null;
}

async function start(which) {
	body.remove('start');
	const problem = checkBrowser();
	if (problem) {
		end(problem);
		return;
	}
	showLoading('Loading…');
	let files;
	try {
		files = await loadPack(which);
	} catch (error) {
		console.warn(error);
		body.remove('loading');
		showMessage("Couldn't download the game. Are you online?", 'Try again', () => start(which));
		return;
	}
	showLoading('Starting…');
	document.title = which === 1 ? 'Descent' : 'Descent II';
	body.toggle('descent2', which === 2);
	body.add('running');
	updateSize();
	new ResizeObserver(updateSize).observe(byId('view'));

	window.Module = {
		canvas,
		arguments: ['-hogdir', '/data', ...new URLSearchParams(location.search).getAll('arg')],
		locateFile: (file) => `${file}?${GAME_HASHES[which]}`,
		print: (text) => console.log(text),
		printErr: (text) => console.warn(text),
		onAbort: (reason) => end(`The game has crashed.\n${reason}`),
		onExit: (code) => end(code ? 'The game has ended with an error.' : 'Thanks for playing!'),
		preRun: [() => {
			const fs = Module.FS;
			for (const [path, bytes] of files) {
				fs.mkdirTree(path.slice(0, path.lastIndexOf('/')));
				fs.writeFile(path, bytes, { canOwn: true });
			}
			files = null;
			Saves.install(fs, `d${which}x`);
		}],
		page: Page,
		onRuntimeInitialized: () => {
			running = true;
			body.remove('loading');
			canvas.focus();
			Touch.init({
				stick: Module._web_stick,
				turn: Module._web_turn,
				button: Module._web_button,
				key: Module._web_key,
				text: (text) => Module.ccall('web_text', null, ['string'], [text]),
			});
		},
	};

	window.addEventListener('error', (event) => end(`The game has crashed.\n${event.message}`));
	window.addEventListener('unhandledrejection', (event) => end(`The game has crashed.\n${event.reason}`));

	const script = document.createElement('script');
	script.src = `d${which}x-rebirth.js?${GAME_HASHES[which]}`;
	script.onerror = () => end("Couldn't download the game.");
	document.body.append(script);
}

byId('game1').onclick = () => start(1);
byId('game2').onclick = () => start(2);
