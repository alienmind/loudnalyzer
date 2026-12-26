// The promo (video/script.json). The window is the real plugin, drawn frame by frame by `LoudnalyzerTests --video`,
// and the original and corrected sound come out of its own player. Captions and cards on top.
import { AbsoluteFill, Audio, Img, Sequence, continueRender, delayRender, interpolate, staticFile, useCurrentFrame, useVideoConfig } from 'remotion';
import config from '../video.config.json';

type Overlay = 'hook' | 'title' | 'listen' | 'corrected' | 'compare' | 'polish' | 'files' | 'windows7' | 'end' | 'corrections' | 'advice' | 'report' | 'ai' | 'app' | 'formats';

/** One caption sentence, in seconds from the start of the scene's voice. */
export type Cue = { text: string; start: number; end: number };
export type Song = { lufs: number; gain: number; after: number };

export interface SceneData {
  id: string;
  cues: Cue[];
  /** First frame of the scene on the timeline. */
  from: number;
  frames: number;
  voiceSeconds: number;
  voiceDelay: number;
  /** The plugin's own sound, after the line, from this frame of the scene. */
  sound: 'original' | 'corrected' | null;
  soundFrom: number;
  overlay: Overlay;
}

// A type alias, not an interface: Remotion wants props assignable to Record<string, unknown>.
export type PromoProps = { scenes: SceneData[]; songs: Song[] };

const C = { night: '#0B0E14', panel: '#131721', cyan: '#5FD4E6', amber: '#FFB454', silver: '#E6EAF2', dim: '#8C94A6' };
const FONT = 'Inter, "Segoe UI", system-ui, sans-serif';

const waiting = delayRender('fonts');
Promise.all(
  [['Regular', '400 500'], ['SemiBold', '600'], ['Bold', '700 800']].map(async ([name, weight]) => {
    document.fonts.add(await new FontFace('Inter', `url(${staticFile(`fonts/Inter-${name}.ttf`)})`, { weight }).load());
  }),
).then(() => continueRender(waiting));

const HOP = 45; // frames per song in shots/compare
const LISTEN_FRAMES = 150;

/** The bed measured about -30 dBFS RMS in ../dawcam. The comparison must be heard as it is: one volume for both. */
const BED = { src: 'source/bed.wav', alone: 1.0, underVoice: 0.45, fade: 0.35, again: 3.7 };
const COMPARE_VOLUME = 0.5;
/** The old Windows sound, on the click after the Windows 7 line. */
const TADA = { src: 'source/tada.wav', after: 0.35, seconds: 1.25 };
const tadaAt = (s: SceneData) => (s.overlay === 'windows7' && s.cues.length ? s.voiceDelay + s.cues[s.cues.length - 1].end + TADA.after : null);
const DUCK_ATTACK = 0.15; // seconds: the music is down before the first word
const DUCK_RELEASE = 0.45;

const clamp = { extrapolateLeft: 'clamp', extrapolateRight: 'clamp' } as const;
const ease = (t: number) => (t < 0.5 ? 2 * t * t : 1 - (-2 * t + 2) ** 2 / 2);
const useVertical = () => {
  const { width, height } = useVideoConfig();
  return height > width;
};
const shot = (name: string, frame: number) => staticFile(`shots/${name}/${String(frame).padStart(4, '0')}.jpg`);

