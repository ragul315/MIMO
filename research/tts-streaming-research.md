# Speech latency: Gemini TTS research

Date of tests: 2026-12-06. Test sentence: "Good morning! It is a lovely day, shall we start?"
Voice: Kore. Key: the Google key in `trial/.env` (GOOGLE_TTS_API_KEY), which the Gemini API accepted.

## Problem

Replies showed on the screen quickly, but the speech came several seconds later. In the pipeline
(speech-to-text -> Groq reply -> Gemini speech), the Gemini step waits for the whole clip, so the
device plays nothing until the full audio has been generated and downloaded.

## Measurements

| Model | Call | First sound | Full audio | Audio parts |
|---|---|---|---|---|
| `gemini-2.5-flash-preview-tts` (old) | `generateContent` | 4.25 s | 4.25 s | 1 |
| `gemini-3.1-flash-tts-preview` | `streamGenerateContent?alt=sse` | 1.2-1.6 s | 2.4-2.8 s | 34-110 events |
| `gemini-3.1-flash-tts-preview` | `generateContent` | not measured | 3.85 s | 1 |

Timings vary between runs; the first-sound figure is the one that matters for latency.

## Audio format (3.1 model)

The streamed parts report `audio/l16; rate=24000; channels=1`: 16-bit little-endian PCM, 24 kHz,
mono. This matches the existing playback path (TTS_RATE = 24000), so no resampling is needed.

## What was decided

- Use `gemini-3.1-flash-tts-preview` with the streaming endpoint.
- Play each audio part as it arrives, instead of waiting for the full reply.
- Keep the old one-shot call as a fallback when streaming fails.

## Caveats

- The 3.1 model is a preview. Its behaviour may change; check the
  [model docs](https://ai.google.dev/gemini-api/docs/speech-generation) before relying on it.
- The test used one short sentence. Longer replies need re-measuring.
- The Cloud Text-to-Speech page says Gemini-TTS does not support streaming. That is a different
  product from the Gemini API, and the measurements above use the Gemini API.
- Each streamed part is base64 on its own, and an odd number of bytes can fall at a part boundary.
  The decoder must keep the leftover byte.

## Sources

- [Speech generation guide](https://ai.google.dev/gemini-api/docs/speech-generation?authuser=0)
- [Gemini 2.5 Flash preview TTS model page](https://ai.google.dev/gemini-api/docs/models/gemini-2.5-flash-preview-tts)
- [Forum thread on Gemini TTS streaming](https://discuss.ai.google.dev/t/gemini-2-5-flash-tts-streaming/88608)
- [Cloud Text-to-Speech Gemini-TTS page](https://docs.cloud.google.com/text-to-speech/docs/gemini-tts)
- [Firebase AI Logic: generate speech](https://firebase.google.com/docs/ai-logic/generate-speech?api=dev)
