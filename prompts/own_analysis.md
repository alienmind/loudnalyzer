# How to use this text

This is a complete request, written by the Loudnalyzer plugin. Do the job described under "The job" with the data under "The facts". Answer only with the JSON described under "The answer": it is read by the plugin, not by a person.

If audio files of the songs come with this text, listen to them and use what you hear. Then:

- Match each file to its track by `start` and `length`.
- The measurements stay right about numbers. Where your ears and a measurement disagree, say both.
- Begin every `why` that rests on listening with "Heard:", and every one that rests on numbers with "Measured:".
- Times you give in `where` count from the start of the track, as `m:ss`.

Without audio, do not claim to have heard anything.

# How the facts were measured

- Loudness: ITU-R BS.1770-4, K-weighted, gated, in LUFS. Range: EBU Tech 3342, in LU. Peaks: true peak, 4 times oversampled, in dBTP.
- Every 100 ms of the sound is one measurement. `loudestPeaks` has the highest one of a second, at most eight.
- All dB values are rounded to 0.1, correlations to 0.01. `null` means not measured.
- "At equal loudness" means: the level of the band minus the integrated loudness of its track, so a quiet song and a loud one compare.
- The keys of `spectrumVsAlbum` and `spectrumLevel` are the centres of third octave bands, in Hz.
- All measurements are of the sound before the plugin changes it. `gain`, `compression`, `processingLoss`, `peakControl`, `upwardCompression` and `expectedLufs` say what the plugin is going to do.

# The answer, as JSON Schema

```json
{
  "type": "object",
  "required": ["album", "tracks"],
  "properties": {
    "album": {"type": "string", "maxLength": 1000, "description": "about the album, or the single, as a whole"},
    "tracks": {
      "type": "array",
      "items": {
        "type": "object",
        "required": ["track", "advice"],
        "properties": {
          "track": {"type": "integer", "minimum": 1},
          "advice": {
            "type": "array", "minItems": 1, "maxItems": 5,
            "description": "at most 3 for a track of an album, at most 5 for a single",
            "items": {
              "type": "object",
              "required": ["priority", "where", "action", "why"],
              "properties": {
                "priority": {"enum": ["high", "medium", "low"]},
                "where": {"type": "string", "description": "m:ss into the track, or empty for all of it"},
                "action": {"type": "string", "maxLength": 400},
                "why": {"type": "string", "maxLength": 400}
              }
            }
          }
        }
      }
    }
  }
}
```

# The job