export const Promo = ({ scenes, songs }: PromoProps) => {
  const { fps, durationInFrames } = useVideoConfig();
  const windows = scenes.map((s) => [s.from / fps + s.voiceDelay, s.from / fps + s.voiceDelay + s.voiceSeconds] as const);
  for (const s of scenes) {
    const at = tadaAt(s);
    if (at !== null) windows.push([s.from / fps + at, s.from / fps + at + TADA.seconds]);
  }
  const speaking = (t: number) =>
    Math.max(0, ...windows.map(([a, b]) => Math.min(1, Math.max(0, Math.min((t - (a - DUCK_ATTACK)) / DUCK_ATTACK, (b + DUCK_RELEASE - t) / DUCK_RELEASE)))));
  const bed = (t: number) => BED.alone + (BED.underVoice - BED.alone) * speaking(t);
  const compare = scenes.filter((s) => s.sound);
  const quietFrom = compare.length ? compare[0].from : durationInFrames;
  const last = compare[compare.length - 1];
  const quietTo = last ? last.from + last.frames : durationInFrames;
  // The music stops with the end card. What comes behind it is an annex.
  const end = scenes.find((s) => s.overlay === 'end');
  const musicTo = end ? end.from + end.frames : durationInFrames;

  return (
    <AbsoluteFill style={{ background: '#000' }}>
      {scenes.map((s) => (
        <Sequence key={s.id} from={s.from} durationInFrames={s.frames}>
          <AbsoluteFill style={{ background: C.night }} />
          <Picture scene={s} songs={songs} />
          {s.overlay !== 'end' ? <Caption cues={s.cues} delay={s.voiceDelay} /> : null}
          <Sequence from={Math.round(s.voiceDelay * fps)}>
            <Audio src={staticFile(`voice/${config.voice}/${s.id}.wav`)} />
          </Sequence>
          {tadaAt(s) !== null ? (
            <Sequence from={Math.round((tadaAt(s) ?? 0) * fps)}>
              <Audio src={staticFile(TADA.src)} volume={0.8} />
            </Sequence>
          ) : null}
          {s.sound ? (
            <Sequence from={s.soundFrom} durationInFrames={3 * HOP}>
              <Audio src={staticFile('shots/compare.wav')} startFrom={s.sound === 'corrected' ? 3 * HOP : 0} volume={COMPARE_VOLUME} />
            </Sequence>
          ) : null}
        </Sequence>
      ))}

      {/* Nothing else plays while the songs are compared. */}
      <Sequence from={0} durationInFrames={Math.max(1, quietFrom)}>
        <Audio src={staticFile(BED.src)} volume={(f) => bed(f / fps) * interpolate(f, [quietFrom - BED.fade * fps, quietFrom], [1, 0], clamp)} />
      </Sequence>
      {quietTo < musicTo ? (
        <Sequence from={quietTo} durationInFrames={musicTo - quietTo}>
          <Audio
            src={staticFile(BED.src)}
            startFrom={Math.round(BED.again * fps)}
            volume={(f) =>
              bed((quietTo + f) / fps) * interpolate(f, [0, BED.fade * fps], [0, 1], clamp) * interpolate(quietTo + f, [musicTo - 1.6 * fps, musicTo - 2], [1, 0], clamp)
            }
          />
        </Sequence>
      ) : null}
    </AbsoluteFill>
  );
};

/** A part of the plugin's window: x, y and width, from 0 to 1. The height follows. */
type Box = [number, number, number];
const FULL: Box = [0, 0, 1];

