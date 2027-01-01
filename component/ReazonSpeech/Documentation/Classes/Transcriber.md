# Transcriber

`cs.ReazonSpeech.Transcriber.new(target : Text; model : Text)` is the feature API
for Japanese speech-to-text. Inside the component the class is `cs.Transcriber`;
a host addresses it with its own namespace, `cs.ReazonSpeech.Transcriber`.

`target` selects the bundled executable: `"macOS-universal"` or `"Windows-x64"`.
`target` may be empty on macOS, where the universal build is used. Other values
produce `unsupported_architecture`; no processor-name heuristic is applied.
Windows ARM64 native execution is not implemented.

`model` is a registry id. An empty Text selects `reazonspeech-k2-v2-ja`, the
ReazonSpeech K2 v2 Japanese model the CLI ships with.

Speech recognition runs in the bundled `reazonspeech-cli` executable
(sherpa-onnx, Zipformer transducer) as a separate process. No plug-in, service,
port or network call is involved: audio stays on the machine.

## Methods

| Method | Purpose |
| --- | --- |
| `transcribe($audio; $options) : Object` | Transcribe one audio file completely |
| `start($options) : Object` | Start a streaming session from the microphone or a file |
| `stop() : Object` | Stop gracefully: decode the pending audio, then end |
| `cancel() : Object` | Stop immediately and discard undecoded audio |
| `status() : Object` | Snapshot of the current or most recent session |
| `terminate() : Object` | Stop every session; safe from a fresh instance |
| `models() : Object` | List registry models and their installation state |
| `install($id; $options) : Object` | Download and verify a model (or the VAD asset) |
| `doctor() : Object` | Report runtime, model cache and microphone permission |

Every method is synchronous. `transcribe`, `install`, `models` and `doctor` run
one CLI command and return when it exits; success is
`{ok:true, stdout:Text, stderr:Text, exitCode:0, value:Object}`.

## transcribe

```4d
var $tool : cs.ReazonSpeech.Transcriber
var $audio; $result : Object
$audio:=Folder("/PACKAGE/Resources").file("speech.wav")
$tool:=cs.ReazonSpeech.Transcriber.new("macOS-universal"; "")
$result:=$tool.transcribe($audio; New object("language"; "ja"))
If ($result.ok)
  ALERT($result.value.text)
Else
  ALERT($result.error.code+": "+$result.error.message)
End if
```

`$audio` must be a `4D.File`; a Text path is rejected so the caller cannot pass
an accidental directory or a value of the wrong type. The CLI decodes WAV, FLAC
and MP3 at any sample rate, up to one hour per file; other formats fail with
`AUDIO_FORMAT_UNSUPPORTED`.

`value` contains `text` (Text), `language`, `segments`, `model`, `audio`,
`statistics` and `requestId`. `segments` holds one `{id, start_ms, end_ms, text,
speaker_id}` per utterance: the recording is split at its pauses, because the
model recognises one utterance at a time. A silent file succeeds with empty `text`; that is
not an error.

Options (all optional): `model`, `modelDir`, `language` (`ja`, `auto`),
`threads`, `timeout` (seconds, default 300), `vad` (`silero` or `none`),
`vad-threshold`, `partial-interval-ms`, `max-utterance-ms`.

## Streaming sessions

```4d
$result:=$tool.start(New object("source"; "mic"; "callback"; "OnSpeechEvent"))
```

`start` returns immediately with `{ok:true, session, source, state:"starting"}`
and launches the CLI in a 4D worker process, so the calling process is never
blocked. `source` is `"mic"` (default) or `"file"`; `"file"` requires `audio` as
a `4D.File`. `timeout` is the process lifetime in seconds (default 86400, one
day). `callback` names a host project method; when it is set it receives every
protocol event as its one Object parameter, once the session has ended. The host
method needs the **Shared by components and host database** property. A callback
that fails adds `CALLBACK_FAILED` to `warnings`; the transcript is unaffected.

Only one session may run per database, whichever instance started it: a second
`start` fails with `session_active` until the first one ends.

