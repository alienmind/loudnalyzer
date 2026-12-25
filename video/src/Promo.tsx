// The promo (video/script.json). The window is the real plugin, drawn frame by frame by `LoudnalyzerTests --video`,
// and the original and corrected sound come out of its own player. Captions and cards on top.
import { AbsoluteFill, Audio, Img, Sequence, continueRender, delayRender, interpolate, staticFile, useCurrentFrame, useVideoConfig } from 'remotion';
import config from '../video.config.json';

type Overlay = 'hook' | 'title' | 'listen' | 'corrected' | 'compare' | 'polish' | 'files' | 'windows7' | 'end';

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

  return (
    <AbsoluteFill style={{ background: C.night }}>
      {scenes.map((s) => (
        <Sequence key={s.id} from={s.from} durationInFrames={s.frames}>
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
      {quietTo < durationInFrames ? (
        <Sequence from={quietTo}>
          <Audio
            src={staticFile(BED.src)}
            startFrom={Math.round(BED.again * fps)}
            volume={(f) =>
              bed((quietTo + f) / fps) * interpolate(f, [0, BED.fade * fps], [0, 1], clamp) * interpolate(quietTo + f, [durationInFrames - 1.6 * fps, durationInFrames - 2], [1, 0], clamp)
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
    case 'files':
      return <Window src={shot('files', 0)} from={FULL} to={[0.17, 0.08, 0.66]} frames={Math.round(scene.frames * 0.5)} />;
    case 'windows7':
      return <Windows7 punchline={Math.round(((scene.cues[1]?.start ?? 2.5) + scene.voiceDelay) * 30)} click={Math.round((tadaAt(scene) ?? 6) * 30)} />;
    case 'end':
      return <EndCard frames={scene.frames} />;
  }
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
            <path d="M1 1v19l4.6-4.4 3 7 3-1.3-3-6.8h6.4z" fill="#fff" stroke="#000" strokeWidth="1.3" />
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
        {cues[i].text}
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
        <div style={{ fontSize: v ? 38 : 30, marginTop: 12, color: C.dim }}>Free and open source. VST3 for Windows.</div>
      </div>
      <div style={{ position: 'absolute', left: 60, right: 60, textWrap: 'balance', bottom: v ? 420 : 28, fontSize: v ? 24 : 20, color: C.dim }}>Music: Dark Cyber Jam by AlienMind, and SIERRA VEINS - Unbroken (AlienMind Extended Club Mix). Levels set apart for this demo.</div>
    </AbsoluteFill>
  );
};