const Picture = ({ scene, songs }: { scene: SceneData; songs: Song[] }) => {
  const frame = useCurrentFrame();
  const p = Math.min(1, frame / Math.max(1, scene.frames - 1));
  switch (scene.overlay) {
    case 'hook':
      return <Hook songs={songs} />;
    case 'title':
      return <Title />;
    case 'listen':
      return <Window src={shot('listen', Math.round(LISTEN_FRAMES * p))} from={FULL} to={FULL} frames={scene.frames} enter />;
    case 'corrected':
      return <Window src={shot('corrected', scene.id.startsWith('09') ? 0 : 2)} from={FULL} to={FULL} frames={1} />;
    case 'compare': {
      const first = scene.sound === 'corrected' ? 3 * HOP : 0;
      const at = Math.min(3 * HOP - 1, Math.max(0, frame - scene.soundFrom));
      return (
        <>
          <Window src={shot('compare', first + at)} from={FULL} to={FULL} frames={1} />
          <Levels songs={songs} corrected={scene.sound === 'corrected'} playing={frame >= scene.soundFrom ? Math.floor(at / HOP) : -1} />
        </>
      );
    }
    case 'polish': {
      // The switches first, then what it says about the song.
      const second = scene.cues[1] ? Math.round((scene.voiceDelay + scene.cues[1].start) * 30) - 6 : scene.frames;
      return frame < second ? (
        <Window src={shot('corrected', 1)} from={FULL} to={[0.22, 0.06, 0.6]} frames={second} />
      ) : (
        <Sequence from={second} layout="none">
          <Window src={shot('corrected', 1)} from={[0.4, 0.5, 0.6]} to={[0.5, 0.56, 0.5]} frames={scene.frames - second} />
        </Sequence>
      );
    }
    case 'corrections': {
      const second = cueFrame(scene, 1);
      return frame < second ? (
        <Window src={shot('corrections', 0)} from={FULL} to={[0.24, 0.06, 0.56]} frames={Math.round(second * 0.45)} />
      ) : (
        <Sequence from={second} layout="none">
          <Window src={shot('corrections', 1)} from={[0.13, 0.11, 0.74]} to={[0.16, 0.13, 0.68]} frames={scene.frames - second} />
        </Sequence>
      );
    }
    case 'advice': {
      // The advice, the click on its time, and where it leads.
      const second = cueFrame(scene, 2) + 14;
      return frame < second ? (
        <>
          <Window src={shot('advice', 0)} from={FULL} to={ADVICE} frames={Math.round(second * 0.35)} />
          <Pointer from={second - 40} click={second - 8} />
        </>
      ) : (
        <Sequence from={second} layout="none">
          <Window src={shot('advice', 1)} from={ADVICE} to={[0, 0.17, 0.7]} frames={24} />
        </Sequence>
      );
    }
    case 'report':
      return <Report frames={scene.frames} />;
    case 'ai':
      return <Window src={shot('ai', 0)} from={[0.12, 0.18, 0.76]} to={[0.23, 0.27, 0.54]} frames={Math.round(scene.frames * 0.4)} />;
    case 'app': {
      const drop = cueFrame(scene, 2) + 34;
      return (
        <>
          <Window src={shot('app', frame < drop ? 0 : 1)} from={FULL} to={FULL} frames={1} enter />
          <Drop from={cueFrame(scene, 2) - 8} to={drop} />
        </>
      );
    }
    case 'formats':
      return <Formats />;
    case 'files':
      return <Window src={shot('files', 0)} from={FULL} to={[0.17, 0.08, 0.66]} frames={Math.round(scene.frames * 0.5)} />;
    case 'windows7':
      return <Windows7 punchline={Math.round(((scene.cues[1]?.start ?? 2.5) + scene.voiceDelay) * 30)} click={Math.round((tadaAt(scene) ?? 6) * 30)} />;
    case 'end':
      return <EndCard frames={scene.frames} />;
  }
};

/** The first frame of a sentence. */
const cueFrame = (scene: SceneData, i: number) => (scene.cues[i] ? Math.round((scene.voiceDelay + scene.cues[i].start) * 30) - 4 : scene.frames);
const ADVICE: Box = [0.6, 0.6, 0.4];

const ARROW = 'M1 1v19l4.6-4.4 3 7 3-1.3-3-6.8h6.4z';

