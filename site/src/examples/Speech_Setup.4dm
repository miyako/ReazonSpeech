#DECLARE()->$result : Object
var $tool : cs.ReazonSpeech.Transcriber
var $model : Object
$tool:=Speech_Tool
$result:=$tool.models()
If ($result.ok)
	$model:=$result.value.models.query("id = :1"; $tool.model).first()
	If (Not($model.installed))
		// About 160 MB, once per machine and user
		$result:=$tool.install($tool.model; New object("timeout"; 1800))
	End if
End if
