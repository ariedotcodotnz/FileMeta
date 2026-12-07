<#
.SYNOPSIS
Tests FileMeta.exe, the command line utility.

.DESCRIPTION
FileMeta.exe works only with files of a type that has File Meta's property handler, so File Meta must be installed,
and its property handler added for the extension that the tests use, which is .fmtest unless another is given. Adding
it needs administrator privileges:

    & "$env:ProgramFiles\File Metadata\FileMetaAssoc.exe" -a -p=Simple .fmtest

The tests work in a new folder in the temporary folder, and remove it afterwards. They change nothing else. The exit
code is the number of tests that failed.

.EXAMPLE
.\CommandLine\CommandLineTest\Test-CommandLine.ps1

.EXAMPLE
.\CommandLine\CommandLineTest\Test-CommandLine.ps1 -FileMeta .\x64\Release\FileMeta.exe
#>
param(
    [string]$FileMeta = (Join-Path $env:ProgramFiles 'File Metadata\FileMeta.exe'),
    [string]$Extension = '.fmtest'
)

Set-StrictMode -Version 3
$ErrorActionPreference = 'Stop'

# FileMeta.exe writes UTF-8 when its output is redirected
[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false

$FileMeta = (Resolve-Path -LiteralPath $FileMeta).ProviderPath
$samples = $PSScriptRoot
$work = Join-Path ([IO.Path]::GetTempPath()) ('FileMetaTest-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory $work | Out-Null

$script:tests = 0
$script:failures = 0

# Runs FileMeta.exe with the arguments given, each as it is, and returns its exit code, and the lines it wrote to
# standard output and to standard error
function Invoke-FileMeta {
    $ErrorActionPreference = 'Continue'
    $lines = & $FileMeta @args 2>&1
    $code = $LASTEXITCODE
    [pscustomobject]@{
        ExitCode = $code
        Output   = @($lines | Where-Object { $_ -isnot [Management.Automation.ErrorRecord] } | ForEach-Object { "$_" })
        Errors   = @($lines | Where-Object { $_ -is [Management.Automation.ErrorRecord] } | ForEach-Object { "$_" })
    }
}

function Assert-Succeeds {
    $result = Invoke-FileMeta @args
    if ($result.ExitCode -ne 0) {
        throw "FileMeta $($args -join ' ') returned $($result.ExitCode): $($result.Errors -join ' ')"
    }
    $result
}

function Assert-Fails {
    $result = Invoke-FileMeta @args
    if ($result.ExitCode -eq 0) {
        throw "FileMeta $($args -join ' ') succeeded, but should have failed"
    }
}

function Assert([bool]$Condition, [string]$Message) {
    if (-not $Condition) {
        throw $Message
    }
}

function Assert-Equal($Expected, $Actual, [string]$What) {
    if ($Expected -cne $Actual) {
        throw "$What was '$Actual', not '$Expected'"
    }
}

function Assert-SameFile([string]$Expected, [string]$Actual) {
    $a = [IO.File]::ReadAllBytes($Expected)
    $b = [IO.File]::ReadAllBytes($Actual)
    Assert ($a.Length -eq $b.Length -and [Linq.Enumerable]::SequenceEqual($a, $b)) "$Actual differs from $Expected"
}

# The value of one property of one file, as FileMeta -g shows it
function Get-Property([string]$Name, [string]$Target, [switch]$Raw) {
    $arguments = @("-g=$Name", $Target)
    if ($Raw) {
        $arguments = @('-w') + $arguments
    }
    (Assert-Succeeds @arguments).Output -join "`n"
}

# The values of a property that holds several, such as Tags, in order
function Get-Values([string]$Name, [string]$Target) {
    @((Get-Property $Name $Target) -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
}

function New-TestFile([string]$Name) {
    $path = Join-Path $work $Name
    [IO.File]::WriteAllText($path, "FileMeta test file`r`n")
    $path
}

function Test([string]$Name, [scriptblock]$Body) {
    $script:tests++
    try {
        & $Body
        Write-Host "  passed  $Name"
    }
    catch {
        $script:failures++
        Write-Host "  FAILED  $Name - $($_.Exception.Message)"
    }
}

Write-Host "Testing $FileMeta with $Extension files in $work"

$all = New-TestFile "allprops$Extension"
$few = New-TestFile "fewprops$Extension"
Assert-Succeeds '-i' "-x=$samples\allprops.txt.metadata.xml" $all | Out-Null
Assert-Succeeds '-i' "-x=$samples\fewprops.txt.metadata.xml" $few | Out-Null

Test 'Export 600 properties, import them to another file, and export them again' {
    $temp = New-TestFile "temp$Extension"
    Assert-Succeeds '-e' "-x=$work\props.xml" $all | Out-Null
    Assert-Succeeds '-i' "-x=$work\props.xml" $temp | Out-Null
    Assert-Succeeds '-e' "-x=$work\props2.xml" $temp | Out-Null
    Assert-SameFile "$work\props.xml" "$work\props2.xml"
    Remove-Item $temp, "$work\props.xml", "$work\props2.xml"
}

Test 'Failures return an error code' {
    $temp = New-TestFile "temp$Extension"
    Assert-Fails '-e' "$work\nofile$Extension"
    Assert-Fails '-i' "-x=$work\noxml.xml" $temp
    Assert-Fails '-e' "-x=$work\nodir\noxml.xml" $temp
    Assert-Fails '-e' "-f=$work\nodir" $temp
    Remove-Item $temp
}

Test 'Options that cannot be used together are refused' {
    $temp = New-TestFile "temp$Extension"
    Assert-Fails '-e' "-x=$work\props.xml" "-f=$work" $few
    Assert-Fails '-e' "-x=$work\props.xml" "$work\*$Extension"
    Assert-Fails '-e' "-x=$work\props.xml" '-d' $few
    Assert-Fails '-ec' "-x=$work\props.xml" $few
    Assert-Fails '-ec' "-f=$work" $few
    Assert-Fails '-ic' $temp
    Assert-Fails '-dc' $temp
    Assert-Fails '-l' '-s=Title=x' $temp
    Assert-Fails '-e' '-w' $temp
    Assert-Fails '-i' '-H' $temp
    Assert-Fails '-ec' '-H' $temp
    Assert-Fails '-e' '-i' $temp
    Assert-Fails $temp
    Remove-Item $temp
}

Test 'Export to and import from a subfolder' {
    $sub = New-Item -ItemType Directory "$work\sub"
    $temp = New-TestFile "temp$Extension"
    Assert-Succeeds '-e' "-x=$sub\props.xml" $few | Out-Null
    Assert-Succeeds '-i' "-x=$sub\props.xml" $temp | Out-Null
    Assert-Succeeds '-e' "-x=$work\props2.xml" $temp | Out-Null
    Assert-SameFile "$sub\props.xml" "$work\props2.xml"
    Assert-Succeeds '-e' "-f=$sub" $few | Out-Null
    Rename-Item "$sub\fewprops$Extension.metadata.xml" "temp$Extension.metadata.xml"
    Assert-Succeeds '-i' "-f=$sub" $temp | Out-Null
    Assert-SameFile "$sub\props.xml" "$sub\temp$Extension.metadata.xml"
    Remove-Item -Recurse $sub, $temp, "$work\props2.xml"
}

Test 'Wildcards export the same as each file one by one' {
    $temp = New-TestFile "temp$Extension"
    $together = New-Item -ItemType Directory "$work\together"
    $apart = New-Item -ItemType Directory "$work\apart"
    Assert-Succeeds '-e' "-f=$together" "$work\*$Extension" | Out-Null
    foreach ($file in Get-ChildItem "$work\*$Extension") {
        Assert-Succeeds '-e' "-f=$apart" $file.FullName | Out-Null
    }
    $exported = @(Get-ChildItem $together)
    Assert-Equal 3 $exported.Count 'the number of XML files'
    foreach ($xml in $exported) {
        Assert-SameFile $xml.FullName "$apart\$($xml.Name)"
    }
    Remove-Item -Recurse $together, $apart, $temp
}

Test 'Delete metadata' {
    $temp = New-TestFile "temp$Extension"
    Copy-Item $few $temp -Force
    Assert-Succeeds '-i' "-x=$samples\fewprops.txt.metadata.xml" $temp | Out-Null
    Assert-Equal 'comment1' (Get-Property 'Comment' $temp) 'the comment'
    Assert-Succeeds '-d' $temp | Out-Null
    Assert-Equal '' (Get-Property 'Comment' $temp) 'the comment after deleting'
    Assert-Succeeds '-e' "-x=$work\after.xml" $temp | Out-Null
    Assert (-not (Select-String -Path "$work\after.xml" -Pattern 'comment1' -Quiet)) 'the deleted comment was exported'
    Remove-Item $temp, "$work\after.xml"
}

Test 'Export to the console' {
    $result = Assert-Succeeds '-ec' $few
    $xml = [xml]($result.Output -join "`n")
    Assert ($null -ne $xml.Metadata) 'no Metadata element'
    Assert (($result.Output -join "`n") -match 'comment1') 'the comment is missing'
}

Test 'Export hidden XML files, and export over them (upstream issue #132)' {
    $temp = New-TestFile "temp$Extension"
    $xml = "$temp.metadata.xml"
    Assert-Succeeds '-e' '-H' $temp | Out-Null
    Assert ((Get-Item $xml -Force).Attributes -band [IO.FileAttributes]::Hidden) 'the XML file is not hidden'
    Assert-Succeeds '-s=Title=Again' $temp | Out-Null
    Assert-Succeeds '-e' $temp | Out-Null
    Assert ((Get-Content $xml -Raw -Force) -match 'Again') 'the hidden XML file was not written'
    Remove-Item $temp
    Remove-Item $xml -Force
}

Test 'Set, get and remove a property that holds one value' {
    $temp = New-TestFile "temp$Extension"
    Assert-Succeeds '-s=Title=A title with spaces' $temp | Out-Null
    Assert-Equal 'A title with spaces' (Get-Property 'Title' $temp) 'the title'
    Assert-Equal 'A title with spaces' (Get-Property 'System.Title' $temp) 'the title by its canonical name'
    Assert-Succeeds '-s=Title=' $temp | Out-Null
    Assert-Equal '' (Get-Property 'Title' $temp) 'the title once set empty'
    Assert-Succeeds '-s=Subject=Gone soon' $temp | Out-Null
    Assert-Succeeds '-r=Subject' $temp | Out-Null
    Assert-Equal '' (Get-Property 'Subject' $temp) 'the subject once removed'
    Remove-Item $temp
}

Test 'Set, add to and remove from a property that holds several values' {
    $temp = New-TestFile "temp$Extension"
    Assert-Succeeds '-s=Tags=red;green' $temp | Out-Null
    Assert-Equal 'red|green' ((Get-Values 'Tags' $temp) -join '|') 'the tags'
    Assert-Succeeds '-a=Tags=blue' $temp | Out-Null
    Assert-Equal 'red|green|blue' ((Get-Values 'Tags' $temp) -join '|') 'the tags after adding'
    Assert-Succeeds '-r=Tags=RED' $temp | Out-Null
    Assert-Equal 'green|blue' ((Get-Values 'Keywords' $temp) -join '|') 'the tags after removing'
    # Removing and adding in one command replaces one value with another
    Assert-Succeeds '-r=Tags=green' '-a=Tags=yellow' $temp | Out-Null
    Assert-Equal 'blue|yellow' ((Get-Values 'System.Keywords' $temp) -join '|') 'the tags after replacing'
    Remove-Item $temp
}

Test 'Several properties and several files at once' {
    $one = New-TestFile "one$Extension"
    $two = New-TestFile "two$Extension"
    Assert-Succeeds '-s=Title=Same' '-s=Comment=Both' $one $two | Out-Null
    $lines = (Assert-Succeeds '-g=Title' '-g=Comment' $one $two).Output
    Assert-Equal 4 $lines.Count 'the number of lines'
    Assert-Equal "$one`tSystem.Title`tSame" $lines[0] 'the first line'
    Assert-Equal "$two`tSystem.Comment`tBoth" $lines[3] 'the last line'
    $list = (Assert-Succeeds '-l' $one).Output -join "`n"
    Assert ($list -match 'Same' -and $list -match 'Both') "-l did not list the properties: $list"
    Remove-Item $one, $two
}

Test 'Dates, and values as they are stored' {
    $temp = New-TestFile "temp$Extension"
    Assert-Succeeds '-s=System.Document.DateCreated=2020-01-02T03:04:05Z' $temp | Out-Null
    Assert-Equal '2020-01-02T03:04:05Z' (Get-Property 'System.Document.DateCreated' $temp -Raw) 'the date'
    Assert ((Get-Property 'System.Document.DateCreated' $temp) -match '2020') 'the date as Explorer shows it'
    Remove-Item $temp
}

Test 'Unicode values' {
    # Built from character codes, so that this script is plain ASCII
    $value = 'Caf' + [char]0xE9 + ' ' + [char]0x65E5 + [char]0x672C + ' ' + [char]0x0416
    $temp = New-TestFile "temp$Extension"
    Assert-Succeeds "-s=Title=$value" $temp | Out-Null
    Assert-Equal $value (Get-Property 'Title' $temp) 'the title'
    Assert-Succeeds '-e' "-x=$work\unicode.xml" $temp | Out-Null
    $other = New-TestFile "other$Extension"
    Assert-Succeeds '-i' "-x=$work\unicode.xml" $other | Out-Null
    Assert-Equal $value (Get-Property 'Title' $other) 'the imported title'
    Remove-Item $temp, $other, "$work\unicode.xml"
}

Test 'Mistakes in property changes are refused' {
    $temp = New-TestFile "temp$Extension"
    Assert-Fails '-s=NoSuchProperty=1' $temp
    Assert-Fails '-a=Title=x' $temp
    Assert-Fails '-s=Title' $temp
    Assert-Fails '-g=NoSuchProperty' $temp
    Remove-Item $temp
}

Test 'Folders (upstream issues #35, #67, #87 and #106)' {
    $folder = New-Item -ItemType Directory "$work\folder"
    $ini = "$folder\desktop.ini"
    Assert-Succeeds '-s=Tags=red;green' $folder.FullName | Out-Null
    $attributes = (Get-Item $ini -Force).Attributes
    Assert (($attributes -band [IO.FileAttributes]::Hidden) -and ($attributes -band [IO.FileAttributes]::System)) "desktop.ini is $attributes"
    Assert ((Get-Item $folder).Attributes -band ([IO.FileAttributes]::ReadOnly -bor [IO.FileAttributes]::System)) 'the folder is not marked to have its desktop.ini read'
    Assert ((Get-Content $ini -Raw -Force) -match 'Prop5=31,red;\s*green') 'desktop.ini does not hold the tags'
    Assert-Equal 'red|green' ((Get-Values 'Tags' $folder.FullName) -join '|') 'the tags as Windows reads them'
    Assert-Succeeds '-a=Tags=blue' $folder.FullName | Out-Null
    Assert-Equal 'red|green|blue' ((Get-Values 'Tags' $folder.FullName) -join '|') 'the tags after adding'
    Assert-Succeeds '-r=Tags' $folder.FullName | Out-Null
    Assert (-not (Test-Path $ini)) 'desktop.ini was not removed with the last property'
    Assert (-not ((Get-Item $folder).Attributes -band [IO.FileAttributes]::ReadOnly)) 'the folder is still read-only'
    Remove-Item $folder
}

Test 'Paths longer than MAX_PATH' {
    $long = $work
    while ($long.Length -lt 300) {
        $long = Join-Path $long ('l' * 40)
    }
    [IO.Directory]::CreateDirectory("\\?\$long") | Out-Null
    $file = "$long\long$Extension"
    [IO.File]::WriteAllText("\\?\$file", "FileMeta test file`r`n")
    Assert-Succeeds '-i' "-x=$samples\fewprops.txt.metadata.xml" $file | Out-Null
    Assert-Succeeds '-e' $file | Out-Null
    Assert ([IO.File]::Exists("\\?\$file.metadata.xml")) 'the XML file was not written'
    Assert-Succeeds '-e' "-x=$work\long.xml" $file | Out-Null
    Assert-Succeeds '-e' "-x=$work\short.xml" $few | Out-Null
    Assert-SameFile "$work\short.xml" "$work\long.xml"
    Assert-Succeeds '-d' $file | Out-Null
    Remove-Item "$work\long.xml", "$work\short.xml"
}

Write-Host ''
Write-Host "$script:failures of $script:tests tests failed"

try {
    Get-ChildItem -LiteralPath $work -Recurse -Force | ForEach-Object { $_.Attributes = [IO.FileAttributes]::Normal }
    Remove-Item -LiteralPath $work -Recurse -Force
}
catch {
    Write-Warning "Could not remove $work - $($_.Exception.Message)"
}

exit $script:failures