/** The mouse goes to the time in the advice and clicks it. Its place is the one in ADVICE. */
const Pointer = ({ from, click }: { from: number; click: number }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const m = ease(interpolate(frame, [from, click - 5], [0, 1], clamp));
  const w = v ? 1040 : 1250;
  const x = (useVideoConfig().width - w) / 2 + POINT[0] * w + (1 - m) * 260;
  const y = (v ? 470 : 36) + POINT[1] * ((w * 880) / 1280) + (1 - m) * 200;
  const ring = interpolate(frame, [click, click + 8], [0, 1], clamp);
  return frame < from ? null : (
    <>
      {frame >= click ? <div style={{ position: 'absolute', left: x - 40 * ring, top: y - 40 * ring, width: 80 * ring, height: 80 * ring, borderRadius: 99, border: `4px solid ${C.cyan}`, opacity: 1 - ring * 0.6 }} /> : null}
      <svg width="44" height="64" viewBox="0 0 17 25" style={{ position: 'absolute', left: x, top: y }}>
        <path d={ARROW} fill="#fff" stroke="#000" strokeWidth="1.3" />
      </svg>
    </>
  );
};
/** The time in the advice, inside what ADVICE shows, from 0 to 1. */
const POINT = [0.335, 0.68];

/** Two pages of a real report, first whole, then the part to work through. The line at the foot of a page stays out. */
const Report = ({ frames }: { frames: number }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const a = ease(interpolate(frame, [0, 14], [0, 1], clamp));
  const near = ease(interpolate(frame, [frames * 0.42, frames * 0.42 + 26], [0, 1], clamp));
  const w = v ? 760 : 610;
  return (
    <AbsoluteFill style={{ alignItems: 'center', overflow: 'hidden' }}>
      <div style={{ display: 'flex', gap: 46, marginTop: v ? 440 : 40, opacity: a, transformOrigin: v ? '20% 62%' : '104.7% 6.7%', transform: `translateY(${(1 - a) * 40}px) scale(${1 + near * (v ? 0.35 : 0.9)})` }}>
        {(v ? [0] : [0, 1]).map((i) => (
          <div key={i} style={{ width: w, height: w * 1.34, overflow: 'hidden', borderRadius: 6, boxShadow: '0 30px 90px rgba(0,0,0,.8)' }}>
            <Img src={shot('report', i)} style={{ width: w }} />
          </div>
        ))}
      </div>
    </AbsoluteFill>
  );
};

/** Three songs dropped on the app. */
const Drop = ({ from, to }: { from: number; to: number }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  if (frame < from || frame >= to) return null;
  const m = ease(interpolate(frame, [from, to - 8], [0, 1], clamp));
  return (
    <AbsoluteFill style={{ alignItems: 'center' }}>
      <div style={{ position: 'absolute', top: (v ? 470 : 36) + 210 + (1 - m) * 420, display: 'flex', gap: 18, fontFamily: FONT, fontSize: 28, fontWeight: 600, opacity: interpolate(frame, [from, from + 6, to - 5, to], [0, 1, 1, 0], clamp) }}>
        {['01 - Night Drive.wav', '02 - Neon Rain.wav', '03 - Last Train.wav'].map((name) => (
          <div key={name} style={{ padding: '16px 24px', borderRadius: 12, background: C.cyan, color: C.night, boxShadow: '0 16px 40px rgba(0,0,0,.6)' }}>{name}</div>
        ))}
      </div>
    </AbsoluteFill>
  );
};

const Formats = () => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const cards = [
    ['VST3', 'Windows and macOS'],
    ['VST2', 'Windows'],
    ['Audio Unit', 'macOS'],
    ['App', 'Windows and macOS'],
  ];
  return (
    <AbsoluteFill style={{ justifyContent: 'center', alignItems: 'center', paddingBottom: v ? 260 : 130 }}>
      <div style={{ display: 'flex', flexDirection: v ? 'column' : 'row', gap: 34, fontFamily: FONT }}>
        {cards.map(([name, where], i) => {
          const a = ease(interpolate(frame, [i * 9 + 4, i * 9 + 18], [0, 1], clamp));
          return (
            <div key={name} style={{ width: v ? 760 : 390, padding: v ? '34px 0' : '70px 0', borderRadius: 22, background: C.panel, border: '2px solid rgba(95,212,230,.35)', textAlign: 'center', opacity: a, transform: `translateY(${(1 - a) * 30}px)` }}>
              <div style={{ fontSize: 62, fontWeight: 800, color: C.cyan }}>{name}</div>
              <div style={{ fontSize: 30, fontWeight: 500, color: C.dim, marginTop: 14 }}>{where}</div>
            </div>
          );
        })}
      </div>
    </AbsoluteFill>
  );
};

