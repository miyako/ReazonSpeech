//%attributes = {"invisible":true,"shared":true}
// Callback of the streaming cases. The component's worker process calls it once
// per protocol event; the fixture compares this log with the session snapshot.
#DECLARE($event : Object)
var $events : Collection
If (Storage.HOST_Events=Null)
	Use (Storage)
		Storage.HOST_Events:=New shared collection
	End use
End if
$events:=Storage.HOST_Events
Use ($events)
	If ($event=Null)
		$events.push("empty")
	Else
		$events.push(String($event.kind))
	End if
End use
