#DECLARE($segments : Collection)->$srt : Text
var $segment : Object
var $n : Integer
For each ($segment; $segments)
	$n:=$n+1
	$srt:=$srt+String($n)+"\n"
	$srt:=$srt+Speech_Time($segment.start_ms)+" --> "+Speech_Time($segment.end_ms)+"\n"
	$srt:=$srt+$segment.text+"\n\n"
End for each