const Window = ({ src, from, to, frames, enter }: { src: string; from: Box; to: Box; frames: number; enter?: boolean }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const w = v ? 1040 : 1250;
  const h = Math.round((w * 880) / 1280);
  const p = ease(Math.min(1, frame / Math.max(1, frames)));
  const [x, y, size] = from.map((a, i) => a + (to[i] - a) * p);
  const k = enter ? ease(interpolate(frame, [0, 12], [0, 1], clamp)) : 1;
  // Never past the edge of the window.
  const left = Math.min(x, 1 - size);
  const top = Math.min(y, 1 - size);
  return (
    <AbsoluteFill style={{ alignItems: 'center', paddingTop: v ? 470 : 36 }}>
      <div style={{ width: w, height: h, position: 'relative', overflow: 'hidden', borderRadius: 12, opacity: k, transform: `scale(${0.97 + 0.03 * k})`, boxShadow: '0 30px 90px rgba(0,0,0,.8), 0 0 0 1px rgba(230,234,242,.12)' }}>
        <Img src={src} style={{ position: 'absolute', width: w / size, height: h / size, left: (-left * w) / size, top: (-top * h) / size, maxWidth: 'none' }} />
      </div>
    </AbsoluteFill>
  );
};

/** The songs of the demo as three blocks, as uneven as they are. */
const Hook = ({ songs }: { songs: Song[] }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  return (
    <AbsoluteFill style={{ justifyContent: 'center', alignItems: 'center', paddingBottom: v ? 260 : 130 }}>
      <div style={{ display: 'flex', alignItems: 'flex-end', gap: v ? 40 : 70, height: 520 }}>
        {songs.map((s, i) => {
          const full = interpolate(s.lufs, [-32, -5], [70, 470], clamp);
          return (
            <div key={i} style={{ width: v ? 280 : 360 }}>
              <div style={{ display: 'flex', alignItems: 'flex-end', gap: 7, height: 480 }}>
                {Array.from({ length: v ? 16 : 20 }, (_, n) => {
                  const wave = 0.72 + 0.28 * Math.sin(n * 1.7 + i * 2 + frame * 0.16) * Math.cos(n * 0.6 + frame * 0.05);
                  const grow = interpolate(frame, [i * 6 + n * 0.5, i * 6 + n * 0.5 + 12], [0, 1], clamp);
                  return <div key={n} style={{ flex: 1, height: full * wave * grow, borderRadius: 6, background: C.cyan }} />;
                })}
              </div>
              <div style={{ textAlign: 'center', marginTop: 18, fontFamily: FONT, fontSize: 34, fontWeight: 600, color: C.dim }}>{s.lufs.toFixed(1)} LUFS</div>
            </div>
          );
        })}
      </div>
    </AbsoluteFill>
  );
};

const Title = () => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const a = interpolate(frame, [2, 18], [0, 1], clamp);
  return (
    <AbsoluteFill style={{ justifyContent: 'center', alignItems: 'center', textAlign: 'center', padding: v ? '0 70px 260px' : '0 140px 120px', fontFamily: FONT, color: C.silver, opacity: a }}>
      <Img src={staticFile('icon.png')} style={{ height: 300, transform: `translateY(${(1 - a) * 20}px)` }} />
      <div style={{ fontSize: v ? 124 : 140, fontWeight: 800, letterSpacing: -4 }}>
        <span style={{ color: C.cyan }}>Loud</span>nalyzer
      </div>
      <div style={{ fontSize: v ? 46 : 40, fontWeight: 500, color: C.dim, marginTop: 10, textWrap: 'balance' }}>One level for the whole album.</div>
    </AbsoluteFill>
  );
};

