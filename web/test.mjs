#!/usr/bin/env node
// Tests of the web version, needs Node 22+ and a Chromium based browser (thorium-browser, or $BROWSER).
// Part of DXX-Rebirth's web version, based on Aquaria's.
//
// usage: web/test.mjs [scenario...]		(all scenarios by default, several run at the same time)
//
// Set DIST to test another folder than build-web/dist. Screenshots go to build-web/test.
// Any console error, exception or WebGL error is a failure.

import { spawn, spawnSync } from 'node:child_process';
import { createServer } from 'node:http';
import { createReadStream, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { dirname, extname, join, normalize } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..');
const DIST = process.env.DIST || join(ROOT, 'build-web/dist');
const OUT = join(ROOT, 'build-web/test');
const PROFILES = join(ROOT, 'build-web/profiles');
const BROWSER = process.env.BROWSER || 'thorium-browser';
const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.png': 'image/png',
	'.txt': 'text/plain', '.ogg': 'audio/ogg' };

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export function serve({ dist = DIST } = {}) {
	const state = { requests: [], missing: null };	// missing: files to refuse
	const server = createServer((request, response) => {
		const path = normalize(decodeURIComponent(new URL(request.url, 'http://x').pathname));
		const file = join(dist, path === '/' ? 'index.html' : path);
		state.requests.push(path);
		if (state.missing?.test(path) || !file.startsWith(dist) || !existsSync(file)) {
			response.writeHead(404).end();
			return;
		}
		response.writeHead(200, { 'Content-Type': TYPES[extname(file)] || 'application/octet-stream',
			'Content-Length': statSync(file).size });
		createReadStream(file).pipe(response);
	});
	return new Promise((resolve) => server.listen(0, '127.0.0.1', () =>
		resolve({ ...state, state, url: `http://127.0.0.1:${server.address().port}/`, close: () => server.close() })));
}

export class Page {
	static all = new Set();
	static async open(name, url, { mobile = null, init = '', flags = [] } = {}) {
		const page = new Page();
		page.name = name;
		page.server = url.split('?')[0];
		Page.all.add(page);
		page.errors = [];
		page.log = [];
		page.handlers = new Map();
		mkdirSync(PROFILES, { recursive: true });		// not in /tmp, which can be too small for the browser's cache
		page.profile = mkdtempSync(join(PROFILES, 'profile-'));
		page.process = spawn(BROWSER, ['--headless=new', '--ignore-gpu-blocklist', '--enable-gpu',
			'--mute-audio', '--no-first-run', '--autoplay-policy=no-user-gesture-required',
			'--remote-debugging-port=0', `--user-data-dir=${page.profile}`,
			`--window-size=1280,820`, ...flags, 'about:blank'], { stdio: 'ignore' });
		page.exited = new Promise((resolve) => page.process.once('exit', resolve));

		const portFile = join(page.profile, 'DevToolsActivePort');
		for (let i = 0; !existsSync(portFile) || !readFileSync(portFile, 'utf8').includes('\n'); i++) {
			if (i > 150)
				throw new Error("the browser didn't start");
			await sleep(100);
		}
		const port = readFileSync(portFile, 'utf8').split('\n')[0];
		const targets = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
		page.socket = new WebSocket(targets.find((target) => target.type === 'page').webSocketDebuggerUrl);
		await new Promise((resolve, reject) => {
			page.socket.onopen = resolve;
			page.socket.onerror = reject;
		});
		page.pending = new Map();
		page.id = 0;
		page.socket.onmessage = ({ data }) => page.onMessage(JSON.parse(data));

		await Promise.all(['Page', 'Runtime', 'Log', 'Network'].map((domain) => page.send(`${domain}.enable`)));
		if (mobile) {
			await page.send('Emulation.setDeviceMetricsOverride', { ...mobile, deviceScaleFactor: 2, mobile: true,
				screenWidth: mobile.width, screenHeight: mobile.height });
			await page.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
		} else {
			await page.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
		}
		if (init)
			await page.send('Page.addScriptToEvaluateOnNewDocument', { source: init });
		await page.goto(url);
		return page;
	}

