//%attributes = {"invisible":true}
// Owns one streaming `serve` process inside its worker process.
//
// 4D.SystemWorker objects belong to the process that created them, so this
// class is only ever instantiated from `RS_Streamer`, the dedicated worker
// started by cs.ReazonSpeech.Transcriber.start(). The session snapshot the host
// observes lives in shared Storage as serialized Text, because a live
// 4D.SystemWorker and the CLI's nested event objects cannot be shared.
property sessionId : Text
property command : Text

Class constructor($sessionId : Text; $command : Text)
	This.sessionId:=$sessionId
	This.command:=$command

Function run()->$result : Object
	var $session : Object
	var $worker : 4D.SystemWorker
	var $options : Object
	var $callback; $control : Text
	var $error : Object
	var $running; $killed : Boolean
	var $timeout; $deadline : Integer

	$session:=This.session()
	If ($session=Null)
		return New object("ok"; False; "error"; New object("code"; "session_missing"; "message"; "Session state is unavailable"))
	End if
	$callback:=$session.callback
	// 4D only publishes stdout and exitCode for a process created with a
	// positive timeout, so "until stopped" becomes a large finite value.
	$timeout:=$session.timeout
	If ($timeout<1)
		$timeout:=86400
	End if
	$options:=New object("dataType"; "text"; "encoding"; "UTF-8"; "hideWindow"; True; "timeout"; $timeout; "currentDirectory"; $session.directory)
	$worker:=4D.SystemWorker.new(This.command; $options)
	If ($worker=Null)
		return This.finish("failed"; New object("code"; "launch_failed"; "message"; "4D could not create the streaming system worker"))
	End if
	$session.state:="running"
	This.save($session)
	$running:=True
	$killed:=False
	While ($running)
		// Only this process may write to the child's stdin, so the shared
		// control request is translated into a stdin command here.
		$control:=This.control()
		Case of 
			: ($control="stop")
				This.post($worker; "stop")
			: ($control="cancel")
				This.post($worker; "cancel")
			: ($control="kill")
				$worker.terminate()
				$killed:=True
				$running:=False
		End case 
		If ($running)
			// A bounded wait both yields to the child and refreshes exitCode;
			// it is the only status 4D updates while the process runs. wait()
			// takes seconds, and a pending stop is only seen between waits.
			DELAY PROCESS(Current process; 6)
			$worker.wait(0.1)
			If ($worker.exitCode#Null)
				$running:=False
			End if
		End if
	End while
	// 4D publishes standard output when the process terminates, so the NDJSON
	// stream is collected once the session has ended rather than line by line.
	// Tickcount is 1/60 s: 300 ticks bound the final status refresh at 5 seconds.
	$deadline:=Tickcount+300
	While (($worker.exitCode=Null) & (Tickcount<$deadline))
		DELAY PROCESS(Current process; 50)
	End while
	This.collect($worker; $session; $callback)
	If (($killed) & ($worker.exitCode#Null))
		// Terminating the child is the requested outcome, not a failure.
		return This.finish("cancelled"; Null)
	End if
	$error:=Null
	If (($worker.exitCode#Null) & ($worker.exitCode#0))
		$error:=New object("code"; "cli_error"; "message"; This.diagnostic($session); "details"; New object("exitCode"; $worker.exitCode))
	End if
	If (($error=Null) & ($worker.exitCode=Null) & ($session.reason=""))
		$error:=New object("code"; "process_terminated"; "message"; "The streaming process ended without a final event")
	End if
	If (($error=Null) & ($worker.errors#Null))
		$error:=New object("code"; "process_error"; "message"; "System worker execution failed"; "details"; $worker.errors)
	End if
	If (($error#Null) & ($session.reason#""))
		// A complete `stopped` event proves the session finished even when the
		// engine reports the child's options or exit status inconsistently.
		$error:=Null
	End if
	If (($error=Null) & ($session.state#"stopped") & ($session.state#"cancelled"))
		$session.state:="stopped"
	End if
	return This.finish(Choose(($error=Null); "stopped"; "failed"); $error)

// Sends one stdin command, tolerating a child that already exited.
Function post($worker : 4D.SystemWorker; $command : Text)
	var $previous : Text
	var $errors : Collection
	var CLI_LastErrors : Collection

	If ($worker.exitCode#Null)
		return 
	End if
	$previous:=Method called on error(ek local)
	CLI_LastErrors:=Null
	ON ERR CALL("_CaptureError"; ek local)
	// Control messages are NDJSON objects with a "cmd" verb, exactly like the
	// events the CLI writes back.
	$worker.postMessage("{\"cmd\":\""+$command+"\"}"+Char(10))
	ON ERR CALL($previous; ek local)
	This.setControl($command+"ing")

// Reads the serialized session snapshot the host process also observes.
Function session()->$session : Object
	If (Storage.RS_Sessions=Null)
		return Null
	End if
	If (Storage.RS_Sessions[This.sessionId]=Null)
		return Null
	End if
	return JSON Parse(Storage.RS_Sessions[This.sessionId].json)

// Publishes the snapshot back to shared Storage for the host process.
Function save($session : Object)
	var $slot : Object
	If (Storage.RS_Sessions=Null)
		return 
	End if
	$slot:=Storage.RS_Sessions[This.sessionId]
	If ($slot=Null)
		return 
	End if
	Use ($slot)
		$slot.json:=JSON Stringify($session)
	End use

Function control()->$control : Text
	If (Storage.RS_Sessions[This.sessionId]=Null)
		return ""
	End if
	return Storage.RS_Sessions[This.sessionId].control

Function setControl($action : Text)
	var $slot : Object
	If (Storage.RS_Sessions=Null)
		return 
	End if
	$slot:=Storage.RS_Sessions[This.sessionId]
	If ($slot=Null)
		return 
	End if
	Use ($slot)
		$slot.control:=$action
	End use

Function finish($state : Text; $error : Object)->$result : Object
	var $session : Object
	$session:=This.session()
	If ($session#Null)
		If ($error#Null)
			$session.state:="failed"
			$session.error:=$error
		Else 
			If ($session.state#"stopped")
				$session.state:=$state
			End if
		End if
		$session.finishedAt:=Timestamp
		This.save($session)
		This.setControl("")
	End if
	return New object("ok"; ($error=Null); "error"; $error; "session"; This.sessionId)

// Applies every NDJSON event the finished process wrote to standard output.
Function collect($worker : 4D.SystemWorker; $session : Object; $callback : Text)->$result : Object
	var $text; $line : Text
	var $lines : Collection
	var $payload : Variant
	var $previous : Text
	var $errors : Collection
	var CLI_LastErrors : Collection

	$text:=$worker.response
	If (Value type($text)#Is text)
		return New object("ok"; True)
	End if
	If ($text="")
		return New object("ok"; True)
	End if
	$lines:=Split string($text; "\n"; sk trimEnd)
	For each ($line; $lines)
		If ($line#"")
			$previous:=Method called on error(ek local)
			CLI_LastErrors:=Null
			ON ERR CALL("_CaptureError"; ek local)
			$payload:=JSON Parse($line)
			ON ERR CALL($previous; ek local)
			$errors:=CLI_LastErrors
			CLI_LastErrors:=Null
			If (($errors#Null) | (Value type($payload)#Is object))
				return New object("ok"; False; "error"; New object("code"; "invalid_protocol"; "message"; "Streaming output must be JSON objects"; "details"; New object("line"; $line; "errors"; $errors)))
			End if
			If ((Value type($payload.kind)=Is text) & (Value type($payload.protocol)=Is real))
				If ($payload.protocol=1)
					This.apply($payload; $session)
					If ($callback#"")
						This.notify($callback; $payload; $session)
						If ($session.callbackFailed=True)
							// Report a broken callback once, not once per event.
							$callback:=""
						End if
					End if
				End if
			End if
		End if
	End for each
	This.save($session)
	return New object("ok"; True)

// Hands one protocol event to the host's callback method.
//
// The second parameter of EXECUTE METHOD receives the called method's result, so
// the event must follow the "*" placeholder. A failing callback becomes a
// session warning: the transcript is already complete and must survive it.
Function notify($callback : Text; $event : Object; $session : Object)
	var $previous : Text
	var $errors : Collection
	var CLI_LastErrors : Collection

	$previous:=Method called on error(ek local)
	CLI_LastErrors:=Null
	ON ERR CALL("_CaptureError"; ek local)
	EXECUTE METHOD($callback; *; $event)
	ON ERR CALL($previous; ek local)
	$errors:=CLI_LastErrors
	CLI_LastErrors:=Null
	If ($errors#Null)
		$session.callbackFailed:=True
		$session.warnings.push("CALLBACK_FAILED")
	End if

// Folds one event into the session snapshot the host reads through status().
Function apply($event : Object; $session : Object)
	Case of 
		: ($event.kind="ready")
			$session.state:="listening"
			$session.ready:=New object("model"; $event.model.id; "language"; $event.language; "capabilities"; $event.capabilities; "engine"; $event.engine.name)
		: ($event.kind="status")
			$session.state:=$event.state
		: ($event.kind="final")
			$session.finals.push(New object("id"; $event.id; "text"; $event.text; "t0"; $event.t0; "t1"; $event.t1; "durationMs"; $event.durationMs; "language"; $event.language))
			$session.text:=$session.text+$event.text
			$session.language:=$event.language
		: ($event.kind="partial")
			$session.partial:=$event.text
		: ($event.kind="error")
			$session.error:=$event.error
			$session.state:="failed"
		: ($event.kind="stopped")
			$session.reason:=$event.reason
			$session.utterances:=$event.utterances
			// finish() sets finishedAt: a host waiting in stop() must not see
			// the session end before every event and callback is processed.
			$session.state:="stopped"
		: ($event.kind="stats")
			$session.stats:=New object("rtf"; $event.rtf; "audioSeconds"; $event.audioSeconds; "processedSeconds"; $event.processedSeconds; "utterances"; $event.utterances; "droppedSamples"; $event.droppedSamples; "queueMilliseconds"; $event.queueMilliseconds)
		: ($event.kind="warning")
			$session.warnings.push($event.code)
		Else 
			// speech events only frame utterance boundaries for the log.
	End case 
	$session.seq:=$event.seq
	$session.events.push(JSON Stringify($event))
	While ($session.events.length>200)
		$session.events.shift()
	End while

Function diagnostic($session : Object)->$message : Text
	var $stderr : Text
	$message:=""
	If (($session#Null) & ($session.error#Null))
		If (Value type($session.error.message)=Is text)
			$message:=$session.error.message
		End if
	End if
	If ($message="")
		$message:="Streaming process failed"
	End if
	return $message
