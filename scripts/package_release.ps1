param(
    [string]$BuildDir = "build-release",
    [string]$OutDir = "dist/GameMaker-Qt",
    [string]$QtPrefix = "",
    [switch]$SkipBuild,
    [switch]$NoArchive,
    [switch]$Use7z,
    [switch]$NoRuntime,
    [switch]$AllPlatforms
)

$ErrorActionPreference = "Stop"
$env:VSLANG = "1033" # Ensure English MSVC /showIncludes so Ninja header dependency tracking stays accurate on all locales
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $RepoRoot

function Find-QtPrefix {
    param([string]$Explicit)
    if ($Explicit) {
        if (Test-Path (Join-Path $Explicit "bin\windeployqt.exe")) {
            return (Resolve-Path $Explicit).Path
        }
        $up3 = Join-Path $Explicit "..\..\.."
        if (Test-Path (Join-Path $up3 "bin\windeployqt.exe")) {
            return (Resolve-Path $up3).Path
        }
    }
    $cmd = Get-Command windeployqt -ErrorAction SilentlyContinue
    if ($cmd) {
        return (Split-Path (Split-Path $cmd.Source -Parent) -Parent)
    }
    $cands = Get-ChildItem "C:\Qt\*\msvc*_64" -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending
    foreach ($c in $cands) {
        if (Test-Path (Join-Path $c.FullName "bin\windeployqt.exe")) {
            return $c.FullName
        }
    }
    throw "Unable to locate Qt6 installation (windeployqt.exe). Pass -QtPrefix C:\Qt\6.x.x\msvc2022_64."
}

function Find-VcVars64 {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($inst) {
            $vc = Join-Path $inst "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $vc) { return $vc }
        }
    }
    $fallbacks = @(
        "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    )
    foreach ($p in $fallbacks) {
        if (Test-Path $p) { return $p }
    }
    throw "Unable to locate Visual Studio vcvars64.bat."
}

$QtRoot = Find-QtPrefix -Explicit $QtPrefix
$WinDeployQt = Join-Path $QtRoot "bin\windeployqt.exe"
Write-Host "Using Qt6: $QtRoot"

# 1. Configure & build Release + LTCG binaries
if (-not $SkipBuild) {
    $VcVars = Find-VcVars64
    Write-Host "Building LTCG Release binaries into '$BuildDir'..."
    $cfgCmd = "`"$VcVars`" >nul && cmake -S `"$RepoRoot`" -B `"$BuildDir`" -G Ninja -DCMAKE_BUILD_TYPE=Release -DGMIDE_ENABLE_LTCG=ON -DCMAKE_PREFIX_PATH=`"$QtRoot`" && cmake --build `"$BuildDir`" --target GameMakerQt gm_compiler -j"
    cmd /c $cfgCmd
    if ($LASTEXITCODE -ne 0) {
        throw "Release build failed with exit code $LASTEXITCODE."
    }
}

$IdeExe = Join-Path $BuildDir "GameMaker-Qt.exe"
$CliExe = Join-Path $BuildDir "gm-compiler.exe"
if (-not (Test-Path $IdeExe)) { throw "Missing $IdeExe" }
if (-not (Test-Path $CliExe)) { throw "Missing $CliExe" }

# 2. Populate fresh clean output directory
if (Test-Path $OutDir) {
    Remove-Item $OutDir -Recurse -Force
}
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

Copy-Item $IdeExe $OutDir
Copy-Item $CliExe $OutDir
Copy-Item -Recurse (Join-Path $RepoRoot "resources") (Join-Path $OutDir "resources")
New-Item -ItemType Directory -Path (Join-Path $OutDir "extensions") -Force | Out-Null

if (-not $NoRuntime) {
    $repoRuntime = Join-Path $RepoRoot "runtime"
    if ($AllPlatforms -and (Test-Path $repoRuntime)) {
        Copy-Item -Recurse $repoRuntime (Join-Path $OutDir "runtime")
    } else {
        $gm8Win = Join-Path $repoRuntime "gm8\windows"
        $gmsWin = Join-Path $repoRuntime "gms\windows"
        if (Test-Path $gm8Win) {
            New-Item -ItemType Directory -Path (Join-Path $OutDir "runtime\gm8") -Force | Out-Null
            Copy-Item -Recurse $gm8Win (Join-Path $OutDir "runtime\gm8\windows")
        }
        if (Test-Path $gmsWin) {
            New-Item -ItemType Directory -Path (Join-Path $OutDir "runtime\gms") -Force | Out-Null
            Copy-Item -Recurse $gmsWin (Join-Path $OutDir "runtime\gms\windows")
        }
    }
}

