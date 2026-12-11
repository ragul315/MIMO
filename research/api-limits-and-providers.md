# API rate limits and speech providers (research, 2026-12)

Context: MIMO uses Groq (speech-to-text and the reply) and Gemini (speech output). The Gemini speech
quota ran out during testing. This note records what we found about limits, languages and
alternatives. Numbers marked **(third-party)** come from blogs or aggregators and are not confirmed
against the provider's own pages. Check the live pages before relying on them.

## 1. Gemini speech models (in use, blocked by quota)

| Model | Free-tier limit seen | Source |
|---|---|---|
| `gemini-3.1-flash-tts-preview` | 10 requests per day (`GenerateRequestsPerDayPerProjectPerModel-FreeTier`), retry after about 48,061 s (13.3 h) | Live error from our key |
| `gemini-2.5-flash-preview-tts` | Forum reports about 10 requests per day after a cut on 3 Nov, not confirmed by Google | [Forum thread](https://discuss.ai.google.dev/t/ai-studio-generate-speech-gemini-tts-11-3/198051.md) |

- Free-tier daily quotas reset at midnight Pacific time.
- Live numbers: [Gemini rate limits](https://ai.google.dev/gemini-api/docs/rate-limits) and
  [AI Studio rate limit page](https://aistudio.google.com/rate-limit).
- Billing: a UPI payment route exists for INR accounts, but it needs an upfront prepayment. A
  forum user reported a "free tier not available in your country" error from a Mumbai backend.
  Source: [Gemini billing](https://ai.google.dev/gemini-api/docs/billing).

## 2. Groq (speech-to-text and the reply, in use)

| Model | Free plan (per Groq's table, via mirror) |
|---|---|
| `whisper-large-v3-turbo` (speech-to-text) | 20 requests per minute, 2,000 per day, 7.2K audio-seconds per hour, 28.8K per day |
| `openai/gpt-oss-20b` (the reply) | 30 requests per minute, 1,000 per day, 8,000 tokens per minute, 200,000 tokens per day |

- One third-party blog lists much higher daily limits for gpt-oss-20b. Treat it as unreliable.
- The 8,000 tokens-per-minute limit is the tightest: long replies or fast back-and-forth could hit it.
- Official: [Groq rate limits](https://console.groq.com/docs/rate-limits). Account limits:
  console.groq.com/settings/limits.

## 3. Groq text-to-speech (checked, not suitable)

- Current TTS is **Orpheus** (PlayAI has been retired). Models: `canopylabs/orpheus-v1-english`
  and `canopylabs/orpheus-arabic-saudi`.
- Languages: English and Saudi Arabic only. No Tamil, Telugu or Malayalam found.
- Limits **(third-party)** for the English model: 10 requests per minute, 100 per day, 1,200
  tokens per minute, 3,600 tokens per day. Too small for the device.
- Sources: [Orpheus announcement](https://groq.com/blog/canopy-labs-orpheus-tts-is-live-on-groqcloud),
  [Orpheus docs](https://console.groq.com/docs/text-to-speech/orpheus).

## 4. Other free-tier speech providers (checked, unverified details)

| Provider | Free allowance | Tamil / Telugu / Malayalam | Notes |
|---|---|---|---|
| **Azure AI Speech** (F0) | 500K neural characters per month | Yes: ta-IN (Pallavi), te-IN (Shruti), ml-IN (Midhun, Sobhana) | Throttled, not billed, when the limit is reached. Free-tier output may not be licensed for commercial use. [Pricing](https://azure.microsoft.com/en-in/pricing/details/speech) |
| **Sarvam AI (Bulbul)** | About ₹1,000 one-time credits (one source says ₹100) | Tamil and Telugu confirmed; Malayalam not confirmed | See section 5. |
| **ElevenLabs** | 10,000 credits per month (about 10K characters) | Claimed by a secondary blog only | No commercial rights on the free tier. [Pricing](https://elevenlabs.io/pricing/api) |
| **Google Cloud TTS** | 4M characters per month on Standard voices **(third-party reading)** | Not confirmed | Needs billing enabled. Our earlier attempt with an API key failed (401, "API keys are not supported"), so it may need a service account. [Pricing](https://cloud.google.com/text-to-speech/pricing) |

Azure is the first candidate because it has the largest free allowance and covers all three
languages. Sarvam is the second, as it is an Indian company focused on these languages.

## 5. Sarvam AI

### TTS: Bulbul
- Models: Bulbul v3 (widely documented) and Bulbul v4 Flash (newer, recommended for new work, more
  voices, lower price). Speaker names differ between versions.
- Languages: 10 Indian languages plus English. Tamil and Telugu confirmed. Malayalam not confirmed
  on the pages read.
- Price: Bulbul v3 is ₹30 per 10,000 characters (rounded up per request). Bulbul v2 is ₹15 per
  10,000 (one source). Bulbul v4 Flash price not found.
- Output: streaming at 24 kHz (matches our device's TTS rate).
- Limits: REST up to 2,500 characters per request; HTTP streaming up to 3,500; WebSocket up to
  2,500 per message, under 500 recommended for lowest latency. Sample rates of 32, 44.1 and 48 kHz
  are REST-only; streaming is capped at 24 kHz.
- Speed: vendor claim of under 250 ms to first audio over WebSocket. Not independently tested.
- Speakers: sources disagree (30+ or 37 named speakers in v3).
- Sources: [Bulbul model page](https://docs.sarvam.ai/api/getting-started/models/bulbul),
  [Bulbul v4 Flash](https://www.sarvam.ai/blogs/bulbul-v4-flash/).

### STT: Saaras
- Versions: Saaras v3 and v4 both appear; the docs disagree on which is recommended. AWS Marketplace
  lists Saaras v3.1 (separate pricing, different route).
- Languages: 22 Indian languages plus English, including mixed-language (code-switched) speech and
  8 kHz telephone audio. Tamil, Hindi, Bengali and Nepali have dedicated pages.
- Price: ₹30 per hour of audio, charged per second, rounded up per request. Diarization (speaker
  separation) ₹45 per hour (beta). Speech to Text + Translate ₹30 per hour.
- For MIMO: a 5-second command costs about ₹0.04.
- Sources: [Sarvam pricing](https://docs.sarvam.ai/api/getting-started/pricing),
  [Saaras Tamil page](https://www.sarvam.ai/apis/speech-to-text/tamil).

### LLM: Sarvam-30B and Sarvam-105B
- Sarvam-M is deprecated; requests with `model="sarvam-m"` will fail. Use 30B or 105B.
- Price (30B): ₹2.5 input, ₹1.5 cached input, ₹10 output per million tokens.
- Price (105B): conflicting. Main pricing page: ₹4 input, ₹2.5 cached, ₹16 output. Token-factory
  page: ₹15 input, ₹5 cached, ₹60 output. An API reference lists ₹10 / ₹0.25 / ₹25 as introductory
  pricing for some 105B variants, which may run through 2026. Check the live page.
- Languages: one summary says 22 Indian languages for 105B. Not confirmed on an official page.
- Several third-party sites quote USD prices that don't match the rupee rates. Ignore them.
- Sources: [Sarvam token pricing](https://www.sarvam.ai/token-factory/pricing),
  [Sarvam models](https://docs.sarvam.ai/api/getting-started/models).

### Free credits and plans
- Sarvam's pricing page says every plan starts with ₹1,000 in free credits. The docs elsewhere say
  ₹100 for new users. Not confirmed on the dashboard.
- Credits do not expire (per docs). Commercial use of generated audio consumes credits on the
  managed platform.

### Rough cost per spoken reply (for planning)
- Speech output (about 120 characters at ₹30 per 10,000): about ₹0.36. This dominates the cost.
- Speech-to-text (5 seconds): about ₹0.04.
- Reply (about 700 tokens in, 60 out): well under ₹0.01.
- So about ₹0.4 per turn. ₹1,000 covers roughly 2,500 turns; ₹100 covers about 250.

## 6. Open questions
- Malayalam support in Bulbul and Saaras: confirm on Sarvam's language list.
- Azure free tier: confirm the 500K limit and whether it applies to the Indic voices.
- Google Cloud TTS: check whether the existing key or a service account can call it, and which
  voice families include ta-IN, te-IN and ml-IN.
- Gemini quota: resets daily, so the next working session needs the samples generated then.

## 7. Related notes
- Gemini speech streaming and model comparison: `research/tts-streaming-research.md`
- Project plan and requirements: `research/mimo-plan.md`, `research/mimo-requirements.md`
