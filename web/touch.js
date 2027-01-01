// Touch controls. index.html has the keys and how they look, similar/main/touch.cpp handles them in the game.
// Part of DXX-Rebirth's web version, based on No Gravity's.
//
// Every finger is tracked on its own. What it does depends on where it starts: on a key, in the left part of the
// screen (stick, which appears under the thumb), or anywhere else (turns the ship).

'use strict';

const Touch = (() => {
	// Keep in sync with `button` in similar/main/touch.cpp
	const BUTTONS = ['fire_primary', 'fire_secondary', 'flare', 'bomb', 'slide_up', 'slide_down', 'bank_left',
		'bank_right', 'next_primary', 'next_secondary', 'map', 'afterburner', 'headlight'];
	const KEYS = { escape: 0, guidebot: 2 };		// keep in sync with web_key()
	const SCREENS = ['menu', 'game', 'map', 'text'];	// keep in sync with web_screen in common/include/web.h
	const STICK_PART = 0.4;			// of the width
	const DEAD_ZONE = 0.08;
	// Seconds of turning at full speed for a drag over the shorter side of the screen. A whole turn takes 2.6 s
	const TURN = 1.2;

	const $ = (id) => document.getElementById(id);
	const body = document.body.classList;
	const fingers = new Map();		// pointer id -> { key, turns, x, y }, or { stick, x, y }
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

	function moveStick(finger, event) {
		const radius = $('knob').offsetWidth * 0.85;
		let x = (event.clientX - finger.x) / radius, y = (event.clientY - finger.y) / radius;
		const length = Math.hypot(x, y);
		if (length > 1) {
			x /= length;
			y /= length;
		}
		$('knob').style.translate = `${x * radius}px ${y * radius}px`;
		const limited = Math.min(length, 1);
		// From 0 behind the dead zone, and finer around the middle
		const scale = limited > DEAD_ZONE ? ((limited - DEAD_ZONE) / (1 - DEAD_ZONE)) ** 1.3 / limited : 0;
		game.stick(x * scale, -y * scale);
	}

	function releaseStick() {
		const { style, classList } = $('stick');
		style.left = style.top = style.bottom = '';
		classList.remove('held');
		$('knob').style.translate = '';
		game.stick(0, 0);
	}

	function onDown(event) {
		const key = event.target.closest('.key')?.id;
		if (!key && !isPlaying())
			return;
		event.preventDefault();
		// The same finger may move anywhere
		try {
			$('touch').setPointerCapture(event.pointerId);
		} catch {}			// it was so short that it's already over, and pointerup follows
		const { clientX: x, clientY: y } = event;
		if (key) {
			fingers.set(event.pointerId, { key, turns: key.startsWith('fire'), x, y });
			hold(key, true);
			return;
		}
		const box = $('touch').getBoundingClientRect();
		if (x < box.left + box.width * STICK_PART) {
			if ([...fingers.values()].some(({ stick }) => stick))
				return;
			const finger = { stick: true, x, y };
			fingers.set(event.pointerId, finger);
			const { style, classList } = $('stick');
			style.left = `${x - box.left}px`;
			style.top = `${y - box.top}px`;
			style.bottom = 'auto';
			classList.add('held');
			moveStick(finger, event);
		} else
			fingers.set(event.pointerId, { turns: true, x, y });
	}

	function onMove(event) {
		const finger = fingers.get(event.pointerId);
		if (!finger)
			return;
		event.preventDefault();
		if (finger.stick)
			moveStick(finger, event);
		else if (finger.turns) {
			const scale = TURN / Math.min(innerWidth, innerHeight);
			game.turn((event.clientX - finger.x) * scale, (event.clientY - finger.y) * scale);
			finger.x = event.clientX;
			finger.y = event.clientY;
		}
	}

	function release(id) {
		const finger = fingers.get(id);
		if (!finger)
			return;
		fingers.delete(id);
		if (finger.stick)
			releaseStick();
		else if (finger.key)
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
