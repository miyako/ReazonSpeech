#DECLARE()->$tool : cs.ReazonSpeech.Transcriber
var $target : Text
$target:="macOS-universal"
If (Is Windows)
	$target:="Windows-x64"
End if
$tool:=cs.ReazonSpeech.Transcriber.new($target; "")