	onMessage(message) {
		if (message.id) {
			const { resolve, reject } = this.pending.get(message.id);
			this.pending.delete(message.id);
			message.error ? reject(new Error(message.error.message)) : resolve(message.result);
			return;
		}
		const { method, params } = message;
		if (method === 'Runtime.consoleAPICalled') {
			const text = params.args.map((arg) => arg.value ?? arg.description ?? '').join(' ');
			this.log.push(text);
			if (params.type === 'error' || /glError|not supported:|INVALID_|GL error|InfoLog[^]*(error|warning)/i.test(text))
				this.errors.push(text);
		} else if (method === 'Runtime.exceptionThrown') {
			const details = params.exceptionDetails;
			this.errors.push(details.exception?.description || details.text);
		} else if (method === 'Log.entryAdded' && (params.entry.level === 'error' || /WebGL|GL_/.test(params.entry.text))) {
			this.errors.push(`${params.entry.text} ${params.entry.url || ''}`);
		}
		this.handlers.get(method)?.(params);
	}

	send(method, params = {}) {
		return new Promise((resolve, reject) => {
			this.pending.set(++this.id, { resolve, reject });
			this.socket.send(JSON.stringify({ id: this.id, method, params }));
		});
	}

	async eval(expression) {
		const { result, exceptionDetails } = await this.send('Runtime.evaluate',
			{ expression, awaitPromise: true, returnByValue: true, userGesture: true });
		if (exceptionDetails)
			throw new Error(exceptionDetails.exception?.description || exceptionDetails.text);
		return result.value;
	}

	async goto(url) {
		const loaded = new Promise((resolve) => this.handlers.set('Page.loadEventFired', resolve));
		await this.send('Page.navigate', { url });
		await loaded;
	}

	async until(what, expression, seconds = 60) {
		for (const end = Date.now() + seconds * 1000; Date.now() < end; await sleep(100))
			if (await this.eval(expression))
				return;
		await this.screenshot('timeout');
		throw new Error(`timeout: ${what}`);
	}

	async untilLog(pattern, seconds = 60) {
		for (const end = Date.now() + seconds * 1000; Date.now() < end; await sleep(100))
			if (this.log.some((line) => pattern.test(line)))
				return;
		await this.screenshot('timeout');
		throw new Error(`timeout: ${pattern}`);
	}

	async screenshot(name) {
		const { data } = await this.send('Page.captureScreenshot', { format: 'png' });
		mkdirSync(OUT, { recursive: true });
		const file = join(OUT, `${this.name}-${name}.png`);
		writeFileSync(file, Buffer.from(data, 'base64'));
		return file;
	}

	// ---------------- The game

	// What touch_update_page() in similar/main/touch.cpp last told the page
	screen() {
		return this.eval('Touch.getScreen()');
	}

	async untilScreen(name, seconds = 30) {
		await this.until(`screen ${name}`, `Touch.getScreen() === '${name}'`, seconds);
		await sleep(300);
	}

	// Position in the page of a point in the picture, from 0 to 1
	async point(x, y) {
		const rect = await this.eval(`(() => { const r = document.getElementById('canvas').getBoundingClientRect();
			return [r.x, r.y, r.width, r.height]; })()`);
		return { x: rect[0] + x * rect[2], y: rect[1] + y * rect[3] };
	}

	mouse(type, at, button = 'left') {
		return this.send('Input.dispatchMouseEvent', { type, ...at, ...(type === 'mouseMoved' ? {} : { button, clickCount: 1 }) });
	}

	async clickAt(x, y, button, ms = 80) {
		const at = await this.point(x, y);
		await this.mouse('mouseMoved', at);
		await sleep(120);
		await this.mouse('mousePressed', at, button);
		await sleep(ms);
		await this.mouse('mouseReleased', at, button);
		await sleep(120);
	}

	touch(type, ...touchPoints) {
		return this.send('Input.dispatchTouchEvent', { type, touchPoints });
	}

	async tapAt(at, ms = 60) {
		await this.touch('touchStart', at);
		await sleep(ms);
		await this.touch('touchEnd');
		await sleep(150);
	}

