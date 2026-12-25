import { Composition, staticFile } from 'remotion';
import config from '../video.config.json';
import script from '../script.json';
import { Promo, type Cue, type PromoProps, type SceneData, type Song } from './Promo';

const AIR = 0.45; // seconds of picture after each line
const VOICE_DELAY = 0.2; // seconds of picture before a line
const CLOSE_AIR = 2.4; // the end card stays this long after its line
const SOUND_FRAMES = 3 * 45; // three songs of 1.5 s each, as `LoudnalyzerTests --video` plays them

async function json<T>(path: string, step: string): Promise<T> {
  const res = await fetch(staticFile(path));
  if (!res.ok) throw new Error(`Missing asset ${path}: run ${step} first`);
  return (await res.json()) as T;
}

/** Scene timing from the voice: the same for every size of the ad. A scene with `sound` plays it after its line. */
const metadata = async () => {
  const voice = await json<Record<string, number>>(`voice/${config.voice}/durations.json`, 'pnpm voice');
  const captions = await json<Record<string, Cue[]>>(`voice/${config.voice}/captions.json`, 'pnpm voice');
  const songs = await json<Song[]>('shots/songs.json', 'pnpm shots');
  let from = 0;
  const scenes: SceneData[] = script.scenes.map((s, i) => {
    const sound = 'sound' in s ? (s.sound as SceneData['sound']) : null;
    const soundFrom = Math.round((VOICE_DELAY + voice[s.id] + 0.1) * config.fps);
    const air = i === script.scenes.length - 1 ? CLOSE_AIR : AIR;
    const frames = sound ? soundFrom + SOUND_FRAMES : Math.round((VOICE_DELAY + voice[s.id] + air) * config.fps);
    const scene: SceneData = {
      id: s.id,
      cues: captions[s.id] ?? [],
      from,
      frames,
      voiceSeconds: voice[s.id],
      voiceDelay: VOICE_DELAY,
      sound,
      soundFrom,
      overlay: s.overlay as SceneData['overlay'],
    };
    from += frames;
    return scene;
  });
  return { durationInFrames: from, props: { scenes, songs } };
};

const defaultProps = { scenes: [], songs: [] } satisfies PromoProps;

export const Root = () => (
  <>
    <Composition id="Promo" component={Promo} fps={config.fps} width={config.width} height={config.height} durationInFrames={config.fps * 60} defaultProps={defaultProps} calculateMetadata={metadata} />
    {/* The 9:16 cut for Reels, Stories and Shorts: the same scenes, voice and captions. */}
    <Composition id="PromoVertical" component={Promo} fps={config.fps} width={1080} height={1920} durationInFrames={config.fps * 60} defaultProps={defaultProps} calculateMetadata={metadata} />
  </>
);
