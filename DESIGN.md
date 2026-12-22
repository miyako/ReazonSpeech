# **ReazonSpeech — Developer Implementation Specification**

Version 1.0 · 21 December 2026 · Implementation specification

Approved architecture: C++17 + sherpa-onnx

**Project:** ReazonSpeech.4dbase\
**Repository:** `miyako/ReazonSpeech`\
**4D namespace:** `ReazonSpeech`\
**Public class:** `cs.ReazonSpeech.Transcriber`\
**Executable:** `reazonspeech-cli`\
**Inference engine:** sherpa-onnx\
**Model architecture:** Zipformer Transducer\
**Model format:** ONNX\
**IPC:** Versioned NDJSON\
**Process management:** `4D.SystemWorker`\
**Platforms:** macOS Universal (arm64 + x86_64), Windows x64\
**Implementation language:** C++17\
**Build system:** CMake

# **Part I — Product definition**

## **1. Purpose**

Develop a native 4D component providing access to the ReazonSpeech automatic speech recognition model family.

The component must provide:

1. Offline transcription of audio files.
2. Continuous microphone transcription.
3. Japanese speech recognition.
4. Japanese-English bilingual speech recognition.
5. Model management and validation.
6. Machine-readable transcription events.
7. A consistent 4D API shared with the other transcription components.

The component must be independently usable through its CLI. The 4D component is a thin integration layer and must not implement speech recognition itself.

The implementation must not require:

- Python.
- PyTorch.
- NVIDIA NeMo.
- ESPnet.
- A Python virtual environment.
- A separately installed ONNX Runtime.
- A separately installed sherpa-onnx.
- A locally running HTTP server.
- TCP sockets.
- External model conversion tools at runtime.

Model weights are distributed separately from the component.

## **2. Architectural decisions**

| Decision             | Required implementation      |
| -------------------- | ---------------------------- |
| Primary model family | ReazonSpeech K2              |
| Primary model        | K2 v2 Japanese               |
| Secondary model      | K2 v2 Japanese-English       |
| Experimental model   | K2 Japanese-English MLS      |
| Inference            | sherpa-onnx                  |
| Inference API        | C++ API                      |
| Model format         | ONNX                         |
| Runtime              | ONNX Runtime                 |
| Audio processing     | Native C++                   |
| Audio capture        | miniaudio                    |
| Audio file decoding  | Native WAV decoder initially |
| VAD                  | sherpa-onnx Silero VAD       |
| Serialization        | nlohmann/json                |
| CLI parsing          | CLI11                        |
| Build                | CMake                        |
| Language standard    | C++17                        |
| IPC                  | NDJSON                       |
| 4D integration       | SystemWorker                 |

### **2.1 Important model distinction**

ReazonSpeech offers several different model families.

The first release must concentrate on the K2 models.

The upstream repository describes:

| Family | Architecture         | Parameters | Runtime      |
| ------ | -------------------- | ---------- | ------------ |
| K2     | Zipformer Transducer | 159M       | sherpa-onnx  |
| NeMo   | FastConformer-RNNT   | 619M       | NVIDIA NeMo  |
| ESPnet | Conformer-Transducer | 120M       | ESPnet       |
| AVSR   | Audio-visual models  | Varies     | Transformers |

K2 is the appropriate choice because it already has a sherpa-onnx inference implementation. There is no reason to introduce a separate model runtime for the first component release.

The upstream K2 implementation supports three language configurations:

- `ja`
- `ja-en`
- `ja-en-mls-5k`

The bilingual model is particularly interesting because of its Japanese-English language identification capability.

Sources:

