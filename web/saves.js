// Keeps pilots, settings, high scores and saved games in the browser's localStorage.
// Part of DXX-Rebirth's web version, based on Aquaria's.
//
// The games read and write files as usual, in the memory of the page. These are copied there before a game starts,
// and sync() looks for files that the game has changed, renamed or deleted since.

'use strict';

const Saves = (() => {
	const FOLDERS = { d1x: '/home/web_user/.d1x-rebirth', d2x: '/home/web_user/.d2x-rebirth' };
	// Recorded demos and screenshots are too large, and nobody needs the logs
	const SKIP = /(^|\/)(demos|screenshots)(\/|$)|\.(dem|txt|tga|png|ppm)$|(^|\/)\./i;
	const IMPORTANT = /\.(plr|plx|eff|sg\w|mg\w|sav)$/i;
	const KEY = /^d[12]x\.[\w .\/~-]+$/;

	let game = null;				// 'd1x' or 'd2x' while it runs
	const known = new Map();		// file -> what it looked like when it was stored

	function encode(bytes) {
		let text = '';
		for (let i = 0; i < bytes.length; i += 0x8000)
			text += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
		return btoa(text);
	}
	const decode = (value) => Uint8Array.from(atob(value), (char) => char.charCodeAt(0));
	const isOurs = (key) => KEY.test(key) && !key.includes('..') && !SKIP.test(key.slice(4));

	// Key -> value. Empty if the browser doesn't let us store anything
	function readAll() {
		const found = {};
		try {
			for (const key of Object.keys(localStorage))
				if (isOurs(key))
					found[key] = localStorage.getItem(key);
		} catch (error) {
			console.warn(`Can't read saved games: ${error}`);
		}
		return found;
	}

	function* listFiles(fs, folder, prefix = '') {
		for (const name of fs.readdir(folder)) {
			if (name === '.' || name === '..' || SKIP.test(prefix + name))
				continue;
			const stat = fs.stat(`${folder}/${name}`);
			if (fs.isDir(stat.mode))
				yield* listFiles(fs, `${folder}/${name}`, `${prefix}${name}/`);
			else
				yield [prefix + name, `${stat.size} ${Number(stat.mtime)}`];
		}
	}

	return {
		// Before the game starts
		install(fs, which) {
			game = which;
			const folder = FOLDERS[game];
			fs.mkdirTree(folder);
			for (const [key, value] of Object.entries(readAll())) {
				if (!key.startsWith(`${game}.`))
					continue;
				const file = `${folder}/${key.slice(4)}`;
				try {
					const bytes = decode(value);
					fs.mkdirTree(file.slice(0, file.lastIndexOf('/')));
					fs.writeFile(file, bytes);
				} catch (error) {
					console.warn(`${key} is damaged: ${error}`);
				}
			}
			for (const [name, look] of listFiles(fs, folder))
				known.set(name, look);
		},

		// Returns the names of the files that couldn't be stored
		sync(fs) {
			if (!game)
				return [];
			const failed = [], now = new Map(listFiles(fs, FOLDERS[game]));
			// First delete, this makes space
			for (const name of known.keys())
				if (!now.has(name)) {
					known.delete(name);
					try {
						localStorage.removeItem(`${game}.${name}`);
					} catch {}
				}
			for (const [name, look] of now) {
				if (known.get(name) === look)
					continue;
				known.set(name, look);		// even if it fails, so that there is only one message
				try {
					// If this throws, the old value stays
					localStorage.setItem(`${game}.${name}`, encode(fs.readFile(`${FOLDERS[game]}/${name}`)));
				} catch (error) {
					console.warn(`Can't store ${name}: ${error}`);
					if (IMPORTANT.test(name))
						failed.push(name);
				}
			}
			return failed;
		},

		count: () => Object.keys(readAll()).length,

		exportFile: () => new Blob([JSON.stringify({ descent: 1, files: readAll() })], { type: 'application/json' }),

		// Replaces files with the same names. Throws if it isn't a file from exportFile(), or if there is no space
		importFile(text) {
			const { descent, files } = JSON.parse(text);
			if (descent !== 1 || !Object.entries(files).every(([key, value]) => isOurs(key) && decode(value)))
				throw new TypeError();
			for (const [key, value] of Object.entries(files)) {
				try {
					localStorage.setItem(key, value);
				} catch {
					throw new Error("There isn't enough space for all saved games.");
				}
			}
		},
	};
})();
