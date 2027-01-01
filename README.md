# ReazonSpeech for 4D

## Approved 4D component migration

- The root `Info.plist` is authoritative at `21.0.0`; its `CFBundleShortVersionString` and `CFBundleVersion` must match `template.json` and `package.json`.
- Release archives use `<name>.4dbase/Contents/`, including `Contents/Info.plist`, `Contents/Resources/`, `Contents/Libraries/`, and `Contents/<name>.4DZ`. Source component folders retain their original project layout.
- **Build** is the only release dispatch. Its `mode` input defaults to `patch`; the integrated bump job reads the plist, commits and pushes synchronized source, and preflight/build/publication use the resulting SHA and prefix-free tag. `bump-version.yml` is retired. Earlier text describing a separate Bump workflow or an old package layout is superseded by this contract.


**[Website, tutorial and docs](https://miyako.github.io/ReazonSpeech/)**

Japanese speech-to-text inside a 4D application, offline, with no server and no
cloud account. `cs.ReazonSpeech.Transcriber` runs the bundled
[ReazonSpeech](https://github.com/reazon-research/ReazonSpeech) K2 v2 model
(Zipformer transducer, sherpa-onnx) in a separate process and hands you plain
Text: the recognised sentence, per-utterance timings, and the model that
produced it.

```4d
var $tool : cs.ReazonSpeech.Transcriber
var $result : Object
$tool:=cs.ReazonSpeech.Transcriber.new("macOS-universal"; "")
$result:=$tool.transcribe($audioFile; Null)
If ($result.ok)
  ALERT($result.value.text)  // 気象庁は雪や路面の凍結による交通への影響に警戒するよう呼びかけています
End if
```

* **Everything stays local.** No port, no HTTP, no plug-in: audio and text never
  leave the machine.
* **One component, two targets.** macOS universal and Windows x64 executables
  ship inside the component; nothing to install separately.
* **A 4D API, not a wrapper script.** Typed results, typed errors, a streaming
  session with lifecycle control, and a documented protocol underneath.

## Requirements

| | |
| --- | --- |
| 4D | 20.7 or later (project mode) |
| macOS | 12 or later, Intel or Apple silicon (universal executable) |
| Windows | 10 (version 1903 or later) or 11, x64 (Windows ARM64 is not supported) |
| Disk | ~160 MB per installed model, in the user's model cache |
| CPU | any; 4 threads are used by default, tuned with `threads` |
| Memory | ~500 MB while a model is loaded; about 600 MB for an 11-minute recording |

Audio input is read by the CLI: WAV, FLAC and MP3 at any sample rate, up to one
hour per file; 16 kHz mono is the fastest. Other formats (Ogg, M4A/AAC) fail with
`AUDIO_FORMAT_UNSUPPORTED`; convert them first. Microphone capture needs the
system permission described below.

## Install

1. Add the component with 4D's **Dependency manager** (tag `21.0.0`), or unzip
   `ReazonSpeech.zip` into your project's `Components/` folder. The component
   folder must be named `ReazonSpeech.4dbase`.
2. Install the model once per machine:

```4d
var $tool : cs.ReazonSpeech.Transcriber
$tool:=cs.ReazonSpeech.Transcriber.new($target; "")
If (Not($tool.models().value.models[0].installed))
  $result:=$tool.install("reazonspeech-k2-v2-ja"; New object("timeout"; 1800))
End if
```

`install` downloads the pinned model into
`~/Library/Application Support/ReazonSpeech/Models` (macOS) or
`%LOCALAPPDATA%\ReazonSpeech\Models` (Windows) and verifies every SHA256 before the
model becomes usable. Ship the call in your setup code, or pre-seed the folder
with a deployment tool; a model that is missing at runtime fails with
`MODEL_NOT_FOUND` and a hint that names the exact command to run.

The target is `"macOS-universal"` on macOS (an empty Text is accepted there) and
`"Windows-x64"` on Windows. Write it as a variable once:

```4d
$target:="macOS-universal"
If (Is Windows)
  $target:="Windows-x64"
End if
```

## Transcribe an audio file

```4d
var $tool : cs.ReazonSpeech.Transcriber
var $result : Object
$tool:=cs.ReazonSpeech.Transcriber.new($target; "")  // default model
$result:=$tool.transcribe($audioFile; New object("language"; "ja"))
If ($result.ok)
  var $text : Text
  $text:=$result.value.text
  // $result.value.segments    -> per-utterance {start_ms, end_ms, text}
  // $result.value.statistics  -> {audio_seconds, processing_seconds, rtf}
  // $result.value.model       -> {id, architecture, language}
Else
  ALERT($result.error.code+": "+$result.error.message)
End if
```

`$audioFile` must be a `4D.File`. A Text path or a `4D.Folder` is rejected with
`invalid_argument`, so a wrong variable cannot silently become a directory.
A silent recording succeeds with empty `text`; that is not an error.

Options, all optional: `model`, `modelDir`, `language` (`ja` or `auto`),
`threads`, `timeout` (seconds, default 300), `vad` (`silero` or `none`),
`vad-threshold`, `partial-interval-ms`, `max-utterance-ms`.

The model recognises one utterance at a time, so the CLI splits a recording at
its pauses with the Silero voice activity model and joins the results. Fast
speech without pauses can still lose words, and a sentence cut at a pause can
repeat one. `vad:"none"` cuts every `max-utterance-ms` instead, even inside a
word; use it only for a single short utterance.

On an Apple M-series laptop an 11-minute recording takes about 10 seconds
(`rtf` ≈ 0.013).

## Streaming session

```4d
$result:=$tool.start(New object("source"; "mic"; "callback"; "OnSpeechEvent"))
...
$result:=$tool.stop()      // decode what is still buffered, then end
$status:=$tool.status()    // {state, text, finals, events, warnings, stats, reason, ...}
```

`start` returns immediately and runs the CLI in a 4D worker process, so your
calling process keeps running. `source` is `"mic"` or `"file"` (`"file"` needs
`audio` as a `4D.File`). With `callback` set, the named project method receives
every protocol event as its one Object parameter, in order, once the session has
ended. The method belongs to the host, so give it the **Shared by components and
host database** property; a callback that fails adds `CALLBACK_FAILED` to
`warnings` and does not affect the transcript.

> **Read this before designing a live UI.** 4D publishes a child process's
> standard output **when that process ends**, not while it runs. `status()`
> therefore reports the session lifecycle (`starting`, `running`, `stopped`,
> `cancelled`, `failed`) live, while `text`, `finals` and `events` fill in once
> the session has ended. For a live screen, use one `transcribe()` call per
> finished recording. This is a property of `4D.SystemWorker`, not of the
> model, which does emit partial hypotheses as it listens.

One session per database, whichever instance started it: a second `start` fails
with `session_active` until the first one ends.

`stop()` finishes the buffered audio; `cancel()` throws it away. Both wait up to
15 seconds for the process to exit. `terminate()` stops every session in the
database, including ones started by another instance, and is safe to call from
a fresh instance in `On Exit`:

```4d
cs.ReazonSpeech.Transcriber.new($target; "").terminate()
```

## Microphone permission (macOS)

Capture is done by the bundled executable, so the *host* application needs the
usage description. Add it to the host's `Info.plist` (or **Build application →
Info.plist** settings):

```xml
<key>NSMicrophoneUsageDescription</key>
<string>Transcribes spoken Japanese into text.</string>
```

Without it the first `start` with `"mic"` fails. `doctor()` tells the two causes
apart:

```4d
$report:=$tool.doctor().value
// $report.microphone -> {status, detail, devices, requiresHostEntitlement}
// $report.models     -> installation state per model
```

The host app must also be signed (even ad hoc) for macOS to remember the answer.

## API

| Method | Result |
| --- | --- |
| `new(target; model)` | Target `"macOS-universal"`/`"Windows-x64"`; empty model = `reazonspeech-k2-v2-ja` |
| `transcribe(file; options)` | `value`: `text`, `language`, `segments`, `model`, `audio`, `statistics`, `requestId` |
| `start(options)` | `{session, source, state}` for a streaming session |
| `stop()` / `cancel()` | Settled session snapshot |
| `status()` | Never fails: last snapshot, or `state:"idle"`/`"unknown"` |
| `terminate()` | `{terminated, sessions, remaining}` |
| `models()` | Registry models, installation state, cache directory |
| `install(id; options)` | Verified download (`timeout`, `force`) |
| `doctor()` | Runtime, engine, model cache, microphone state |

Every call is synchronous and returns `{ok:true, stdout, stderr, exitCode, value}`
or `{ok:false, error:{code, message, details}}`. When the CLI rejected the
request, its own code is passed through (`MODEL_NOT_FOUND`, `AUDIO_*`), so the
message names the offending value instead of a generic transport error.

| Error code | Meaning |
| --- | --- |
| `invalid_argument` | Wrong 4D type, unknown `source`, malformed option |
| `audio_not_found` | The `4D.File` does not exist |
| `MODEL_NOT_FOUND` | Unknown registry id, or the model is not installed |
| `missing_executable` | The bundled CLI for this target is absent |
| `unsupported_architecture`, `unsupported_platform` | Wrong target for this machine |
| `launch_failed` | 4D could not start the process |
| `cli_error`, `process_error`, `process_terminated` | The process failed or exited nonzero |
| `invalid_protocol` | Response is not a supported JSON envelope |
| `session_active`, `no_session`, `stop_timeout` | Session misuse or a stuck process |

## The bundled CLI

The component is a thin, typed layer over one executable; you can run it by hand
to reproduce anything, and to see what a host will get:

| Command | Purpose |
| --- | --- |
| `reazonspeech-cli transcribe --input FILE --model-id ID --format json` | One-shot transcription |
| `reazonspeech-cli serve --source mic\|file [--input FILE] [--realtime]` | NDJSON event stream on stdout |
| `reazonspeech-cli models list` / `models download --id ID [--force]` | Registry and verified download |
| `reazonspeech-cli doctor` | Runtime, cache and microphone diagnostics |
| `reazonspeech-cli --version` | `{"protocol":1,"version":"21.0.1"}` |

`transcribe --format json` prints one object with `schema_version:1`. `serve`
writes one JSON object per line with `protocol:1` — `ready`, `partial`, `final`,
`stats`, `warning`, `error`, `stopped` — and reads NDJSON commands from stdin
(`{"cmd":"stop"}`, `pause`, `resume`, `flush`, `get_stats`, `cancel`); a bare
`stop` is rejected as malformed input. Diagnostics go to stderr, never to
stdout, so the stream stays parseable.

Exit codes: `0` ok, `2` invalid arguments, `3` model or language, `4` audio,
`5` runtime, `6` download, `7` output, `8` missing dependency, `130` interrupted.

The same executable is published on its own, for shell scripts and for 4D
sessions that never install the component:

| Asset | Runs on |
| --- | --- |
| `reazon-cli-macos-universal.zip` | macOS 12+, Intel and Apple silicon (one universal executable, Developer ID signed and notarized) |
| `reazon-cli-windows-x64.zip` | Windows 10/11 x64, Authenticode signed |
| `reazon-cli-windows-arm64.zip` | Windows 11 on Arm, Authenticode signed |

Each ZIP holds the single executable, `reazonspeech-cli`
(`reazonspeech-cli.exe` on Windows), statically linked; nothing else has to be
installed. The model is the same one the component downloads. Third-party
notices for the statically linked speech engine ship with the component in
`Resources/licenses/` and in this repository, not inside the CLI ZIP.

## Troubleshooting

| Symptom | Cause and fix |
| --- | --- |
| `MODEL_NOT_FOUND` | Model not installed: call `install()`, or `models download --id …` |
| `missing_executable` | The zip was unpacked without `Resources/bin`, or the target is wrong for this machine |
| Empty `text` for real speech | Wrong `language` (`auto` vs `ja`), silent input, or speech too quiet for the voice activity model (lower `vad-threshold`) |
| `start` fails with `session_active` | Call `stop()`, `cancel()` or `terminate()` first |
| Microphone never becomes `granted` | Add `NSMicrophoneUsageDescription`, then re-sign the host |
| First transcription is slow | The model is loaded per process; a long file in one call amortises it |
| A CLI process outlives the app | Call `terminate()` in `On Exit` |

## Licensing and provenance

The component is MIT (see `LICENSE`). The bundled executable statically links
sherpa-onnx, ONNX Runtime and the Kaldi/OpenFST stack; every license text is in
`Resources/licenses/`, together with `NOTICES.md`. The ReazonSpeech K2 v2 model
(`reazon-research/reazonspeech-k2-v2`, revision pinned in the CLI registry) is
Apache-2.0 and is downloaded on first use, not bundled.

## Working on the component

Component sources are in `component/ReazonSpeech`; the CLI is a C++17 CMake
project in `cli/`. The maintainer playbook — build targets, compilation,
packaging, host acceptance and release gates — is [AGENTS.md](AGENTS.md), with
the design record in [DESIGN.md](DESIGN.md).

```sh
python3 -m pip install -r tooling/requirements-workflow.txt
python3 scripts/build_cli.py --root . --target macos-arm64
python3 scripts/workflow_contract.py --root .
python3 scripts/test_4d.py --root . --tool4d .tools/tool4d.app/Contents/MacOS/tool4d
python3 scripts/compile_component.py --root . --tool4d .tools/tool4d.app/Contents/MacOS/tool4d
python3 -m unittest discover -s tests
```

`workflow-contract.json` selects the `cli-universal-v1` profile that
`scripts/workflow_contract.py` enforces: macOS universal plus Windows x64 CLI
assets, resource assembly, compilation and compiled-package host acceptance,
with Intel/Windows 4D execution reported as `not_run` rather than passed.

Releases are built by the hosted **Build** workflow on macOS and Windows
runners: universal macOS and Windows x64/arm64 CLI assets, Developer ID signing
and notarization on macOS, Authenticode signing through
[miyako/4d-windows-signing](https://github.com/miyako/4d-windows-signing), then
the compiled component is host-tested before `ReazonSpeech.zip` is published.

Release tags and component versions are identical **prefix-free** SemVer, for
example `0.1.0`; a prefixed tag such as `v0.1.0` is rejected rather than
stripped, because the Dependency manager resolves the tag, not the display
title. The proposed release metadata therefore reads:

```json
{"tag": "21.0.0", "component": "ReazonSpeech.4dbase", "cli": "reazonspeech-cli"}
```

[Follow 4D version](https://blog.4d.com/follow-4d-version-a-smarter-way-to-manage-your-dependencies/)
is a separate, host-aligned convention (LTS `20.2.3`, R release `20R3.2`) that
this component does not claim; ordinary component SemVer does not imply it.

The six Apple credential names are user-owned setup for every repository that
runs an Apple release workflow; see the
[user-owned credential setup](#user-owned-credential-setup-and-reuse) section of
AGENTS.md and `scripts/set-release-secrets.sh`. They are stored as Actions
secrets, never in this repository, and their presence is checked by name only.

### User-owned credential setup and reuse

The Apple signing/notarization path needs `APPLE_DEVELOPER_ID_CERTIFICATE`,
`APPLE_DEVELOPER_ID_CERTIFICATE_PASSWORD`, `KEYCHAIN_PASSWORD`,
`NOTARYTOOL_APPLE_ID`, `NOTARYTOOL_PASSWORD` and `NOTARYTOOL_TEAM_ID`. Windows
Authenticode signing is delegated to the central signer and needs no secret in
this repository. Registering the names is a user action; the agent reports the
missing names as an incomplete setup task instead of weakening the gate.