**Standard output of a child process is delivered when that process ends.**
`4D.SystemWorker` publishes `.response` only after the CLI exits, so a live
session does not update `status()` while it runs. `status()` reports the
lifecycle state (`starting`, `running`, `stopped`, `cancelled`, `failed`), and
once the session ends it also holds `text`, `finals`, `events` (the complete
NDJSON protocol log), `warnings`, `stats` and `reason`. The intended use of this
component is therefore one file per `transcribe()` call, or a `start()` session
that ends on end-of-file. A persistent microphone session is available
(`source:"mic"`) but its transcript is observable only after it stops. This is a
property of the 4D runtime, not of the CLI, which does emit partial hypotheses
while it listens.

`stop()` decodes pending audio before ending; `cancel()` discards it. Both wait
up to 15 seconds for the CLI to exit and return the settled snapshot. After the
session has ended they return that snapshot immediately.

`status()` never fails: it returns the last known snapshot, or `state:"idle"` or
`"unknown"` when nothing has run in this database. `finals` is a collection of
utterances with `id`, `text`, `t0`, `t1`, `durationMs` and `language`. `partial`
is the last partial hypothesis the CLI emitted.

`terminate()` stops every session recorded in this database, including ones
started by another instance, and is callable from a fresh instance — use it in
`On Exit` or `On Server Shutdown` to avoid leaving a CLI process behind:

```4d
cs.ReazonSpeech.Transcriber.new($target; "").terminate()
```

## Bundle version

The bundled executable and this component share one version. The CLI reports it
on stdout when asked directly, which is the cheapest way to identify the binary a
host is actually running:

```sh
reazonspeech-cli --version
{"protocol":1,"version":"21.0.1"}
```

## models, install, doctor

`models()` returns `value` with `cacheDir`, `models`, `assets` and `cliVersion`.
Each model reports `id`, `name`, `language` (`{default, supported}`),
`architecture`, `installed`, `available`, `files` and `directory`.

`install($id; $options)` downloads and verifies a model. The first use of the
default model on a machine therefore costs one explicit call:

```4d
$result:=$tool.install("reazonspeech-k2-v2-ja"; New object("timeout"; 1800))
```

The CLI verifies every pinned SHA256 before the model becomes usable, so an
interrupted download is retried rather than half-used. `force:true` re-downloads.

`doctor()` reports `platform`, `architecture`, `cliVersion`, `engine`, `runtime`,
`cpuThreads`, `cacheDir`, `models`, `microphone` and `vadAsset`. Use it to
distinguish a missing model from a denied microphone permission.

## Errors

Failures have `ok:false` and `error:{code, message, details}`. When the CLI
itself rejected the request, the CLI's own error code and message are surfaced
(`MODEL_NOT_FOUND`, `AUDIO_*`, …), so the host can diagnose the input rather
than a generic transport failure. Process results retain `stdout`, `stderr` and
`exitCode`; prelaunch failures have no exit code.

| Code | Meaning |
| --- | --- |
| `invalid_argument` | Wrong 4D type, missing source, or malformed option |
| `audio_not_found` | The `4D.File` does not exist |
| `MODEL_NOT_FOUND` | Unknown registry id, or a model that is not installed |
| `missing_executable` | The bundled CLI for this target is absent |
| `unsupported_architecture` | `target` is not `macOS-universal`/`Windows-x64` |
| `unsupported_platform` | The target does not match the running OS |
| `launch_failed` | 4D could not start the process |
| `process_error`, `process_terminated` | The process failed or vanished |
| `cli_error` | Nonzero exit without a CLI error envelope |
| `invalid_protocol` | Response is not a supported JSON envelope |
| `session_active` | A session is already running in this database |
| `no_session` | `stop`/`cancel` with nothing to stop |
| `stop_timeout` | The CLI did not end within 15 seconds |

The protocol version must be numeric before it is compared with 1; Boolean and
Null versions, and top-level Boolean, Null, numeric or Collection payloads, are
rejected before any field access. Unexpected runtime errors are captured
narrowly with diagnostic details instead of aborting the host.

`_cli`, `_decode` and the helper classes are implementation details; underscore
names are a convention in 4D, not an access-control boundary.
