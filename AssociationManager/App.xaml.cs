using System;
using System.Windows;
using System.Windows.Threading;

namespace FileMetadataAssociationManager
{
    /// <summary>
    /// Interaction logic for App.xaml
    /// </summary>
    public partial class App : Application
    {
        public App()
        {
            // Errors that nothing else catches are reported rather than closing the program without a word
            // (upstream issues #149, #103, #62 and #22)
            DispatcherUnhandledException += App_DispatcherUnhandledException;
            AppDomain.CurrentDomain.UnhandledException += CurrentDomain_UnhandledException;
        }

        private void App_DispatcherUnhandledException(object sender, DispatcherUnhandledExceptionEventArgs e)
        {
            ErrorReport.Show(e.Exception);
            e.Handled = true;

            // If the main window never appeared, there is nothing to go on with
            if (MainWindow == null || !MainWindow.IsVisible)
                Shutdown(1);
        }

        private void CurrentDomain_UnhandledException(object sender, UnhandledExceptionEventArgs e)
        {
            // From another thread, and the program will end
            var ex = e.ExceptionObject as Exception;
            if (ex != null)
                ErrorReport.Show(ex);
        }
    }
}
