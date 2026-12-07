// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

using System;
using System.Collections.Generic;
using System.IO;
using Microsoft.Win32;

namespace FileMetadataAssociationManager
{
    // The settings shared by the property handler, the context menu handler and FileMeta.exe, as described in
    // Common\FileMetaSettings.h. They are kept for everyone in HKEY_LOCAL_MACHINE\SOFTWARE\FileMeta, in the 64-bit
    // view of the registry, so that 32-bit and 64-bit programs see the same, and a value in
    // HKEY_CURRENT_USER\Software\FileMeta overrides one of them for that user. A missing value means the default,
    // so a value that is set back to its default is removed.
    public class HandlerSettings
    {
        const string KeyPath = @"SOFTWARE\FileMeta";
        const string PreserveDateModifiedName = "PreserveDateModified";
        const string HideExportedXmlName = "HideExportedXml";
        const string ChainedHandlerIsolationName = "ChainedHandlerIsolation";
        const string LogLevelName = "LogLevel";
        const string LogMaxSizeKBName = "LogMaxSizeKB";

        // Put a file's Date Modified back after its metadata has been written
        public bool PreserveDateModified { get; set; }

        // Make the XML files that metadata is exported to hidden
        public bool HideExportedXml { get; set; }

        // 0 = run chained property handlers in the calling program, 1 = in a separate process unless the handler
        // says it is safe in-process (the default), 2 = always in a separate process
        public int ChainedHandlerIsolation { get; set; } = 1;

        // 0 = no logging (the default), 1 = errors, 2 = every call made to the property handler
        public int LogLevel { get; set; }

        // Where the property handler writes its logs, for the user running the Association Manager
        public static string LogFolder
        {
            get
            {
                return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "FileMeta", "Logs");
            }
        }

        static RegistryKey OpenMachineKey(bool writable)
        {
            using (RegistryKey hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,
                Environment.Is64BitOperatingSystem ? RegistryView.Registry64 : RegistryView.Default))
            {
                return writable ? hklm.CreateSubKey(KeyPath) : hklm.OpenSubKey(KeyPath, false);
            }
        }

        // A DWORD value is read as an int; anything else is ignored, as the handlers ignore it
        static int ReadDword(RegistryKey key, string name, int defaultValue)
        {
            object value = key.GetValue(name);
            return value is int ? (int)value : defaultValue;
        }

        public static HandlerSettings Load()
        {
            var settings = new HandlerSettings();
            using (RegistryKey key = OpenMachineKey(false))
            {
                if (key != null)
                {
                    settings.PreserveDateModified = ReadDword(key, PreserveDateModifiedName, 0) != 0;
                    settings.HideExportedXml = ReadDword(key, HideExportedXmlName, 0) != 0;
                    settings.ChainedHandlerIsolation = Math.Max(0, Math.Min(2, ReadDword(key, ChainedHandlerIsolationName, 1)));
                    settings.LogLevel = Math.Max(0, Math.Min(2, ReadDword(key, LogLevelName, 0)));
                }
            }
            return settings;
        }

        public void Save()
        {
            using (RegistryKey key = OpenMachineKey(true))
            {
                Write(key, PreserveDateModifiedName, PreserveDateModified ? 1 : 0, 0);
                Write(key, HideExportedXmlName, HideExportedXml ? 1 : 0, 0);
                Write(key, ChainedHandlerIsolationName, ChainedHandlerIsolation, 1);
                Write(key, LogLevelName, LogLevel, 0);
            }
        }

        static void Write(RegistryKey key, string name, int value, int defaultValue)
        {
            if (value == defaultValue)
                key.DeleteValue(name, false);
            else
                key.SetValue(name, value, RegistryValueKind.DWord);
        }

        // The names of the settings that the current user has values of their own for, which override these
        public static IList<string> CurrentUserOverrides()
        {
            var names = new List<string>();
            using (RegistryKey key = Registry.CurrentUser.OpenSubKey(KeyPath, false))
            {
                if (key != null)
                {
                    foreach (string name in new[] { PreserveDateModifiedName, HideExportedXmlName, ChainedHandlerIsolationName,
                                                    LogLevelName, LogMaxSizeKBName })
                    {
                        if (key.GetValue(name) != null)
                            names.Add(name);
                    }
                }
            }
            return names;
        }
    }
}
