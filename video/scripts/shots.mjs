// Pictures of the real plugin window for the promo, and the real sound of its A/B player, into tmp/promo/shots/.
// Needs the album (pnpm album) and a Release build of LoudnalyzerTests.
import { spawnSync } from 'node:child_process';
import { existsSync, mkdirSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const tests = ['build/LoudnalyzerTests_artefacts/Release/LoudnalyzerTests.exe', 'build/LoudnalyzerTests_artefacts/Release/LoudnalyzerTests']
	.map((path) => resolve(root, path))
	.find(existsSync);
if (!tests) {
	console.error('No LoudnalyzerTests: cmake --build build --config Release --target LoudnalyzerTests');
	process.exit(1);
}
mkdirSync(resolve(root, 'tmp/promo/shots'), { recursive: true });
process.exit(spawnSync(tests, ['--video', 'tmp/promo/source/album.wav', 'tmp/promo/shots'], { cwd: root, stdio: 'inherit' }).status ?? 1);