const Levels = ({ songs, corrected, playing }: { songs: Song[]; corrected: boolean; playing: number }) => {
  const v = useVertical();
  const colour = corrected ? C.amber : C.cyan;
  return (
    <AbsoluteFill style={{ justifyContent: 'flex-end', alignItems: 'center', paddingBottom: v ? 560 : 34, fontFamily: FONT }}>
      {playing >= 0 ? (
        <div style={{ display: 'flex', alignItems: 'center', gap: 22 }}>
          {v ? null : <div style={{ fontSize: 34, fontWeight: 700, color: colour, width: 190 }}>{corrected ? 'Corrected' : 'Original'}</div>}
          {songs.map((s, i) => (
            <div key={i} style={{ padding: '14px 26px', borderRadius: 14, background: i === playing ? colour : C.panel, color: i === playing ? C.night : C.dim, fontSize: 34, fontWeight: 700 }}>
              {(corrected ? s.after : s.lufs).toFixed(1)} LUFS
            </div>
          ))}
        </div>
      ) : null}
    </AbsoluteFill>
  );
};

/** For a friend who will not upgrade. A window from back then, drawn here: no logo of anyone. */
const Windows7 = ({ punchline, click }: { punchline: number; click: number }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const a = ease(interpolate(frame, [0, 12], [0, 1], clamp));
  const b = ease(interpolate(frame, [punchline - 4, punchline + 8], [0, 1], clamp));
  // The mouse goes to "Not now" by itself.
  const m = ease(interpolate(frame, [click - 32, click - 6], [0, 1], clamp));
  const pressed = frame >= click;
  const button = (label: string, on: boolean) => (
    <div style={{ padding: '12px 34px', borderRadius: 5, border: `2px solid ${on ? '#3C7FB1' : '#8e8f8f'}`, background: on ? 'linear-gradient(#e5f4fc,#98d1ef)' : 'linear-gradient(#f3f3f3,#cfcfcf)', color: '#111', fontSize: 28 }}>{label}</div>
  );
  return (
    <AbsoluteFill style={{ background: 'radial-gradient(circle at 40% 30%, #2f8fc4 0%, #0f4c81 55%, #072a4d 100%)', justifyContent: 'center', alignItems: 'center', fontFamily: '"Segoe UI", sans-serif', paddingBottom: v ? 260 : 120, opacity: a }}>
      <div style={{ width: v ? 940 : 1020, borderRadius: 12, padding: '0 12px 12px', background: 'linear-gradient(rgba(215,235,250,.85), rgba(160,200,230,.65))', boxShadow: '0 30px 80px rgba(0,0,0,.55), inset 0 0 0 2px rgba(255,255,255,.6)' }}>
        <div style={{ height: 58, display: 'flex', alignItems: 'center', justifyContent: 'space-between', color: '#10202e', fontSize: 26 }}>
          <span style={{ paddingLeft: 10 }}>Loudnalyzer for Windows 7</span>
          <span style={{ background: 'linear-gradient(#e08f7f,#b5301a)', color: '#fff', padding: '2px 26px 6px', borderRadius: '0 0 6px 6px', alignSelf: 'flex-start' }}>x</span>
        </div>
        <div style={{ background: '#fff', color: '#111', padding: '44px 50px 34px', position: 'relative' }}>
          <div style={{ display: 'flex', alignItems: 'center', gap: 36 }}>
            <Img src={staticFile('icon-dark.png')} style={{ width: 130, borderRadius: 18 }} />
            <div>
              <div style={{ fontSize: 40, color: '#003399' }}>Your system is from 2009.</div>
              <div style={{ fontSize: 30, marginTop: 12, opacity: b }}>We know. You like it that way.</div>
            </div>
          </div>
          <div style={{ display: 'flex', justifyContent: 'flex-end', gap: 18, marginTop: 44, opacity: b }}>
            {button('Upgrade', false)}
            {button('Never', m > 0.9 || pressed)}
          </div>
          <svg width="34" height="50" viewBox="0 0 17 25" style={{ position: 'absolute', right: 90 + (1 - m) * 420, bottom: 14 + (1 - m) * 190, opacity: b, transform: `scale(${pressed && frame < click + 6 ? 0.85 : 1})` }}>
            <path d={ARROW} fill="#fff" stroke="#000" strokeWidth="1.3" />
          </svg>
        </div>
      </div>
    </AbsoluteFill>
  );
};

