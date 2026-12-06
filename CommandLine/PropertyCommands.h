// Copyright (c) 2026, FileMeta contributors, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.
//
// Reading and changing single properties from the command line (upstream issues #89, #99 and #111), through the
// Windows property system, so that they work for any file type that has a property handler: FileMeta's, where it
// has been added for the file type, or Windows' own, for example for JPEG or MP3 files. The properties of a folder
// are changed in its desktop.ini file, from which Windows reads them (upstream issues #35, #67, #87 and #106).

#pragma once

#include <string>
#include <vector>

enum class PropertyEditKind
{
    Set,        // -s Name=Value: replace the value; an empty value removes the property
    Add,        // -a Name=Value: add values to a property that holds several, such as Tags
    Remove      // -r Name=Value: remove values from a property that holds several; -r Name removes the property
};

struct PropertyEdit
{
    PropertyEditKind kind;
    std::wstring name;
    std::wstring value;
    bool hasValue;
};

// Parses "Name=Value", or "Name" alone when allowed. Returns false if the text is not of that form.
bool ParsePropertyEdit(PropertyEditKind kind, const std::wstring& text, PropertyEdit& edit);

// Each of these writes its results to standard output and its errors to standard error, and returns 0 if all
// went well, or otherwise the Windows error code of the last thing that failed.
// raw shows values as they are stored rather than as Explorer shows them.
int ListProperties(const std::vector<std::wstring>& targets, bool raw);
int GetProperties(const std::vector<std::wstring>& targets, const std::vector<std::wstring>& names, bool raw);
int EditProperties(const std::vector<std::wstring>& targets, const std::vector<PropertyEdit>& edits);
