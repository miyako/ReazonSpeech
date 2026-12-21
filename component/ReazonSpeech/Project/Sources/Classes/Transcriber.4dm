property _cli : cs._CLI
property model : Text

// Transcribes speech with the bundled ReazonSpeech K2 (sherpa-onnx) CLI.
//
// $target is the bundled executable target: "macOS-universal" or "Windows-x64".
// $model names a registry model; an empty Text selects the bundled default
// `reazonspeech-k2-v2-ja`.
//
// transcribe() is synchronous. start() streams utterances from a dedicated
// worker process and reports them through status() and an optional host
// callback method; stop(), cancel() and terminate() end it.
Class constructor($target : Text; $model : Text)
	If (Value type($model)#Is text)
		$model:=""
	End if
	If ($model="")
		$model:="reazonspeech-k2-v2-ja"
	End if
	This.model:=$model
	This._cli:=cs._CLI.new("reazonspeech-cli"; $target)

// Transcribes one audio file and returns the complete text.
//
// $options: model (Text id), modelDir (Text path), language (Text), threads,
// timeout (seconds, default 300), vad (silero|none), vad-threshold,
// partial-interval-ms, max-utterance-ms.
Function transcribe($audio : 4D.File; $options : Object)->$result : Object
	var $arguments : Collection
	var $timeout : Integer
	var $envelope; $payload; $transport : Object
	var $text : Text

	If (Not(OB Instance of($audio; 4D.File)))
		return This._failure("invalid_argument"; "A 4D.File audio input is required")
	End if
	If (Not($audio.exists))
		return This._failure("audio_not_found"; "Audio file does not exist: "+$audio.path; New object("path"; $audio.path))
	End if
	$timeout:=300
	If (This._number($options; "timeout")>0)
		$timeout:=This._number($options; "timeout")
	End if
	$arguments:=New collection("transcribe")
	$arguments:=$arguments.concat(This._modelArguments($options))
	$arguments:=$arguments.concat(This._commonArguments($options))
	$arguments.push("--input")
	$arguments.push($audio)
	$arguments.push("--format")
	$arguments.push("json")
	$transport:=This._cli.execute($arguments; New object("timeout"; $timeout))
	$result:=This._envelope($transport)
	If (Not($result.ok))
		return $result
	End if
	$payload:=$result.value
	If (Not(OB Instance of($payload.transcription; 4D.Object)))
		return This._failure("invalid_protocol"; "CLI response has no transcription object")
	End if
	$text:=$payload.transcription.text
	If (Not(Value type($text)=Is text))
		$text:=""
	End if
	$result.value:=New object("text"; $text; "language"; $payload.transcription.language ; "segments"; $payload.segments; "model"; $payload.model; "audio"; $payload.audio ; "statistics"; $payload.statistics; "requestId"; $payload.request_id)
	return $result

// Starts a streaming session and returns its identifier.
//
// $options: source ("mic" default, or "file"), audio (4D.File, required for
// file), callback (Text host method name), realtime (Boolean), timeout
// (seconds, 0 = until stopped) plus the transcribe() options.
Function start($options : Object)->$result : Object
	var $sessionId; $source; $callback; $directory; $command : Text
	var $timeout : Integer
	var $arguments : Collection
	var $state; $resolved; $slot; $sessions; $last : Object

	$source:="mic"
	$callback:=""
	$directory:=""
	$timeout:=86400
	If (OB Instance of($options; 4D.Object))
		If (Value type($options.source)=Is text)
			$source:=$options.source
		End if
		If (Value type($options.callback)=Is text)
			$callback:=$options.callback
		End if
		If ((Value type($options.timeout)=Is real) | (Value type($options.timeout)=Is integer) | (Value type($options.timeout)=Is longint))
			$timeout:=$options.timeout
		End if
	End if
	If (($source#"mic") & ($source#"file"))
		return This._failure("invalid_argument"; "source must be \"mic\" or \"file\""; New object("source"; $source))
	End if
	If (This._runningSessions().length>0)
		// One live session per component instance: a second start() would leak
		// the first process and overwrite the snapshot the host is reading.
		return This._failure("session_active"; "Stop the current session before starting another"; New object("session"; This._runningSessions()[0]))
	End if
	$arguments:=New collection("serve"; "--source"; $source)
	If ($source="file")
		If (Not(OB Instance of($options.audio; 4D.File)))
			return This._failure("invalid_argument"; "source \"file\" requires audio as a 4D.File")
		End if
		If (Not($options.audio.exists))
			return This._failure("audio_not_found"; "Audio file does not exist: "+$options.audio.path; New object("path"; $options.audio.path))
		End if
		$directory:=$options.audio.parent.path
		$arguments.push("--input")
		$arguments.push($options.audio)
	End if
	If ($options.realtime=True)
		$arguments.push("--realtime")
	End if
	$arguments:=$arguments.concat(This._modelArguments($options))
	$arguments:=$arguments.concat(This._commonArguments($options))
	$command:=This._commandLine($arguments)
	If ($command="")
		return This._failure("missing_executable"; "The bundled CLI is unavailable or the arguments contain NUL")
	End if
	This._ensureStorage()
	$sessionId:=Generate UUID
	// The streaming worker process owns the system worker and publishes the
	// session as serialized Text: a live 4D.SystemWorker and the CLI's nested
	// event objects cannot be stored in a shared object, but Text can.
	$state:=New object("id"; $sessionId; "state"; "starting"; "source"; $source; "callback"; $callback; "directory"; $directory; "text"; ""; "finals"; New collection(); "events"; New collection(); "warnings"; New collection(); "parsed"; 0; "seq"; 0; "error"; Null; "ready"; Null; "stats"; Null; "partial"; ""; "language"; ""; "reason"; ""; "utterances"; 0; "model"; This.model; "timeout"; $timeout; "startedAt"; Timestamp; "finishedAt"; Null)
	$slot:=New shared object("json"; JSON Stringify($state); "control"; "")
	$sessions:=Storage.RS_Sessions
	Use ($sessions)
		$sessions[$sessionId]:=$slot
	End use
	$last:=Storage.RS_Last
	Use ($last)
		$last.value:=$sessionId
	End use
	CALL WORKER("rs-"+$sessionId; "RS_Streamer"; $sessionId; $command)
	return New object("ok"; True; "session"; $sessionId; "source"; $source; "state"; "starting")

// Requests a graceful stop: pending audio is decoded before the process exits.
Function stop()->$result : Object
	return This._end("stop")

// Cancels the session and discards audio that has not been decoded yet.
Function cancel()->$result : Object
	return This._end("cancel")

// Stops every session, including ones started by another instance.
//
// Safe from a fresh instance: it needs only shared session state, so a host's
// On Exit can clean up without holding a handle. Waits a bounded five seconds
// and then kills a wedged worker; succeeds when nothing is running.
Function terminate()->$result : Object
	var $stopped; $remaining : Collection
	var $sessionId : Text
	var $deadline : Integer
	var $state; $last : Object

	This._ensureStorage()
	$stopped:=New collection()
	For each ($sessionId; This._runningSessions())
		This._control($sessionId; "cancel")
		$stopped.push($sessionId)
	End for each
	$deadline:=Tickcount+300
	While ((Tickcount<$deadline) & (This._runningSessions().length>0))
		DELAY PROCESS(Current process; 50)
	End while
	$remaining:=This._runningSessions()
	For each ($sessionId; $remaining)
		This._control($sessionId; "kill")
		KILL WORKER("rs-"+$sessionId)
	End for each
	If (Storage.RS_Last#Null)
		$last:=Storage.RS_Last
		Use ($last)
			$last.value:=""
		End use
	End if
	return New object("ok"; True; "terminated"; $stopped.length; "sessions"; $stopped; "remaining"; $remaining.length)

// Returns the snapshot of this instance's session, or the most recent one.
Function status()->$status : Object
	var $sessionId : Text
	var $state : Object

	This._ensureStorage()
	$sessionId:=""
	If (Storage.RS_Last#Null)
		$sessionId:=Storage.RS_Last.value
	End if
	If ($sessionId="")
		return New object("ok"; True; "session"; Null; "state"; "idle"; "text"; ""; "finals"; New collection(); "warnings"; New collection(); "events"; New collection())
	End if
	$state:=This._session($sessionId)
	If ($state=Null)
		return New object("ok"; True; "session"; $sessionId; "state"; "unknown"; "text"; ""; "finals"; New collection(); "warnings"; New collection(); "events"; New collection())
	End if
	$status:=New object("ok"; True; "session"; $sessionId; "state"; $state.state; "source"; $state.source ; "text"; $state.text; "partial"; $state.partial; "language"; $state.language ; "finals"; $state.finals; "warnings"; $state.warnings; "events"; This._events($state.events); "error"; $state.error ; "stats"; $state.stats; "ready"; $state.ready; "reason"; $state.reason ; "utterances"; $state.utterances; "startedAt"; $state.startedAt; "finishedAt"; $state.finishedAt ; "running"; ($state.finishedAt=Null))
	// Deep, non-shared copy: the host may keep or modify the snapshot freely.
	return JSON Parse(JSON Stringify($status))

// Lists registry models and their installation state.
Function models()->$result : Object
	var $envelope; $payload : Object

	$envelope:=This._envelope(This._cli.execute(New collection("models"; "list"); New object("timeout"; 60)))
	If (Not($envelope.ok))
		return $envelope
	End if
	$result:=$envelope
	$payload:=$result.value
	$result.value:=New object("cacheDir"; $payload.cacheDir; "models"; $payload.models ; "assets"; $payload.assets; "cliVersion"; $payload.cliVersion)
	return $result

// Downloads, verifies and installs a registry model (or the VAD asset).
//
// $id is a registry id such as "reazonspeech-k2-v2-ja" or "silero-vad". The
// first use of a model needs this call once per machine; the CLI verifies every
// pinned SHA256 before the model becomes usable.
Function install($id : Text; $options : Object)->$result : Object
	var $arguments : Collection
	var $timeout : Integer
	var $result; $envelope; $payload : Object

	If (Not(Value type($id)=Is text))
		return This._failure("invalid_argument"; "A registry model id is required")
	End if
	If ($id="")
		$id:=This.model
	End if
	$timeout:=3600
	If (This._number($options; "timeout")>0)
		$timeout:=This._number($options; "timeout")
	End if
	$arguments:=New collection("models"; "download"; "--id"; $id)
	If ($options.force=True)
		$arguments.push("--force")
	End if
	$result:=This._envelope(This._cli.execute($arguments; New object("timeout"; $timeout)))
	If (Not($result.ok))
		return $result
	End if
	$payload:=$result.value
	$result.value:=New object("id"; $payload.id; "directory"; $payload.directory ; "files"; $payload.files; "bytesDownloaded"; $payload.bytes_downloaded)
	return $result

// Reports the runtime, the model cache and the microphone permission state.
Function doctor()->$result : Object
	var $envelope; $payload : Object

	$envelope:=This._envelope(This._cli.execute(New collection("doctor"); New object("timeout"; 60)))
	If (Not($envelope.ok))
		return $envelope
	End if
	$result:=$envelope
	$payload:=$result.value
	$result.value:=New object("platform"; $payload.platform; "architecture"; $payload.architecture ; "cliVersion"; $payload.cliVersion; "engine"; $payload.engine ; "runtime"; $payload.runtime; "cpuThreads"; $payload.cpuThreads ; "cacheDir"; $payload.cacheDir; "models"; $payload.models ; "microphone"; $payload.microphone; "vadAsset"; $payload.vadAsset)
	return $result

// Decodes one CLI envelope and keeps the CLI's own diagnostics.
Function _decode($transport : Object; $field : Text)->$envelope : Object
	return This._envelope($transport)

// --- internals -------------------------------------------------------------

Function _ensureStorage()
	If (Storage.RS_Sessions=Null)
		Use (Storage)
			Storage.RS_Sessions:=New shared object()
		End use
	End if
	If (Storage.RS_Last=Null)
		Use (Storage)
			Storage.RS_Last:=New shared object("value"; "")
		End use
	End if

// Rebuilds the protocol event log the session collected, newest last.
Function _events($lines : Collection)->$events : Collection
	var $line : Text
	var $previous : Text
	var $errors : Collection
	var CLI_LastErrors : Collection
	var $event : Variant

	$events:=New collection()
	If (Not(Value type($lines)=Is collection))
		return $events
	End if
	For each ($line; $lines)
		If (Value type($line)=Is text)
			$previous:=Method called on error(ek local)
			CLI_LastErrors:=Null
			ON ERR CALL("_CaptureError"; ek local)
			$event:=JSON Parse($line)
			ON ERR CALL($previous; ek local)
			$errors:=CLI_LastErrors
			CLI_LastErrors:=Null
			If ((Value type($event)=Is object) & ($errors=Null))
				$events.push($event)
			End if
		End if
	End for each
	return $events

// Parses the serialized snapshot of one session.
Function _session($sessionId : Text)->$session : Object
	If ($sessionId="")
		return Null
	End if
	If (Storage.RS_Sessions=Null)
		return Null
	End if
	If (Storage.RS_Sessions[$sessionId]=Null)
		return Null
	End if
	return JSON Parse(Storage.RS_Sessions[$sessionId].json)

// Sessions that still hold a live process, across every component instance.
Function _runningSessions()->$sessions : Collection
	var $sessionId : Text
	var $state : Object

	$sessions:=New collection()
	If (Storage.RS_Sessions=Null)
		return $sessions
	End if
	For each ($sessionId; Storage.RS_Sessions)
		$state:=This._session($sessionId)
		If ($state#Null)
			If ($state.finishedAt=Null)
				$sessions.push($sessionId)
			End if
		End if
	End for each
	return $sessions

Function _control($sessionId : Text; $action : Text)
	var $slot : Object
	If (Storage.RS_Sessions=Null)
		return 
	End if
	If (Storage.RS_Sessions[$sessionId]=Null)
		return 
	End if
	// Only the worker that created the system worker may write to its stdin, so
	// the command is handed over as shared state the streamer polls.
	$slot:=Storage.RS_Sessions[$sessionId]
	Use ($slot)
		$slot.control:=$action
	End use

// Ends one session and waits, bounded, for its final snapshot.
Function _end($action : Text)->$result : Object
	var $sessionId : Text
	var $deadline : Integer
	var $session : Object

	This._ensureStorage()
	$sessionId:=""
	If (Storage.RS_Last#Null)
		$sessionId:=Storage.RS_Last.value
	End if
	$session:=This._session($sessionId)
	If (($sessionId="") | ($session=Null))
		return This._failure("no_session"; "No streaming session is running")
	End if
	If ($session.finishedAt#Null)
		This._control($sessionId; $action)
		// Tickcount is 1/60 s: 900 ticks bound the graceful stop at 15 seconds.
		$deadline:=Tickcount+900
		While ((Tickcount<$deadline) & (This._session($sessionId).finishedAt=Null))
			DELAY PROCESS(Current process; 50)
		End while
		If (This._session($sessionId).finishedAt=Null)
			$result:=This.status()
			$result.ok:=False
			$result.error:=New object("code"; "stop_timeout"; "message"; "The streaming session did not stop within 15 seconds")
			return $result
		End if
	End if
	return This.status()

// Builds the quoted command line the streaming worker launches.
Function _commandLine($arguments : Collection)->$command : Text
	var $resolved : Object
	var $process : cs._Process
	var $value : Variant
	var $argument : Text

	$resolved:=This._cli.resolve()
	If (Not($resolved.ok))
		return ""
	End if
	$process:=cs._Process.new()
	$command:=$process.quote($resolved.file.path)
	If (Position(Char(0); $resolved.file.path; *)>0)
		return ""
	End if
	For each ($value; $arguments)
		$argument:=$process.text($value)
		If (($argument="") & (Value type($value)#Is text))
			return ""
		End if
		If (Position(Char(0); $argument; *)>0)
			return ""
		End if
		$command:=$command+" "+$process.quote($argument)
	End for each
	return $command

Function _modelArguments($options : Object)->$arguments : Collection
	var $model; $modelDir : Text

	$arguments:=New collection()
	$model:=This.model
	$modelDir:=""
	If (OB Instance of($options; 4D.Object))
		If (Value type($options["model"])=Is text)
			If ($options["model"]#"")
				$model:=$options["model"]
			End if
		End if
		If (Value type($options["modelDir"])=Is text)
			$modelDir:=$options["modelDir"]
		End if
	End if
	If ($modelDir#"")
		$arguments.push("--model")
		$arguments.push($modelDir)
	Else 
		$arguments.push("--model-id")
		$arguments.push($model)
	End if
	return $arguments

Function _commonArguments($options : Object)->$arguments : Collection
	var $value : Variant
	var $option : Text

	$arguments:=New collection()
	For each ($option; New collection("language"; "threads"; "vad"; "vad-threshold"; "partial-interval-ms"; "max-utterance-ms"))
		If (OB Instance of($options; 4D.Object))
			$value:=$options[$option]
			If (Not(Value type($value)=Is undefined))
				$arguments.push("--"+$option)
				$arguments.push(String($value))
			End if
		End if
	End for each
	return $arguments

Function _number($options : Object; $name : Text)->$number : Integer
	$number:=0
	If (OB Instance of($options; 4D.Object))
		If ((Value type($options[$name])=Is real) | (Value type($options[$name])=Is integer) | (Value type($options[$name])=Is longint))
			$number:=$options[$name]
		End if
	End if
	return $number

// Decodes one CLI envelope. The CLI writes {"protocol":1,"ok":false,"error":…}
// for recoverable failures, so they must reach the host as CLI diagnostics.
Function _envelope($result : Object)->$envelope : Object
	var $payload : Variant
	var $error : Object
	var $previous : Text
	var $parseErrors : Collection
	var CLI_LastErrors : Collection

	If (Not($result.ok))
		// A rejected request carries the CLI's own versioned error envelope on
		// stderr; keep its feature code (MODEL_NOT_FOUND, AUDIO_*) instead of
		// reporting the transport failure only.
		$error:=This._cliError($result)
		return New object("ok"; False; "error"; $error; "stdout"; $result.stdout; "stderr"; $result.stderr; "exitCode"; $result.exitCode)
	End if
	$previous:=Method called on error(ek local)
	CLI_LastErrors:=Null
	ON ERR CALL("_CaptureError"; ek local)
	$payload:=JSON Parse($result.stdout)
	ON ERR CALL($previous; ek local)
	$parseErrors:=CLI_LastErrors
	CLI_LastErrors:=Null
	If (($parseErrors#Null) | (Value type($payload)#Is object))
		return This._protocolFailure($result; "CLI response must be a JSON object"; New object("errors"; $parseErrors))
	End if
	// Streaming/registry envelopes carry protocol:1; a one-shot transcription
	// carries schema_version:1 instead. Both are versioned, so either must match.
	If (Not(Value type($payload.protocol)=Is undefined))
		If ((Value type($payload.protocol)#Is real) & (Value type($payload.protocol)#Is longint))
			return This._protocolFailure($result; "Unsupported CLI protocol version"; Null)
		End if
		If ($payload.protocol#1)
			return This._protocolFailure($result; "Unsupported CLI protocol version"; New object("protocol"; $payload.protocol))
		End if
	Else 
		If ((Value type($payload.schema_version)#Is real) | (Value type($payload.schema_version)#Is longint))
			If ($payload.schema_version#1)
				return This._protocolFailure($result; "Unsupported CLI schema version"; New object("schema_version"; $payload.schema_version))
			End if
		Else 
			return This._protocolFailure($result; "CLI response has no protocol or schema version"; Null)
		End if
	End if
	If ($payload.ok=False)
		return New object("ok"; False; "error"; $payload.error; "stdout"; $result.stdout ; "stderr"; $result.stderr; "exitCode"; $result.exitCode)
	End if
	return New object("ok"; True; "stdout"; $result.stdout; "stderr"; $result.stderr ; "exitCode"; $result.exitCode; "value"; $payload)

// Turns a failed CLI invocation into a feature error, preferring the CLI's own
// {error:{code,message,details}} envelope when one was written.
// A rejected CLI response keeps the transport detail so a host can diagnose it.
Function _protocolFailure($result : Object; $message : Text; $details : Variant)->$failure : Object
	var $error : Object
	$error:=New object("code"; "invalid_protocol"; "message"; $message)
	If ($details#Null)
		$error.details:=$details
	End if
	$failure:=New object("ok"; False; "error"; $error; "stdout"; $result.stdout; "stderr"; $result.stderr; "exitCode"; $result.exitCode)
	return $failure

Function _cliError($result : Object)->$error : Object
	var $previous : Text
	var $errors : Collection
	var CLI_LastErrors : Collection
	var $payload : Variant
	var $text : Text
	var $i : Integer
	var $done : Boolean

	$error:=$result.error
	For ($i; 1; 2)
		If (($done=False) & ($i=1))
			$text:=$result.stderr
			If (Value type($text)#Is text)
				$text:=""
			End if
			If (Position("{\"error\""; $text; *)>0)
				$previous:=Method called on error(ek local)
				CLI_LastErrors:=Null
				ON ERR CALL("_CaptureError"; ek local)
				$payload:=JSON Parse($text)
				ON ERR CALL($previous; ek local)
				$errors:=CLI_LastErrors
				CLI_LastErrors:=Null
				If (($errors=Null) & (Value type($payload)=Is object))
					If ((Value type($payload.error)=Is object) & (Value type($payload.error.code)=Is text))
						$error:=New object("code"; $payload.error.code; "message"; $payload.error.message; "details"; $payload.error.details)
						$done:=True
					End if
				End if
			End if
		End if
		If (($done=False) & ($i=2))
			$text:=$result.stdout
			If (Value type($text)#Is text)
				$text:=""
			End if
			If (Position("{\"error\""; $text; *)>0)
				$previous:=Method called on error(ek local)
				CLI_LastErrors:=Null
				ON ERR CALL("_CaptureError"; ek local)
				$payload:=JSON Parse($text)
				ON ERR CALL($previous; ek local)
				$errors:=CLI_LastErrors
				CLI_LastErrors:=Null
				If (($errors=Null) & (Value type($payload)=Is object))
					If ((Value type($payload.error)=Is object) & (Value type($payload.error.code)=Is text))
						$error:=New object("code"; $payload.error.code; "message"; $payload.error.message; "details"; $payload.error.details)
						$done:=True
					End if
				End if
			End if
		End if
	End for 
	return $error

Function _failure($code : Text; $message : Text; $details : Variant)->$result : Object
	$result:=New object("ok"; False; "error"; New object("code"; $code; "message"; $message))
	If (Not(Value type($details)=Is undefined))
		$result.error.details:=$details
	End if
	return $result
