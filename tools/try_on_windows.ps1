# Installs Tree MD silently, opens a new vault with it, takes a picture of the screen, closes the window and uninstalls it.
# Fails if one of these steps does not do what it should. For the tests on GitHub; on a computer that Tree MD is used on, it
# would update and then remove that installation, so it refuses to work there.
#
# -OpenGL: a folder with the opengl32.dll and libgallium_wgl.dll of Mesa, which draw with the processor. A computer without a
# graphics card, such as those of GitHub, has no OpenGL 3.3 of its own. They lie beside the program only while it runs here.
param([Parameter(Mandatory)][string]$Setup, [string]$Picture, [string]$OpenGL)
$ErrorActionPreference = 'Stop'

$home_ = Join-Path $env:LOCALAPPDATA 'Programs\Tree MD'
if (Test-Path $home_) { throw "$home_ is there already." }
# An installation in another folder is told by the registry only, and the installer would go into that folder. The key is the
# one of packaging/windows/installer.nsi; any trace of it is enough to stop.
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Tree MD'
if (Test-Path $key) { throw "Tree MD is installed already, in '$((Get-ItemProperty $key).InstallLocation)'." }
$work = Join-Path ([IO.Path]::GetTempPath()) ('tree-md-' + [guid]::NewGuid())
New-Item -ItemType Directory $work | Out-Null

$run = Start-Process $Setup '/S' -PassThru -Wait
if ($run.ExitCode -ne 0) { throw "The installer ended with $($run.ExitCode)." }
$program = Join-Path $home_ 'tree-md.exe'
foreach ($file in 'tree-md.exe', 'libcurl-x64.dll', 'SDL3.dll', 'uninstall.exe', 'fonts\NotoEmoji-Regular.ttf') {
    if (-not (Test-Path (Join-Path $home_ $file))) { throw "The installer has not written $file." }
}

$drawing = 'opengl32.dll', 'libgallium_wgl.dll'
if ($OpenGL) {
    foreach ($file in $drawing) { Copy-Item (Join-Path $OpenGL $file) $home_ }
    $env:GALLIUM_DRIVER = 'llvmpipe'
}
$vault = Join-Path $work 'vault'
$errors = Join-Path $work 'errors.txt'
$app = Start-Process $program "`"$vault`"" -PassThru -RedirectStandardError $errors
function Stop-Trial([string]$why) {
    if (-not $app.HasExited) { $app.Kill(); $app.WaitForExit() }
    throw "$why It wrote: $(Get-Content $errors -Raw)"
}
$database = Join-Path $vault 'tree-md.sqlite3'
for ($i = 0; $i -lt 60 -and -not $app.HasExited; $i++) {
    Start-Sleep 1
    $app.Refresh()
    if ($app.MainWindowHandle -ne 0 -and (Test-Path $database)) { break }
}
if ($app.HasExited) { Stop-Trial "Tree MD ended by itself with $($app.ExitCode)." }
if (-not (Test-Path $database)) { Stop-Trial 'There is no vault.' }
if ($app.MainWindowHandle -eq 0) { Stop-Trial 'There is no window.' }
Start-Sleep 8
if ($Picture) {
    Add-Type -AssemblyName System.Windows.Forms, System.Drawing
    $screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bitmap = [System.Drawing.Bitmap]::new($screen.Width, $screen.Height)
    [System.Drawing.Graphics]::FromImage($bitmap).CopyFromScreen($screen.Location, [System.Drawing.Point]::Empty, $screen.Size)
    $bitmap.Save($Picture)
}
$app.Refresh()
if ($app.HasExited) { Stop-Trial "Tree MD ended by itself with $($app.ExitCode)." }
Write-Output "The window is called '$($app.MainWindowTitle)'."
if (-not $app.CloseMainWindow()) { throw 'The window does not take the wish to close it.' }
if (-not $app.WaitForExit(20000)) { $app.Kill(); throw 'The window was not closed.' }
if ($app.ExitCode -ne 0) { throw "Tree MD ended with $($app.ExitCode)." }

if ($OpenGL) { foreach ($file in $drawing) { Remove-Item (Join-Path $home_ $file) } }

# The uninstaller works in a copy of itself, so it is waited for the result and not for the process.
Start-Process (Join-Path $home_ 'uninstall.exe') '/S' -Wait
for ($i = 0; $i -lt 30 -and ((Test-Path $home_) -or (Test-Path $key)); $i++) { Start-Sleep 1 }
if (Test-Path $key) { throw 'Uninstalling has left its key in the registry.' }
if (Test-Path $home_) { throw "Uninstalling has left $((Get-ChildItem $home_ -Recurse -Name) -join ', ')." }
if (-not (Test-Path $database)) { throw 'Uninstalling has removed a vault.' }
Remove-Item $work -Recurse
Write-Output 'Installed, started, closed and uninstalled.'
