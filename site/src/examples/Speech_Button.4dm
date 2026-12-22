var $name : Text
$name:=Select document(""; ".wav"; "Choose a WAV file"; 0)
If (OK=1)
	Form.text:="Transcribing..."
	CALL WORKER("speech"; "Speech_Job"; Document; Current form window)
End if
