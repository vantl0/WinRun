on open theFiles
	repeat with f in theFiles
		launch_file(f)
	end repeat
end open

on run
	launch_file(choose file with prompt "Choose a Windows program (.exe)")
end run

on launch_file(f)
	try
		do shell script "/bin/bash " & quoted form of (POSIX path of (path to resource "run.sh")) & " " & quoted form of (POSIX path of f)
	on error errText
		display alert "WinRun could not open this file" message errText as critical
	end try
end launch_file
