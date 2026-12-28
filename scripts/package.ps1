param(
    [string]$BuildDir = 'out/build/win-amd64-release',
    [string]$OutputDir = 'out/package'
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot

Push-Location $repoRoot
try {
    $match = Select-String -Path 'CMakeLists.txt' -Pattern '^project\(rerevved_tools VERSION (\d+\.\d+\.\d+) '
    if (-not $match) { throw 'Project version not found in CMakeLists.txt.' }
    $version = $match.Matches[0].Groups[1].Value
    $packages = foreach ($tool in 'rerevved-tools', 'rerevved-asset-cli') {
        $exe = Join-Path $BuildDir "$tool.exe"
        $archive = Join-Path $OutputDir "$tool-v$version-windows-x64.zip"
        if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Missing executable: $exe" }
        if (Test-Path -LiteralPath $archive) { throw "Package already exists: $archive" }
        [pscustomobject]@{ Executable = $exe; Archive = $archive }
    }

    New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
    foreach ($package in $packages) {
        Compress-Archive -LiteralPath $package.Executable, 'LICENSE', 'README.md', 'licenses' -DestinationPath $package.Archive
        Write-Host "package: $($package.Archive)"
    }
}
finally {
    Pop-Location
}