	center(id) {
		return this.eval(`(() => { const r = document.getElementById('${id}').getBoundingClientRect();
			return { x: r.x + r.width / 2, y: r.y + r.height / 2 }; })()`);
	}

	async key(key, code, vk, ms = 80) {
		const params = { key, code, windowsVirtualKeyCode: vk, nativeVirtualKeyCode: vk };
		await this.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', ...params });
		await sleep(ms);
		await this.send('Input.dispatchKeyEvent', { type: 'keyUp', ...params });
		await sleep(80);
	}

	async type(text) {
		for (const key of text) {
			const params = { key, code: `Key${key.toUpperCase()}`, windowsVirtualKeyCode: key.toUpperCase().charCodeAt(0) };
			await this.send('Input.dispatchKeyEvent', { type: 'keyDown', text: key, ...params });
			await sleep(50);
			await this.send('Input.dispatchKeyEvent', { type: 'keyUp', ...params });
			await sleep(50);
		}
	}

	// From the start button to the first picture
	async load(game) {
		await this.eval(`document.getElementById('game${game}').click()`);
		await this.until('loading', `!/\\b(start|loading)\\b/.test(document.body.className) || document.body.classList.contains('message')`);
		const message = await this.message();
		if (message)
			throw new Error(message);
	}

	// The page's message, or an empty text
	message() {
		return this.eval(`document.body.classList.contains('message') ? document.getElementById('messagetext').textContent : ''`);
	}

