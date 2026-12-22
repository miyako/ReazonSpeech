#DECLARE($finals : Collection)->$srt : Text
var $final : Object
var $n : Integer
For each ($final; $finals)
	$n:=$n+1
	$srt:=$srt+String($n)+"\n"
	$srt:=$srt+Speech_Time($final.t0)+" --> "+Speech_Time($final.t1)+"\n"
	$srt:=$srt+$final.text+"\n\n"
End for each
