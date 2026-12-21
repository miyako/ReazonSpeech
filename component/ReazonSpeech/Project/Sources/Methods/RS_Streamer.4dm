//%attributes = {"invisible":true}
// Dedicated worker process that owns one streaming `serve` system worker.
//
// The host never calls this method directly: cs.ReazonSpeech.Transcriber.start()
// messages it through CALL WORKER with the shared session identifier and the
// quoted command line built by the component.
var $sessionId; $command; $previous : Text
var $result : Object
var $errors : Collection
var CLI_LastErrors : Collection
$sessionId:=$1
$command:=$2
If (Storage.RS_Sessions=Null)
	return 
End if
If (Storage.RS_Sessions[$sessionId]=Null)
	return 
End if
$previous:=Method called on error(ek local)
CLI_LastErrors:=Null
ON ERR CALL("_CaptureError"; ek local)
$result:=cs._Stream.new($sessionId; $command).run()
ON ERR CALL($previous; ek local)
$errors:=CLI_LastErrors
CLI_LastErrors:=Null
If ($errors#Null)
	// A runtime abort must not leave a session that looks alive forever: the
	// host's stop()/terminate() would wait for a process that is already gone.
	Use (Storage)
		If (Storage.RS_Sessions[$sessionId]#Null)
			Storage.RS_Sessions[$sessionId].state:="failed"
			Storage.RS_Sessions[$sessionId].error:=New shared object("code"; "worker_error"; "message"; "The streaming worker failed"; "details"; JSON Stringify($errors))
			Storage.RS_Sessions[$sessionId].finishedAt:=Timestamp
			Storage.RS_Sessions[$sessionId].running:=False
			Storage.RS_Sessions[$sessionId].control:=""
		End if
	End use
End if
