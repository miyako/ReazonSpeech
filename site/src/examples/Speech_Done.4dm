#DECLARE($result : Object)
If ($result.ok)
	Form.text:=$result.value.segments.extract("text").join("\n")
Else
	Form.text:=$result.error.code+": "+$result.error.message
End if
