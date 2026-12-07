# File Metadata

File Meta lets Windows Explorer show and change metadata, such as tags, comments and titles, for files of any type, and lets Windows Search find files by it.

This repository carries on from [File Meta by Dijji](https://github.com/Dijji/FileMeta), whose repository is no longer maintained. Version 1.7 fixes many of the problems reported there, works on Windows 10 and Windows 11, and adds a few things that were asked for: see [What's new in 1.7](#whats-new-in-17). Dijji's [documentation](https://github.com/Dijji/FileMeta/wiki) was written for version 1.6, and nearly all of it still applies.

## About File Meta

*Dijji's introduction, from version 1.6.*

In Windows XP, Explorer could see and edit metadata (for example comments or tags) for any type of file. In Vista and later, this has been possible only for certain types of file, such as Office documents, JPEGs and MP3s.

It is pretty clear that Microsoft originally intended to ship a broader capability. What this package does is wire together pieces that were built into Windows in readiness, but never joined up: it connects Explorer's ability to see and edit metadata with NTFS's support for storing property data in an annex to any file, and so allowing metadata to be added to files of any type. And because Windows Search uses the same property system hooks as Explorer, you can also search using this metadata, both in Explorer and from the Start Menu. That all this takes just one small DLL and some registry settings tells you how close Microsoft got.

One reason why Microsoft never shipped the complete solution is that all works well when the file is moved around between NTFS drives, but the metadata is lost when a file is, say, emailed, or moved to a FAT file system. Also, if your files are still being edited, then you need to check that associated metadata is preserved on save. Some file editors, rather than update the file in place, save updates using a write-new-file, delete-original-file, rename-new-to-original strategy that loses any metadata held in the annex to the original file. You do need to be aware of these limitations, but think of being able to add metadata to txt files, pdfs, anything, editable directly in Explorer! And because XP used the same storage mechanism for the general case (see [XP, Vista and File Metadata](https://github.com/Dijji/FileMeta/wiki/XP,-Vista-and-File-Metadata) for the full story), this package will also read some metadata written under XP, hidden by a Windows upgrade, and invisible ever since. Also, to help with unfriendly editors and non-NTFS transfers, the installation optionally sets up an Explorer context menu that lets you right click on a file to export its metadata to a separate XML file, and import it again to reapply it to the original file (or indeed to a different file). If you want to backup all your metadata, then there is also a command line utility for bulk metadata export and import that works with the same XML file format.

The final element of the package is a file association manager, to manage the registry settings that turn file metadata support on (and off) per file extension and tell Explorer to allow you to see and edit the metadata for a file type. By default, file metadata will not appear for any additional extensions, you need to turn support on explicitly per extension. To protect existing functionality, the file association manager will not let you interfere where Explorer already knows how to handle a file type, it only allows you to add metadata support for file types that aren't already covered by Windows or 3rd party software.

To see how File Metadata appears in Windows Explorer, look at [What you see](https://github.com/Dijji/FileMeta/wiki/What-you-see). For the installation steps, see [Getting Started](https://github.com/Dijji/FileMeta/wiki/Getting-Started), and to understand what happens when a file type already has a property handler, see [Using the File Meta Association Manager](https://github.com/Dijji/FileMeta/wiki/Using-the-File-Meta-Association-Manager).

## Installing

Download an installer from this repository's [Releases](../../releases):

- **FileMeta-1.7.0-x64.msi** for 64-bit Windows, which is nearly every PC running Windows 10 or Windows 11. It installs the 32-bit property handler as well, for 32-bit programs.
- **FileMeta-1.7.0-x86.msi** for 32-bit Windows only. It will not install on 64-bit Windows, where 64-bit Explorer could not use it.
- **FileMetaCommandLine-1.7.0-x64.msi** or **-x86.msi**, for the command line utility on its own.

File Meta needs .NET Framework 4.8, which is part of Windows 10 from the May 2019 Update, and of Windows 11, and an administrator to install it. It replaces version 1.6, and the file types that were given File Meta's property handler with 1.6 keep it, with their metadata; Add or Remove Programs now names "FileMeta contributors" as its publisher. The installers are not signed, so Windows SmartScreen may ask whether to run them.

After installing, use the File Association Manager, in the Start menu, to add File Meta's property handler to the file types you want metadata for.

## What's new in 1.7

Issue numbers are those of [Dijji's repository](https://github.com/Dijji/FileMeta/issues).

**Windows 10 and Windows 11**

- Built with Visual Studio 2022 or 2026, with the C runtime linked in, so the Visual C++ 2010 runtime is no longer needed, nor installed: a misplaced copy of it caused errors such as 0x800700C1 ([#3](https://github.com/Dijji/FileMeta/issues/3), [#90](https://github.com/Dijji/FileMeta/issues/90)).
- The Association Manager is built for .NET Framework 4.8, which Windows 10 and 11 include, rather than .NET Framework 3.5, which they do not.
- The installers are built with WiX Toolset v5, and each push is built, installed, tested, and upgraded from 1.6, on Windows Server 2022 and 2025, which share their code with Windows 10 and Windows 11.

**The property handler, which Explorer loads**

- It reads a file's metadata into memory and lets go of the file, so that Explorer no longer keeps files locked, or stops other programs saving them ([#58](https://github.com/Dijji/FileMeta/issues/58), [#63](https://github.com/Dijji/FileMeta/issues/63), [#75](https://github.com/Dijji/FileMeta/issues/75), [#97](https://github.com/Dijji/FileMeta/issues/97)).
- It runs a file type's own property handler, when File Meta extends one, in a separate process, so that a fault in that handler no longer brings down Explorer, which caused many of the crashes and hangs reported ([#44](https://github.com/Dijji/FileMeta/issues/44), [#69](https://github.com/Dijji/FileMeta/issues/69), [#76](https://github.com/Dijji/FileMeta/issues/76), [#78](https://github.com/Dijji/FileMeta/issues/78), [#85](https://github.com/Dijji/FileMeta/issues/85), [#90](https://github.com/Dijji/FileMeta/issues/90), [#101](https://github.com/Dijji/FileMeta/issues/101), [#129](https://github.com/Dijji/FileMeta/issues/129)).
- It works with paths longer than 260 characters, and repairs metadata that has been damaged ([#93](https://github.com/Dijji/FileMeta/issues/93)).
- It logs only when asked to, and never lets an error escape into Explorer ([#147](https://github.com/Dijji/FileMeta/issues/147)).
- It can keep a file's Date Modified when its metadata is changed, so that backup programs are not misled ([#105](https://github.com/Dijji/FileMeta/issues/105)).

**The context menu**

- Right-clicking a file with a path longer than 260 characters no longer brings Explorer down ([#157](https://github.com/Dijji/FileMeta/issues/157)), the Metadata menu no longer takes Rename's shortcut key ([#142](https://github.com/Dijji/FileMeta/issues/142)), and it stays out of menus that are not for files ([#14](https://github.com/Dijji/FileMeta/issues/14)).
- Explorer shows the new values as soon as metadata is imported or deleted, and files that are online only, in OneDrive for example, are not downloaded to look for metadata.
- Exported XML files can be hidden, and exporting over a hidden one works ([#132](https://github.com/Dijji/FileMeta/issues/132)).
- The Export menu for file types whose own property handler Windows will not let File Meta replace, such as .m4a, is now installed ([#122](https://github.com/Dijji/FileMeta/issues/122)).

**The command line**

- FileMeta.exe can now list, read and change properties, not just export and import them ([#89](https://github.com/Dijji/FileMeta/issues/89), [#99](https://github.com/Dijji/FileMeta/issues/99), [#111](https://github.com/Dijji/FileMeta/issues/111)), including the tags and other properties of folders ([#35](https://github.com/Dijji/FileMeta/issues/35), [#67](https://github.com/Dijji/FileMeta/issues/67), [#87](https://github.com/Dijji/FileMeta/issues/87), [#106](https://github.com/Dijji/FileMeta/issues/106)). See [The command line](#the-command-line).
- It writes any character, where 1.6 stopped at the first that was not ASCII.

**The File Association Manager**

- It says what went wrong when something does, rather than closing without a word ([#22](https://github.com/Dijji/FileMeta/issues/22), [#62](https://github.com/Dijji/FileMeta/issues/62), [#103](https://github.com/Dijji/FileMeta/issues/103), [#149](https://github.com/Dijji/FileMeta/issues/149)).
- It can find an extension in the list, and add one that is not there ([#42](https://github.com/Dijji/FileMeta/issues/42), [#79](https://github.com/Dijji/FileMeta/issues/79), [#117](https://github.com/Dijji/FileMeta/issues/117), [#150](https://github.com/Dijji/FileMeta/issues/150)), and fits on smaller screens ([#48](https://github.com/Dijji/FileMeta/issues/48)).
- Profiles show the names that Explorer shows for properties, beside their canonical names ([#24](https://github.com/Dijji/FileMeta/issues/24)).
- A Settings window changes the options described in [Settings](#settings).

## The command line

FileMeta.exe is installed in `C:\Program Files\File Metadata`. It works with files of the types that File Meta's property handler has been added to, and with folders.

```
FileMeta -l report.txt                               list the properties of a file
FileMeta -g=Tags report.txt                          show one property
FileMeta -s="Tags=red;green" -s="Title=Q3 report" report.txt
FileMeta -a=Tags=blue -r=Tags=red *.txt              add and remove one value of several
FileMeta -r=Title report.txt                         remove a property
FileMeta -s="Tags=photos;2026" "D:\Pictures\Trip"    tag a folder
FileMeta -e -f=D:\Backup *.txt                       export metadata to XML files in D:\Backup
FileMeta -i -f=D:\Backup *.txt                       and import it again
FileMeta --help
```

- A property can be named as Explorer names it (Tags), by its canonical name (System.Keywords), or by that without System. (Keywords).
- Separate the values of a property that holds several, such as Tags, with semicolons, and put quotes around anything with a semicolon or a space in it, as above. This works in both Command Prompt and PowerShell.
- Dates are written as `2026-12-07` or `2026-12-07T09:30`, in local time, or with a `Z` on the end in UTC. With `-w`, `-l` and `-g` show values as they are stored rather than as Explorer shows them.
- With `-e`, `-H` makes the XML files hidden, `-c` writes the XML to the console, and `-x=file.xml` names the XML file for a single file.
- The exit code is 0 when everything worked.

Windows reads some of a folder's properties, among them Tags, Title, Authors and Rating, from the folder's desktop.ini file, so that Explorer shows them and Windows Search finds folders by them, but it has no way to change them. FileMeta.exe writes them to desktop.ini, and marks the folder so that Windows reads it; when the last of them is removed, and nothing else is left in desktop.ini, it removes the file and the mark. Windows does not show some properties for folders, such as Comment and Subject, and FileMeta.exe says so when it writes one.

## Settings

The File Association Manager's Settings window changes the first four of these for everyone who uses the computer. They are kept in `HKEY_LOCAL_MACHINE\SOFTWARE\FileMeta`, and a DWORD value of the same name in `HKEY_CURRENT_USER\Software\FileMeta` takes their place for one user.

| Value | What it does |
| --- | --- |
| `PreserveDateModified` | 1 puts a file's Date Modified back after its metadata has been written. The default is 0. |
| `HideExportedXml` | 1 makes the XML files that metadata is exported to hidden. The default is 0. |
| `ChainedHandlerIsolation` | How a file type's own property handler is run, when File Meta extends one: 1, the default, in a separate process unless the handler says that it is safe in the calling program; 2, always in a separate process; 0, in the calling program, as 1.6 did. |
| `LogLevel` | 1 logs errors, and 2 everything the property handler is asked to do, to `%LOCALAPPDATA%\FileMeta\Logs`. The default is 0, no logging. |
| `LogMaxSizeKB` | The size of log file at which a new one is started. Only one old file is kept. The default is 1024. |

## Building

You need:

- Visual Studio 2022 or later, or its Build Tools, with the "Desktop development with C++" workload
- the .NET SDK, 8 or later, which builds the C# projects and fetches WiX Toolset v5 from NuGet

Then, in PowerShell:

```powershell
.\build.ps1                                   # the programs for x64 and x86, and the four installers, into artifacts\
.\build.ps1 -Platforms x64 -NoInstallers      # just the 64-bit programs
```

The C++ programs are built into `x64\Release\` and `Release\` (for x86). Opening FileMetadata.sln in Visual Studio, with the ".NET desktop development" workload too, builds the same programs, but not the installers, which build.ps1 builds after them.

Windows Installer cannot work with very long paths, so if building an installer fails with error WIX0216, build from a folder with a shorter path.

To make a release, change the version in `Setup\Setup.wixproj`, `CommandLine\CommandLineSetup\CommandLineSetup.wixproj`, the `.rc` files of the C++ projects and the `AssemblyInfo.cs` files, and push a tag such as `v1.7.0`: GitHub Actions then builds and tests it, and makes a draft release with the installers.

## Testing

- `Tests\HandlerTest` tests the property handler and the context menu handler by loading the DLLs directly, so nothing needs to be installed:

  ```powershell
  .\x64\Release\HandlerTest.exe .\x64\Release\FileMetaPropertyHandler.dll $env:TEMP\handlertest --context-menu .\x64\Release\FileMetaContextMenuHandler.dll
  ```

  With File Meta installed and its property handler added to .jpg files, `--registered` runs the tests that need it registered too.
- `CommandLine\CommandLineTest\Test-CommandLine.ps1` tests FileMeta.exe as installed, with File Meta's property handler added to .fmtest files.
- `Tests\Test-Installation.ps1` checks what the 64-bit installer has installed, and with `-Removed`, that it has all gone.

[`.github/workflows/build.yml`](.github/workflows/build.yml) runs all of these on GitHub Actions: it builds everything, installs it on Windows Server 2022 and 2025, tests it, and removes it again, and checks that it upgrades 1.6.

## Licence

File Meta was written by Dijji, and is released under the Microsoft Public License: see [LICENCE.md](LICENCE.md). It includes RapidXML, the Windows API Code Pack and GongSolutions.Wpf.DragDrop, under the licences in this folder.