	async close() {
		Page.all.delete(this);
		this.send('Browser.close').catch(() => {});		// (may never be answered)
		await Promise.race([this.exited, sleep(5000)]);
		// The command may be a script, and the browser has many processes: make sure that none is left
		spawnSync('pkill', ['-9', '-f', '--', `user-data-dir=${this.profile}`]);
		rmSync(this.profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
	}
}


// ---------------------------------------------------------------- Scenarios

function check(what, condition) {
	if (!condition)
		throw new Error(`failed: ${what}`);
}

const ENTER = ['Enter', 'Enter', 13], ESCAPE = ['Escape', 'Escape', 27], DOWN = ['ArrowDown', 'ArrowDown', 40],
	UP = ['ArrowUp', 'ArrowUp', 38], PAUSE = ['Pause', 'Pause', 19], TAB = ['Tab', 'Tab', 9];
const PHONE = { width: 844, height: 390 };

const SOON = '?arg=-notitles';		// (without the titles, to save time)

// A small version of the picture, with values from 0 to 255
async function look(page) {
	const { data } = await page.send('Page.captureScreenshot', { format: 'png' });
	return page.eval(`(async () => {
		const image = new Image();
		image.src = 'data:image/png;base64,${data}';
		await image.decode();
		const small = Object.assign(document.createElement('canvas'), { width: 96, height: 54 }).getContext('2d');
		small.drawImage(image, 0, 0, 96, 54);
		return [...small.getImageData(0, 0, 96, 54).data].filter((_, i) => i % 4 === 1);
	})()`);
}

// Average difference in the upper part of the picture
function difference(a, b, count) {
	let sum = 0;
	for (let i = 0; i < count; i++)
		sum += Math.abs(a[i] - b[i]);
	return sum / count;
}

// Fails if the picture doesn't change as much as it should while something is done
async function changes(page, what, action, least = 3, lines = 30) {
	const before = await look(page);
	await action();
	const much = difference(before, await look(page), 96 * lines);
	if (much < least)
		await page.screenshot('no-change');
	check(`the picture changes: ${what} (${much.toFixed(1)})`, much >= least);
}

const HAS_PILOT = `(() => {
	const folder = '/home/web_user/.d' + (document.body.classList.contains('descent2') ? 2 : 1) + 'x-rebirth';
	return [folder, folder + '/Players'].some((path) => {
		try { return Module.FS.readdir(path).some((name) => name.endsWith('.plr')); } catch { return false; }
	});
})()`;

// The game creates the first pilot by itself, just before the menu appears
async function toMenu(page) {
	await page.until('the pilot', HAS_PILOT);
	await page.untilScreen('menu');
	await sleep(700);
}

// From the main menu into the first level. Harder means less time to escape
async function toLevel(page, harder = 0) {
	await page.key(...ENTER);
	await page.untilScreen('text');
	await page.key(...ENTER);
	await page.untilScreen('menu');
	for (let i = 0; i < harder; i++)
		await page.key(...DOWN);
	await page.key(...ENTER);
	await sleep(800);
	for (let i = 0; i < 20 && await page.screen() !== 'game'; i++) {	// briefing
		await page.key(...ESCAPE);
		await sleep(700);
	}
	await page.untilScreen('game');
}

async function chooseInGameMenu(page, downs) {
	await page.key(...ESCAPE);
	await page.untilScreen('menu');
	for (let i = 0; i < downs; i++)
		await page.key(...DOWN);
	await page.key(...ENTER);
	await sleep(600);
}

async function save(page, text) {
	await chooseInGameMenu(page, 2);
	await page.key(...ENTER);
	await page.untilScreen('text');
	await page.type(text);
	await page.key(...ENTER);
	await page.untilScreen('game');
}

const keys = (page) => page.eval('Object.keys(localStorage).sort()');

async function untilStored(page, pattern) {
	await page.until(`${pattern} is stored`, `Object.keys(localStorage).some((key) => ${pattern}.test(key))`, 10);
}

// The whole way through the game with the keyboard
async function play({ url }, game) {
	const page = await Page.open(`play${game}`, url);
	await page.load(game);
	check('WebGL 1, not 2', await page.eval(`!!canvas.getContext('webgl') && !canvas.getContext('webgl2')`));
	await sleep(1500);
	await page.screenshot('1-title');
	for (let i = 0; i < 10 && !await page.eval(HAS_PILOT); i++) {
		await page.key(...ESCAPE);
		await sleep(700);
	}
	await toMenu(page);
	await page.screenshot('2-menu');
	await toLevel(page);
	await page.screenshot('3-level');
	await changes(page, 'flying forward', () => page.key('w', 'KeyW', 87, 1000));
	await changes(page, 'turning', () => page.key('ArrowRight', 'ArrowRight', 39, 500));
	await changes(page, 'firing', () => page.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', key: 'Control',
		code: 'ControlLeft', windowsVirtualKeyCode: 17 }).then(() => sleep(400)), 0.3);
	await page.send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17 });
	await page.key(...TAB);
	await page.untilScreen('map');
	await page.screenshot('4-map');
	await page.key(...TAB);
	await page.untilScreen('game');
	await page.key(...PAUSE);
	await page.untilScreen('menu');
	await page.screenshot('5-pause');
	await page.key(...PAUSE);
	await page.untilScreen('game');
	await save(page, 'one');
	await untilStored(page, `/^d${game}x\\..*\\.sg0$/`);
	await chooseInGameMenu(page, 0);	// abort
	await page.untilScreen('menu');
	await page.screenshot('6-menu');
	return page;
}

