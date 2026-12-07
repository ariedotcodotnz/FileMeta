<#
.SYNOPSIS
Builds File Meta and its installers.

.DESCRIPTION
Builds the C++ projects with the MSBuild of Visual Studio 2022 or later, or of its Build Tools, which needs the
"Desktop development with C++" workload, and the C# projects and the installers with the .NET SDK (8 or later),
which fetches WiX Toolset v5 from NuGet. The 64-bit installer includes the 32-bit property handler, so x86 is built
whenever x64 is.

Opening FileMetadata.sln in Visual Studio, with the .NET desktop workload as well, builds the same programs.

The installers are copied to artifacts\. Windows Installer cannot work with very long paths, so if building an
installer fails with error WIX0216, build from a folder with a shorter path.

.EXAMPLE
.\build.ps1

.EXAMPLE
.\build.ps1 -Platforms x64 -Configuration Debug -NoInstallers
#>
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',

    [ValidateSet('x64', 'x86')]
    [string[]]$Platforms = @('x64', 'x86'),

    # Build the programs only
    [switch]$NoInstallers
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) {
    throw 'Visual Studio 2022 or later, or its Build Tools, is needed, and vswhere.exe, which comes with it, was not found.'
}
$msbuild = & $vswhere -latest -prerelease -products * -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'MSBuild\**\Bin\MSBuild.exe' |
    Select-Object -First 1
if (-not $msbuild) {
    throw 'No installation of Visual Studio 2022 or later, or of its Build Tools, has the C++ x86/x64 build tools.'
}
$dotnet = Get-Command dotnet -ErrorAction SilentlyContinue
if (-not $dotnet) {
    throw 'The .NET SDK, 8 or later, is needed: dotnet was not found. It can be downloaded from https://dotnet.microsoft.com/download'
}

function Invoke-Tool([string]$Tool, [string[]]$Arguments) {
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Failed: $Tool $($Arguments -join ' ')"
    }
}

$nativeProjects = 'PropertyHandler\PropertyHandler.vcxproj', 'ContextMenuHandler\ContextMenuHandler.vcxproj',
    'CommandLine\FileMeta.vcxproj', 'Tests\HandlerTest\HandlerTest.vcxproj'
$managedProjects = 'AssociationManager\FileMetaAssociationManager.csproj',
    'CommandLineAssociationManager\CommandLineAssociationManager.csproj'

$toBuild = @($Platforms)
if (-not $NoInstallers -and $Platforms -contains 'x64' -and $toBuild -notcontains 'x86') {
    $toBuild += 'x86'
}
foreach ($platform in $toBuild) {
    $nativePlatform = if ($platform -eq 'x86') { 'Win32' } else { $platform }
    foreach ($project in $nativeProjects) {
        Invoke-Tool $msbuild @("$root\$project", '-m', '-nologo', '-v:m', "-p:Configuration=$Configuration", "-p:Platform=$nativePlatform")
    }
    foreach ($project in $managedProjects) {
        Invoke-Tool $dotnet.Source @('build', "$root\$project", '-nologo', '-v:m', '-c', $Configuration, "-p:Platform=$platform")
    }
}

if ($NoInstallers) {
    return
}

$artifacts = Join-Path $root 'artifacts'
New-Item -ItemType Directory -Force $artifacts | Out-Null
foreach ($platform in $Platforms) {
    foreach ($project in 'Setup\Setup.wixproj', 'CommandLine\CommandLineSetup\CommandLineSetup.wixproj') {
        $path = Join-Path $root $project
        Invoke-Tool $dotnet.Source @('build', $path, '-nologo', '-v:m', '-c', $Configuration, "-p:Platform=$platform")
        Copy-Item (Join-Path (Split-Path $path) "bin\$platform\$Configuration\*.msi") $artifacts
    }
}
Get-ChildItem (Join-Path $artifacts '*.msi') | ForEach-Object { $_.FullName }
