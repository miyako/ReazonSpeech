#DECLARE($file : 4D.File)->$result : Object
$result:=Speech_Tool.transcribe($file; New object("language"; "ja"))
