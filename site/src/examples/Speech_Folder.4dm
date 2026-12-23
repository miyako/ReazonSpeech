#DECLARE($folder : 4D.Folder)->$report : Collection
var $file : 4D.File
var $result : Object
var $segments : Collection
$report:=New collection
For each ($file; $folder.files().query("extension in :1"; New collection(".wav"; ".mp3"; ".flac")))
	$result:=Speech_Read($file)
	If ($result.ok)
		$segments:=$result.value.segments
		$folder.file($file.name+".txt").setText($segments.extract("text").join("\n"))
		$folder.file($file.name+".srt").setText(Speech_Srt($segments))
		$report.push(New object("file"; $file.fullName; "segments"; $segments.length))
	Else
		$report.push(New object("file"; $file.fullName; "error"; $result.error.code))
	End if
End for each
