#DECLARE($file : 4D.File)->$status : Object
var $tool : cs.ReazonSpeech.Transcriber
$tool:=Speech_Tool
$status:=$tool.start(New object("source"; "file"; "audio"; $file; "language"; "ja"))
If ($status.ok)
	Repeat
		DELAY PROCESS(Current process; 10)
		$status:=$tool.status()
	Until (Not($status.running))
	$status.ok:=($status.state="stopped")
End if