- [ReazonSpeech repository](https://github.com/reazon-research/ReazonSpeech?utm_source=chatgpt.com)
- [K2 ASR package](https://github.com/reazon-research/ReazonSpeech/tree/master/pkg/k2-asr?utm_source=chatgpt.com)
- [ReazonSpeech K2 v2 on Hugging Face](https://huggingface.co/reazon-research/reazonspeech-k2-v2?utm_source=chatgpt.com)

## **3. Non-goals for v1**

The following are explicitly excluded:

- NeMo model support.
- ESPnet model support.
- AVSR support.
- Video input.
- Speaker diarization.
- Speaker identification.
- Translation.
- Text-to-speech.
- Forced alignment.
- Training and fine-tuning.
- Native token-by-token streaming.
- GPU acceleration.
- Cloud inference.
- Network-based transcription.
- User-supplied model conversion.

The architecture should permit future engine adapters without changing the public 4D interface.

## **4. Most important implementation constraint: offline versus streaming**

The ReazonSpeech K2 v2 models must be treated as offline Zipformer Transducer models.

The existence of a streaming Zipformer implementation in sherpa-onnx does not establish that the ReazonSpeech checkpoints are compatible with that streaming architecture.

The first release must therefore use:

V1 inference strategy

**Offline inference with VAD-based utterance segmentation.**

For microphone transcription:

1. Capture microphone audio continuously.
2. Normalize it to 16 kHz mono float32.
3. Detect speech activity.
4. Maintain an utterance buffer.
5. Detect the end of the utterance.
6. Submit the complete utterance to the offline recognizer.
7. Emit a final transcription event.
8. Continue capturing.

Optional partial hypotheses may be generated by periodically decoding the currently open utterance.

These must be identified as provisional. They are not native streaming output.

The CLI must never advertise `native-stream` for the initial models.

This distinction is a product requirement, not merely an implementation detail.

# **Part II — Model specification**

## **5. Model registry**

The component must support multiple models through a registry.

Model identification must be independent of filesystem layout.

Canonical identifiers:

```
reazonspeech-k2-v2-ja
reazonspeech-k2-v2-ja-en
reazonspeech-k2-v2-ja-en-mls-5k
```

These are component-level identifiers. They must not be confused with Hugging Face repository IDs.

### **5.1 Compatibility matrix**

| Model ID                          | Architecture         | Languages         | Engine      | V1 status    |
| --------------------------------- | -------------------- | ----------------- | ----------- | ------------ |
| `reazonspeech-k2-v2-ja`           | Zipformer Transducer | Japanese          | sherpa-onnx | Supported    |
| `reazonspeech-k2-v2-ja-en`        | Zipformer Transducer | Japanese, English | sherpa-onnx | Conditional  |
| `reazonspeech-k2-v2-ja-en-mls-5k` | Zipformer Transducer | Japanese, English | sherpa-onnx | Experimental |

The Japanese model is the release baseline.

The bilingual and MLS variants must not be marked supported until their exact ONNX artifacts have passed the compatibility tests in section 34.

### **5.2 Model sources**

Primary repository:

`reazon-research/reazonspeech-k2-v2`

Model acquisition must use the official repository and its documented artifacts.

The component must not assume that every variant has identical filenames or model configuration.

### **5.3 sherpa-onnx reference artifact**

There is an official sherpa-onnx package:

`sherpa-onnx-zipformer-ja-reazonspeech-2024-08-01`

It is based on ReazonSpeech and is Japanese-only.

Its documented file layout includes:

```
sherpa-onnx-zipformer-ja-reazonspeech-2024-08-01/
    encoder-epoch-99-avg-1.int8.onnx
    decoder-epoch-99-avg-1.onnx
    joiner-epoch-99-avg-1.int8.onnx
    tokens.txt
```

This package should be the first artifact used to validate the C++ inference implementation.

The model documentation describes it as trained on 35,000 hours of data.

Reference:

[Official sherpa-onnx Zipformer Transducer model documentation](https://k2-fsa.github.io/sherpa/onnx/pretrained_models/offline-transducer/zipformer-transducer-models.html?utm_source=chatgpt.com)

Important: this artifact and the upstream K2 v2 repository must remain separate registry entries if their actual files, revisions, quantization or configurations differ.

Do not assume they are interchangeable merely because they share the ReazonSpeech model lineage.

## **6. Model directory structure**

The component must not impose a particular upstream repository layout.

Instead, it should normalize downloaded or manually installed artifacts into a component-controlled directory.

Recommended layout:

```
ReazonSpeech.4dbase/
    Resources/
        models/
            registry.json

            reazonspeech-k2-v2-ja/
                manifest.json
                encoder.onnx
                decoder.onnx
                joiner.onnx
                tokens.txt

            reazonspeech-k2-v2-ja-en/
                manifest.json
                encoder.onnx
                decoder.onnx
                joiner.onnx
                tokens.txt

            vad/
                silero_vad.onnx
                manifest.json
```

The normalized filenames are component conventions. They are not assertions about the upstream artifact names.

The installation process may rename files after verifying their SHA-256 hashes.

Model files must never be modified after installation.

## **7. Model manifest schema**

Each model directory must contain a `manifest.json`.

Example:

```
{
  "schema_version": 1,
  "id": "reazonspeech-k2-v2-ja",
  "name": "ReazonSpeech K2 v2 Japanese",
  "family": "reazonspeech-k2",
  "architecture": "zipformer-transducer",
  "engine": "sherpa-onnx",
  "engine_api": "offline-transducer",
  "source": {
    "type": "huggingface",
    "repository": "reazon-research/reazonspeech-k2-v2",
    "revision": "PINNED_COMMIT_OR_REVISION",
    "license": "Apache-2.0"
  },
  "language": {
    "supported": ["ja"],
    "default": "ja",
    "automatic_detection": false
  },
  "audio": {
    "sample_rate": 16000,
    "channels": 1,
    "sample_type": "float32",
    "feature_dimension": 80
  },
  "recognizer": {
    "model_type": "transducer",
    "decoding_method": "greedy_search",
    "timestamps": false
  },
  "files": {
    "encoder": {
      "path": "encoder.onnx",
      "sha256": "REQUIRED_HASH"
    },
    "decoder": {
      "path": "decoder.onnx",
      "sha256": "REQUIRED_HASH"
    },
    "joiner": {
      "path": "joiner.onnx",
      "sha256": "REQUIRED_HASH"
    },
    "tokens": {
      "path": "tokens.txt",
      "sha256": "REQUIRED_HASH"
    }
  },
  "capabilities": {
    "offline": true,
    "native_streaming": false,
    "vad": true,
    "partial_hypotheses": true,
    "word_timestamps": false,
    "speaker_diarization": false
  },
  "status": "supported"
}
```

The placeholder values must be replaced during model packaging.

A manifest containing placeholder hashes must fail production validation.

### **7.1 Manifest requirements**

Required properties:

- Schema version.
- Unique model ID.
- Architecture.
- Engine identifier.
- Source repository.
- Immutable source revision.
- License.
- Language capabilities.
- Audio input requirements.
- Model filenames.
- SHA-256 hashes.
- Quantization metadata.
- Engine compatibility.
- Supported capabilities.

### **7.2 Manifest validation**

The validator must check:

1. JSON syntax.
2. Schema version.
3. Required properties.
4. Model ID.
5. Architecture.
6. All required files.
7. File sizes greater than zero.
8. SHA-256 hashes.
9. ONNX model readability.
10. Tokens file readability.
11. Model compatibility with the selected sherpa-onnx version.

A valid manifest alone does not prove that a model can be loaded.

The `check` command must actually instantiate the recognizer.

## **8. Model capability representation**

The engine adapter must expose capabilities dynamically.

```
struct ModelCapabilities {
    bool offline;
    bool native_streaming;
    bool vad;
    bool partial_hypotheses;
    bool sentence_timestamps;
    bool word_timestamps;
    bool speaker_diarization;

    std::vector<std::string> languages;
};
```

For the initial Japanese model:

```
offline                 true
native_streaming        false
vad                     true
partial_hypotheses      true
sentence_timestamps     false
word_timestamps         false
speaker_diarization     false
languages               ["ja"]
```

The `partial_hypotheses` flag indicates that the component can periodically re-decode an unfinished utterance. It does not indicate that the model itself is streaming.

For the bilingual model, `languages` must contain both `ja` and `en`. Automatic language selection must only be enabled after validation of the exact model.

# **Part III — Native architecture**

## **9. Process architecture**

```
4D Application
    |
    +-- cs.ReazonSpeech.Transcriber
            |
            +-- Session Manager
                    |
                    +-- 4D.SystemWorker
                            |
                            +-- reazonspeech-cli
                                    |
                                    +-- Configuration
                                    |
                                    +-- Model Registry
                                    |
                                    +-- sherpa-onnx Engine
                                    |       |
                                    |       +-- Offline Recognizer
                                    |       +-- ONNX Runtime
                                    |
                                    +-- Audio Subsystem
                                    |       |
                                    |       +-- miniaudio
                                    |       +-- WAV decoder
                                    |       +-- Resampler
                                    |       +-- Channel Mixer
                                    |
                                    +-- VAD Subsystem
                                    |       |
                                    |       +-- Silero VAD
                                    |
                                    +-- Utterance Manager
                                    |
                                    +-- Inference Worker
                                    |
                                    +-- Transcript Aggregator
                                    |
                                    +-- NDJSON Protocol
```

### **9.1 Mandatory rules**

- One CLI process per active session.
- One loaded model per CLI process.
- One SystemWorker per session.
- One active session per Transcriber instance.
- Multiple Transcriber instances may run independently.
- No TCP.
- No HTTP.
- No polling transcript files.
- No shell wrappers.
- No PATH-based executable lookup.
- No model reload for each utterance.
- No audio inference inside the audio capture callback.
- No diagnostics on stdout.
- No unbounded audio queues.

### **9.2 Thread architecture**

Use separate execution responsibilities.

| Thread           | Responsibility                         |
| ---------------- | -------------------------------------- |
| Main             | CLI lifecycle and session coordination |
| Audio callback   | Receive microphone samples             |
| Audio processing | Resampling and channel mixing          |
| VAD              | Speech activity processing             |
| Inference        | sherpa-onnx decoding                   |
| Protocol         | Serialize and write events             |

The capture callback must perform minimal work.

It must copy audio into a bounded, preallocated ring buffer and return.

It must not:

- Allocate large objects.
- Load models.
- Run ONNX inference.
- Write JSON.
- Perform filesystem access.
- Block waiting for inference.

### **9.3 Queue overflow**

Audio loss must never be silent.

If the audio processing queue becomes full:

1. Record the dropped sample count.
2. Emit a warning.
3. Mark the affected utterance as incomplete.
4. Do not produce a normal final transcript for corrupted audio.
5. Recover according to the configured overflow policy.

The default overflow policy is `error`.

## **10. Audio subsystem**

### **10.1 Canonical audio format**

All audio supplied to sherpa-onnx must be normalized to:

| Property    | Value                    |
| ----------- | ------------------------ |
| Sample rate | 16,000 Hz                |
| Channels    | 1                        |
| Sample type | float32                  |
| Range       | -1.0 to +1.0             |
| Byte order  | Native float32 in memory |

### **10.2 Microphone capture**

Use miniaudio.

Reasons:

- Single-header integration.
- Native C API.
- Cross-platform support.
- No external audio service.
- Suitable for statically linked deployment.

The audio device's native format may differ from the inference format.

The component must normalize it internally.

### **10.3 Audio file support**

V1 must support:

- WAV PCM 16-bit.
- WAV PCM 24-bit.
- WAV PCM 32-bit.
- WAV IEEE float32.
- Mono and multichannel WAV.
- Common sample rates from 8 kHz through 192 kHz.

Multichannel audio must be mixed to mono using an explicit, documented downmix policy.

Do not simply select channel zero without documenting that choice.

Additional formats such as MP3, AAC and FLAC are optional future extensions.

### **10.4 Resampling**

Use a proper band-limited resampler.

Do not use sample skipping or naive linear interpolation as the production resampling algorithm.

The resampler must:

- Preserve duration.
- Avoid aliasing.
- Handle arbitrary supported input sample rates.
- Handle arbitrary input buffer sizes.
- Maintain state across consecutive audio blocks.
- Flush correctly at end of stream.

### **10.5 Audio clock**

All timestamps must derive from the audio sample clock, not wall-clock time.

At 16 kHz:

\\[ t\_{\mathrm{ms}} = \frac{\text{sample index}}{16} \\]

All event timestamps must be relative to the beginning of the audio session.

# **Part IV — Inference implementation**

## **11. sherpa-onnx integration**

Use the official sherpa-onnx C++ API.

Do not execute the upstream `sherpa-onnx-offline` binary as a subprocess.

The component must link the library directly.

Reference:

- [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx?utm_source=chatgpt.com)
- [Offline ASR C API documentation](https://k2-fsa.github.io/sherpa/onnx/c-api/html/offline_asr.html?utm_source=chatgpt.com)
- [C++ API examples](https://github.com/k2-fsa/sherpa-onnx/tree/master/cxx-api-examples?utm_source=chatgpt.com)

### **11.1 Recognizer configuration**

The ReazonSpeech K2 adapter must configure:

```
OfflineRecognizerConfig

    feature configuration:
        sample_rate = 16000
        feature_dim = 80

    model configuration:
        transducer.encoder
        transducer.decoder
        transducer.joiner
        tokens
        provider = cpu
        num_threads = configured value

    decoding:
        greedy_search
```

The actual API structures and property names must be taken from the pinned sherpa-onnx checkout.

Do not copy configuration examples from a different sherpa-onnx release without compiling against the pinned version.

### **11.2 Inference lifecycle**

```
Create recognizer
    |
    +-- Validate configuration
    |
    +-- Load ONNX models
    |
    +-- Create offline stream
    |
    +-- Accept audio waveform
    |
    +-- Decode offline stream
    |
    +-- Retrieve result
    |
    +-- Copy result into application-owned structure
    |
    +-- Destroy offline stream
    |
    +-- Reuse recognizer
```

The recognizer remains alive for the entire CLI session.

Only the per-utterance stream and result objects are created and destroyed repeatedly.

### **11.3 Decoding**

V1 uses `greedy_search` as the default.

The adapter must expose the decoding method internally so future versions can enable other methods where supported.

Do not expose arbitrary sherpa-onnx decoder settings as public CLI arguments until they have been validated for ReazonSpeech.

### **11.4 Thread count**

Default:

```
--threads 0
```

Meaning: automatic selection.

The implementation should calculate a conservative default based on the available logical processors.

It must avoid consuming every available core by default.

The resolved thread count must appear in the `ready` event.

### **11.5 Model memory**

The model is loaded once.

Memory usage must be measured and reported.

The component must not attempt to load multiple model variants into the same CLI process in v1.

To change models, stop the current process and create a new session.

## **12. VAD subsystem**

Use Silero VAD through sherpa-onnx.

The VAD model is an independent model asset.

It must have its own manifest and checksum.

### **12.1 Default configuration**

| Setting         | Default     |
| --------------- | ----------- |
| Threshold       | 0.5         |
| Minimum silence | 0.6 seconds |
| Minimum speech  | 0.2 seconds |
| Maximum speech  | 20 seconds  |
| Pre-roll        | 0.3 seconds |
| Post-roll       | 0.1 seconds |

These are component defaults and must be configurable.

### **12.2 Segmentation lifecycle**

```
Audio arrives
    |
    +-- VAD detects speech
    |       |
    |       +-- Create utterance
    |       +-- Include pre-roll
    |
    +-- Speech continues
    |       |
    |       +-- Append samples
    |       +-- Optionally decode partial
    |
    +-- Silence detected
            |
            +-- Apply hangover
            +-- Close utterance
            +-- Submit to inference
            +-- Emit final
```

### **12.3 Maximum utterance length**

If the maximum utterance length is reached:

- Close the current utterance.
- Submit it for inference.
- Start a new utterance.
- Preserve timing continuity.
- Emit a warning indicating forced segmentation.

The implementation must avoid cutting speech at arbitrary points where practical.

### **12.4 Partial hypotheses**

Partial transcription is optional.

Default:

```
--partial-interval-ms 0
```

Zero disables partial inference.

If enabled:

1. Decode the buffered utterance at the configured interval.
2. Compare with the previous hypothesis.
3. Emit a new partial event.
4. Reuse the same utterance ID.
5. Emit a final event when the utterance closes.

Partial inference must not block audio capture.

If partial inference cannot keep up with incoming audio, it must be skipped or throttled, with a warning when appropriate.

The final transcription always takes priority.

# **Part V — CLI specification**

## **13. Executable**

Names:

```
macOS:
    reazonspeech-cli

Windows:
    reazonspeech-cli.exe
```

The CLI is a standalone product and must function without 4D.

It must provide complete help, version, model validation and transcription functionality.

## **14. Command hierarchy**

Required commands:

```
reazonspeech-cli --help
reazonspeech-cli --version

reazonspeech-cli devices
reazonspeech-cli permission
reazonspeech-cli permission --request

reazonspeech-cli backends

reazonspeech-cli models list
reazonspeech-cli models info --model PATH
reazonspeech-cli models validate --model PATH
reazonspeech-cli models download --id MODEL_ID
reazonspeech-cli models remove --id MODEL_ID

reazonspeech-cli check --model PATH

reazonspeech-cli transcribe \
    --model PATH \
    --input AUDIO.wav

reazonspeech-cli serve \
    --model PATH

reazonspeech-cli doctor
```

### **14.1 Command responsibilities**

| Command                | Responsibility                           |
| ---------------------- | ---------------------------------------- |
| `--help`               | Display help                             |
| `--version`            | Display build and runtime versions       |
| `devices`              | Enumerate audio input devices            |
| `permission`           | Check microphone permission              |
| `permission --request` | Trigger microphone permission request    |
| `backends`             | Enumerate supported inference backends   |
| `models list`          | List registered and installed models     |
| `models info`          | Display model metadata                   |
| `models validate`      | Validate model files and hashes          |
| `models download`      | Download and install a model             |
| `models remove`        | Remove an installed model                |
| `check`                | Validate model and runtime compatibility |
| `transcribe`           | One-shot transcription                   |
| `serve`                | Persistent microphone transcription      |
| `doctor`               | Diagnose installation                    |

The first usable release must not depend on model downloading. Models must also be installable manually.

### **14.2 Global options**

| Argument        | Type | Default |
| --------------- | ---- | ------- |
| `--version`     | Flag | false   |
| `--help`        | Flag | false   |
| `--log-level`   | Enum | `warn`  |
| `--json-errors` | Flag | false   |
| `--no-color`    | Flag | false   |

Allowed log levels:

```
trace
debug
info
warn
error
off
```

Global diagnostic options must never cause ordinary logs to appear on stdout.

## **15. Exact CLI argument contracts**

### **15.1 Model options**

| Argument       | Type           | Default          |
| -------------- | -------------- | ---------------- |
| `--model`      | Directory path | Required         |
| `--model-id`   | String         | None             |
| `--model-type` | Enum           | `auto`           |
| `--cache-dir`  | Directory path | Platform default |
| `--offline`    | Flag           | false            |

`--model` accepts a model directory containing `manifest.json`.

`--model-id` resolves a registered model from the configured model registry.

Exactly one must be provided.

`--model-type`:

```
auto
zipformer-transducer
```

The CLI must reject a mismatch between the model manifest and the requested model type.

### **15.2 Audio options**

| Argument        | Type    | Default                 |
| --------------- | ------- | ----------------------- |
| `--source`      | Enum    | `mic`                   |
| `--input`       | Path    | Required for transcribe |
| `--wav`         | Path    | Alias for `--input`     |
| `--device`      | String  | `default`               |
| `--sample-rate` | Integer | Auto                    |
| `--channels`    | Integer | Auto                    |

`--wav` is retained as an alias for compatibility with Transcribepsy2.

If both `--wav` and `--input` are specified, reject the invocation.

Supported sources:

```
mic
```

V1 `serve` accepts microphone input only.

File input is handled through `transcribe`.

Raw PCM stdin is deliberately excluded from the initial release because multiplexing binary audio and JSON control commands over the same stream creates unnecessary protocol complexity.

A future release may introduce a separately framed audio channel.

### **15.3 Language options**

| Argument     | Type | Default |
| ------------ | ---- | ------- |
| `--language` | Enum | `auto`  |

Allowed:

```
auto
ja
en
ja-en
```

Rules:

- Japanese-only model: `ja` or `auto`, with `auto` resolving to Japanese.
- Bilingual model: `ja`, `en`, `ja-en` or `auto` only as supported by the validated model.
- MLS bilingual model: same rules, subject to its tested capabilities.

The language option must not silently change the model.

An unsupported language must result in exit code 3.

### **15.4 Inference options**

| Argument            | Type    | Default         |
| ------------------- | ------- | --------------- |
| `--backend`         | Enum    | `auto`          |
| `--threads`         | Integer | `0`             |
| `--strategy`        | Enum    | `auto`          |
| `--decoding-method` | Enum    | `greedy_search` |

Allowed backend:

```
auto
cpu
```

Allowed strategy:

```
auto
vad-utterance
offline-chunked
```

`native-stream` must be rejected in v1.

`auto` resolves to `vad-utterance` for microphone sessions and `offline-chunked` for file processing.

`offline-chunked` must be treated as independent complete-utterance or segment inference, not as native model streaming.

### **15.5 VAD options**

| Argument                | Type    | Default |
| ----------------------- | ------- | ------- |
| `--vad`                 | Enum    | `auto`  |
| `--vad-threshold`       | Float   | 0.5     |
| `--vad-hangover-ms`     | Integer | 600     |
| `--pre-roll-ms`         | Integer | 300     |
| `--post-roll-ms`        | Integer | 100     |
| `--min-utterance-ms`    | Integer | 200     |
| `--max-utterance-ms`    | Integer | 20000   |
| `--partial-interval-ms` | Integer | 0       |
| `--max-queue-ms`        | Integer | 5000    |
| `--overflow-policy`     | Enum    | `error` |

Allowed VAD:

```
auto
silero
none
```

Allowed overflow policies:

```
error
```

Only `error` is supported in v1.

### **15.6 Timestamp options**

| Argument       | Type | Default |
| -------------- | ---- | ------- |
| `--timestamps` | Enum | `segments` |

Allowed:

```
none
segments
```

`segments` uses VAD boundaries or file segment boundaries.

It must not be represented as precise word alignment.

The following is explicitly unsupported in v1:

```
--timestamps words
```

This must produce an invalid-configuration error.

### **15.7 Output options**

| Argument      | Type | Default |
| ------------- | ---- | ------- |
| `--format`    | Enum | `json`  |
| `--output`    | Path | stdout  |
| `--overwrite` | Flag | false   |

Allowed formats:

```
text
json
jsonl
srt
vtt
```

The output file must be written atomically where practical.

Existing files must not be overwritten without `--overwrite`.

### **15.8 Statistics options**

| Argument              | Type    | Default |
| --------------------- | ------- | ------- |
| `--stats-interval-ms` | Integer | 0       |
| `--verbose`           | Flag    | false   |

Zero disables periodic statistics.

Statistics are emitted through NDJSON in serve mode.

### **15.9 Validation ranges**

| Parameter           | Minimum | Maximum   |
| ------------------- | ------- | --------- |
| Threads             | 0       | 256       |
| VAD threshold       | 0.0     | 1.0       |
| Hangover            | 0       | 10000 ms  |
| Pre-roll            | 0       | 5000 ms   |
| Post-roll           | 0       | 5000 ms   |
| Minimum utterance   | 50      | 10000 ms  |
| Maximum utterance   | 1000    | 120000 ms |
| Partial interval    | 0       | 10000 ms  |
| Maximum queue       | 500     | 60000 ms  |
| Statistics interval | 0       | 60000 ms  |

The CLI must reject invalid ranges before opening audio devices or loading the model.

## **16. CLI usage examples**

### **16.1 Offline transcription**

```
reazonspeech-cli transcribe \
    --model ./Models/reazonspeech-k2-v2-ja \
    --input meeting.wav \
    --language ja \
    --backend cpu \
    --threads 4 \
    --timestamps segments \
    --format json \
    --output meeting.json
```

### **16.2 Japanese-English transcription**

```
reazonspeech-cli transcribe \
    --model ./Models/reazonspeech-k2-v2-ja-en \
    --input interview.wav \
    --language auto \
    --format json \
    --output interview.json
```

### **16.3 Live microphone transcription**

```
reazonspeech-cli serve \
    --model ./Models/reazonspeech-k2-v2-ja \
    --source mic \
    --language ja \
    --backend cpu \
    --threads 4 \
    --strategy vad-utterance \
    --vad silero \
    --partial-interval-ms 700
```

### **16.4 Disable partial hypotheses**

```
reazonspeech-cli serve \
    --model ./Models/reazonspeech-k2-v2-ja \
    --partial-interval-ms 0
```

### **16.5 Model validation**

```
reazonspeech-cli models validate \
    --model ./Models/reazonspeech-k2-v2-ja
```

### **16.6 Runtime diagnosis**

```
reazonspeech-cli doctor
```

# **Part VI — NDJSON protocol**

## **17. Protocol specification**

The CLI must expose a versioned event protocol over stdout.

Protocol name:

`ReazonSpeech NDJSON Protocol`

Version:

`1`

The protocol must remain independent of sherpa-onnx and the underlying model architecture.

This allows future model adapters to replace the K2 implementation without requiring changes to the 4D component.

### **17.1 Transport**

| Property         | Contract                         |
| ---------------- | -------------------------------- |
| Encoding         | UTF-8                            |
| Framing          | One JSON object per line         |
| Line ending      | LF                               |
| Flush            | After every event                |
| stdout           | Protocol only                    |
| stderr           | Diagnostics only                 |
| Input            | JSON control messages            |
| Session identity | UUID                             |
| Sequence         | Monotonically increasing integer |

No banners, progress bars, compiler messages, model-loading logs or unstructured diagnostic text may appear on stdout.

### **17.2 Common event envelope**

Every event must contain:

```
{
  "protocol": 1,
  "kind": "status",
  "seq": 1,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:00.000+09:00"
}
```

| Property    | Type            | Required |
| ----------- | --------------- | -------- |
| `protocol`  | Integer         | Yes      |
| `kind`      | String          | Yes      |
| `seq`       | Integer         | Yes      |
| `session`   | UUID string     | Yes      |
| `timestamp` | ISO-8601 string | Yes      |

`seq` starts at 1 and increases by exactly one for each emitted event.

The timestamp is wall-clock time. Audio positions use a separate sample-derived clock.

### **17.3 Event types**

| Event     | Purpose                       |
| --------- | ----------------------------- |
| `ready`   | Model and session initialized |
| `status`  | Session state changed         |
| `speech`  | Speech activity detected      |
| `partial` | Provisional transcription     |
| `final`   | Committed transcription       |
| `stats`   | Performance statistics        |
| `warning` | Non-fatal condition           |
| `error`   | Error                         |
| `stopped` | Session termination           |

The protocol must not introduce a separate event for every internal inference operation.

## **18. JSONL event schemas**

### **18.1&#x20;**`ready`

Emitted exactly once after successful model loading and audio initialization.

```
{
  "protocol": 1,
  "kind": "ready",
  "seq": 1,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:00.000+09:00",
  "version": "1.0.0",
  "engine": {
    "name": "sherpa-onnx",
    "version": "PINNED_VERSION"
  },
  "model": {
    "id": "reazonspeech-k2-v2-ja",
    "family": "zipformer-transducer",
    "language": ["ja"]
  },
  "source": "mic",
  "language": "ja",
  "backend": "cpu",
  "threads": 4,
  "strategy": "vad-utterance",
  "audio": {
    "sample_rate": 16000,
    "channels": 1,
    "sample_type": "float32"
  },
  "capabilities": {
    "offline": true,
    "native_streaming": false,
    "partial_hypotheses": true,
    "timestamps": ["none", "segments"],
    "diarization": false
  },
  "effective_options": {
    "vad": "silero",
    "vad_threshold": 0.5,
    "vad_hangover_ms": 600,
    "pre_roll_ms": 300,
    "post_roll_ms": 100,
    "partial_interval_ms": 700
  }
}
```

The `ready` event must describe the actual configuration after defaults and automatic settings have been resolved.

It must not simply echo the original command-line arguments.

### **18.2&#x20;**`status`

```
{
  "protocol": 1,
  "kind": "status",
  "seq": 2,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:01.000+09:00",
  "state": "listening",
  "message": null
}
```

Allowed states:

```
initializing
listening
speech
processing
paused
stopping
stopped
error
```

### **18.3&#x20;**`speech`

```
{
  "protocol": 1,
  "kind": "speech",
  "seq": 3,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:02.000+09:00",
  "state": "started",
  "id": "utt-000001",
  "t0": 1200
}
```

Allowed states:

```
started
ended
```

`t0` is the utterance start time in milliseconds relative to the beginning of the session.

### **18.4&#x20;**`partial`

```
{
  "protocol": 1,
  "kind": "partial",
  "seq": 4,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:03.000+09:00",
  "id": "utt-000001",
  "revision": 2,
  "t0": 1200,
  "t1": 3500,
  "text": "今日はいい天気",
  "language": "ja",
  "isFinal": false
}
```

Requirements:

- `revision` starts at 1 for each utterance.
- Every subsequent partial increments it.
- A partial replaces the previous partial for that utterance.
- Partial text is not appended to the final transcript.
- Partial text may change between revisions.
- A partial may be omitted entirely.

### **18.5&#x20;**`final`

```
{
  "protocol": 1,
  "kind": "final",
  "seq": 5,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:04.000+09:00",
  "id": "utt-000001",
  "t0": 1200,
  "t1": 5800,
  "text": "今日はいい天気ですね。",
  "language": "ja",
  "isFinal": true,
  "durationMs": 4600,
  "speakerId": null,
  "tokens": []
}
```

| Property     | Type        | Meaning                           |
| ------------ | ----------- | --------------------------------- |
| `id`         | String      | Utterance identifier              |
| `t0`         | Integer     | Start time, milliseconds          |
| `t1`         | Integer     | End time, milliseconds            |
| `text`       | String      | Final transcript                  |
| `language`   | String/null | Language                          |
| `isFinal`    | Boolean     | Always true                       |
| `durationMs` | Integer     | Utterance duration                |
| `speakerId`  | Null        | Reserved for future diarization   |
| `tokens`     | Array       | Reserved for future token details |

The `tokens` array must be empty in v1.

The `speakerId` property must be null in v1.

Do not fabricate token-level timestamps.

### **18.6&#x20;**`stats`

```
{
  "protocol": 1,
  "kind": "stats",
  "seq": 6,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:05.000+09:00",
  "audioSeconds": 5.8,
  "processedSeconds": 0.42,
  "rtf": 0.072,
  "memoryBytes": 1258291200,
  "cpuThreads": 4,
  "utterances": 1,
  "partials": 2,
  "droppedSamples": 0,
  "queueMilliseconds": 0
}
```

Definitions:

\\[ RTF = \frac{\text{processing time}}{\text{audio duration}} \\]

Lower RTF is better.

`processedSeconds` is cumulative inference time, not session wall-clock time.

### **18.7&#x20;**`warning`

```
{
  "protocol": 1,
  "kind": "warning",
  "seq": 7,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:06.000+09:00",
  "code": "PARTIAL_SKIPPED",
  "message": "Partial inference was skipped because the inference queue was busy."
}
```

Warning codes must be stable identifiers.

Initial codes:

```
PARTIAL_SKIPPED
QUEUE_HIGH_WATER
FORCED_SEGMENTATION
AUDIO_DEVICE_CHANGED
VAD_FALLBACK
MODEL_CAPABILITY_LIMIT
```

### **18.8&#x20;**`error`

```
{
  "protocol": 1,
  "kind": "error",
  "seq": 8,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:07.000+09:00",
  "code": "AUDIO_DEVICE_ERROR",
  "message": "Unable to initialize the requested microphone.",
  "fatal": true,
  "details": {
    "device": "default"
  }
}
```

The `details` object is optional.

Error messages are for humans. Applications must make decisions based on the stable error code.

### **18.9&#x20;**`stopped`

```
{
  "protocol": 1,
  "kind": "stopped",
  "seq": 9,
  "session": "550e8400-e29b-41d4-a716-446655440000",
  "timestamp": "2026-12-21T17:00:08.000+09:00",
  "reason": "requested",
  "audioSeconds": 8.0,
  "wallSeconds": 8.5,
  "utterances": 1
}
```

Allowed reasons:

```
requested
eof
signal
cancelled
error
```

## **19. Partial and final event semantics**

This section is normative.

For each utterance:

1. A `speech` started event may be emitted.
2. Zero or more `partial` events may be emitted.
3. Exactly one `final` event may be emitted if inference succeeds.
4. A `speech` ended event may be emitted.
5. No additional partial or final event may be emitted for that utterance.

The final event commits the transcript.

A final event may arrive without any preceding partial.

An utterance that fails inference must not be represented as a successful final.

The host must maintain final transcript history separately from provisional partial state.

## **20. Control protocol**

Control commands arrive through stdin as individual JSON lines.

### **Supported commands**

```
{"cmd":"pause"}
{"cmd":"resume"}
{"cmd":"flush"}
{"cmd":"get_stats"}
{"cmd":"stop"}
{"cmd":"cancel"}
```

### **Command semantics**

| Command     | Contract                            |
| ----------- | ----------------------------------- |
| `pause`     | Stop accepting new microphone audio |
| `resume`    | Resume microphone capture           |
| `flush`     | Close and process pending utterance |
| `get_stats` | Emit immediate stats event          |
| `stop`      | Graceful shutdown                   |
| `cancel`    | Immediate cancellation              |

Every command must be processed in the order received.

Unknown commands must produce a nonfatal protocol error.

Malformed JSON must produce a protocol error.

### **20.1 Stop semantics**

`stop` must:

1. Stop microphone capture.
2. Flush pending audio.
3. Complete pending inference.
4. Emit outstanding final events.
5. Emit `stopped`.
6. Exit with code 0.

### **20.2 Cancel semantics**

`cancel` must:

1. Stop microphone capture immediately.
2. Discard unprocessed audio.
3. Cancel pending work where safe.
4. Emit `stopped` with reason `cancelled`.
5. Exit with code 130.

No new final transcript should be generated from discarded audio.

### **20.3 stdin EOF**

EOF must be treated as graceful shutdown.

The CLI must not remain alive indefinitely after the control channel has been closed.

### **20.4 Protocol ordering**

The protocol writer must serialize all events through a single output queue.

This prevents concurrent threads from producing malformed or interleaved JSON lines.

## **21. JSON schemas**

The implementation must ship formal JSON Schema documents.

Recommended directory:

```
schemas/
    common.schema.json
    manifest.schema.json
    event-ready.schema.json
    event-status.schema.json
    event-speech.schema.json
    event-partial.schema.json
    event-final.schema.json
    event-stats.schema.json
    event-warning.schema.json
    event-error.schema.json
    event-stopped.schema.json
    control.schema.json
    transcription.schema.json
```

Use JSON Schema Draft 2020-12.

All event schemas must:

- Require the common envelope.
- Require their event-specific properties.
- Set `additionalProperties` to false, except where a deliberately versioned extension object is defined.
- Validate primitive types.
- Validate integer time fields.
- Validate event kinds against constants.
- Validate protocol version.

Future protocol changes must introduce a documented compatibility strategy.

Do not silently redefine existing fields.

## **22. One-shot transcription output**

The `transcribe` command must support JSON output.

Example:

```
{
  "schema_version": 1,
  "request_id": "request-001",
  "engine": {
    "name": "sherpa-onnx",
    "version": "PINNED_VERSION"
  },
  "model": {
    "id": "reazonspeech-k2-v2-ja",
    "architecture": "zipformer-transducer",
    "language": "ja"
  },
  "audio": {
    "duration_ms": 12500,
    "sample_rate": 16000,
    "channels": 1
  },
  "transcription": {
    "text": "今日はいい天気ですね。",
    "language": "ja"
  },
  "segments": [
    {
      "id": 0,
      "start_ms": 1200,
      "end_ms": 5800,
      "text": "今日はいい天気ですね。",
      "speaker_id": null
    }
  ],
  "statistics": {
    "processing_seconds": 0.82,
    "audio_seconds": 12.5,
    "rtf": 0.065
  }
}
```

The `segments` array may be empty if timestamps are disabled.

For `timestamps=segments`, boundaries must originate from the audio segmentation process.

They must not be generated by distributing transcript characters or words evenly over the utterance duration.

# **Part VII — C++ implementation**

## **23. Source tree**

Recommended repository structure:

```
ReazonSpeech/
    CMakeLists.txt
    CMakePresets.json
    LICENSE
    README.md

    cmake/
        Dependencies.cmake
        Platform.cmake
        StaticLinkage.cmake
        Version.cmake

    cli/
        main.cpp
        cli.cpp
        cli.hpp
        config.cpp
        config.hpp
        errors.cpp
        errors.hpp

    src/
        application/
            application.cpp
            application.hpp
            session.cpp
            session.hpp

        engine/
            speech_engine.hpp
            sherpa_engine.cpp
            sherpa_engine.hpp
            model_adapter.cpp
            model_adapter.hpp
            model_registry.cpp
            model_registry.hpp
            capabilities.hpp

        audio/
            audio_buffer.hpp
            capture.cpp
            capture.hpp
            wav_reader.cpp
            wav_reader.hpp
            resampler.cpp
            resampler.hpp
            mixer.cpp
            mixer.hpp
            ring_buffer.hpp

        vad/
            vad.hpp
            silero_vad.cpp
            silero_vad.hpp
            segmenter.cpp
            segmenter.hpp

        inference/
            inference_worker.cpp
            inference_worker.hpp
            utterance.cpp
            utterance.hpp
            transcript.cpp
            transcript.hpp

        protocol/
            event.hpp
            event.cpp
            writer.hpp
            writer.cpp
            reader.hpp
            reader.cpp
            control.hpp
            control.cpp

        model/
            manifest.hpp
            manifest.cpp
            validator.cpp
            validator.hpp
            downloader.cpp
            downloader.hpp
            sha256.cpp

        platform/
            platform.hpp
            macos.cpp
            windows.cpp

        utility/
            logger.hpp
            logger.cpp
            uuid.cpp
            time.cpp
            filesystem.cpp

    tests/
        unit/
        integration/
        fixtures/
        acceptance/

    schemas/

    resources/
        models/
            registry.json

        vad/
            manifest.json

    scripts/
        build-macos.sh
        build-windows.ps1
        verify-static.sh
        verify-universal.sh
```

The sherpa-onnx source must be pinned as a dependency, not copied piecemeal into the application source tree.

## **24. C++ dependency selection**

| Dependency                 | Purpose              | Linkage                   |
| -------------------------- | -------------------- | ------------------------- |
| sherpa-onnx                | ASR and VAD          | Static                    |
| ONNX Runtime               | Inference runtime    | Static                    |
| miniaudio                  | Audio capture        | Compiled into CLI         |
| nlohmann/json              | JSON serialization   | Header-only               |
| CLI11                      | CLI argument parsing | Header-only               |
| OpenSSL or platform crypto | SHA-256              | Prefer platform or static |
| C++ standard library       | Runtime              | Platform appropriate      |

Use the fewest dependencies possible.

The WAV decoder should initially be implemented in the project or use a small, permissively licensed library.

Avoid introducing a large media framework merely to support WAV input.

### **24.1 Version pinning**

All third-party dependencies must be pinned.

Required:

- sherpa-onnx commit SHA.
- ONNX Runtime version.
- miniaudio version.
- CLI11 version.
- nlohmann/json version.
- Compiler version.
- CMake version.

No floating `master` dependencies in release builds.

The repository must contain a dependency lock or a reproducible CMake FetchContent configuration.

## **25. Core C++ interfaces**

The following interfaces are product-owned abstractions.

They must not be mistaken for verbatim sherpa-onnx declarations.

### **25.1 AudioBuffer**

```
#pragma once

#include <cstdint>
#include <vector>

struct AudioBuffer {
    uint32_t sample_rate = 16000;
    uint32_t channels = 1;

    uint64_t first_sample = 0;

    std::vector<float> samples;

    uint64_t NumSamples() const;
    double DurationSeconds() const;
    bool IsValid() const;
};
```

The buffer contains mono, interleaved float32 samples.

The `first_sample` property identifies its position in the session audio clock.

### **25.2 ModelConfig**

```
#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct ModelConfig {
    std::string id;
    std::string architecture;
    std::string engine;

    std::filesystem::path root;
    std::filesystem::path encoder;
    std::filesystem::path decoder;
    std::filesystem::path joiner;
    std::filesystem::path tokens;

    std::vector<std::string> languages;

    std::string default_language;
    std::string decoding_method = "greedy_search";

    int sample_rate = 16000;
    int feature_dimension = 80;

    int num_threads = 0;
};
```

### **25.3 TranscriptResult**

```
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct TranscriptResult {
    std::string text;
    std::string language;

    uint64_t start_sample = 0;
    uint64_t end_sample = 0;

    double processing_seconds = 0.0;

    bool is_final = true;
};
```

### **25.4 SpeechEngine**

```
#pragma once

#include <memory>
#include <string>

class SpeechEngine {
public:
    virtual ~SpeechEngine() = default;

    virtual bool Load(
        const ModelConfig& config
    ) = 0;

    virtual TranscriptResult Transcribe(
        const AudioBuffer& audio
    ) = 0;

    virtual void Reset() = 0;

    virtual bool IsLoaded() const = 0;

    virtual std::string Name() const = 0;

    virtual EngineStatistics GetStatistics() const = 0;
};
```

`EngineStatistics` must be defined as a project-owned structure containing processing time, memory use and inference counts.

### **25.5 SherpaEngine**

```
#pragma once

#include "speech_engine.hpp"

namespace sherpa_onnx {
namespace cxx {
    class OfflineRecognizer;
}
}

class SherpaEngine final : public SpeechEngine {
public:
    SherpaEngine();
    ~SherpaEngine() override;

    bool Load(
        const ModelConfig& config
    ) override;

    TranscriptResult Transcribe(
        const AudioBuffer& audio
    ) override;

    void Reset() override;

    bool IsLoaded() const override;

    std::string Name() const override;

    EngineStatistics GetStatistics() const override;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
```

Use a PImpl implementation to avoid leaking sherpa-onnx types into the public application headers.

The implementation must use the pinned release's actual C++ API.

### **25.6 ModelAdapter**

```
#pragma once

#include "model_config.hpp"
#include "capabilities.hpp"

class ModelAdapter {
public:
    virtual ~ModelAdapter() = default;

    virtual bool CanLoad(
        const ModelConfig& config
    ) const = 0;

    virtual ModelCapabilities Capabilities() const = 0;

    virtual std::unique_ptr<SpeechEngine> CreateEngine() const = 0;
};
```

The initial adapter:

```
class ReazonSpeechK2Adapter final : public ModelAdapter {
public:
    bool CanLoad(
        const ModelConfig& config
    ) const override;

    ModelCapabilities Capabilities() const override;

    std::unique_ptr<SpeechEngine> CreateEngine() const override;
};
```

### **25.7 VadEngine**

```
#pragma once

#include "audio_buffer.hpp"

struct VadResult {
    bool speech_started = false;
    bool speech_ended = false;
    bool speech_active = false;

    uint64_t start_sample = 0;
    uint64_t end_sample = 0;
};

class VadEngine {
public:
    virtual ~VadEngine() = default;

    virtual bool Load(
        const std::filesystem::path& model
    ) = 0;

    virtual VadResult Process(
        const AudioBuffer& audio
    ) = 0;

    virtual void Reset() = 0;
};
```

The Silero implementation must use sherpa-onnx's VAD implementation where available.

### **25.8 Utterance**

```
#pragma once

#include "audio_buffer.hpp"

#include <string>

struct Utterance {
    std::string id;

    uint64_t start_sample = 0;
    uint64_t end_sample = 0;

    AudioBuffer audio;

    uint32_t revision = 0;

    bool closed = false;
    bool finalized = false;
};
```

### **25.9 SessionManager**

```
#pragma once

#include <memory>
#include <string>

class SessionManager {
public:
    bool Start(const SessionConfig& config);

    void Pause();
    void Resume();

    void Flush();

    void Stop();
    void Cancel();

    bool IsRunning() const;

    SessionStatus GetStatus() const;

    SessionStatistics GetStatistics() const;

private:
    std::unique_ptr<SpeechEngine> engine_;
    std::unique_ptr<VadEngine> vad_;

    std::unique_ptr<AudioCapture> capture_;
    std::unique_ptr<InferenceWorker> inference_;

    std::unique_ptr<ProtocolWriter> protocol_;
};
```

### **25.10 ProtocolWriter**

```
#pragma once

#include <string>
#include <nlohmann/json.hpp>

class ProtocolWriter {
public:
    explicit ProtocolWriter(std::ostream& output);

    void Emit(const nlohmann::json& event);

    void Ready(const ReadyEvent& event);
    void Status(const StatusEvent& event);
    void Speech(const SpeechEvent& event);
    void Partial(const PartialEvent& event);
    void Final(const FinalEvent& event);
    void Stats(const StatsEvent& event);
    void Warning(const WarningEvent& event);
    void Error(const ErrorEvent& event);
    void Stopped(const StoppedEvent& event);

private:
    uint64_t next_sequence_ = 1;
    std::string session_id_;
};
```

All writes must be serialized.

A mutex or dedicated output queue must protect against concurrent event generation.

### **25.11 ControlReader**

```
class ControlReader {
public:
    explicit ControlReader(std::istream& input);

    bool ReadNext(ControlCommand& command);

private:
    std::istream& input_;
};
```

The control reader must never block the audio capture thread.

# **Part VIII — CMake and static linkage**

## **26. Build strategy**

Static linkage is a primary deployment requirement.

The desired executable must not require users to install sherpa-onnx or ONNX Runtime.

The current sherpa-onnx CMake configuration provides a static-library build path through:

```
BUILD_SHARED_LIBS=OFF
```

It also supports platform-specific static ONNX Runtime packages.

The implementation should build sherpa-onnx as a pinned CMake dependency.

Reference:

- [sherpa-onnx CMakeLists.txt](https://github.com/k2-fsa/sherpa-onnx/blob/master/CMakeLists.txt?utm_source=chatgpt.com)
- [sherpa-onnx ONNX Runtime CMake configuration](https://github.com/k2-fsa/sherpa-onnx/blob/master/cmake/onnxruntime.cmake?utm_source=chatgpt.com)

## **27. Required CMake configuration**

The sherpa-onnx dependency must use these settings as the initial baseline:

```
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_PYTHON OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_TESTS OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_CHECK OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_GPU OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_DIRECTML OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_JNI OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_WEBSOCKET OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_WASM OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_TTS OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_SPEAKER_DIARIZATION OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_BINARY OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_C_API OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_PORTAUDIO OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE OFF
    CACHE BOOL "" FORCE)
```

The last setting is important.

When set to `OFF`, sherpa-onnx uses its configured ONNX Runtime download/build path instead of accepting an accidentally installed runtime.

This helps make the build reproducible.

The project must use the C++ API and verify the exact target names and linkage exposed by the pinned sherpa-onnx checkout.

### **27.1 Why disable PortAudio?**

The component will use miniaudio for its own capture implementation.

The PortAudio option in sherpa-onnx is primarily associated with its demo binary configuration.

There is no reason to introduce a second audio-capture implementation.

### **27.2 CMake integration**

Recommended structure:

```
cmake_minimum_required(VERSION 3.24)

project(reazonspeech
    VERSION 1.0.0
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_ENABLE_PYTHON OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_GPU OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_DIRECTML OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_JNI OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_WEBSOCKET OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_WASM OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_TTS OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_SPEAKER_DIARIZATION OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_BINARY OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_C_API OFF CACHE BOOL "" FORCE)
set(SHERPA_ONNX_ENABLE_PORTAUDIO OFF CACHE BOOL "" FORCE)

set(SHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE
    OFF CACHE BOOL "" FORCE)

include(FetchContent)

FetchContent_Declare(
    sherpa_onnx
    GIT_REPOSITORY https://github.com/k2-fsa/sherpa-onnx.git
    GIT_TAG PINNED_COMMIT_SHA
    GIT_SHALLOW FALSE
)

FetchContent_MakeAvailable(sherpa_onnx)

add_executable(reazonspeech-cli
    cli/main.cpp
    cli/cli.cpp
    cli/config.cpp

    src/application/session.cpp

    src/engine/sherpa_engine.cpp
    src/engine/model_registry.cpp

    src/audio/capture.cpp
    src/audio/wav_reader.cpp
    src/audio/resampler.cpp

    src/vad/silero_vad.cpp
    src/vad/segmenter.cpp

    src/inference/inference_worker.cpp

    src/protocol/event.cpp
    src/protocol/writer.cpp
    src/protocol/reader.cpp

    src/model/manifest.cpp
    src/model/validator.cpp

    src/utility/logger.cpp
    src/utility/time.cpp
)

target_compile_features(
    reazonspeech-cli PRIVATE cxx_std_17
)
```

This is a project integration template, not a complete drop-in CMake file. The developer must resolve the actual exported sherpa-onnx target names and include paths from the pinned checkout.

The final build must link the sherpa-onnx C++ API and all its required dependencies.

### **27.3 Dependency target verification**

During configuration, the build must verify:

- sherpa-onnx C++ API target exists.
- ONNX Runtime static archive is selected.
- No shared sherpa-onnx library is selected.
- No preinstalled ONNX Runtime is used.
- Required platform audio libraries are available.
- No unsupported execution provider is enabled.

Configuration must fail if a shared inference dependency is accidentally selected.

## **28. macOS Universal build**

Target:

```
arm64
x86_64
```

Set:

```
set(CMAKE_OSX_ARCHITECTURES
    "arm64;x86_64"
    CACHE STRING ""
    FORCE
)

set(CMAKE_OSX_DEPLOYMENT_TARGET
    "11.0"
    CACHE STRING ""
    FORCE
)
```

Use a compatible Apple Clang toolchain.

The build must produce one Universal executable.

The static ONNX Runtime build path in sherpa-onnx explicitly supports the Universal macOS configuration.

### **28.1 macOS verification**

Required checks:

```
file reazonspeech-cli
```

```
lipo -info reazonspeech-cli
```

```
otool -L reazonspeech-cli
```

The executable must contain both architectures.

No bundled ONNX Runtime dylib or sherpa-onnx dylib may be required.

System frameworks and operating-system libraries are permitted.

### **28.2 Signing**

The final component distribution must be signed where required by the distribution mechanism.

The CLI must be executable from within the 4D component resource directory.

Do not assume that an executable downloaded independently from the internet will automatically pass macOS Gatekeeper checks.

## **29. Windows x64 build**

Target:

```
x86_64
```

Use Visual Studio 2022 or a compatible MSVC toolchain.

Required setting:

```
set(SHERPA_ONNX_USE_STATIC_CRT ON CACHE BOOL "" FORCE)
```

This selects:

```
/MT
```

for release configurations.

The static ONNX Runtime path for Windows x64 must be selected.

### **29.1 Windows verification**

```
dumpbin /headers reazonspeech-cli.exe
```

```
dumpbin /dependents reazonspeech-cli.exe
```

The executable must not depend on:

- `onnxruntime.dll`
- `sherpa-onnx.dll`
- Project-specific third-party runtime DLLs.

Windows system DLLs are permitted.

### **29.2 Windows audio**

Microphone capture must use miniaudio's Windows backend.

The implementation must not require PortAudio installation.

## **30. Static-linkage acceptance policy**

Static linkage must be verified, not assumed.

The release build is rejected if:

- A shared sherpa-onnx library is required.
- A shared ONNX Runtime library is required.
- Python is required.
- A separately installed inference runtime is required.
- A third-party audio runtime is required.
- The executable cannot run on a clean target installation.

Some operating-system frameworks and native system libraries will remain dynamically linked. This is expected and does not constitute a failure.

# **Part IX — Platform and distribution**

## **31. Target platforms**

| Platform | Architecture             | Status          |
| -------- | ------------------------ | --------------- |
| macOS    | Universal arm64 + x86_64 | Required        |
| Windows  | x64                      | Required        |
| Windows  | ARM64                    | Future          |
| Linux    | x64                      | Optional future |

The first release must not introduce a Linux-specific implementation requirement.

## **32. Component directory**

Recommended:

```
ReazonSpeech.4dbase/
    manifest.json

    Resources/
        bin/
            macOS/
                reazonspeech-cli

            Windows/
                reazonspeech-cli.exe

        models/
            registry.json

        schemas/
            *.schema.json

        documentation/
            README.md
            LICENSES/

    Methods/
        Build.4dm
        ReazonSpeech.4dm

    Classes/
        Transcriber.4dm

    Forms/
        optional/
```

Model weights should not be bundled by default.

They should be installed separately, allowing users to choose their model size and language variant.

## **33. Model installation and caching**

The component must support two installation methods.

**Manual installation**

The user downloads the model and supplies its directory.

**CLI installation**

```
reazonspeech-cli models download \
    --id reazonspeech-k2-v2-ja
```

The downloader must:

1. Resolve the official repository.
2. Resolve a pinned revision.
3. Download the manifest.
4. Download the required files.
5. Verify file hashes.
6. Verify model configuration.
7. Install into a temporary directory.
8. Atomically move the completed installation into the model cache.
9. Update the registry.

An interrupted download must never leave an apparently valid model installation.

### **33.1 Model cache paths**

Use operating-system application data directories.

Recommended:

| Platform | Cache location                                       |
| -------- | ---------------------------------------------------- |
| macOS    | `~/Library/Application Support/ReazonSpeech/Models/` |
| Windows  | `%LOCALAPPDATA%\ReazonSpeech\Models\`                |

Do not write model weights into the 4D application directory by default.

### **33.2 Offline installation**

The component must work entirely offline after installation.

`--offline` must disable all network access, including model metadata lookup.

# **Part X — 4D component contract**

## **34. Public component interface**

Component:

`ReazonSpeech.4dbase`

Namespace:

`ReazonSpeech`

Public class:

`cs.ReazonSpeech.Transcriber`

The class must remain independent of the selected model.

The same API should be usable for Japanese-only and bilingual models.

### **34.1 Constructor**

```
var $transcriber : cs.ReazonSpeech.Transcriber

$transcriber:=cs.ReazonSpeech.Transcriber.new()
```

The constructor must:

1. Resolve the current platform.
2. Resolve the bundled CLI executable.
3. Validate the executable's existence.
4. Initialize internal state.
5. Create the session manager.
6. Not load a model automatically.

A missing CLI executable must produce a descriptive error.

### **34.2 Method contract**

| Method            | Parameters         | Return     | Description              |
| ----------------- | ------------------ | ---------- | ------------------------ |
| `start`           | options; callbacks | Object     | Start microphone session |
| `stop`            | None               | Object     | Graceful stop            |
| `terminate`       | None               | Object     | Immediate cancellation   |
| `pause`           | None               | Boolean    | Pause capture            |
| `resume`          | None               | Boolean    | Resume capture           |
| `flush`           | None               | Boolean    | Process pending audio    |
| `transcribeFile`  | path; options      | Object     | One-shot transcription   |
| `check`           | options            | Object     | Validate configuration   |
| `devices`         | None               | Collection | Enumerate microphones    |
| `permission`      | request            | Object     | Check/request permission |
| `models`          | None               | Collection | List models              |
| `modelInfo`       | modelID            | Object     | Model details            |
| `validateModel`   | modelPath          | Object     | Validate model           |
| `backends`        | None               | Collection | List inference backends  |
| `version`         | None               | Object     | Version information      |
| `isRunning`       | None               | Boolean    | Session status           |
| `getStatus`       | None               | Object     | Session snapshot         |
| `getStats`        | None               | Object     | Statistics               |
| `getTranscript`   | None               | Object     | Accumulated results      |
| `clearTranscript` | None               | Boolean    | Clear host-side results  |

### **34.3&#x20;**`start(options; callbacks)`

Options:

```
var $options : Object

$options:=New object(\
    "model"; "reazonspeech-k2-v2-ja"; \
    "language"; "ja"; \
    "source"; "mic"; \
    "backend"; "cpu"; \
    "threads"; 4; \
    "strategy"; "vad-utterance"; \
    "vad"; "silero"; \
    "partialIntervalMs"; 700 \
)
```

Contract:

- Returns immediately after process startup has been initiated.
- Does not block until transcription finishes.
- Delivers readiness asynchronously through `onReady`.
- Reports startup failure through `onError`.
- Rejects a second start while the same instance is running.

The returned object:

```
{
  "started": true,
  "session": "session-uuid",
  "state": "initializing"
}
```

### **34.4&#x20;**`stop()`

Graceful shutdown.

The method sends:

```
{"cmd":"stop"}
```

The process must finish pending transcription and return a stopped event.

The 4D method should support asynchronous completion.

### **34.5&#x20;**`terminate()`

Immediate cancellation.

The method sends:

```
{"cmd":"cancel"}
```

Pending unprocessed audio may be discarded.

### **34.6&#x20;**`transcribeFile(path; options)`

Example:

```
var $result : Object

$result:=$transcriber.transcribeFile(\
    "/Users/me/Documents/meeting.wav"; \
    New object(\
        "model"; "reazonspeech-k2-v2-ja"; \
        "language"; "ja"; \
        "format"; "json" \
    )\
)
```

The method must return a structured result object.

It must not expose raw JSON strings as its primary API.

### **34.7&#x20;**`getTranscript()`

Return:

```
{
  "text": "今日はいい天気ですね。",
  "utterances": [
    {
      "id": "utt-000001",
      "startMs": 1200,
      "endMs": 5800,
      "text": "今日はいい天気ですね。",
      "language": "ja",
      "isFinal": true
    }
  ]
}
```

Only final utterances are included in accumulated transcript history.

Partials must be maintained separately.

### **34.8&#x20;**`getStats()`

Return:

```
{
  "audioSeconds": 125.5,
  "processedSeconds": 8.2,
  "rtf": 0.065,
  "memoryBytes": 1258291200,
  "utterances": 25,
  "partials": 43,
  "droppedSamples": 0,
  "state": "listening"
}
```

### **34.9&#x20;**`getStatus()`

Return:

```
{
  "running": true,
  "state": "listening",
  "session": "session-uuid",
  "model": "reazonspeech-k2-v2-ja",
  "language": "ja",
  "backend": "cpu",
  "strategy": "vad-utterance"
}
```

## **35. Event callbacks**

The component must support:

```
onReady
onPartial
onFinal
onStatus
onSpeech
onStats
onWarning
onError
onStopped
```

Example:

```
var $callbacks : Object

$callbacks:=New object

$callbacks.onReady:=Formula(On_reazonspeech_ready($1))

$callbacks.onPartial:=Formula(On_reazonspeech_partial($1))

$callbacks.onFinal:=Formula(On_reazonspeech_final($1))

$callbacks.onError:=Formula(On_reazonspeech_error($1))

$callbacks.onStopped:=Formula(On_reazonspeech_stopped($1))
```

The callback argument must always be a 4D object.

Callbacks must not receive raw JSON strings.

### **35.1 Callback threading**

The native CLI runs as a separate process.

Protocol events must be received through the SystemWorker event mechanism.

4D callbacks must execute through a safe 4D execution context.

Do not invoke arbitrary 4D code from a native audio callback.

The implementation must avoid reentrant callback execution where possible.

### **35.2 Callback errors**

A user callback exception must not terminate the native CLI or corrupt the session protocol.

Callback failures should be reported through the component's own error handling mechanism.

## **36. 4D SystemWorker integration**

Use the same general process lifecycle conventions as Transcribepsy2 and Parakeet.

Requirements:

- Resolve the executable using component resources.
- Use the platform-specific executable.
- Pass arguments as individual process arguments.
- Do not concatenate untrusted input into shell commands.
- Receive stdout incrementally.
- Parse complete NDJSON lines.
- Preserve partial lines across read boundaries.
- Handle stderr independently.
- Detect child-process termination.
- Detect malformed protocol messages.
- Prevent duplicate shutdown operations.

### **36.1 Process state machine**

```
Created
   |
   v
Starting
   |
   +----> Failed
   |
   v
Initializing
   |
   v
Ready
   |
   v
Listening
   |
   +----> Paused
   |         |
   |         +----> Listening
   |
   v
Stopping
   |
   v
Stopped
```

Any state may transition to `Failed` on a fatal error.

### **36.2 Process termination**

The component must handle:

- Normal exit.
- Unexpected process exit.
- User cancellation.
- 4D application shutdown.
- Component destruction.
- Invalid JSON.
- Broken stdin.
- Broken stdout.
- Startup timeout.

A process that exits without emitting `stopped` must be treated as an unexpected termination unless the host has already requested immediate cancellation.

# **Part XI — Error handling and operational behavior**

## **37. CLI exit codes**

Use the following stable exit-code mapping.

| Code | Name              | Meaning                                    |
| ---- | ----------------- | ------------------------------------------ |
| 0    | Success           | Successful operation                       |
| 2    | Invalid arguments | Invalid CLI configuration                  |
| 3    | Model error       | Missing, invalid or incompatible model     |
| 4    | Audio error       | Device, permission or capture failure      |
| 5    | Runtime error     | Inference or protocol failure              |
| 6    | Download error    | Network or download failure                |
| 7    | Output error      | File creation or writing failure           |
| 8    | Dependency error  | Missing or incompatible runtime dependency |
| 130  | Interrupted       | Immediate cancellation                     |

### **37.1 Error codes**

Stable error identifiers:

```
INVALID_ARGUMENT
INVALID_CONFIGURATION
MODEL_NOT_FOUND
MODEL_MANIFEST_INVALID
MODEL_HASH_MISMATCH
MODEL_INCOMPATIBLE
MODEL_LOAD_FAILED
MODEL_LANGUAGE_UNSUPPORTED
MODEL_CAPABILITY_UNSUPPORTED
AUDIO_DEVICE_NOT_FOUND
AUDIO_PERMISSION_DENIED
AUDIO_CAPTURE_FAILED
AUDIO_FORMAT_UNSUPPORTED
AUDIO_QUEUE_OVERFLOW
VAD_LOAD_FAILED
INFERENCE_FAILED
PROTOCOL_INVALID_JSON
PROTOCOL_UNKNOWN_COMMAND
PROTOCOL_WRITE_FAILED
OUTPUT_WRITE_FAILED
DOWNLOAD_FAILED
DEPENDENCY_MISSING
INTERNAL_ERROR
```

The CLI must produce useful diagnostics containing:

- Error code.
- Human-readable description.
- Relevant model or device identifier.
- Suggested corrective action where appropriate.

## **38. Logging**

Use a structured logging implementation.

Log levels:

```
trace
debug
info
warn
error
off
```

Default:

```
warn
```

All logs go to stderr.

The protocol writer must own stdout exclusively.

Logging must not interfere with protocol output, even under concurrent execution.

## **39. Startup timeout**

The 4D component must distinguish:

- Process launched.
- Model loading.
- Model loaded.
- Audio device initialized.
- Session ready.

The host should use a configurable startup timeout.

Recommended initial value:

```
60 seconds
```

A large model load or slower machine may need longer.

Timeout must trigger orderly process termination and a structured host-side error.

## **40. Performance requirements**

These are initial engineering targets, not claims about measured model performance.

| Metric                  | Initial target                            |
| ----------------------- | ----------------------------------------- |
| Model load              | Under 15 seconds on reference machine     |
| Audio capture loss      | Zero under normal operation               |
| Protocol event delivery | Under 100 ms after event creation         |
| Control response        | Under 500 ms, excluding pending inference |
| Audio queue             | Bounded                                   |
| Idle CPU                | Minimal                                   |
| Memory growth           | Stable over 60-minute session             |
| Model lifetime          | One load per session                      |

The benchmark reference machine must be documented.

Use Apple Silicon as the primary development benchmark environment.

## **41. Concurrency and resource management**

The implementation must support multiple independent Transcriber instances.

However, each instance loads its own recognizer.

Before creating another session, the host should be able to query model memory requirements and current resource use.

V1 must not share recognizer objects across independent sessions.

A shared-model process architecture can be considered later if memory usage proves problematic.

# **Part XII — Testing and acceptance**

## **42. Testing strategy**

The project must have four levels of testing:

1. Unit tests.
2. Engine integration tests.
3. CLI acceptance tests.
4. 4D integration tests.

All tests must be runnable without requiring the 4D IDE, except the final 4D-specific acceptance suite.

## **43. Unit tests**

### **43.1 Audio tests**

| Test                 | Expected result            |
| -------------------- | -------------------------- |
| PCM16 WAV            | Correct float32 conversion |
| PCM24 WAV            | Correct conversion         |
| PCM32 WAV            | Correct conversion         |
| Float32 WAV          | Correct conversion         |
| Mono audio           | Preserved                  |
| Stereo audio         | Correct mono mix           |
| 44.1 kHz audio       | Correct resampling         |
| 48 kHz audio         | Correct resampling         |
| Empty WAV            | Rejected                   |
| Corrupt WAV          | Rejected                   |
| Unsupported encoding | Explicit error             |
| Extremely long WAV   | Bounded processing memory  |

### **43.2 Model tests**

| Test                     | Expected result |
| ------------------------ | --------------- |
| Valid manifest           | Accepted        |
| Missing manifest         | Rejected        |
| Invalid JSON             | Rejected        |
| Missing encoder          | Rejected        |
| Missing decoder          | Rejected        |
| Missing joiner           | Rejected        |
| Missing tokens           | Rejected        |
| Incorrect hash           | Rejected        |
| Unsupported architecture | Rejected        |
| Wrong engine API         | Rejected        |
| Corrupt ONNX file        | Load failure    |

### **43.3 Protocol tests**

Test:

- Event serialization.
- JSON escaping.
- Unicode.
- Japanese text.
- Multilingual text.
- Sequence ordering.
- Session UUID.
- Newline framing.
- Flush behavior.
- Partial line reads.
- Multiple events in one read.
- One event split across multiple reads.
- Malformed JSON.
- Unknown commands.
- EOF handling.
- Concurrent event generation.

### **43.4 VAD tests**

Test:

- Silence.
- Speech onset.
- Speech offset.
- Continuous speech.
- Short speech.
- Long speech.
- Background noise.
- Pre-roll.
- Post-roll.
- Maximum utterance length.
- Queue saturation.
- Reset between sessions.

## **44. Engine integration tests**

Use the official Japanese ReazonSpeech sherpa-onnx model package.

The following must pass:

1. Load encoder.
2. Load decoder.
3. Load joiner.
4. Load tokens.
5. Construct offline recognizer.
6. Accept 16 kHz audio.
7. Decode an utterance.
8. Retrieve result.
9. Destroy stream.
10. Reuse recognizer for another utterance.
11. Destroy recognizer cleanly.

The tests must include multiple consecutive utterances without reloading the model.

### **44.1 Audio corpus**

Create a small committed test corpus containing:

- Clean Japanese speech.
- Japanese conversational speech.
- Japanese with background noise.
- Japanese-English mixed speech.
- English speech.
- Silence.
- Very short speech.
- Long speech.

The corpus must have reference transcripts.

The source and redistribution license of every recording must be documented.

Do not distribute recordings from ReazonSpeech or other corpora without verifying their redistribution terms.

## **45. Accuracy tests**

For Japanese:

Use Character Error Rate (CER).

\\[ CER = \frac{S + D + I}{N} \\]

Where:

- \\(S\\): substitutions.
- \\(D\\): deletions.
- \\(I\\): insertions.
- \\(N\\): number of reference characters.

For English:

Use Word Error Rate (WER).

\\[ WER = \frac{S + D + I}{N} \\]

The evaluation implementation must document:

- Unicode normalization.
- Japanese punctuation handling.
- Whitespace normalization.
- English case normalization.
- Number normalization.
- Reference transcript preparation.

Accuracy thresholds must be established from baseline measurements using the official model artifacts.

Do not set arbitrary CER targets before measuring the reference model.

The component must not silently modify transcripts through language-specific post-processing.

## **46. CLI acceptance tests**

The following are mandatory release tests.

| ID      | Test                              | Expected              |
| ------- | --------------------------------- | --------------------- |
| CLI-001 | `--help`                          | Exit 0                |
| CLI-002 | `--version`                       | Exit 0                |
| CLI-003 | Missing command                   | Exit 2                |
| CLI-004 | Missing model                     | Exit 3                |
| CLI-005 | Invalid manifest                  | Exit 3                |
| CLI-006 | Missing ONNX file                 | Exit 3                |
| CLI-007 | Unsupported language              | Exit 3                |
| CLI-008 | Unsupported strategy              | Exit 2                |
| CLI-009 | Unsupported timestamps            | Exit 2                |
| CLI-010 | Invalid audio                     | Explicit error        |
| CLI-011 | Offline WAV transcription         | Valid result          |
| CLI-012 | JSON output                       | Valid JSON            |
| CLI-013 | JSONL output                      | Valid NDJSON          |
| CLI-014 | SRT output                        | Valid subtitle        |
| CLI-015 | VTT output                        | Valid subtitle        |
| CLI-016 | Existing output without overwrite | Exit 7                |
| CLI-017 | Missing device                    | Exit 4                |
| CLI-018 | Missing microphone permission     | Exit 4                |
| CLI-019 | Start persistent session          | Ready event           |
| CLI-020 | Pause                             | Paused state          |
| CLI-021 | Resume                            | Listening state       |
| CLI-022 | Flush                             | Pending final emitted |
| CLI-023 | Stop                              | Stopped event         |
| CLI-024 | Cancel                            | Exit 130              |
| CLI-025 | Control EOF                       | Graceful shutdown     |
| CLI-026 | Malformed control JSON            | Protocol error        |
| CLI-027 | Unknown control command           | Nonfatal error        |
| CLI-028 | 60-minute session                 | Stable memory         |
| CLI-029 | Repeated utterances               | No model reload       |
| CLI-030 | Partial disabled                  | No partial events     |

## **47. JSONL protocol acceptance tests**

### **47.1 Event ordering**

For a valid session:

```
ready
status
speech
partial*
final
stats*
stopped
```

The `*` indicates zero or more occurrences.

The exact order of `stats` relative to speech events may vary, but `seq` must always increase.

### **47.2 Partial replacement**

Given:

```
{"kind":"partial","id":"utt-1","revision":1,"text":"今日は"}
```

Then:

```
{"kind":"partial","id":"utt-1","revision":2,"text":"今日はいい天気"}
```

Then:

```
{"kind":"final","id":"utt-1","text":"今日はいい天気ですね。","isFinal":true}
```

The host must store only the final transcript in committed history.

It must not produce:

```
今日は今日はいい天気今日はいい天気ですね。
```

### **47.3 Exactly-once finalization**

For every successful utterance:

- Exactly one final event.
- No final after cancellation.
- No partial after final.
- No duplicate utterance ID.
- No duplicate final sequence.

### **47.4 Unicode acceptance**

Test strings must include:

```
今日はいい天気ですね。
東京都渋谷区で会議をしています。
これは日本語とEnglishを混ぜた文章です。
音声認識の精度を検証します。
```

All output must remain valid UTF-8.

## **48. 4D acceptance tests**

### **48.1 Construction**

- Constructor succeeds.
- CLI is resolved correctly.
- Platform detection succeeds.
- Missing CLI produces a descriptive error.
- Constructor does not load a model.

### **48.2 Startup**

- `start()` returns promptly.
- Child process starts.
- `ready` is received.
- Model identity is correct.
- Audio configuration is correct.
- Callback registration works.

### **48.3 Live transcription**

- Speak into microphone.
- Receive speech event.
- Receive optional partial.
- Receive final.
- Final appears in `getTranscript()`.
- Statistics update.

### **48.4 Lifecycle**

- Pause stops capture.
- Resume restarts capture.
- Flush processes pending audio.
- Stop drains pending work.
- Terminate cancels.
- Unexpected process exit is detected.

### **48.5 Multiple sessions**

Test two independent Transcriber instances.

Verify:

- Independent model loading.
- Independent session IDs.
- Independent event sequences.
- Independent transcript histories.
- No cross-session audio.
- Correct cleanup.

### **48.6 Application shutdown**

Closing the 4D application must not leave orphaned CLI processes.

The component must clean up its SystemWorker sessions.

# **Part XIII — Build and release acceptance**

## **49. Clean-machine verification**

The final executable must be tested on machines without:

- Python.
- PyTorch.
- sherpa-onnx installed separately.
- ONNX Runtime installed separately.
- Development tools.
- CMake.
- A compiler.
- PortAudio.

The model must be installed separately.

The executable must launch and transcribe successfully.

## **50. Release build verification**

### **macOS**

Required:

```
lipo -info reazonspeech-cli
otool -L reazonspeech-cli
codesign -dv --verbose=4 reazonspeech-cli
```

### **Windows**

Required:

```
dumpbin /headers reazonspeech-cli.exe
dumpbin /dependents reazonspeech-cli.exe
```

### **Model validation**

Required:

```
reazonspeech-cli models validate \
    --model ./Models/reazonspeech-k2-v2-ja
```

### **Runtime validation**

Required:

```
reazonspeech-cli doctor
```

All release artifacts must pass these tests.

## **51. CI pipeline**

Recommended build matrix:

| Target          | Compiler    | Build   |
| --------------- | ----------- | ------- |
| macOS Universal | Apple Clang | Release |
| Windows x64     | MSVC        | Release |

CI must:

1. Checkout pinned source revisions.
2. Download pinned dependencies.
3. Configure static builds.
4. Compile.
5. Run unit tests.
6. Run protocol tests.
7. Run model integration tests where model assets are available.
8. Verify linkage.
9. Package CLI.
10. Produce checksums.

The release workflow must not depend on a developer's locally installed ONNX Runtime.

# **Part XIV — Implementation phases**

## **52. Development milestones**

The implementation should be divided into independently testable milestones.

- **M0 — sherpa-onnx feasibility**

  Release blocker resolved first
  - Pin sherpa-onnx.
  - Build static ONNX Runtime.
  - Compile the C++ API.
  - Load the official Japanese ReazonSpeech model.
  - Transcribe reference audio.
  - Verify UTF-8 Japanese output.
  - Verify Universal macOS and Windows builds.

  **Deliverable:** standalone proof-of-concept executable.
- **M1 — Offline CLI**
  - CLI argument parser.
  - Model manifest parser.
  - Model validator.
  - WAV reader.
  - Audio normalization.
  - sherpa-onnx adapter.
  - One-shot transcription.
  - JSON, JSONL, SRT and VTT output.

  **Deliverable:** fully functional offline CLI.
- **M2 — Persistent session**
  - Session manager.
  - NDJSON writer.
  - Control reader.
  - Event serialization.
  - Process lifecycle.
  - Model persistence.
  - Statistics.

  **Deliverable:** functional `serve` command without microphone capture.
- **M3 — Live microphone**
  - miniaudio capture.
  - Audio normalization.
  - Silero VAD.
  - Utterance segmentation.
  - Inference worker.
  - Partial hypotheses.
  - Graceful stop.

  **Deliverable:** continuous microphone transcription.
- **M4 — 4D integration**
  - Transcriber class.
  - SystemWorker integration.
  - Callback management.
  - Transcript history.
  - Statistics.
  - Lifecycle management.
  - Error handling.

  **Deliverable:** working ReazonSpeech.4dbase.
- **M5 — Production packaging**
  - macOS Universal.
  - Windows x64.
  - Static-link verification.
  - Model installation.
  - Clean-machine tests.
  - Documentation.
  - Release automation.

  **Deliverable:** distributable component.

## **53. Definition of done**

The project is considered complete when all the following are true:

- Japanese ReazonSpeech K2 model loads successfully.
- Offline transcription works.
- Japanese UTF-8 output is correct.
- Bilingual model passes its compatibility tests.
- Model manifests are validated.
- File hashes are verified.
- CLI commands are documented.
- CLI exit codes are stable.
- NDJSON protocol is implemented.
- JSON Schema files are included.
- Microphone capture works.
- VAD segmentation works.
- Partial and final events work.
- Model is loaded only once per session.
- Graceful stop and cancellation work.
- 4D callbacks work.
- Multiple independent sessions work.
- macOS Universal executable works.
- Windows x64 executable works.
- No separate ONNX Runtime installation is required.
- Static linkage has been verified.
- Clean-machine testing passes.

# **Part XV — Future extensions**

## **54. Features deliberately reserved for later**

The architecture should permit these additions without changing the public 4D interface.

| Feature               | Possible implementation                       |
| --------------------- | --------------------------------------------- |
| Native streaming      | Compatible streaming Zipformer checkpoint     |
| Additional languages  | Additional K2-compatible models               |
| Word timestamps       | Forced alignment or validated token alignment |
| Speaker diarization   | sherpa-onnx diarization                       |
| More audio formats    | Additional decoder library                    |
| GPU inference         | Validated execution provider                  |
| Hotwords              | sherpa-onnx contextual biasing                |
| Domain adaptation     | Language model or contextual decoding         |
| Raw PCM input         | Framed binary input protocol                  |
| Shared model sessions | Multi-session inference service               |

### **54.1 Hotword support**

Japanese transcription could benefit from contextual vocabulary, particularly for:

- Personal names.
- Company names.
- Product names.
- Technical terminology.
- Domain-specific vocabulary.

However, hotword support must be tested against the exact ReazonSpeech decoder.

Do not expose a generic hotword option unless the selected model and sherpa-onnx decoder actually support it.

### **54.2 Native streaming**

If a compatible streaming ReazonSpeech model becomes available, implement a second engine adapter.

Do not change:

- The public 4D class.
- The event envelope.
- The callback interface.
- The transcript result schema.
- The session lifecycle.

Only the engine adapter and capability registry should change.

# **Part XVI — Reference documentation**

The following documents should be considered the primary implementation references.

| Reference                                                                                                                 | Purpose                                     |
| ------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------- |
| [ReazonSpeech](https://github.com/reazon-research/ReazonSpeech?utm_source=chatgpt.com)                                    | Model family and upstream tooling           |
| [K2 ASR README](https://github.com/reazon-research/ReazonSpeech/blob/master/pkg/k2-asr/README.rst?utm_source=chatgpt.com) | Official K2 interface and language variants |
| [ReazonSpeech K2 v2](https://huggingface.co/reazon-research/reazonspeech-k2-v2?utm_source=chatgpt.com)                    | Model artifacts                             |
| [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx?utm_source=chatgpt.com)                                               | Inference engine                            |
| [Offline ASR C API](https://k2-fsa.github.io/sherpa/onnx/c-api/html/offline_asr.html?utm_source=chatgpt.com)              | Offline Transducer configuration            |
| [Online ASR C API](https://k2-fsa.github.io/sherpa/onnx/c-api/html/online_asr.html?utm_source=chatgpt.com)                | Future streaming investigation              |
| [sherpa-onnx C++ examples](https://github.com/k2-fsa/sherpa-onnx/tree/master/cxx-api-examples?utm_source=chatgpt.com)     | Native API usage                            |
| [sherpa-onnx CMakeLists](https://github.com/k2-fsa/sherpa-onnx/blob/master/CMakeLists.txt?utm_source=chatgpt.com)         | Build configuration                         |
| [Transcribepsy2 DESIGN.md](https://github.com/miyako/Transcribepsy2/blob/main/DESIGN.md?utm_source=chatgpt.com)           | Process and component conventions           |
| [Parakeet DESIGN.md](https://github.com/miyako/Parakeet/blob/main/DESIGN.md?utm_source=chatgpt.com)                       | CLI, protocol and component conventions     |

The Transcribepsy2 and Parakeet designs should be treated as the architectural compatibility baseline, while this document defines the ReazonSpeech-specific implementation.

# **Final engineering decisions**

## **ReazonSpeech v1 — Implementation baseline**

Recommended for development

| Area                     | Decision                |
| ------------------------ | ----------------------- |
| Model                    | ReazonSpeech K2 v2      |
| Architecture             | Zipformer Transducer    |
| Engine                   | sherpa-onnx             |
| Engine API               | Offline C++ API         |
| Runtime                  | ONNX Runtime            |
| Language                 | Japanese                |
| Secondary language model | Japanese-English        |
| CLI                      | `reazonspeech-cli`      |
| Language                 | C++17                   |
| Audio capture            | miniaudio               |
| VAD                      | Silero via sherpa-onnx  |
| Audio format             | 16 kHz mono float32     |
| IPC                      | NDJSON v1               |
| Process                  | 4D.SystemWorker         |
| Build                    | CMake                   |
| macOS                    | Universal               |
| Windows                  | x64                     |
| Linkage                  | Static where supported  |
| Distribution             | Separate model packages |

## **Important items to resolve before implementation**

There are four engineering questions that should be treated as explicit M0 gates rather than assumptions:

1\. **Bilingual artifacts:** verify the exact ONNX files, configuration and language-routing behaviour of `ja-en` and `ja-en-mls-5k`. The Japanese sherpa-onnx release artifact is not proof that all variants use the same configuration.

2\. **Static ONNX Runtime:** verify the actual archive selection and transitive dependencies on both target platforms. `BUILD_SHARED_LIBS=OFF` is necessary but not sufficient evidence of a fully self-contained executable.

3\. **Partial transcription:** benchmark repeated decoding of growing utterances. It can be computationally expensive, especially when inference competes with audio capture.

4\. **Timestamp accuracy:** VAD boundaries are utterance boundaries, not word alignment. Keep word-level timestamps out of the v1 public contract.

**My strongest recommendation:** get M0 working with the official Japanese model before implementing the microphone, VAD or 4D integration. Once the static C++ inference path is proven, the rest of this specification is a fairly conventional CLI-backed 4D component implementation.

The resulting architecture will also give you a reusable native sherpa-onnx foundation for other speech-recognition components, without committing ReazonSpeech itself to the implementation details of those other projects.