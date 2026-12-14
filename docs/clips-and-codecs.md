# Clips and codecs

A **Clip** is a video loop that plays in time with the beat clock: its downbeat lands on the beat, every loop, and it
follows tempo changes without drifting. It is an ordinary OBS source, so it works in any scene and in VJ Mixer channels.

## Add clips

- **Easiest:** in the [Quick Setup wizard](first-show.md), choose your clip folder. Every video in it (up to 24) becomes a
  Clip in the **VJ Library**. Run **Tools > Projection Mapping Setup Wizard...** again to add another folder.
- **By hand:** in the VJ Library dock press **+**, choose **Clip**, name it, and browse to the video.
- Then drag the tile onto a mixer lane.

![Clip properties](images/clip-properties.svg)

## Tell the clip its tempo

For the beat lock the clip needs to know its **BPM** (how fast its visual rhythm is) and where its **downbeat** is.

1. Open the clip's properties (the gear on its library tile).
2. Click **Analyze**. It looks at the first two minutes in the background and fills in BPM, loop end and downbeat.
3. Check it by eye. A clip with no clear visual pulse gives no useful tempo. Fix the numbers by hand if needed.
4. Click **Save to sidecar** so the values live in a small `.vj.json` file next to the video and come with it.

The clip plays at **Clip BPM x BPM multiplier**: a loop that pulses at 43.1 BPM with a multiplier of 3 plays as 129.3 BPM.
Modes: **Beat lock** (default, never drifts), **Speed follow** (for loops with no clear start) and **Free** (normal speed).
**Launch quantize** makes a clip start on the next beat or bar. All the options: [Clips reference](reference/clips.md).

## Codecs

Beat lock jumps to any frame at any moment, so how a video is encoded matters.

| Codec | Verdict |
| --- | --- |
| **HAP** | The usual VJ codec. Every frame stands alone, fast to jump around. Needs an FFmpeg with Snappy to encode. |
| **ProRes**, **DNxHR**, **MJPEG** | Also every frame stands alone. Big files, very reliable. |
| **H.264 / HEVC** (normal .mp4) | Works. Best when the loop is short enough to fit in memory (below). Re-encode with `-g 15` if jumps look glitchy. |

Convert a clip with [FFmpeg](https://ffmpeg.org) (free; run in a terminal):

```
ffmpeg -i input.mp4 -c:v hap -format hap -an output.mov
ffmpeg -i input.mp4 -c:v prores_ks -profile:v 1 -an output.mov
ffmpeg -i input.mp4 -c:v h264 -g 15 -crf 18 -an output.mp4
```

(`-an` drops audio; clips are silent here.)

## Memory

If the whole loop fits the **Frame cache limit** (1024 MB per clip, 4 GB for all clips) it is decoded once into memory
and plays perfectly. Longer loops stream from disk. A rough guide: 10 seconds of 1080p30 H.264 is about 0.9 GB decoded.
Shorter loops and fewer clips on screen are kinder to the computer. The clip's properties say whether it is cached or
streaming. Clips you are not showing release their memory.

## Problems

[Troubleshooting: clips](troubleshooting.md#clips-stutter-or-are-not-on-the-beat).
