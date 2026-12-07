<#
.SYNOPSIS
Checks what the 64-bit installer has installed, or that it has all been removed.

.DESCRIPTION
Checks the files that the installer puts in Program Files, and the registry entries for File Meta's COM classes, in
both the 64-bit and 32-bit views of the registry, including the surrogate process that chained property handlers are
run in, and the entry in Add or Remove Programs. With -Removed, checks that none of them is left. It changes nothing.
The exit code is the number of checks that failed.

.EXAMPLE
.\Tests\Test-Installation.ps1

.EXAMPLE
.\Tests\Test-Installation.ps1 -Removed
#>
param(
    [switch]$Removed
)

Set-StrictMode -Version 3
$ErrorActionPreference = 'Stop'

$folder = Join-Path $env:ProgramFiles 'File Metadata'
$folder32 = Join-Path ${env:ProgramFiles(x86)} 'File Metadata'
$version = '1.7.0'

$script:failures = 0

function Report([bool]$Passed, [string]$What) {
    if ($Passed) {
        Write-Host "  ok      $What"
    }
    else {
        $script:failures++
        Write-Host "  FAILED  $What"
    }
}

function Open-Key([Microsoft.Win32.RegistryView]$View, [string]$Path) {
    [Microsoft.Win32.RegistryKey]::OpenBaseKey('LocalMachine', $View).OpenSubKey($Path)
}

function Test-File([string]$Path) {
    $exists = Test-Path -LiteralPath $Path
    if ($Removed) {
        Report (-not $exists) "$Path has been removed"
    }
    else {
        Report $exists "$Path is installed"
    }
}

# A COM class, with the DLL it is in, and the values it needs
function Test-Class([Microsoft.Win32.RegistryView]$View, [string]$Clsid, [string]$Dll, [hashtable]$Values = @{}, [string]$AppId) {
    $what = "class $Clsid ($View)"
    $key = Open-Key $View "SOFTWARE\Classes\CLSID\$Clsid"
    if ($Removed) {
        Report ($null -eq $key) "$what has been removed"
        return
    }
    if ($null -eq $key) {
        Report $false "$what is registered"
        return
    }
    $server = $key.OpenSubKey('InprocServer32')
    $path = if ($server) { [string]$server.GetValue('') } else { '' }
    $threading = if ($server) { [string]$server.GetValue('ThreadingModel') } else { '' }
    Report ($path -eq $Dll) "$what is in $Dll (registered: '$path')"
    Report ($threading -eq 'Both') "$what has ThreadingModel Both (registered: '$threading')"
    foreach ($name in $Values.Keys) {
        $value = $key.GetValue($name)
        Report ($value -eq $Values[$name]) "$what has $name = $($Values[$name]) (registered: '$value')"
    }
    if ($AppId) {
        $value = [string]$key.GetValue('AppID')
        Report ($value -eq $AppId) "$what has AppID $AppId (registered: '$value')"
    }
}

# An AppID that runs its classes in the default surrogate process (dllhost.exe), which an empty DllSurrogate says
function Test-Surrogate([Microsoft.Win32.RegistryView]$View, [string]$AppId) {
    $what = "AppID $AppId ($View)"
    $key = Open-Key $View "SOFTWARE\Classes\AppID\$AppId"
    if ($Removed) {
        Report ($null -eq $key) "$what has been removed"
        return
    }
    $kind = if ($key -and $key.GetValueNames() -contains 'DllSurrogate') { $key.GetValueKind('DllSurrogate') } else { 'missing' }
    $value = if ($key) { $key.GetValue('DllSurrogate') } else { $null }
    Report ($kind -eq 'String' -and $value -eq '') "$what has an empty DllSurrogate string (found: $kind '$value')"
}

function Test-Uninstall {
    $entries = foreach ($view in 'Registry64', 'Registry32') {
        $uninstall = Open-Key $view 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
        foreach ($name in $uninstall.GetSubKeyNames()) {
            $entry = $uninstall.OpenSubKey($name)
            if ([string]$entry.GetValue('DisplayName') -like 'File Metadata*') {
                $entry
            }
        }
    }
    $entries = @($entries)
    if ($Removed) {
        Report ($entries.Count -eq 0) 'File Metadata is no longer in Add or Remove Programs'
        return
    }
    Report ($entries.Count -eq 1) "File Metadata is in Add or Remove Programs once (found $($entries.Count))"
    if ($entries.Count -eq 1) {
        $entry = $entries[0]
        Report ($entry.GetValue('DisplayName') -eq "File Metadata 64-bit (v$version)") "its name is $($entry.GetValue('DisplayName'))"
        Report ($entry.GetValue('DisplayVersion') -eq $version) "its version is $($entry.GetValue('DisplayVersion'))"
        Report ($entry.GetValue('Publisher') -eq 'FileMeta contributors') "its publisher is $($entry.GetValue('Publisher'))"
    }
}

Write-Host $(if ($Removed) { 'Checking that File Meta has been removed' } else { 'Checking what has been installed' })

foreach ($file in 'FileMetaPropertyHandler.dll', 'FileMetaContextMenuHandler.dll', 'FileMeta.exe', 'FileMetaAssoc.exe',
    'FileMetaAssoc.exe.config', 'FileMetaAssociationManager.exe', 'FileMetaAssociationManager.exe.config',
    'GongSolutions.Wpf.DragDrop.dll', 'AssociationMessages.dll') {
    Test-File (Join-Path $folder $file)
}
Test-File (Join-Path $folder32 'FileMetaPropertyHandler.dll')
$shortcut = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\File Metadata\File Association Manager.lnk'
Test-File $shortcut

$handler = Join-Path $folder 'FileMetaPropertyHandler.dll'
$handler32 = Join-Path $folder32 'FileMetaPropertyHandler.dll'
$menu = Join-Path $folder 'FileMetaContextMenuHandler.dll'
$handlerValues = @{ DisableProcessIsolation = 1; ManualSafeSave = 1; EnableShareDenyWrite = 1; EnableShareDenyNone = 1 }

# The property handlers, 64-bit and 32-bit
Test-Class Registry64 '{D06391EE-2FEB-419B-9667-AD160D0849F3}' $handler $handlerValues
Test-Class Registry32 '{60211757-EF87-465E-B6C1-B37CF98295F9}' $handler32 $handlerValues

# The hosts for chained property handlers, which run in a surrogate process
Test-Class Registry64 '{1D453596-E36A-46EB-9225-B0F0844463C6}' $handler -AppId '{3CAE7EE6-E1F1-4436-A503-E10EF6412041}'
Test-Surrogate Registry64 '{3CAE7EE6-E1F1-4436-A503-E10EF6412041}'
Test-Class Registry32 '{27422467-5C0B-418E-BBE7-7573FDA1EACC}' $handler32 -AppId '{B8289101-A4F4-4EA9-AA8B-52B3DE362005}'
Test-Surrogate Registry32 '{B8289101-A4F4-4EA9-AA8B-52B3DE362005}'

# The context menu handlers: the full menu, and the one that offers only Export
Test-Class Registry64 '{28D14D00-2D80-4956-9657-9D50C8BB47A5}' $menu
Test-Class Registry64 '{DE4C4CAF-C564-4EEA-9FF7-C46FB8023818}' $menu

Test-Uninstall

Write-Host ''
Write-Host "$script:failures checks failed"
exit $script:failures
