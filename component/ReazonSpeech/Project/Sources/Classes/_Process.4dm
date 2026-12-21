// Converts one supported argument into the Text the CLI receives: a File or
// Folder contributes its native path, everything else must already be Text.
Function text($value : Variant)->$argument : Text
	$argument:=""
	If (Value type($value)=Is text)
		$argument:=$value
	Else 
		If ((Value type($value)=Is object) & (OB Instance of($value; 4D.File)))
			If (Is Windows)
				$argument:=$value.platformPath
			Else 
				$argument:=$value.path
			End if
		End if
		If ((Value type($value)=Is object) & (OB Instance of($value; 4D.Folder)))
			If (Is Windows)
				$argument:=$value.platformPath
			Else 
				$argument:=$value.path
			End if
		End if
	End if
	return $argument

Function quote($argument : Text)->$quoted : Text
	var $i; $slashes; $j : Integer
	var $character : Text
	$quoted:="\""
	$slashes:=0
	For ($i; 1; Length($argument))
		$character:=Substring($argument; $i; 1)
		If (Is Windows)
			Case of
				: ($character="\\")
					$slashes+=1
				: ($character="\"")
					For ($j; 1; (2*$slashes)+1)
						$quoted+="\\"
					End for
					$quoted+="\""
					$slashes:=0
				Else
					For ($j; 1; $slashes)
						$quoted+="\\"
					End for
					$quoted+=$character
					$slashes:=0
			End case
		Else
			If (($character="\\") | ($character="\""))
				$quoted+="\\"
			End if
			$quoted+=$character
		End if
	End for
	For ($j; 1; 2*$slashes)
		$quoted+="\\"
	End for
	$quoted+="\""

Function execute($file : 4D.File; $arguments : Collection; $settings : Object)->$result : Object
	var $command; $argument : Text
	var $value : Variant
	var $options : Object
	var $previous : Text
	var $launchErrors : Collection
	var CLI_LastErrors : Collection
	var $worker : 4D.SystemWorker
	var $paused; $timeout : Integer
	If (($file=Null) | ($arguments=Null))
		return New object("ok"; False; "error"; New object("code"; "invalid_argument"; "message"; "Executable File and arguments Collection are required"))
	End if
	$command:=This.quote($file.path)
	For each ($value; $arguments)
		If ((Value type($value)#Is text) & (Value type($value)#Is object))
			return New object("ok"; False; "error"; New object("code"; "invalid_argument"; "message"; "Arguments must be Text, File or Folder"))
		End if
		$argument:=This.text($value)
		If ($argument="")
			If (Value type($value)#Is text)
				return New object("ok"; False; "error"; New object("code"; "invalid_argument"; "message"; "Arguments must be Text, File or Folder"))
			End if
		End if
		If (Position(Char(0); $argument; *)>0)
			return New object("ok"; False; "error"; New object("code"; "invalid_argument"; "message"; "NUL is not permitted in process arguments"))
		End if
		$command+=" "+This.quote($argument)
	End for each
	$timeout:=30
	If (OB Instance of($settings; 4D.Object))
		If ((Value type($settings.timeout)=Is real) | (Value type($settings.timeout)=Is integer) | (Value type($settings.timeout)=Is longint))
			If ($settings.timeout>0)
				$timeout:=$settings.timeout
			End if
		End if
	End if
	$options:=New object("dataType"; "text"; "encoding"; "UTF-8"; "hideWindow"; True; "timeout"; $timeout; "currentDirectory"; $file.parent)
	$previous:=Method called on error(ek local)
	CLI_LastErrors:=Null
	ON ERR CALL("_CaptureError"; ek local)
	$worker:=4D.SystemWorker.new($command; $options)
	ON ERR CALL($previous; ek local)
	$launchErrors:=CLI_LastErrors
	CLI_LastErrors:=Null
	If ($worker=Null)
		return New object("ok"; False; "error"; New object("code"; "launch_failed"; "message"; "4D could not create the system worker"; "details"; $launchErrors))
	End if
	$worker.closeInput()
	$worker.wait()
	// The engine can publish a worker's termination status just after wait()
	// returns for a process that exits immediately after its last write. Re-read
	// the status for a bounded time so a successful run is not reported as
	// process_terminated; a really killed or timed-out process keeps a Null
	// exit code and still fails the checks below.
	$paused:=0
	While (($worker.exitCode=Null) & ($paused<20))
		DELAY PROCESS(Current process; 6)
		$paused:=$paused+1
	End while
	$result:=New object("ok"; False; "stdout"; $worker.response; "stderr"; $worker.responseError; "exitCode"; $worker.exitCode)
	Case of
		: ($worker.errors#Null)
			$result.error:=New object("code"; "process_error"; "message"; "System worker execution failed"; "details"; $worker.errors)
		: ($worker.exitCode=Null)
			$result.error:=New object("code"; "process_terminated"; "message"; "Process did not exit normally (including timeout)")
		: ($worker.exitCode#0)
			$result.error:=New object("code"; "cli_error"; "message"; $worker.responseError)
		Else
			$result.ok:=True
	End case
