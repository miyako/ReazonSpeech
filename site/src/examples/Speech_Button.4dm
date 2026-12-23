var $name : Text
$name:=Select document(""; ".wav;.mp3;.flac"; "Choose a recording"; 0)
If (OK=1)
	Form.text:="Transcribing..."
	CALL WORKER("speech"; "Speech_Job"; Document; Current form window)
End if
