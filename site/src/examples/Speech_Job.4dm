#DECLARE($path : Text; $window : Integer)
var $result : Object
$result:=Speech_Read(File($path; fk platform path))
CALL FORM($window; "Speech_Done"; $result)
