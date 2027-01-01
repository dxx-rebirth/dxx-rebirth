// Touch controls. index.html has the keys and how they look, similar/main/touch.cpp handles them in the game.
// Part of DXX-Rebirth's web version, based on No Gravity's.
//
// Every finger is tracked on its own. What it does depends on where it starts: on a key, or on one of the two
// D-pads. The left one is for moving, like W, A, S and D, the right one for turning, like the arrow keys.

'use strict';

const Touch = (() => {
	// Keep in sync with `button` in similar/main/touch.cpp
	const BUTTONS = ['fire_primary', 'fire_secondary', 'flare', 'bomb', 'slide_up', 'slide_down',
		'next_primary', 'next_secondary', 'map', 'afterburner', 'headlight'];
	const KEYS = { escape: 0, accept: 1, guidebot: 2 };		// keep in sync with web_key()
	const SCREENS = ['menu', 'game', 'map', 'text'];	// keep in sync with web_screen in common/include/web.h
	const DEAD_ZONE = 0.2;			// around the middle of a D-pad, of the distance to its edge
	const DIAGONAL = Math.sin(Math.PI / 8);	// all eight directions are equally wide

	const $ = (id) => document.getElementById(id);
	const body = document.body.classList;
	const fingers = new Map();		// pointer id -> { key } or { pad }
	let game = null;
	let screen = 'menu';

	const isPlaying = () => screen === 'game' || screen === 'map';

	function hold(key, down) {
		$(key).classList.toggle('held', down);
		const button = BUTTONS.indexOf(key);
		if (button >= 0)
			game.button(button, down ? 1 : 0);
		else if (!down)
			game.key(KEYS[key]);
	}

	// Right and up are positive
	function press(pad, x, y) {
		const { classList } = $(pad);
		classList.toggle('right', x > 0);
		classList.toggle('left', x < 0);
		classList.toggle('up', y > 0);
		classList.toggle('down', y < 0);
		game[pad](x, y);
	}

	// The finger may leave the D-pad, and still chooses the direction
	function movePad(pad, event) {
		const box = $(pad).getBoundingClientRect();
		const x = event.clientX - box.left - box.width / 2, y = box.top + box.height / 2 - event.clientY;
		const length = Math.hypot(x, y);
		const direction = (value) => length > box.width / 2 * DEAD_ZONE && Math.abs(value) > length * DIAGONAL ? Math.sign(value) : 0;
		press(pad, direction(x), direction(y));
	}

	function onDown(event) {
		const key = event.target.closest('.key')?.id, pad = event.target.closest('.pad')?.id;
		if (!key && !isPlaying())
			return;
		event.preventDefault();
		if ((!key && !pad) || [...fingers.values()].some((finger) => pad && finger.pad === pad))
			return;
		// The same finger may move anywhere
		try {
			$('touch').setPointerCapture(event.pointerId);
		} catch {}			// it was so short that it's already over, and pointerup follows
		fingers.set(event.pointerId, { key, pad });
		if (key)
			hold(key, true);
		else
			movePad(pad, event);
	}

	function onMove(event) {
		const finger = fingers.get(event.pointerId);
		if (!finger)
			return;
		event.preventDefault();
		if (finger.pad)
			movePad(finger.pad, event);
	}

	function release(id) {
		const finger = fingers.get(id);
		if (!finger)
			return;
		fingers.delete(id);
		if (finger.pad)
			press(finger.pad, 0, 0);
		else
			hold(finger.key, false);
	}

	function releaseAll() {
		for (const [id, { key }] of fingers) {
			// Escape must not be pressed just because the game has opened a menu
			if (key in KEYS) {
				$(key).classList.remove('held');
				fingers.delete(id);
			} else
				release(id);
		}
	}

	return {
		init(functions) {
			game = functions;
			const touch = $('touch');
			touch.addEventListener('pointerdown', onDown);
			touch.addEventListener('pointermove', onMove);
			for (const type of ['pointerup', 'pointercancel'])
				touch.addEventListener(type, (event) => release(event.pointerId));
			window.addEventListener('blur', releaseAll);
			window.addEventListener('contextmenu', (event) => event.preventDefault());
			$('textfield').addEventListener('input', () => game.text($('textfield').value));
			$('text').addEventListener('submit', (event) => {
				event.preventDefault();
				$('canvas').focus();		// closes the phone's keyboard
				game.key(1);
			});
		},

		// The game calls this if something changes
		setScreen(number, controls, text, length) {
			const changed = screen !== SCREENS[number];
			if (changed && game)
				releaseAll();
			screen = SCREENS[number];
			for (const name of SCREENS)
				body.toggle(`screen-${name}`, name === screen);
			body.toggle('playing', isPlaying());
			body.toggle('has-afterburner', !!(controls & 1));
			body.toggle('has-headlight', !!(controls & 2));
			$('escapetext').textContent = screen === 'game' ? 'MENU' : 'BACK';
			if (screen === 'text') {
				$('textfield').maxLength = length;
				$('textfield').value = text;
			} else if (changed && document.activeElement === $('textfield'))
				$('canvas').focus();
		},

		getScreen: () => screen,
	};
})();

// Which device is in use? Known before the game starts, so that the page starts out right.
if (matchMedia('(pointer: coarse)').matches)
	document.body.classList.add('touch');
window.addEventListener('pointerdown', (event) => {
	if (event.pointerType !== 'touch')
		return;
	document.body.classList.add('touch');
	// Touches have no position while the mouse is locked
	if (document.pointerLockElement) {
		document.exitPointerLock();
		event.stopImmediatePropagation();
	}
}, true);
window.addEventListener('keydown', (event) => {
	if (!event.target.closest?.('#text'))		// (that may be the keyboard on the screen)
		document.body.classList.remove('touch');
}, true);
