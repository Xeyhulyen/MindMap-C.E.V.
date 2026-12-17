#requires -Version 5.1
# 构建 MindMap Builder（找到 MSVC 后依次编译应用与自测程序）
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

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
    foreach ($root in @("$env:ProgramFiles\Microsoft Visual Studio", "${env:ProgramFiles(x86)}\Microsoft Visual Studio")) {
        if (Test-Path $root) {
            $found = Get-ChildItem -LiteralPath $root -Recurse -Filter vcvars64.bat -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($found) { $vcvars = $found.FullName; break }
        }
    }
}
if (-not $vcvars) {
    Write-Host '[错误] 未找到 Visual Studio 的 C++ 生成工具。' -ForegroundColor Red
    Write-Host '       请安装 Visual Studio 并勾选「使用 C++ 的桌面开发」工作负载。'
    exit 1
}
Write-Host "      使用 $vcvars"

New-Item -ItemType Directory -Force -Path build, build\app-obj, build\test-obj | Out-Null

function Invoke-Msvc {
    param([string]$Body, [string]$Label)
    $cmd = "`"$vcvars`" >nul 2>&1 && cd /d `"$PSScriptRoot`" && $Body"
    cmd /c $cmd
    if ($LASTEXITCODE -ne 0) {
        Write-Host "[错误] $Label 失败（退出码 $LASTEXITCODE）" -ForegroundColor Red
        exit $LASTEXITCODE
    }
}

Write-Host '[2/3] 编译资源与应用...'
$appBody = 'rc /nologo /c 65001 /fo build\app.res src\app.rc && ' +
    'cl /nologo /std:c++20 /EHsc /MT /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /I src ' +
    'src\json.cpp src\model.cpp src\render.cpp src\app.cpp src\main.cpp build\app.res ' +
    '/Fe:build\MindMapBuilder.exe /Fo:build\app-obj\ ' +
    '/link /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib gdiplus.lib shell32.lib ' +
    'comdlg32.lib ole32.lib shlwapi.lib comctl32.lib'
Invoke-Msvc -Body $appBody -Label '应用编译'

Write-Host '[3/3] 编译自测程序...'
$testBody = 'cl /nologo /std:c++20 /EHsc /MT /O2 /utf-8 /DUNICODE /D_UNICODE /I src ' +
    'src\json.cpp src\model.cpp src\selftest.cpp /Fe:build\selftest.exe /Fo:build\test-obj\ ' +
    '/link gdiplus.lib user32.lib shell32.lib'
Invoke-Msvc -Body $testBody -Label '自测程序编译'

Write-Host ''
Write-Host '构建完成：build\MindMapBuilder.exe' -ForegroundColor Green
Write-Host '运行测试：test.bat'
Write-Host '启动应用：run.bat'
exit 0
