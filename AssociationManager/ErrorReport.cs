// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

using System;
using System.IO;
using System.Reflection;
using System.Text;
using System.Windows;
using AssociationMessages;

namespace FileMetadataAssociationManager
{
    // Reports errors that would otherwise close the Association Manager without a word (upstream issues #149, #103,
    // #62 and #22): it says what went wrong, and writes the details to a log file that can go with a bug report
    static class ErrorReport
    {
        const long MaxLogSize = 256 * 1024;

        public static string LogPath
        {
            get
            {
                return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                    "FileMeta", "AssociationManager.log");
            }
        }

        // what says what was being done, where that helps, and may be null
        public static void Show(Exception ex, string what = null)
        {
            string log = Log(ex, what);

            var ae = ex as AssocMgrException;
            var message = new StringBuilder();
            if (what != null)
                message.Append(what).Append("\r\n\r\n");
            message.Append(ae != null ? ae.DisplayString : ex.Message);
            if (log != null)
                message.Append("\r\n\r\n").AppendFormat(LocalizedMessages.ErrorDetailsLogged, log);

            try
            {
                MessageBox.Show(message.ToString(), LocalizedMessages.ErrorHeader, MessageBoxButton.OK, MessageBoxImage.Error);
            }
            catch (Exception)
            {
                // Nothing more can be done
            }
        }

        // Returns the path of the log file, or null if it could not be written
        public static string Log(Exception ex, string what = null)
        {
            try
            {
                string path = LogPath;
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                var fi = new FileInfo(path);
                if (fi.Exists && fi.Length > MaxLogSize)
                    fi.Delete();

                File.AppendAllText(path, String.Format("{0:yyyy-MM-dd HH:mm:ss} FileMetaAssociationManager {1} on {2}{3}\r\n{4}\r\n\r\n",
                    DateTime.Now, Assembly.GetExecutingAssembly().GetName().Version, Environment.OSVersion.VersionString,
                    what != null ? ": " + what : "", ex), Encoding.UTF8);
                return path;
            }
            catch (Exception)
            {
                return null;
            }
        }
    }
}
