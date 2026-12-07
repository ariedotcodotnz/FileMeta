// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

using System;
using System.Diagnostics;
using System.IO;
using System.Windows;
using AssociationMessages;

namespace FileMetadataAssociationManager
{
    // Changes the settings that File Meta's handlers and FileMeta.exe share, which could before be changed only
    // with the Registry Editor: keeping Date Modified (upstream issue #105), hiding exported XML files (#132), how
    // chained property handlers are run, and logging
    public partial class SettingsWindow : Window
    {
        private readonly HandlerSettings settings;

        public SettingsWindow()
        {
            InitializeComponent();

            settings = HandlerSettings.Load();
            preserveDate.IsChecked = settings.PreserveDateModified;
            hideXml.IsChecked = settings.HideExportedXml;
            (settings.ChainedHandlerIsolation == 0 ? isolationNever :
                settings.ChainedHandlerIsolation == 2 ? isolationAlways : isolationAuto).IsChecked = true;
            (settings.LogLevel == 1 ? logErrors : settings.LogLevel == 2 ? logAll : logOff).IsChecked = true;

            var overridden = HandlerSettings.CurrentUserOverrides();
            if (overridden.Count > 0)
            {
                overrides.Text = String.Format(LocalizedMessages.SettingsOverridden, String.Join(", ", overridden));
                overrides.Visibility = Visibility.Visible;
            }
        }

        private void ok_Click(object sender, RoutedEventArgs e)
        {
            settings.PreserveDateModified = preserveDate.IsChecked == true;
            settings.HideExportedXml = hideXml.IsChecked == true;
            settings.ChainedHandlerIsolation = isolationNever.IsChecked == true ? 0 : isolationAlways.IsChecked == true ? 2 : 1;
            settings.LogLevel = logErrors.IsChecked == true ? 1 : logAll.IsChecked == true ? 2 : 0;

            try
            {
                settings.Save();
                DialogResult = true;
            }
            catch (Exception ex)
            {
                ErrorReport.Show(ex, LocalizedMessages.SettingsNotSaved);
            }
        }

        private void openLogs_Click(object sender, RoutedEventArgs e)
        {
            try
            {
                string folder = HandlerSettings.LogFolder;
                Directory.CreateDirectory(folder);
                Process.Start("explorer.exe", "\"" + folder + "\"");
            }
            catch (Exception ex)
            {
                ErrorReport.Show(ex);
            }
        }
    }
}