// With fingers only, as a phone has no other way
async function touch({ url }, game) {
	const page = await Page.open(`touch${game}`, url + SOON, { mobile: PHONE });
	const tap = async (x, y) => { await page.tapAt({ x, y }); await sleep(900); };
	const tapKey = async (id) => page.tapAt(await page.center(id));
	// The middle of an arrow
	const arrow = async (pad, side) => page.eval(`(() => { const r = document.querySelector('#${pad} .${side}').getBoundingClientRect();
		return { x: r.x + r.width / 2, y: r.y + r.height / 2 }; })()`);
	const holdKeys = async (ms, ...at) => {
		await page.touch('touchStart', ...at.map((point, id) => ({ ...point, id })));
		await sleep(ms);
		await page.touch('touchEnd');
	};
	const enterText = async (text) => {
		await page.untilScreen('text');
		check('the text field is there', await page.eval(`getComputedStyle(document.getElementById('text')).display !== 'none'`));
		await page.eval(`(() => { const t = document.getElementById('textfield'); t.value = '${text}';
			t.dispatchEvent(new Event('input')); })()`);
		await sleep(300);
		await page.tapAt(await page.eval(`(() => { const r = document.querySelector('#text button').getBoundingClientRect();
			return { x: r.x + r.width / 2, y: r.y + r.height / 2 }; })()`));
	};
	await page.load(game);
	await toMenu(page);
	await untilStored(page, `/^d${game}x\\.(Players\\/)?player\\.plr$/`);
	await page.screenshot('1-menu');
	if (game === 1) {
		await tap(390, 203);			// change pilots
		await tap(405, 155);			// create new
		await enterText('Fing er');
		await page.untilScreen('menu');
		await untilStored(page, `/^d1x\\.(Players\\/)?fing_er\\.plr$/i`);
		await sleep(700);
	}
	await tap(380, 155);				// new game
	await page.screenshot('2-first-level');
	await tapKey('accept');
	await sleep(900);
	await tap(380, 200);				// difficulty
	await page.screenshot('2-briefing');
	await tap(420, 200);				// the whole text at once
	await tapKey('escape');
	await page.untilScreen('game');
	await sleep(700);
	await page.screenshot('3-level');
	const at = (await page.eval(`[...document.querySelectorAll('.key')].filter((key) => key.offsetWidth).map((key) => key.id)`));
	check(`the buttons are there: ${at}`, ['fire_primary', 'fire_secondary', 'flare', 'bomb', 'next_primary', 'next_secondary', 'map', 'escape'].every((id) => at.includes(id)));
	check('only buttons that work', at.includes('guidebot') === (game === 2) && !at.includes('afterburner') && !at.includes('headlight') && !at.includes('accept'));

	// (pitch first, as the ship soon levels out by itself)
	for (const [pad, side] of [['turn', 'n'], ['turn', 's'], ['turn', 'w'], ['turn', 'e'], ['move', 'n'], ['move', 's'], ['move', 'w'], ['move', 'e']]) {
		await changes(page, `${pad} ${side}`, async () => {
			await page.touch('touchStart', await arrow(pad, side));
			await sleep(500);
			await page.screenshot(`4-${pad}-${side}`);
			const held = await page.eval(`document.getElementById('${pad}').className`);
			check(`lights up: ${held}`, held === 'pad ' + { n: 'up', s: 'down', w: 'left', e: 'right' }[side]);
			await page.touch('touchEnd');
		}, 1);
		check('released', await page.eval(`document.getElementById('${pad}').className`) === 'pad');
	}
	await changes(page, 'both pads and firing', async () => {
		await holdKeys(500, await arrow('move', 'n'), await arrow('turn', 'w'), await page.center('fire_primary'));
	});
	// Slide from one direction to another, beyond the edge
	const right = await arrow('turn', 'e'), left = await arrow('turn', 'w');
	await page.touch('touchStart', right);
	await page.touch('touchMove', { x: left.x - 60, y: left.y - 60 });
	await sleep(50);
	check('slides', await page.eval(`document.getElementById('turn').className`) === 'pad left up');
	await page.touch('touchEnd');
	await sleep(500);
	// Shorter than one frame
	await page.tapAt(await page.center('map'), 0);
	await page.untilScreen('map');
	await page.screenshot('6-map');
	await changes(page, 'the map turns', async () => holdKeys(500, await arrow('turn', 'w')), 0.3);
	await tapKey('escape');
	await page.untilScreen('game');
	await tapKey('escape');
	await page.untilScreen('menu');
	await page.screenshot('7-game-menu');
	await tap(422, 212);				// save
	await page.screenshot('7-save');
	await tapKey('accept');				// the first slot
	await enterText('one');
	await page.untilScreen('game');
	await untilStored(page, `/^d${game}x\\..*\\.sg0$/`);

	// A keyboard may be connected
	await page.key('w', 'KeyW', 87);
	check('keys hide the controls', !await page.eval(`document.body.classList.contains('touch')`));
	await tap(600, 100);
	check('touches show them', await page.eval(`document.body.classList.contains('touch')`));

	// Turn the phone
	await page.send('Emulation.setDeviceMetricsOverride', { width: PHONE.height, height: PHONE.width, deviceScaleFactor: 2,
		mobile: true, screenWidth: PHONE.height, screenHeight: PHONE.width });
	await sleep(1000);
	await page.screenshot('8-portrait');
	const size = await page.eval(`(() => { const r = canvas.getBoundingClientRect(); return [canvas.width, canvas.height, r.width * 2, r.height * 2]; })()`);
	check(`the picture fits: ${size}`, Math.abs(size[0] - size[2]) < 2 && Math.abs(size[1] - size[3]) < 2);
	await page.tapAt(await page.center('escape'));
	await page.untilScreen('menu');
	await page.screenshot('9-portrait-menu');
	if (game === 1) {
		await page.goto(url + SOON);
		await page.load(1);
		await toMenu(page);
		await untilStored(page, '/descent\\.cfg$/');
		const config = await page.eval(`Module.FS.readFile('/home/web_user/.d1x-rebirth/descent.cfg', { encoding: 'utf8' })`);
		check('the last pilot is used again', /LastPlayer=fing_er/i.test(config));
	}
	return page;
}

