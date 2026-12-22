#DECLARE($status : Object)
If ($status.ok)
	Form.text:=$status.finals.extract("text").join("\n")
Else
	Form.text:=$status.error.code+": "+$status.error.message
End if
