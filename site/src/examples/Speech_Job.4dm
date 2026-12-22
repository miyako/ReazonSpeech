#DECLARE($path : Text; $window : Integer)
var $status : Object
$status:=Speech_Read(File($path; fk platform path))
CALL FORM($window; "Speech_Done"; $status)
