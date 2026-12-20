[CmdletBinding()]
param(
    # Build tree produced by `cmake --preset windows-vs2022`.
    [string]$BuildDirectory = '.build/windows-vs2022',
    # Directory that contains cabbird-plugin.exe (from Cabbird-<version>-tools.zip).
    [string]$ToolsDirectory = '.temp/dependencies/tools',
    # OWNER/REPOSITORY used for RepoUrl and the download links; defaults to the
    # GitHub Actions repository, so local runs must pass it explicitly.
    [string]$Repository = $env:GITHUB_REPOSITORY,
    # Release tag; must be v<manifest version>. Defaults to v<manifest version>.
    [string]$Tag,
    # Optional: package this directory as-is and skip `cmake --install`. Useful for
    # packaging a preview build (for example the Zig output in dist/AppearanceStudio).
    [string]$PackageDirectory,
    [string]$OutputDirectory = 'dist'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $Repository) { throw 'Specify -Repository OWNER/REPOSITORY for the download URLs' }
if ($Repository -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') { throw 'Invalid repository name' }
Push-Location $root
try {
    $manifest = Get-Content plugins/AppearanceStudio/manifest.json -Raw | ConvertFrom-Json
    $version = $manifest.version
    if (-not $Tag) { $Tag = "v$version" }
    if ($Tag -cne "v$version") { throw "Tag $Tag must match manifest version v$version" }

    # Tip: the catalog is a JSON array holding exactly one entry, which is updated
    # in place from manifest.json below. (Avoid -AsHashtable so Windows PowerShell 5.1
    # can run this script too.)
    $parsed = Get-Content pluginmaster.json -Raw | ConvertFrom-Json
    if ($parsed -is [Array]) {
        if ($parsed.Count -ne 1) {
            throw 'pluginmaster.json must be an array containing the single plugin built by this repository'
        }
        $entry = $parsed[0]
    } else {
        $entry = $parsed
    }
    if ($null -eq $entry.PSObject.Properties['Name'] -or $null -eq $entry.PSObject.Properties['InternalName']) {
        throw 'pluginmaster.json entry is missing Name/InternalName'
    }

    if ($PackageDirectory) {
        $package = [IO.Path]::GetFullPath((Join-Path $root $PackageDirectory))
        if (-not (Test-Path -LiteralPath (Join-Path $package 'manifest.json'))) {
            throw "Package directory has no manifest.json: $package"
        }
    } else {
        # The GameRuntime install component contains the DLL and package data only,
        # excluding linker and debug outputs such as plugin.pdb.
        cmake --install $BuildDirectory --config RelWithDebInfo --prefix .temp/stage --component GameRuntime
        if ($LASTEXITCODE -ne 0) { throw 'Plugin installation failed' }
        $package = Join-Path $root '.temp/stage/Cabbird/plugins/AppearanceStudio'
    }

    $validator = Join-Path $root (Join-Path $ToolsDirectory 'cabbird-plugin.exe')
    if (Test-Path -LiteralPath $validator) {
        & $validator validate $package
        if ($LASTEXITCODE -ne 0) { throw 'Plugin package validation failed' }
    } else {
        Write-Warning "cabbird-plugin.exe not found under $ToolsDirectory; skipping package validation"
    }

    $output = Join-Path $root $OutputDirectory
    New-Item -ItemType Directory -Force -Path $output | Out-Null
    $archiveName = "$($manifest.id)-$version.zip"
    $archive = Join-Path $output $archiveName
    if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive }
    Add-Type -AssemblyName System.IO.Compression.FileSystem -ErrorAction SilentlyContinue
    # The ZIP root must directly contain manifest.json and plugin.dll - no extra folder level.
    [IO.Compression.ZipFile]::CreateFromDirectory($package, $archive)

    $download = "https://github.com/$Repository/releases/download/$Tag/$archiveName"
    $entry.Name = $manifest.name
    $entry.InternalName = $manifest.id
    $entry.Version = $version
    $entry.Author = $manifest.author
    $entry.Description = $manifest.description
    $entry.Games = @($manifest.games)
    $entry.ApiMajor = $manifest.api.major
    $entry.RepoUrl = "https://github.com/$Repository"
    $entry.DownloadLinkInstall = $download
    $entry.DownloadLinkUpdate = $download
    $json = ConvertTo-Json -InputObject @($entry) -Depth 8
    [IO.File]::WriteAllText((Join-Path $output 'pluginmaster.json'), $json + "`n", (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "Packaged $archive"
} finally {
    Pop-Location
}
