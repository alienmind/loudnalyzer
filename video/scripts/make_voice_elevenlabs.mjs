// One WAV per scene with ElevenLabs, and their durations, from video/script.json into tmp/promo/voice/<voice>/.
// Taken from ../dawcam/video/scripts/make_voice_elevenlabs.mjs. The voice, model and settings are in
// video.config.json (`elevenlabs`).
//
//   node scripts/make_voice_elevenlabs.mjs          the first promo
//   node scripts/make_voice_elevenlabs.mjs promo3   the one of 0.3.0
//   node scripts/make_voice_elevenlabs.mjs voices   lists the account's premade voices, makes no speech
//
// The key: ELEVENLABS_API_KEY, from the environment or from a .env at the repository root. It is never printed.
// With the key in [str]dltn's .env: node --env-file=../../strdltn/.env scripts/make_voice_elevenlabs.mjs
//
// A `(pause)` in a line is silence. Each stretch of speech is one request, with the text before and after it as
// `previousText` / `nextText` (request stitching), cached under the voice folder by its text and settings.
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { ElevenLabsClient } from '@elevenlabs/elevenlabs-js';

const video = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const root = resolve(video, '..');
const envFile = join(root, '.env');
if (!process.env.ELEVENLABS_API_KEY && existsSync(envFile)) process.loadEnvFile(envFile);
if (!process.env.ELEVENLABS_API_KEY) {
	console.error('No ELEVENLABS_API_KEY: run `npx -y @elevenlabs/cli@latest onboard init` at the repository root.');
	process.exit(1);
}

const config = JSON.parse(readFileSync(join(video, 'video.config.json'), 'utf8'));
const settings = config.elevenlabs ?? {};
const client = new ElevenLabsClient();
const what = process.argv[2] ?? 'promo';

if (what === 'voices') {
	const { voices } = await client.voices.getAll();
	for (const voice of voices) console.log(`${voice.voiceId}  ${voice.name}  (${voice.category}) ${Object.values(voice.labels ?? {}).join(', ')}`);
	process.exit(0);
}

if (!settings.voiceId) throw new Error('Set elevenlabs.voiceId in video/video.config.json');
const SCRIPTS = { promo: 'script.json', promo3: 'script-0.3.0.json' };   // and their folder in tmp/
const scriptFile = SCRIPTS[what] ?? 'script.json';
const assets = join(root, 'tmp', SCRIPTS[what] ? what : 'promo');
const out = join(assets, 'voice', config.voice);
const cache = join(out, 'cache');
mkdirSync(cache, { recursive: true });

/** PCM at 24 kHz, 16 bit, mono: on every plan, and no decoder needed to measure or join it. */
const RATE = 24000;
const FORMAT = 'pcm_24000';
/** A `(pause)` in a line: a beat of music with no voice. */
const PAUSE_SECONDS = settings.pauseSeconds ?? 0.8;
/** Silence after each stretch of speech inside a scene, so sentences do not run into a pause. */
const GAP_SECONDS = 0.15;

const silence = (seconds) => Buffer.alloc(Math.round(seconds * RATE) * 2);

/**
 * The voice up to a peak of 0.95, at most +14 dB. ElevenLabs' PCM came at about -10 dB peak and -28 dB on average,
 * under a music bed normalised to 0.95, and the maintainer found the voice too low (2026-11-29). Applied when the
 * scene is put together, so the cache keeps the original and no line is asked again.
 */
function loud(pcm) {
	let peak = 1;
	for (let i = 0; i < pcm.length; i += 2) peak = Math.max(peak, Math.abs(pcm.readInt16LE(i)));
	const gain = Math.min(5, (0.95 * 32767) / peak);
	const out = Buffer.alloc(pcm.length);
	for (let i = 0; i < pcm.length; i += 2) out.writeInt16LE(Math.max(-32768, Math.min(32767, Math.round(pcm.readInt16LE(i) * gain))), i);
	return out;
}

function wav(pcm) {
	const header = Buffer.alloc(44);
	header.write('RIFF', 0);
	header.writeUInt32LE(36 + pcm.length, 4);
	header.write('WAVE', 8);
	header.write('fmt ', 12);
	header.writeUInt32LE(16, 16);
	header.writeUInt16LE(1, 20);
	header.writeUInt16LE(1, 22);
	header.writeUInt32LE(RATE, 24);
	header.writeUInt32LE(RATE * 2, 28);
	header.writeUInt16LE(2, 32);
	header.writeUInt16LE(16, 34);
	header.write('data', 36);
	header.writeUInt32LE(pcm.length, 40);
	return Buffer.concat([header, pcm]);
}

/**
 * How a line is said, where it differs from how it is written. Captions show the written line. DAW is one word, not
 * spelled out. A scene with `say` brings its own spoken line, with directions for the voice like [sarcastic].
 */
const SAY = [
	[/\bLoudnalyzer\b/g, 'Loud-nalyzer'],
	[/\bDAW\b/g, 'Daw'],
	[/\bWAV\b/g, 'wave'],
	[/\bFLAC\b/g, 'flack'],
	[/\bMP3\b/g, 'M P 3'],
	[/\bAIFF\b/g, 'A I F F'],
	[/\bVST(\d)\b/g, 'V S T $1'],
];
const spoken = (text) => SAY.reduce((t, [from, to]) => t.replace(from, to), text);

