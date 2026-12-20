#requires -Version 5.1
# 构建 samples\extensions\* 下的示例/测试扩展到 build\ext-demo\（独立 DLL，不计入主 exe 体积）。
# 用法：powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-extensions.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root

Write-Host '[1/3] 查找 Visual Studio C++ 生成工具...'
$vcvars = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
    if ($vs) {
        $candidate = Join-Path ($vs | Select-Object -First 1).Trim() 'VC\Auxiliary\Build\vcvars64.bat'
        if (Test-Path $candidate) { $vcvars = $candidate }
    }
}
if (-not $vcvars) {
    foreach ($rootDir in @("$env:ProgramFiles\Microsoft Visual Studio", "${env:ProgramFiles(x86)}\Microsoft Visual Studio")) {
        if (Test-Path $rootDir) {
            $found = Get-ChildItem -LiteralPath $rootDir -Recurse -Filter vcvars64.bat -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($found) { $vcvars = $found.FullName; break }
        }
    }
}
if (-not $vcvars) {
    Write-Host '[错误] 未找到 Visual Studio 的 C++ 生成工具。' -ForegroundColor Red
    exit 1
}
Write-Host "      使用 $vcvars"

$sampleRoot = Join-Path $root 'samples\extensions'
$outDir = Join-Path $root 'build\ext-demo'
$objDir = Join-Path $root 'build\ext-obj'
New-Item -ItemType Directory -Force -Path $outDir, $objDir | Out-Null

$dirs = Get-ChildItem -LiteralPath $sampleRoot -Directory -ErrorAction SilentlyContinue | Sort-Object Name
if (-not $dirs -or $dirs.Count -eq 0) {
    Write-Host '[错误] samples\extensions 下没有示例扩展。' -ForegroundColor Red
    exit 1
}

$built = 0
foreach ($d in $dirs) {
    $name = $d.Name
    $src = Join-Path $d.FullName ($name + '.cpp')
    if (-not (Test-Path -LiteralPath $src)) {
        Write-Host "      [跳过] $name：未找到 $name.cpp"
        continue
    }
    Write-Host "[2/3] 编译扩展 $name ..."
    $dll = Join-Path $outDir ($name + '.dll')
    $obj = Join-Path $objDir ($name + '.obj')
    $body = "`"$vcvars`" >nul 2>&1 && cd /d `"$root`" && " +
        "cl /nologo /std:c++20 /EHsc /MT /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /LD /I src " +
        "`"$src`" /Fe:`"$dll`" /Fo:`"$obj`""
    cmd /c $body
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[错误] 扩展 $name 编译失败（退出码 $LASTEXITCODE）" -ForegroundColor Red
        exit $LASTEXITCODE
    }
    if (-not (Test-Path -LiteralPath $dll)) {
        Write-Host "[错误] 未生成 $dll" -ForegroundColor Red
        exit 1
    }
    $size = (Get-Item -LiteralPath $dll).Length
    $exp = cmd /c "`"$vcvars`" >nul 2>&1 && cd /d `"$root`" && dumpbin /nologo /exports `"$dll`"" 2>$null | Select-String 'MindMapExt_GetModule'
    if (-not $exp) {
        Write-Host "[错误] $name.dll 缺少导出入口 MindMapExt_GetModule" -ForegroundColor Red
        exit 1
    }
    Write-Host ("      -> build\ext-demo\{0}.dll（{1:N0} 字节，导出 MindMapExt_GetModule）" -f $name, $size) -ForegroundColor Green
    $built++
}

Write-Host "[3/3] 完成：构建 $built 个扩展到 build\ext-demo\"
Write-Host '加载验证：build\MindMapC.E.V.exe --demo --extensions-dir build\ext-demo'
Write-Host '自动验证：powershell -NoProfile -ExecutionPolicy Bypass -File tools\test-extensions.ps1'
exit 0
