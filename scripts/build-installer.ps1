[CmdletBinding()]
param(
    [string]$BuildDir,
    [string]$StageDir,
    [string]$OutputDir,
    [string]$ThirdPartyNoticesDir,
    [string]$CMake = 'cmake.exe',
    [string]$ISCC = "${env:ProgramFiles(x86)}/Inno Setup 6/ISCC.exe"
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$version = (Get-Content -Raw -LiteralPath (Join-Path $repo 'VERSION')).Trim()
if (-not $BuildDir) { $BuildDir = Join-Path $repo 'build/stemtex-ninja' }
if (-not $StageDir) { $StageDir = Join-Path $repo "dist/package-stage/StemTeX-$version" }
if (-not $OutputDir) { $OutputDir = Join-Path $repo 'dist/installer' }
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$StageDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($StageDir)
$OutputDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDir)
if (Test-Path -LiteralPath $StageDir) { throw "Package stage already exists. Choose a fresh -StageDir: $StageDir" }
$CMake = (Get-Command -CommandType Application $CMake).Source
$ISCC = (Get-Command -CommandType Application $ISCC).Source
$notices = $null
if ($ThirdPartyNoticesDir) {
    $notices = Get-Item -LiteralPath $ThirdPartyNoticesDir
    if (-not $notices.PSIsContainer) { throw "ThirdPartyNoticesDir must be a directory" }
}
New-Item -ItemType Directory -Path $StageDir | Out-Null

& $CMake --install $BuildDir --config Release --prefix $StageDir
if ($LASTEXITCODE -ne 0) { throw "CMake application install failed ($LASTEXITCODE)" }
& $CMake --install $BuildDir --config Release --prefix $StageDir --component LuaHBTeX
if ($LASTEXITCODE -ne 0) { throw "CMake LuaHBTeX component install failed ($LASTEXITCODE)" }
if ($notices) {
    Copy-Item -LiteralPath $notices.FullName -Destination (Join-Path $StageDir 'licenses') -Recurse
}

$runtime = Join-Path $StageDir 'runtime'
if ((Get-Content -Raw -LiteralPath (Join-Path $runtime 'VERSION')).Trim() -ne $version) {
    throw "Staged VERSION does not match $version"
}

# Use the toolset's matching runtime to set the installer prerequisite. These
# app-local developer-stage files must not reach the release package.
$coreCrtNames = 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'
$vcRedistVersion = $null
foreach ($directory in 'gui', 'runtime/bin/sdk', 'runtime/bin/windows') {
    $crtNames = $coreCrtNames
    if ($directory -eq 'gui') { $crtNames += 'msvcp140_1.dll', 'msvcp140_2.dll' }
    foreach ($name in $crtNames) {
        $file = Get-Item -LiteralPath (Join-Path (Join-Path $StageDir $directory) $name)
        $info = $file.VersionInfo
        $fileVersion = [version]::new($info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart, $info.FilePrivatePart)
        if ($fileVersion.Major -ne 14 -or ($vcRedistVersion -and $fileVersion -ne $vcRedistVersion)) {
            throw "Unexpected Visual C++ runtime version $fileVersion in $($file.FullName)"
        }
        $vcRedistVersion = $fileVersion
        Remove-Item -LiteralPath $file.FullName
    }
}
$bundledCrt = Get-ChildItem -LiteralPath $StageDir -File -Recurse | Where-Object {
    $_.Name -match '^(?:msvcp140|vcruntime140|concrt140|vccorlib140).*\.dll$|^vc_?redist.*\.exe$'
} | Select-Object -First 1
if ($bundledCrt) { throw "The release stage includes a Microsoft Visual C++ runtime file: $($bundledCrt.FullName)" }

# Build from the staged macro tree, even when the optional prebuilt format is older.
$bin = Join-Path $runtime 'bin/windows'
$workName = 'installer-format-' + [guid]::NewGuid().ToString('N')
$work = [IO.Path]::GetFullPath((Join-Path $BuildDir $workName))
New-Item -ItemType Directory -Path $work | Out-Null
$start = New-Object System.Diagnostics.ProcessStartInfo
$start.UseShellExecute = $false
$start.FileName = Join-Path $bin 'xetexdaemon.exe'
$start.WorkingDirectory = $work
$start.Arguments = '-ini -etex -jobname=xelatexdaemon -interaction=nonstopmode -halt-on-error -output-directory=. xelatex.ini'
$start.EnvironmentVariables.Clear()
foreach ($name in 'SystemRoot','SystemDrive','WINDIR','TEMP','TMP','USERPROFILE','LOCALAPPDATA','APPDATA') {
    $value = [Environment]::GetEnvironmentVariable($name)
    if ($value) { $start.EnvironmentVariables[$name] = $value }
}
$start.EnvironmentVariables['PATH'] = "$bin;$env:SystemRoot\System32"
$start.EnvironmentVariables['TEXMFROOT'] = $runtime
$start.EnvironmentVariables['TEXMFCNF'] = Join-Path $runtime 'texmf-dist/web2c'
$start.EnvironmentVariables['TEXMFDIST'] = Join-Path $runtime 'texmf-dist'
$start.EnvironmentVariables['ICU_DATA'] = Join-Path $bin 'icu-data'
$start.EnvironmentVariables['FONTCONFIG_PATH'] = Join-Path $runtime 'texmf-var/fonts/conf'
$start.EnvironmentVariables['XE_FONTCONFIG_PATH'] = $start.EnvironmentVariables['FONTCONFIG_PATH']
$process = [Diagnostics.Process]::Start($start)
try {
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { throw "XeTeX format generation failed ($($process.ExitCode)). See $work/xelatexdaemon.log" }
} finally {
    $process.Dispose()
}
$formatDir = Join-Path $runtime 'texmf-var/web2c/xetex'
New-Item -ItemType Directory -Force -Path $formatDir | Out-Null
Copy-Item -LiteralPath (Join-Path $work 'xelatexdaemon.fmt') -Destination $formatDir -Force
if ([IO.Path]::GetDirectoryName($work) -ne $BuildDir.TrimEnd('\','/') -or [IO.Path]::GetFileName($work) -ne $workName) {
    throw "Unexpected temporary format directory: $work"
}
Remove-Item -LiteralPath $work -Recurse -Force

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
Write-Host "Microsoft Visual C++ Redistributable (x64) prerequisite: $vcRedistVersion"
& $ISCC "/DSourceDir=$StageDir" "/DOutputDir=$OutputDir" "/DAppVersion=$version" `
    "/DRequiredVCRedistVersion=$vcRedistVersion" (Join-Path $repo 'installer/stemtex.iss')
if ($LASTEXITCODE -ne 0) { throw "Inno Setup compilation failed ($LASTEXITCODE)" }
Write-Host "Installer: $(Join-Path $OutputDir "StemTeX-$version-Setup.exe")"
