// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Windows.Data;

namespace FileMetadataAssociationManager
{
    // The names that Windows Explorer shows for properties, so that a property such as System.Photo.DateTaken
    // can be recognised as "Date taken" (upstream issue #24)
    public static class PropertyLabels
    {
        private static Dictionary<string, string> displayNames = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

        // The name Explorer shows for a property, or null if it has none, or it is not known
        public static string DisplayNameOf(string canonicalName)
        {
            if (String.IsNullOrEmpty(canonicalName))
                return null;

            string displayName;
            if (!displayNames.TryGetValue(canonicalName, out displayName))
            {
                displayName = LookUp(canonicalName);
                displayNames[canonicalName] = displayName;
            }
            return displayName;
        }

        // A property's name followed by the name Explorer shows for it, if there is one, keeping any leading '*'
        public static string Label(string nameString)
        {
            if (nameString == null)
                return null;

            string displayName = DisplayNameOf(nameString.TrimStart('*'));
            return displayName == null ? nameString : String.Format("{0} ({1})", nameString, displayName);
        }

        // A property group's name, such as Camera, followed by the name Explorer shows for it, if that differs
        public static string GroupLabel(string group)
        {
            if (group == null)
                return null;

            string displayName = DisplayNameOf("System.PropGroup." + group);
            return displayName == null || String.Equals(displayName, group, StringComparison.CurrentCultureIgnoreCase) ?
                group : String.Format("{0} ({1})", group, displayName);
        }

        private static string LookUp(string canonicalName)
        {
            IPropertyDescription description = null;
            try
            {
                PropertyKey key;
                if (PropertySystemNativeMethods.PSGetPropertyKeyFromName(canonicalName, out key) < 0)
                    return null;

                Guid guid = new Guid(ShellIIDGuid.IPropertyDescription);
                if (!CoreErrorHelper.Succeeded(PropertySystemNativeMethods.PSGetPropertyDescription(ref key, ref guid, out description)) ||
                    description == null)
                    return null;

                IntPtr p;
                if (!CoreErrorHelper.Succeeded(description.GetDisplayName(out p)) || p == IntPtr.Zero)
                    return null;

                string displayName = Marshal.PtrToStringUni(p);
                Marshal.FreeCoTaskMem(p);
                return String.IsNullOrWhiteSpace(displayName) ? null : displayName;
            }
            catch (Exception)
            {
                // A label is a convenience: the property's own name is shown without one
                return null;
            }
            finally
            {
                if (description != null)
                    Marshal.ReleaseComObject(description);
            }
        }
    }

    // Shows a property group's name, as listed by its name alone, with the name Explorer shows for it
    public class GroupLabelConverter : IValueConverter
    {
        public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
        {
            return PropertyLabels.GroupLabel(value as string);
        }

        public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture)
        {
            throw new NotSupportedException();
        }
    }
}
