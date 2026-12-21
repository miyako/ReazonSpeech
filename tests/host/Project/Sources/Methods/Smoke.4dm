//%attributes = {"invisible":true}
var $ignored; $deadline : Integer
var $parameter; $name; $target : Text
var $folderPath; $modelId : Text
var $request; $result; $report; $status; $models; $state; $case : Object
var $tool : cs.ReazonSpeech.Transcriber
var $installed : Boolean
var $requestFile; $statusFile; $speech : 4D.File
var $assets : 4D.Folder
var $renamedExecutable : 4D.File
var $finals : Collection
var $invalid : Variant
var HOST_StatusFile : 4D.File
var HOST_Phase : Text
var HOST_PreviousHandler : Text
$ignored:=Get database parameter(User param value; $parameter)
If (Is Windows)
	$requestFile:=File($parameter; fk platform path)
Else
	$requestFile:=File($parameter; fk posix path)
End if
$request:=JSON Parse($requestFile.getText())
If (Is Windows)
	$statusFile:=File($request.status; fk platform path)
Else
	$statusFile:=File($request.status; fk posix path)
End if
$statusFile.setText("{\"success\":false,\"phase\":\"starting\"}")
HOST_StatusFile:=$statusFile
HOST_Phase:="constructor"
HOST_PreviousHandler:=Method called on error(ek local)
ON ERR CALL("Host_error"; ek local)
$target:="macOS-universal"
If (Is Windows)
	$target:="Windows-x64"
End if
$tool:=cs.ReazonSpeech.Transcriber.new($target; "")
$report:=New object("success"; True; "finished"; False; "cases"; New collection)
$report.compiled:=$tool._cli.compiled
HOST_Phase:="renamed executable"
If (Is Windows)
	$renamedExecutable:=File($request.executable; fk platform path)
Else
	$renamedExecutable:=File($request.executable; fk posix path)
End if
$report.renamedExecutable:=cs.ReazonSpeech._Process.new().execute($renamedExecutable; New collection("--version"))
If (Not($report.renamedExecutable.ok))
	$report.success:=False
