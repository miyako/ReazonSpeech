#DECLARE($folder : 4D.Folder)->$report : Collection
var $file : 4D.File
var $status : Object
$report:=New collection
For each ($file; $folder.files().query("extension = :1"; ".wav"))
	$status:=Speech_Read($file)
	If ($status.ok)
		$folder.file($file.name+".txt").setText($status.finals.extract("text").join("\n"))
		$folder.file($file.name+".srt").setText(Speech_Srt($status.finals))
		$report.push(New object("file"; $file.fullName; "utterances"; $status.finals.length))
	Else
		$report.push(New object("file"; $file.fullName; "error"; $status.error.code))
	End if
End for each