const SCENARIOS = {
	play1: (server) => play(server, 1),
	play2: (server) => play(server, 2),
	touch1: (server) => touch(server, 1),
	touch2: (server) => touch(server, 2),

	// Everything is there again after a reload, and deleted files stay deleted
	async saves({ url }) {
		const page = await Page.open('saves', url + SOON);
		await page.load(1);
		await toMenu(page);
		await toLevel(page);
		await save(page, 'one');
		await untilStored(page, '/sg0$/');
		const before = await keys(page);
		const exported = await page.eval('Saves.exportFile().text()');
		await page.goto(url + SOON);
		await page.load(1);
		await toMenu(page);
		await sleep(1500);
		await page.screenshot('1-reloaded');
		check(`the same files: ${before} / ${await keys(page)}`, JSON.stringify(await keys(page)) === JSON.stringify(before));
		await page.key(...DOWN);
		await page.key(...ENTER);
		await sleep(800);
		await page.screenshot('2-load');
		await page.key(...ENTER);
		await page.untilScreen('game');
		await page.screenshot('3-loaded');
		// What the game deletes is gone here as well
		await page.eval(`Module.FS.unlink('/home/web_user/.d1x-rebirth/' + ${JSON.stringify(before.find((key) => key.endsWith('sg0')).slice(4))})`);
		await page.until('deleted', `!Object.keys(localStorage).some((key) => key.endsWith('sg0'))`, 5);
		// Delete the pilot in the game. It asks in a dialog within another one
		await chooseInGameMenu(page, 0);
		await page.untilScreen('menu');
		for (let i = 0; i < 2; i++)		// (the last choice was "Load game")
			await page.key(...DOWN);
		await page.key(...ENTER);
		await sleep(700);
		await page.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17 });
		await page.key('d', 'KeyD', 68);
		await page.send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Control', code: 'ControlLeft', windowsVirtualKeyCode: 17 });
		await sleep(700);
		await page.screenshot('4-delete');
		await page.key(...ENTER);
		await page.until('the pilot is deleted', `!Object.keys(localStorage).some((key) => key.endsWith('.plr'))`, 5);
		// Descent 2 doesn't see the files of Descent 1
		await page.goto(url + SOON);
		await page.eval(`Saves.importFile(${JSON.stringify(exported)})`);
		check('imported', JSON.stringify(await keys(page)) === JSON.stringify(before));
		for (const bad of ['', '{}', '{"descent":1,"files":{"other":"YQ=="}}', '{"descent":1,"files":{"d1x.../../x":"YQ=="}}'])
			check(`refuses ${bad}`, await page.eval(`(() => { try { Saves.importFile(${JSON.stringify(bad)}); } catch { return true; } return false; })()`));
		await page.load(2);
		await toMenu(page);
		check('a new pilot', (await keys(page)).some((key) => /^d2x.*player\.plr$/.test(key)));
		return page;
	},

	// The game works if nothing can be stored, and says so
	async blocked({ url }) {
		const page = await Page.open('blocked', url + SOON, {
			init: `Object.defineProperty(window, 'localStorage', { get() { throw new DOMException('no', 'SecurityError'); } });` });
		await page.load(1);
		await toMenu(page);
		await page.until('the message', `document.body.classList.contains('message')`, 10);
		check('says it', /couldn't be saved/.test(await page.message()));
		await page.screenshot('message');
		await page.eval(`document.getElementById('retry').click()`);
		await sleep(300);
		await toLevel(page);
		return page;
	},

	async full({ url }) {
		const page = await Page.open('full', url + SOON);
		await page.load(1);
		await toMenu(page);
		await toLevel(page);
		await page.eval(`(() => { for (let size = 1 << 22; size; size >>= 1) try { for (let i = 0;; i++)
			localStorage.setItem('fill' + size + '-' + i, 'x'.repeat(size)); } catch {} })()`);
		await save(page, 'one');
		await page.until('the message', `document.body.classList.contains('message')`, 10);
		check('says it', /couldn't be saved/.test(await page.message()));
		check('the pilot is still there', (await keys(page)).some((key) => /\.plr$/.test(key)));
		return page;
	},

	// The game waits while nobody sees it
	async hidden({ url }) {
		const page = await Page.open('hidden', url + SOON);
		await page.load(2);
		await toMenu(page);
		await toLevel(page);
		await page.eval(`Object.defineProperty(document, 'hidden', { configurable: true, get: () => true });
			document.dispatchEvent(new Event('visibilitychange'))`);
		await page.untilScreen('menu');
		check('silent', await page.eval(`audioContexts.every((context) => context.state !== 'running')`));
		await page.eval(`delete document.hidden; document.dispatchEvent(new Event('visibilitychange'))`);
		await sleep(500);
		check('sound again', await page.eval(`audioContexts.some((context) => context.state === 'running')`));
		await page.screenshot('pause');
		await page.key(...PAUSE);
		await page.untilScreen('game');
		return page;
	},

	// Everything that waits by itself: credits, high scores, the list of demos, dialogs
	async waiting({ url }) {
		const page = await Page.open('waiting', url + SOON);
		await page.load(1);
		await toMenu(page);
		for (let i = 0; i < 6; i++)
			await page.key(...DOWN);
		await page.key(...ENTER);
		await sleep(2500);
		await page.screenshot('1-credits');
		await changes(page, 'credits scroll', () => sleep(1500), 1, 54);
		await page.key(...ESCAPE);
		await sleep(700);
		await page.key(...UP);
		await page.key(...ENTER);
		await sleep(700);
		await page.screenshot('2-scores');
		await page.key(...ESCAPE);
		await sleep(700);
		await page.key(...UP);
		await page.key(...ENTER);
		await sleep(700);
		await page.screenshot('3-demos');
		await page.key(...ESCAPE);
		await sleep(700);
		await page.screenshot('4-menu');
		await changes(page, 'options', async () => {
			await page.clickAt(0.4, 0.475);
			await sleep(700);
		}, 1, 54);
		await page.screenshot('5-options');
		return page;
	},

	// The reactor explodes: escape from the mine or die, the score, and the briefing of the next level
	async level_end({ url }) {
		const page = await Page.open('level_end', url + SOON);
		await page.load(1);
		await toMenu(page);
		await toLevel(page, 3);
		await page.type('gabbagabbahey');
		await page.type('poboys');
		await sleep(500);
		await page.screenshot('1-countdown');
		await page.until('the explosion', `Touch.getScreen() !== 'game'`, 75);
		await page.screenshot('2-after');
		for (let i = 0; i < 15 && await page.screen() !== 'game'; i++) {
			await page.key(...(i % 2 ? ESCAPE : ENTER));
			await sleep(1200);
			await page.screenshot(`3-${i}`);
		}
		await page.untilScreen('game');
		await changes(page, 'flying in the next level', () => page.key('w', 'KeyW', 87, 1000));
		await page.screenshot('4-next');
		return page;
	},

	// The ship is destroyed. Any touch must continue, not only a key
	async death({ url }) {
		const page = await Page.open('death', url + SOON, { mobile: PHONE });
		await page.load(1);
		await toMenu(page);
		await toLevel(page, 3);
		await page.key('ArrowDown', 'ArrowDown', 40, 500);
		for (let i = 0; i < 7; i++) {
			await page.key(' ', 'Space', 32, 150);		// missiles into the wall
			await sleep(600);
		}
		await page.key('ArrowUp', 'ArrowUp', 38, 400);
		const forward = { key: 'w', code: 'KeyW', windowsVirtualKeyCode: 87 };
		await page.send('Input.dispatchKeyEvent', { type: 'rawKeyDown', ...forward });
		await page.until('the robots win', `Touch.getScreen() !== 'game'`, 150);
		await page.send('Input.dispatchKeyEvent', { type: 'keyUp', ...forward });
		await sleep(500);
		await page.screenshot('1-destroyed');
		for (let i = 0; i < 20 && await page.screen() !== 'game'; i++) {
			await page.tapAt({ x: 420, y: 200 });
			await sleep(500);
		}
		await page.untilScreen('game');
		await page.screenshot('2-again');
		return page;
	},

	async quit({ url }) {
		const page = await Page.open('quit', url + SOON);
		await page.load(1);
		await toMenu(page);
		for (let i = 0; i < 7; i++)		// (debug versions have another entry below)
			await page.key(...DOWN);
		await page.key(...ENTER);
		await sleep(700);
		await page.screenshot('1-question');
		if (!await page.message())
			await page.key(...ENTER);
		await page.until('the end', `document.body.classList.contains('message')`, 30);
		check(`goodbye: ${await page.message()}`, /Thanks/.test(await page.message()));
		await untilStored(page, '/descent\\.cfg$/');
		return page;
	},

	// Old browsers, missing files and lost graphics have a message
	async problems(server) {
		const old = await Page.open('old', server.url, { init: 'delete WebAssembly.Suspending;' });
		await old.eval(`document.getElementById('game1').click()`);
		await old.until('the message', `document.body.classList.contains('message')`, 10);
		check('too old', /too old/.test(await old.message()));
		await old.screenshot('message');
		await old.close();

		server.state.missing = /\.pack$/;
		const page = await Page.open('problems', server.url + SOON);
		await page.eval(`document.getElementById('game1').click()`);
		await page.until('the message', `document.body.classList.contains('message')`, 10);
		check('no download', /download/.test(await page.message()));
		server.state.missing = null;
		page.errors.length = 0;				// (the 404 is one)
		await page.eval(`document.getElementById('retry').click()`);
		await toMenu(page);
		await page.eval(`canvas.getContext('webgl').getExtension('WEBGL_lose_context').loseContext()`);
		await page.until('the message', `document.body.classList.contains('message')`, 10);
		check('lost', /graphics/.test(await page.message()));
		page.errors = page.errors.filter((error) => !/CONTEXT_LOST/.test(error));
		return page;
	},
};

async function run(name) {
	const server = await serve();
	let page;
	const started = Date.now();
	try {
		page = await SCENARIOS[name](server);
		check(`no errors in the console, but got:\n${[...new Set(page.errors)].slice(0, 5).join('\n')}`, !page.errors.length);
		console.log(`ok      ${name} (${((Date.now() - started) / 1000).toFixed(0)} s)`);
		return true;
	} catch (error) {
		console.log(`FAILED  ${name}: ${error.message}`);
		for (const other of Page.all)
			if (other.server.startsWith(server.url) && other.errors.length)
				console.log([...new Set(other.errors)].slice(0, 5).join('\n'));
		return false;
	} finally {
		await Promise.all([...Page.all].filter((other) => other.server.startsWith(server.url)).map((other) => other.close()));
		server.close();
	}
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
	const names = process.argv.length > 2 ? process.argv.slice(2) : Object.keys(SCENARIOS);
	const results = [];
	// More at once would slow each other down
	const next = async () => {
		for (let name; (name = names.shift());)
			results.push(await run(name));
	};
	await Promise.all(Array.from({ length: 6 }, next));
	process.exit(results.every(Boolean) ? 0 : 1);
}
