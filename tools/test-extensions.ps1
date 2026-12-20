#requires -Version 5.1
# End-to-end verification for the example extension (auto_number).
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tools\test-extensions.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root

$exe = Join-Path $root 'build\MindMapC.E.V.exe'
$extDir = Join-Path $root 'build\ext-demo'
$dll = Join-Path $extDir 'auto_number.dll'
$tmp = Join-Path $root 'build\ext-verify'

if (-not (Test-Path -LiteralPath $exe)) {
    Write-Host "[FAIL] missing $exe; run build.bat first" -ForegroundColor Red
    exit 1
}
if (-not (Test-Path -LiteralPath $dll)) {
    Write-Host '[info] extension DLL missing, building sample extensions...'
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build-extensions.ps1')
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $dll)) {
        Write-Host '[FAIL] could not build auto_number.dll' -ForegroundColor Red
        exit 1
    }
}
if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
New-Item -ItemType Directory -Path $tmp -Force | Out-Null

$script:pass = 0
$script:fail = 0
function Check([bool]$ok, [string]$name) {
    if ($ok) { $script:pass++; Write-Host "  [PASS] $name" }
    else { $script:fail++; Write-Host "  [FAIL] $name" -ForegroundColor Red }
}
function RunApp([string[]]$arguments, [int]$timeoutMs = 30000) {
    $p = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $root -PassThru
    if (-not $p.WaitForExit($timeoutMs)) { $p.Kill(); return -999 }
    return $p.ExitCode
}
function Read-RootChildren([string]$file) {
    $d = Get-Content -LiteralPath $file -Raw -Encoding UTF8 | ConvertFrom-Json
    return @($d.centers[0].children | ForEach-Object { [string]$_.text })
}
function Join-Text([string[]]$texts) { return ($texts -join "`n") }

$module = 'com.mindmapcev.example.autonumber'
$base = Join-Path $tmp 'base.json'
$run = Join-Path $tmp 'run.json'
$undo = Join-Path $tmp 'undo.json'
$failed = Join-Path $tmp 'fail.json'

$rc = RunApp @('--demo', '--save-json', $base)
Check ($rc -eq 0) 'baseline --demo --save-json exits 0'
$baseChildren = Read-RootChildren $base
Check ($baseChildren.Count -ge 3) 'baseline has children'

$rc = RunApp @('--demo', '--extensions-dir', $extDir, '--select-node', '产品发布计划',
    '--run-ext-command', "${module}:number-children", '--save-json', $run)
Check ($rc -eq 0) 'extension command exits 0'
$runChildren = Read-RootChildren $run
Check ($runChildren.Count -eq $baseChildren.Count -and ($runChildren[0] -like '1. *')) 'number-children numbers direct children'
Check (($runChildren | Where-Object { $_ -notmatch '^\d+\. ' }).Count -eq 0) 'all children numbered'

$rc = RunApp @('--demo', '--extensions-dir', $extDir, '--select-node', '产品发布计划',
    '--run-ext-command', "${module}:number-children", '--run-ext-command', 'mm:edit.undo',
    '--save-json', $undo)
Check ($rc -eq 0) 'extension command + undo exits 0'
$undoChildren = Read-RootChildren $undo
Check ((Join-Text $undoChildren) -eq (Join-Text $baseChildren)) 'undo restores original document'

$rc = RunApp @('--demo', '--extensions-dir', $extDir, '--select-node', '产品发布计划',
    '--run-ext-command', "${module}:number-children-fail", '--save-json', $failed)
Check ($rc -ne 0) 'failing extension command exits non-zero'
$failChildren = Read-RootChildren $failed
Check ((Join-Text $failChildren) -eq (Join-Text $baseChildren)) 'failed command rolls back document'

# Save veto: copy base to veto.json, arm veto then save-now; file must stay unchanged.
$veto = Join-Path $tmp 'veto.json'
Copy-Item -LiteralPath $base -Destination $veto -Force
$before = (Get-FileHash -LiteralPath $veto -Algorithm SHA256).Hash
$rc = RunApp @($veto, '--extensions-dir', $extDir,
    '--run-ext-command', "${module}:arm-veto-save",
    '--run-ext-command', "${module}:save-now")
$after = (Get-FileHash -LiteralPath $veto -Algorithm SHA256).Hash
Check ($rc -ne 0) 'save veto exits non-zero'
Check ($before -eq $after) 'save veto leaves file untouched'

Write-Host ''
Write-Host ("Extension verification: {0} passed, {1} failed" -f $script:pass, $script:fail)
if ($script:fail -eq 0) { Write-Host 'All extension checks passed.' -ForegroundColor Green }
exit $(if ($script:fail -eq 0) { 0 } else { 1 })
