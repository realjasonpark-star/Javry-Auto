# Builds Javry Auto (VST3, Windows x64) on GitHub Actions (windows-latest)
# and packs "Javry Auto.vst3" into dist/Javry_Auto_VST3_Windows_x64.zip
#
# Visual Studio detection:
#   * vswhere lists every installed VS instance (2019 / 2022 / 2026 "Visual Studio 18" ...)
#   * the newest instance is matched to the CMake generator of the same major version
#     (e.g. VS 18.x 2026 -> "Visual Studio 18 2026", VS 17.x -> "Visual Studio 17 2022")
#   * if CMake does not know a generator for the newest VS, the script falls back to the
#     next installed VS instance, and finally to the CMake default generator.
$ErrorActionPreference = 'Stop'
Set-Location -Path $env:GITHUB_WORKSPACE

Write-Host '=== Toolchain diagnostics ==='
cmake --version
$cmakeHelp = (cmake --help) -join "`n"

# --- Visual Studio instances (via vswhere) -----------------------------------
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$instances = @()
if (Test-Path $vswhere) {
    Write-Host "vswhere: $vswhere"
    $raw = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json
    $instances = @($raw | ConvertFrom-Json)
} else {
    Write-Host 'vswhere not found'
}
foreach ($inst in $instances) {
    Write-Host ("VS instance: {0}  version={1}  path={2}" -f $inst.displayName, $inst.installationVersion, $inst.installationPath)
}

# --- CMake Visual Studio generators ------------------------------------------
Write-Host '--- CMake Visual Studio generators ---'
$vsGenerators = @()
foreach ($line in ($cmakeHelp -split "`n")) {
    if ($line -match 'Visual Studio (\d+)\s+(\d{4})') {
        $genName = $Matches[0].Trim()
        Write-Host $genName
        $vsGenerators += [pscustomobject]@{
            Name  = $genName
            Major = [int]$Matches[1]
            Year  = [int]$Matches[2]
        }
    }
}

# --- Pick the generator matching the newest installed VS instance -------------
$generator = $null
$sorted = @($instances | Sort-Object { [version]$_.installationVersion } -Descending)
foreach ($inst in $sorted) {
    $major = [int](($inst.installationVersion -split '\.')[0])
    $match = $vsGenerators | Where-Object { $_.Major -eq $major } | Sort-Object Year -Descending | Select-Object -First 1
    if ($match) {
        $generator = $match.Name
        Write-Host ("VS {0} (major {1}) -> generator: {2}" -f $inst.displayName, $major, $generator)
        break
    }
    Write-Host ("VS {0} (major {1}) has no matching CMake generator - trying older instance" -f $inst.displayName, $major)
}
if ($generator) {
    Write-Host "Selected generator: $generator"
} else {
    Write-Host 'No matching Visual Studio generator found; using CMake default generator.'
}

Write-Host '=== Configure ==='
$genArgs = @()
if ($generator) { $genArgs = @('-G', $generator) }
cmake -B build @genArgs -A x64 -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed (exit $LASTEXITCODE)" }

Write-Host '=== Build Javry_Auto_VST3 ==='
cmake --build build --config Release --target Javry_Auto_VST3 --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed (exit $LASTEXITCODE)" }

Write-Host '=== Locate Javry Auto.vst3 ==='
$vst3 = Get-ChildItem -Path build -Recurse -Directory -Filter 'Javry Auto.vst3' | Select-Object -First 1
if (-not $vst3) { throw 'Javry Auto.vst3 was not produced by the build.' }
Write-Host "Found: $($vst3.FullName)"
Get-ChildItem -Path $vst3.FullName -Recurse -File |
    ForEach-Object { '{0,12}  {1}' -f $_.Length, $_.FullName.Substring($vst3.FullName.Length) }

Write-Host '=== Package zip ==='
New-Item -ItemType Directory -Force -Path dist | Out-Null
$zip = Join-Path 'dist' 'Javry_Auto_VST3_Windows_x64.zip'
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path $vst3.FullName -DestinationPath $zip -CompressionLevel Optimal
Get-Item $zip | Format-List Name, Length
