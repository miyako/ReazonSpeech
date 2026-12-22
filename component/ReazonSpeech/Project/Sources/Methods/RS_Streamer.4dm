//%attributes = {"invisible":true}
// Dedicated worker process that owns one streaming `serve` system worker.
//
// The host never calls this method directly: cs.ReazonSpeech.Transcriber.start()
// messages it through CALL WORKER with the shared session identifier and the
// quoted command line built by the component.
var $sessionId; $command; $previous : Text
var $stream : cs._Stream
var $session : Object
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
$stream:=cs._Stream.new($sessionId; $command)
$stream.run()
ON ERR CALL($previous; ek local)
$errors:=CLI_LastErrors
CLI_LastErrors:=Null
$session:=$stream.session()
If (($errors#Null) & ($session.finishedAt=Null))
	// A runtime abort must not leave a session that looks alive forever: the
	// host's stop()/terminate() would wait for a process that is already gone.
	// finish() writes the serialized snapshot that status() and stop() read.
	$stream.finish("failed"; New object("code"; "worker_error"; "message"; "The streaming worker failed"; "details"; $errors))
End if