# 3. Deploy minimal Qt6 runtime (omit --no-svg since minimal qtbase-only installs lack qtsvg; Step 4 strips Qt6Svg if present)
Write-Host "Running windeployqt..."
& $WinDeployQt `
    --release `
    --no-translations `
    --no-opengl-sw `
    --no-system-d3d-compiler `
    --no-compiler-runtime `
    (Join-Path $OutDir "GameMaker-Qt.exe") `
    (Join-Path $OutDir "gm-compiler.exe")
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE."
}

# 4. Strip unused DLLs & plugins not needed by pure Qt Widgets 2D UI + miniaudio
$unusedFiles = @(
    "opengl32sw.dll",
    "dxcompiler.dll",
    "dxil.dll",
    "D3Dcompiler_47.dll",
    "Qt6Svg.dll",
    "Qt6Network.dll",
    "Qt6Multimedia.dll"
)
foreach ($f in $unusedFiles) {
    $p = Join-Path $OutDir $f
    if (Test-Path $p) { Remove-Item $p -Force }
}
Get-ChildItem $OutDir -Filter "av*.dll" -ErrorAction SilentlyContinue | Remove-Item -Force
Get-ChildItem $OutDir -Filter "sw*.dll" -ErrorAction SilentlyContinue | Remove-Item -Force

$unusedDirs = @("iconengines", "generic", "tls", "networkinformation", "multimedia", "translations")
foreach ($d in $unusedDirs) {
    $p = Join-Path $OutDir $d
    if (Test-Path $p) { Remove-Item $p -Recurse -Force }
}

# Keep only ICO / JPEG / GIF image plugins (PNG & BMP are built into Qt6Gui.dll)
$imgDir = Join-Path $OutDir "imageformats"
if (Test-Path $imgDir) {
    $keepImg = @("qico.dll", "qjpeg.dll", "qgif.dll")
    Get-ChildItem $imgDir -File | Where-Object { $keepImg -notcontains $_.Name.ToLower() } | Remove-Item -Force
}

# 5. Print unpacked size breakdown
Write-Host ""
Write-Host "=== Release Package Breakdown ($OutDir) ==="
$allFiles = Get-ChildItem $OutDir -Recurse -File
$totalBytes = ($allFiles | Measure-Object Length -Sum).Sum
Get-ChildItem $OutDir -File | Sort-Object Length -Descending | ForEach-Object {
    Write-Host ("  {0,-28} {1,6:N2} MB" -f $_.Name, ($_.Length / 1MB))
}
Get-ChildItem $OutDir -Directory | ForEach-Object {
    $sz = (Get-ChildItem $_.FullName -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
    [PSCustomObject]@{ Name = $_.Name + "/"; Bytes = $sz }
} | Sort-Object Bytes -Descending | ForEach-Object {
    Write-Host ("  {0,-28} {1,6:N2} MB" -f $_.Name, ($_.Bytes / 1MB))
}
Write-Host ("  {0,-28} {1,6:N2} MB ({2} files)" -f "TOTAL UNPACKED:", ($totalBytes / 1MB), $allFiles.Count)

# 6. Build compressed release archive
if (-not $NoArchive) {
    $SevenZip = $null
    foreach ($cand in @("7z", "C:\Program Files\7-Zip\7z.exe", "C:\Program Files (x86)\7-Zip\7z.exe")) {
        $cmd = Get-Command $cand -ErrorAction SilentlyContinue
        if ($cmd) { $SevenZip = $cmd.Source; break }
        if (Test-Path $cand) { $SevenZip = $cand; break }
    }

    $distParent = Split-Path (Resolve-Path $OutDir).Path -Parent
    $pkgFolderName = Split-Path (Resolve-Path $OutDir).Path -Leaf
    if ($Use7z -and $SevenZip) {
        $archivePath = Join-Path $distParent "$pkgFolderName-win64.7z"
        if (Test-Path $archivePath) { Remove-Item $archivePath -Force }
        Write-Host ""
        Write-Host "Creating solid LZMA2 archive: $archivePath"
        Push-Location $distParent
        & $SevenZip a -t7z -m0=lzma2 -mx=9 -ms=on $archivePath $pkgFolderName | Out-Null
        Pop-Location
        if ($LASTEXITCODE -ne 0) { throw "7z compression failed." }
        $archBytes = (Get-Item $archivePath).Length
        Write-Host ("Archive created: {0} ({1:N2} MB)" -f $archivePath, ($archBytes / 1MB))
    } elseif ($SevenZip) {
        $archivePath = Join-Path $distParent "$pkgFolderName-win64.zip"
        if (Test-Path $archivePath) { Remove-Item $archivePath -Force }
        Write-Host ""
        Write-Host "Creating standard ZIP archive (max Deflate via 7z): $archivePath"
        Push-Location $distParent
        & $SevenZip a -tzip -mx=9 $archivePath $pkgFolderName | Out-Null
        Pop-Location
        if ($LASTEXITCODE -ne 0) { throw "7z zip compression failed." }
        $archBytes = (Get-Item $archivePath).Length
        Write-Host ("Archive created: {0} ({1:N2} MB)" -f $archivePath, ($archBytes / 1MB))
    } else {
        $archivePath = Join-Path $distParent "$pkgFolderName-win64.zip"
        if (Test-Path $archivePath) { Remove-Item $archivePath -Force }
        Write-Host ""
        Write-Host "Creating ZIP archive: $archivePath"
        Compress-Archive -Path $OutDir -DestinationPath $archivePath -CompressionLevel Optimal
        $archBytes = (Get-Item $archivePath).Length
        Write-Host ("Archive created: {0} ({1:N2} MB)" -f $archivePath, ($archBytes / 1MB))
    }
}
