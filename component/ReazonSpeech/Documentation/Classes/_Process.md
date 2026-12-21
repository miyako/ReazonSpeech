# _Process (internal convention)

This adapter launches a standalone executable through `4D.SystemWorker`; it is
not a native 4D plug-in loader. Features requiring native 4D SDK integration
belong to the separate host-installed plug-in architecture, not a private
component backend.

`cs._Process.new().execute(file : 4D.File; arguments : Collection) : Object`
is the generic synchronous process adapter. Arguments must be Text, File or
Folder. File/Folder values are expanded to physical POSIX paths on macOS or
platform paths on Windows; NUL is rejected using exact string comparison.
Numeric, Boolean, Null, date/time and Collection values are rejected before
object-instance checks; plain Objects are also rejected. They return
`invalid_argument`, rather than raising a 4D object-type error or launching a process.

`quote(argument : Text) : Text` always quotes one argument. macOS double quotes
escape backslashes and quotes; Windows follows the CRT backslash-before-quote
and trailing-backslash rules. This is 4D command-line parsing, not a shell.
The executable is a physical POSIX File path as required by SystemWorker.
Native 4D round-trip tests, not shell tests, are necessary on each platform.

`execute(file; arguments; settings)` accepts
`settings.timeout` in seconds (default 30; `transcribe` passes 300, `install`
3600, a streaming session its session lifetime). The worker always gets a
positive timeout: a `4D.SystemWorker` created with `timeout:0` never publishes
`.response` or `.exitCode`, so a zero timeout is treated as the default.

Worker options are `dataType:"text"`, `encoding:"UTF-8"`, `hideWindow:true`,
and `currentDirectory:file.parent`. Input is closed immediately, then
`.wait()` completes. The adapter captures `.response` (stdout),
`.responseError` (stderr), `.exitCode` and `.errors` separately.
Nonempty stderr does not turn a zero exit code into failure. Missing/undefined
exitCode is abnormal termination, not zero.

The engine can publish a worker's status just after `wait()` returns for a
process that exits right after its last write, so `execute` re-reads `exitCode`
for a bounded two seconds before reporting `process_terminated`. A process that
was really killed or timed out keeps a Null exit code and still fails.

`text(value : Variant) : Text` converts one argument to the path form the CLI
needs on the current platform: POSIX on macOS, `.platformPath` on Windows. A
`4D.File` or `4D.Folder` keeps the caller's object type — only the string form
differs — which is why a File argument reaches the CLI as a native path on both
platforms.

Creation errors use `_CaptureError` and restore `Method called on error(ek local)`
immediately afterward. Diagnostic `Last errors` are returned, not swallowed.
There is no shared async queue/PID map or global handler. For binary feature
protocols, add a deliberately separate Blob mode rather than corrupting UTF-8 text.

`cs._Stream` is the asynchronous counterpart: it runs inside a 4D worker
process, owns the single `4D.SystemWorker` of one streaming session, forwards
`{"cmd":"stop"|"cancel"}` NDJSON control lines to the CLI's stdin and collects
the NDJSON protocol events when the process ends.