/** One sentence at a time, timed from ElevenLabs' alignment (captions.json). */
const Caption = ({ cues, delay }: { cues: Cue[]; delay: number }) => {
  const frame = useCurrentFrame();
  const { fps } = useVideoConfig();
  const v = useVertical();
  const t = frame / fps - delay;
  const i = cues.findIndex((c, k) => t >= c.start - 0.05 && t < (k + 1 < cues.length ? cues[k + 1].start - 0.05 : c.end + 0.4));
  if (i < 0) return null;
  const appear = interpolate((t - cues[i].start + 0.05) * fps, [0, 5], [0, 1], clamp);
  return (
    <AbsoluteFill style={{ justifyContent: 'flex-end', alignItems: 'center', paddingBottom: v ? 430 : 46 }}>
      <div style={{ fontFamily: FONT, fontSize: v ? 50 : 44, fontWeight: 600, color: '#fff', background: 'rgba(8,10,14,.86)', padding: '14px 30px', borderRadius: 16, maxWidth: v ? 940 : 1300, textAlign: 'center', textWrap: 'balance', opacity: appear, transform: `translateY(${(1 - appear) * 12}px)` }}>
        {cues[i].text.replace('zero point three', '0.3')}
      </div>
    </AbsoluteFill>
  );
};

const EndCard = ({ frames }: { frames: number }) => {
  const frame = useCurrentFrame();
  const v = useVertical();
  const rise = interpolate(frame, [0, 14], [0, 1], clamp);
  const url = interpolate(frame, [16, 30], [0, 1], clamp);
  const fadeOut = interpolate(frame, [frames - 15, frames], [1, 0], clamp);
  return (
    <AbsoluteFill style={{ background: `radial-gradient(circle at 50% 40%, #14303a 0%, ${C.night} 70%)`, justifyContent: 'center', alignItems: 'center', textAlign: 'center', padding: v ? '0 60px 200px' : '0 0 40px', fontFamily: FONT, color: C.silver, opacity: fadeOut * rise }}>
      <Img src={staticFile('icon.png')} style={{ height: 280, transform: `scale(${0.94 + 0.06 * rise})` }} />
      <div style={{ fontSize: 110, fontWeight: 800, letterSpacing: -3 }}>
        <span style={{ color: C.cyan }}>Loud</span>nalyzer
      </div>
      <div style={{ fontSize: v ? 48 : 42, fontWeight: 600, marginTop: 14, textWrap: 'balance' }}>The last touch before your album goes out</div>
      <div style={{ marginTop: 34, opacity: url, transform: `translateY(${(1 - url) * 12}px)` }}>
        <div style={{ fontSize: v ? 58 : 56, fontWeight: 800, color: C.amber }}>{config.url}</div>
        <div style={{ fontSize: v ? 38 : 30, marginTop: 12, color: C.dim }}>Free and open source. Windows and macOS.</div>
      </div>
      <div style={{ position: 'absolute', left: 60, right: 60, textWrap: 'balance', bottom: v ? 420 : 28, fontSize: v ? 24 : 20, color: C.dim }}>Music: Dark Cyber Jam by AlienMind, and SIERRA VEINS - Unbroken (AlienMind Extended Club Mix). Levels set apart for this demo.</div>
    </AbsoluteFill>
  );
};
