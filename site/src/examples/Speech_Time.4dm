#DECLARE($ms : Integer)->$time : Text
$time:=String($ms\3600000; "00")+":"
$time:=$time+String(($ms\60000)%60; "00")+":"
$time:=$time+String(($ms\1000)%60; "00")+","
$time:=$time+String($ms%1000; "000")
