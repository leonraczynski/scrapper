# Buduje 64-bitową wersję Release z lokalnie zainstalowanego MSVC i Windows SDK.
param([switch]$Installer, [string]$InnoSetupCompiler)

$ErrorActionPreference = 'Stop'
$installerScript = Join-Path $PSScriptRoot 'installer/Scrapper.iss'
$versionDefinition = [regex]::Match([IO.File]::ReadAllText($installerScript),
    '(?m)^#define ScrapperVersion "(?<version>(?:0|[1-9][0-9]{0,4})\.(?:0|[1-9][0-9]{0,4})\.(?:0|[1-9][0-9]{0,4}))"\r?$')
if (-not $versionDefinition.Success) {
    throw 'ScrapperVersion musi mieć format X.Y.Z.'
}
$releaseVersion = $versionDefinition.Groups['version'].Value
$versionParts = $releaseVersion.Split('.')
if ($versionParts.Where({ [int]$_ -gt 65535 }).Count -ne 0) {
    throw 'Każdy człon ScrapperVersion musi mieścić się w zakresie od 0 do 65535.'
}

# Opcjonalny kompilator przenośny można wskazać przez -InnoSetupCompiler.
if ($Installer -and -not $InnoSetupCompiler) {
    $installedCommand = Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue
    if ($installedCommand) {
        $InnoSetupCompiler = $installedCommand.Source
    } else {
        $programRoots = @(
            [Environment]::GetFolderPath('ProgramFiles'),
            [Environment]::GetFolderPath('ProgramFilesX86'),
            (Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Programs')
        )
        $InnoSetupCompiler = foreach ($programRoot in $programRoots) {
            foreach ($version in @('Inno Setup 7', 'Inno Setup 6')) {
                $candidate = Join-Path (Join-Path $programRoot $version) 'ISCC.exe'
                if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                    $candidate
                }
            }
        }
        $InnoSetupCompiler = $InnoSetupCompiler | Select-Object -First 1
    }
}
if ($Installer) {
    if (-not $InnoSetupCompiler -or -not (Test-Path -LiteralPath $InnoSetupCompiler -PathType Leaf)) {
        throw 'Nie znaleziono ISCC.exe. Podaj ścieżkę do kompilatora Inno Setup przez -InnoSetupCompiler.'
    }
    $InnoSetupCompiler = (Resolve-Path -LiteralPath $InnoSetupCompiler).ProviderPath
    $changelog = Join-Path $PSScriptRoot "changelogs/$releaseVersion.md"
    if (-not (Test-Path -LiteralPath $changelog -PathType Leaf)) {
        throw "Brak changelogu wydania $releaseVersion w katalogu changelogs."
    }
}

$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw 'Brak vswhere.exe. Wymagane są narzędzia MSVC i Windows SDK.'
}
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $installation) {
    throw 'Nie znaleziono instalacji Visual Studio z narzędziami C++ dla x64.'
}
$vcvars = Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat'
$environmentLines = & $env:ComSpec /d /c ('call "{0}" >nul && set' -f $vcvars)
if ($LASTEXITCODE -ne 0) {
    throw 'Nie udało się skonfigurować środowiska MSVC.'
}

# Zachowujemy poprzednie wartości, aby skrypt mógł też działać z otwartego PowerShella.
$previousEnvironment = @{}
try {
    foreach ($line in $environmentLines) {
        if ($line -match '^([^=]+)=(.*)$') {
            $name = $Matches[1]
            $value = $Matches[2]
            $oldValue = [Environment]::GetEnvironmentVariable($name, 'Process')
            if ($oldValue -cne $value) {
                $previousEnvironment[$name] = $oldValue
                [Environment]::SetEnvironmentVariable($name, $value, 'Process')
            }
        }
    }

    $sourceDirectory = Join-Path $PSScriptRoot 'src'
    $outputDirectory = Join-Path $PSScriptRoot 'build'
    New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
    # Z jednej wersji powstają metadane pliku EXE oraz nazwa katalogu wydania.
    $versionHeader = Join-Path $outputDirectory 'scrapper-version.h'
    [IO.File]::WriteAllLines($versionHeader, @(
        "#define SCRAPPER_VERSION_NUMBERS $($versionParts -join ','),0",
        "#define SCRAPPER_VERSION_TEXT ""$releaseVersion"""
    ), [System.Text.Encoding]::ASCII)
    Push-Location -LiteralPath $outputDirectory
    try {
        & rc.exe /nologo /i $outputDirectory /i (Join-Path $PSScriptRoot 'assets') /fo scrapper.res (Join-Path $sourceDirectory 'scrapper.rc')
        if ($LASTEXITCODE -ne 0) { throw 'Kompilacja zasobów nie powiodła się.' }

        $sources = @('main.cpp', 'metrics.cpp', 'startup.cpp', 'taskbar.cpp') |
            ForEach-Object { Join-Path $sourceDirectory $_ }
        $manifest = Join-Path $sourceDirectory 'scrapper.manifest'
        & cl.exe /nologo /std:c++20 /W4 /WX /permissive- /utf-8 /EHsc /O2 /MT /DNDEBUG /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX @sources scrapper.res /Fe:Scrapper.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTINPUT:$manifest" user32.lib gdi32.lib shell32.lib ole32.lib uuid.lib pdh.lib dwmapi.lib advapi32.lib
        if ($LASTEXITCODE -ne 0) { throw 'Kompilacja lub linkowanie nie powiodły się.' }
        $executable = Get-Item -LiteralPath (Join-Path $outputDirectory 'Scrapper.exe')
        $executable
        if ($Installer) {
            & $InnoSetupCompiler $installerScript
            if ($LASTEXITCODE -ne 0) { throw 'Budowanie instalatora Inno Setup nie powiodło się.' }
            $releaseDirectory = Join-Path (Join-Path $outputDirectory 'releases') "Scrapper-$releaseVersion"
            Copy-Item -LiteralPath $changelog -Destination (Join-Path $releaseDirectory 'changelog.md')
            Get-Item -LiteralPath (Join-Path $releaseDirectory "Scrapper-$releaseVersion-Setup.exe")
        }
    } finally {
        Pop-Location
    }
} finally {
    foreach ($name in $previousEnvironment.Keys) {
        [Environment]::SetEnvironmentVariable($name, $previousEnvironment[$name], 'Process')
    }
}