/** The line as stretches of speech and pauses, in order. */
function parts(voice) {
	return spoken(voice)
		.split(/(\(pause\))/)
		.map((part) => part.trim())
		.filter(Boolean)
		.map((part) => (part === '(pause)' ? { pause: true } : { text: part }));
}

/** Sentences of a line, with their end punctuation. Written and spoken lines split the same way. */
const sentences = (text) => text.match(/[^.?!]+(?:[.?!]+|$)/g)?.map((x) => x.trim()).filter(Boolean) ?? [text.trim()];
/** Without the directions in brackets, and with "..." inside a sentence as a comma, so it does not end there. */
const plain = (text) => text.replace(/\[[^\]]*\]/g, ' ').replace(/\.\.\.(?=\s+[a-z])/g, ',').replace(/\s+/g, ' ').trim();

/** PCM and per-character timing for one stretch of speech. */
async function speak(text, previousText, nextText) {
	const request = {
		text,
		modelId: settings.model ?? 'eleven_v4',
		outputFormat: FORMAT,
		voiceSettings: { stability: settings.stability ?? 0.5, similarityBoost: settings.similarityBoost ?? 0.75 },
		...(previousText ? { previousText } : {}),
		...(nextText ? { nextText } : {}),
	};
	const key = createHash('sha256').update(JSON.stringify({ voice: settings.voiceId, ...request })).digest('hex').slice(0, 20);
	const file = join(cache, `${key}.pcm`);
	const timing = join(cache, `${key}.json`);
	if (existsSync(file) && existsSync(timing)) return { pcm: readFileSync(file), alignment: JSON.parse(readFileSync(timing, 'utf8')) };
	const response = await client.textToSpeech.convertWithTimestamps(settings.voiceId, request);
	const pcm = Buffer.from(response.audioBase64, 'base64');
	const alignment = response.alignment;
	if (!alignment) throw new Error(`No alignment for: ${text}`);
	writeFileSync(file, pcm);
	writeFileSync(timing, JSON.stringify(alignment));
	return { pcm, alignment };
}

/** Start and end, in seconds from the stretch's start, of each sentence of the spoken stretch. */
function sentenceTimes(text, alignment) {
	// Letters and digits only, outside of brackets: directions and punctuation may or may not come back.
	const heard = [];
	let inside = false;
	alignment.characters.forEach((c, i) => {
		if (c === '[') inside = true;
		else if (c === ']') inside = false;
		else if (!inside && /[\p{L}\p{N}]/u.test(c)) heard.push([c.toLowerCase(), i]);
	});
	const chars = heard.map(([c]) => c).join('');
	const out = [];
	let from = 0;
	for (const sentence of sentences(plain(text))) {
		const letters = sentence.toLowerCase().replace(/[^\p{L}\p{N}]/gu, '');
		const found = chars.indexOf(letters, from);
		if (found < 0) throw new Error(`Alignment does not match: ${sentence}`);
		const at = heard[found][1];
		const last = heard[found + letters.length - 1][1];
		out.push([alignment.characterStartTimesSeconds[at], alignment.characterEndTimesSeconds[last]]);
		from = found + letters.length;
	}
	return out;
}

const scenes = JSON.parse(readFileSync(join(video, scriptFile), 'utf8')).scenes;
// The whole read as one list of stretches, so each knows what is said before and after it, across scenes too.
const stretches = scenes.flatMap((scene) => parts(scene.say ?? scene.voice).filter((part) => !part.pause).map((part) => part.text));
let index = 0;
const durations = {};
/** Per scene: the written sentences and when the voice says them, in seconds from the scene's WAV start. */
const captions = {};
let total = 0;
for (const scene of scenes) {
	const pieces = [];
	const times = [];
	let at = 0;
	for (const part of parts(scene.say ?? scene.voice)) {
		if (part.pause) {
			pieces.push(silence(PAUSE_SECONDS));
			at += PAUSE_SECONDS;
			continue;
		}
		const { pcm, alignment } = await speak(part.text, stretches[index - 1], stretches[index + 1]);
		for (const [start, end] of sentenceTimes(part.text, alignment)) times.push([at + start, at + end]);
		pieces.push(pcm, silence(GAP_SECONDS));
		at += pcm.length / 2 / RATE + GAP_SECONDS;
		index++;
	}
	const written = sentences(scene.voice.replace(/\(pause\)/g, ' ').replace(/\s+/g, ' '));
	if (scene.voice.trim() && written.length !== times.length) throw new Error(`${scene.id}: ${written.length} sentences written, ${times.length} spoken`);
	captions[scene.id] = scene.voice.trim()
		? written.map((text, i) => ({ text, start: Math.round(times[i][0] * 100) / 100, end: Math.round(times[i][1] * 100) / 100 }))
		: [];
	const pcm = loud(Buffer.concat(pieces));
	writeFileSync(join(out, `${scene.id}.wav`), wav(pcm));
	const seconds = pcm.length / 2 / RATE;
	durations[scene.id] = Math.round(seconds * 100) / 100;
	total += seconds;
	console.log(`${scene.id.padEnd(16)} ${seconds.toFixed(2).padStart(6)} s`);
}
writeFileSync(join(out, 'durations.json'), JSON.stringify(durations, null, 2));
writeFileSync(join(out, 'captions.json'), JSON.stringify(captions, null, 2));
console.log(`total voice ${total.toFixed(1)} s -> ${out}`);
