// Packs the data of each game into one file, with only those instruments that its songs use.
// Part of DXX-Rebirth's web version.
//
// usage: node pack.mjs <output folder>, with D1_DATA, D2_DATA and PATCHES from build.sh
//
// The result is compressed: the length of the list of files as a 32-bit number, the list as JSON
// [[path, size], ...], and then the files. page.js reads it.

import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';

const out = process.argv[2];
const { D1_DATA, D2_DATA, PATCHES } = process.env;

function readHog(file) {
	const data = fs.readFileSync(file);
	const found = new Map();
	for (let at = 3; at + 17 <= data.length;) {
		const name = data.toString('latin1', at, at + 13).split('\0')[0].toLowerCase();
		const size = data.readUInt32LE(at + 13);
		found.set(name, data.subarray(at + 17, at + 17 + size));
		at += 17 + size;
	}
	return found;
}

// Which programs and drums a song uses. See hmp_open() and hmptrk2mid() in common/misc/hmp.cpp
function findInstruments(song, programs, drums) {
	const tracks = song.readUInt32LE(0x30);
	let start = 0x308;
	for (let track = 0; track < tracks; track++) {
		const end = start + song.readUInt32LE(start + 4);
		let at = start + 12;
		while (at < end) {
			while (!(song[at++] & 0x80));		// time until the event
			const status = song[at];
			if (status === 0xFF) {
				if (song[at + 1] === 0x2F)
					break;
				at += 3 + song[at + 2];
				continue;
			}
			const channel = status & 15, type = status >> 4;
			if (type < 8 || type === 15)
				throw new Error('bad HMP');
			if (type === 12 && channel !== 9)
				programs.add(song[at + 1]);
			if (type === 9 && channel === 9 && song[at + 2])
				drums.add(song[at + 1]);
			at += type === 12 || type === 13 ? 2 : 3;
		}
		start = end;
	}
}

// Timidity's configuration and the instruments for these songs
function readInstruments(songs) {
	const programs = new Set([0]), drums = new Set();	// (0 is what a channel starts with)
	for (const song of songs)
		findInstruments(song, programs, drums);
	const files = new Map(), lines = ['dir /patches'];
	let used = null;
	for (const line of fs.readFileSync(path.join(PATCHES, 'timidity.cfg'), 'latin1').split(/\r?\n/)) {
		if (/^(bank|drumset)\b/.test(line)) {
			used = line.startsWith('bank') ? programs : drums;
			lines.push(line);
			continue;
		}
		const [, number, name] = /^\s*(\d+)\s+(\S+)/.exec(line) || [];
		if (!name || !used?.has(Number(number)))
			continue;
		const file = [`${name}.pat`, name].map((each) => path.join(PATCHES, each)).find((each) => fs.existsSync(each));
		if (!file) {
			console.warn(`pack.mjs: there is no instrument ${name}`);
			continue;
		}
		files.set(`/patches/${path.basename(file)}`, fs.readFileSync(file));
		lines.push(line);
	}
	files.set('/etc/timidity.cfg', Buffer.from(`${lines.join('\n')}\n`, 'latin1'));
	return files;
}

function pack(name, folder, hog, others) {
	const songs = [...readHog(path.join(folder, hog))].filter(([file]) => file.endsWith('.hmp')).map(([, data]) => data);
	const files = readInstruments(songs);
	const instruments = files.size - 1;
	for (const file of [hog, ...others])
		files.set(`/data/${file}`, fs.readFileSync(path.join(folder, file)));
	const list = Buffer.from(JSON.stringify([...files].map(([file, data]) => [file, data.length])));
	const length = Buffer.alloc(4);
	length.writeUInt32LE(list.length);
	const packed = zlib.gzipSync(Buffer.concat([length, list, ...files.values()]), { level: 9 });
	fs.writeFileSync(path.join(out, name), packed);
	console.log(`${name}: ${files.size} files, ${instruments} instruments for ${songs.length} songs, ${(packed.length / 1e6).toFixed(1)} MB`);
}

pack('d1.pack', D1_DATA, 'descent.hog', ['descent.pig']);
pack('d2.pack', D2_DATA, 'd2demo.hog', ['d2demo.ham', 'd2demo.pig']);