End if
$case:=New object("value"; JSON Parse($report.renamedExecutable.stdout))
// The bundled executable must report this component's own version.
If ($case.value.version#"0.1.0")
	$report.success:=False
End if
If ($request.expectCompiled#$report.compiled)
	$report.success:=False
End if
HOST_Phase:="model"
// The fixture needs the pinned model and the speech sample it ships with. The
// component installs a missing model through the CLI, which verifies every
// pinned SHA256 before the model becomes usable.
$assets:=Folder(Get 4D folder(Database folder); fk platform path).folder("assets")
$speech:=$assets.file("speech-ja.wav")
$report.speech:=$speech.path
If (Not($speech.exists))
	$report.success:=False
	$report.speechMissing:=True
End if
$models:=$tool.models()
$report.models:=$models
$installed:=False
If ($models.ok)
	For each ($state; $models.value.models)
		If ($state.id=$tool.model)
			$installed:=$state.installed
		End if
	End for each
End if
$report.installed:=$installed
If (Not($installed))
	$report.install:=$tool.install($tool.model; Null)
	If (Not($report.install.ok))
		$report.success:=False
	End if
End if
HOST_Phase:="feature cases"
// Case 1: one-shot transcription of the bundled Japanese speech sample.
$result:=$tool.transcribe($speech; Null)
$report.cases.push($result)
If (Not($result.ok))
	$report.success:=False
End if
// Case 2: the registry surfaces the model this component decodes with.
$result:=$tool.models()
$report.cases.push($result)
If (Not($result.ok))
	$report.success:=False
End if
HOST_Phase:="streaming session"
$report.stream:=New object("started"; False; "text"; ""; "finals"; New collection)
$result:=$tool.start(New object("source"; "file"; "audio"; $speech))
$report.stream.start:=$result
If ($result.ok)
	$report.stream.started:=True
	$deadline:=Tickcount+10800
	Repeat 
		DELAY PROCESS(Current process; 100)
		$status:=$tool.status()
	Until (($status.state="stopped") | ($status.state="failed") | (Tickcount>$deadline))
	$status:=$tool.status()
	$report.stream.status:=$status
	$report.stream.state:=$status.state
	$report.stream.text:=$status.text
	$report.stream.reason:=$status.reason
	$report.stream.finals:=$status.finals
	$report.stream.warnings:=$status.warnings
	$report.stream.error:=$status.error
	$report.stream.stats:=$status.stats
	If ($status.state#"stopped")
		$report.success:=False
	End if
	If ($status.text="")
		$report.success:=False
	End if
	// stop() after the end of stream returns the settled snapshot instead of
	// waiting for a process that already exited.
	$report.stream.stop:=$tool.stop()
	If (Not($report.stream.stop.ok))
		$report.success:=False
	End if
Else 
	$report.success:=False
End if
HOST_Phase:="negative feature cases"
$report.missingAudio:=$tool.transcribe($assets.file("missing.wav"); Null)
If ($report.missingAudio.ok | ($report.missingAudio.error.code#"audio_not_found"))
	$report.success:=False
End if
$report.missingModel:=$tool.transcribe($speech; New object("model"; "not-a-registry-model"))
If ($report.missingModel.ok | ($report.missingModel.error.code#"MODEL_NOT_FOUND"))
	$report.success:=False
End if
$report.badSource:=$tool.start(New object("source"; "network"))
If ($report.badSource.ok | ($report.badSource.error.code#"invalid_argument"))
	$report.success:=False
End if
$report.fileSource:=cs.ReazonSpeech.Transcriber.new($target; "").start(New object("source"; "file"))
If ($report.fileSource.ok | ($report.fileSource.error.code#"invalid_argument"))
	$report.success:=False
End if
// A fresh instance stops whatever is still running and succeeds when idle.
$report.terminate:=cs.ReazonSpeech.Transcriber.new($target; "").terminate()
If (Not($report.terminate.ok) | ($report.terminate.remaining#0))
	$report.success:=False
End if
HOST_Phase:="malformed protocol"
$report.protocol:=$tool._decode(New object("ok"; True; "stdout"; "not json"; "stderr"; ""; "exitCode"; 0); "text")
If ($report.protocol.error.code#"invalid_protocol")
	$report.success:=False
End if
// A protocol version must be the number 1: a Boolean flag, an explicit null and
// non-object payloads are all rejected without becoming a decoded value.
$report.protocolTypes:=New collection
For each ($name; New collection("{\"protocol\":true,\"text\":\"invalid\"}"; "{\"protocol\":false,\"text\":\"invalid\"}"))
	$result:=$tool._decode(New object("ok"; True; "stdout"; $name; "stderr"; ""; "exitCode"; 0); "text")
	$report.protocolTypes.push($result)
	If ($result.ok | ($result.error.code#"invalid_protocol"))
		$report.success:=False
	End if
End for each
$report.protocolNull:=$tool._decode(New object("ok"; True; "stdout"; "{\"protocol\":null,\"text\":\"invalid\"}"; "stderr"; ""; "exitCode"; 0); "text")
If ($report.protocolNull.ok | ($report.protocolNull.error.code#"invalid_protocol"))
	$report.success:=False
End if
$report.protocolScalars:=New collection
For each ($name; New collection("true"; "false"; "[]"; "123"; "\"text\""))
	$result:=$tool._decode(New object("ok"; True; "stdout"; $name; "stderr"; ""; "exitCode"; 0); "text")
	$report.protocolScalars.push($result)
	If ($result.ok | ($result.error.code#"invalid_protocol"))
		$report.success:=False
	End if
End for each
HOST_Phase:="File argument"
// The feature call above passes a 4D.File; this checks the adapter's platform
// path conversion for a File and a Folder directly.
$result:=cs.ReazonSpeech._CLI.new("reazonspeech-cli"; $target).execute(New collection("transcribe"; "--model-id"; $tool.model; "--input"; $speech; "--format"; "json"))
$report.fileArgument:=$result
If (Not($result.ok))
	$report.success:=False
Else 
	If (Value type(JSON Parse($result.stdout).transcription.text)#Is text)
		$report.success:=False
	End if
End if
HOST_Phase:="Folder argument"
$result:=cs.ReazonSpeech._CLI.new("reazonspeech-cli"; $target).execute(New collection("models"; "list"; "--cache-dir"; $speech.parent))
$report.folderArgument:=$result
If (Not($result.ok))
	$report.success:=False
End if
HOST_Phase:="missing executable"
$result:=cs.ReazonSpeech._CLI.new("missing-cli"; $target).execute(New collection("--version"))
$report.missing:=$result
If ($result.error.code#"missing_executable")
	$report.success:=False
End if
$result:=cs.ReazonSpeech.Transcriber.new("unsupported-arm-target").doctor()
$report.unsupported:=$result
If ($result.error.code#"unsupported_architecture")
	$report.success:=False
End if
HOST_Phase:="launch failure"
$result:=cs.ReazonSpeech._Process.new().execute($requestFile; New collection)
$report.launch:=$result
If ($result.error.code#"launch_failed")
	$report.success:=False
End if
HOST_Phase:="scalar arguments"
$report.rejectedArguments:=New collection
For each ($invalid; New collection(123; 1.25; True; False; Null; Current date; Current time; New collection; New object))
	$result:=cs.ReazonSpeech._Process.new().execute($requestFile; New collection($invalid))
	$report.rejectedArguments.push(New object("type"; Value type($invalid); "result"; $result))
	If ($result.ok | ($result.error.code#"invalid_argument"))
		$report.success:=False
	End if
End for each
HOST_Phase:="NUL arguments"
$report.rejectedNul:=New collection
For each ($name; New collection(Char(0)+"prefix"; "middle"+Char(0)+"suffix"; "trailing"+Char(0)))
	$result:=cs.ReazonSpeech._Process.new().execute($requestFile; New collection($name))
	$report.rejectedNul.push($result)
	If ($result.ok | ($result.error.code#"invalid_argument"))
		$report.success:=False
	End if
End for each
$report.missingFile:=cs.ReazonSpeech._Process.new().execute(Null; New collection)
$report.missingArguments:=cs.ReazonSpeech._Process.new().execute($requestFile; Null)
If ($report.missingFile.ok | ($report.missingFile.error.code#"invalid_argument"))
	$report.success:=False
End if
If ($report.missingArguments.ok | ($report.missingArguments.error.code#"invalid_argument"))
	$report.success:=False
End if
HOST_Phase:="finish"
$report.finished:=True
ON ERR CALL(HOST_PreviousHandler; ek local)
$statusFile.setText(JSON Stringify($report))
HOST_StatusFile:=Null
HOST_Phase:=""
HOST_PreviousHandler:=""
QUIT 4D
