// Copyright (c) 2013, Dijji, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

#include "stdafx.h"
#include "XmlHelpers.h"
#include "tclap/CmdLine.h"
#include "resource.h"
#include "PropertyCommands.h"
#include "..\Common\FileMetaSettings.h"
#include <iostream>
#include <algorithm>
#include <strsafe.h>
#include <direct.h>
#include <io.h>
#include <fcntl.h>

using namespace rapidxml;
using namespace TCLAP;
using namespace std;

// PathFileExists, used before, fails for paths longer than MAX_PATH
static bool FileExists(const wstring& path)
{
	return GetFileAttributesW(FileMetaPaths::ToExtendedPath(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Unicode text is written to the console as UTF-16, so that it shows correctly whatever the console's code page,
// and to a file or pipe as UTF-8. FileMeta 1.6 wrote only ASCII: the first other character stopped all output.
static void SetUnicodeOutput(FILE* stream, DWORD handle)
{
	DWORD mode;
	bool console = GetConsoleMode(GetStdHandle(handle), &mode) != FALSE;
	_setmode(_fileno(stream), console ? _O_U16TEXT : _O_U8TEXT);
}

int wmain(int argc, WCHAR* argv[])
{
	int result = 0;
	bool prompt = false;
	CoInitialize(NULL);
	SetUnicodeOutput(stdout, STD_OUTPUT_HANDLE);
	SetUnicodeOutput(stderr, STD_ERROR_HANDLE);

	try
	{
		CExtensionChecker checker;

		// Define the command line object.
		CmdLine cmd(L"Export, import or delete File Meta metadata, and read or change the properties of files and folders.\n"
			L"Separate the values of a property that holds several, such as Tags, with semicolons, and put quotes around "
			L"anything containing a semicolon or a space, for example -s=\"Tags=red;green\".", L'=', L"1.7");

		// Define function switches. Exactly one function must be chosen, which is checked after parsing, as the
		// property changes -s, -a and -r can be used together.
		SwitchArg deleteSwitch(L"d",L"delete",L"Remove all metadata from file", false);
		cmd.add(deleteSwitch);
		SwitchArg importSwitch(L"i",L"import",L"Import metadata from XML", false);
		cmd.add(importSwitch);
		SwitchArg exportSwitch(L"e",L"export",L"Export metadata to XML", false);
		cmd.add(exportSwitch);

		// Define property functions (upstream issues #89, #99 and #111)
		SwitchArg listSwitch(L"l",L"list",L"List the properties of each file or folder", false);
		cmd.add(listSwitch);
		MultiArg<wstring> getArg(L"g",L"get",L"Show a property, named as in System.Keywords, Keywords or Tags", false, L"property");
		cmd.add(getArg);
		MultiArg<wstring> setArg(L"s",L"set",L"Set a property; an empty value removes it", false, L"property=value");
		cmd.add(setArg);
		MultiArg<wstring> addArg(L"a",L"add",L"Add values to a property that holds several, such as Tags", false, L"property=value");
		cmd.add(addArg);
		MultiArg<wstring> removeArg(L"r",L"remove",L"Remove values from a property that holds several, or without a value remove the property", false, L"property[=value]");
		cmd.add(removeArg);
		SwitchArg rawSwitch(L"w",L"raw",L"With -l or -g, show values as they are stored rather than as Explorer shows them", false);
		cmd.add(rawSwitch);

		// Define prompt switch
		SwitchArg promptSwitch(L"p",L"prompt",L"After execution, prompt to continue", false);
		cmd.add(promptSwitch);

		// Define Explorer view of meta data switch
		SwitchArg explorerSwitch(L"v", L"explorer", L"Export the metadata that Explorer sees", false);
		cmd.add(explorerSwitch);

		// Define XML file name override
		ValueArg<wstring> xmlFileArg(L"x",L"xml",L"Name of XML file (only valid if one target file)",false,L"",L"file name");
		cmd.add( xmlFileArg );

		// Define XML file directory override
		ValueArg<wstring> xmlDirArg(L"f",L"folder",L"Directory for XML files (default is same directory as target file)",false,L"",L"directory name");
		cmd.add( xmlDirArg );

		// Define XML console override
		SwitchArg xmlConsoleSwitch(L"c",L"console",L"Output XML to console instead of file (only valid for --export)",false);
		cmd.add( xmlConsoleSwitch );

		// Define hidden XML file switch (upstream issue #132)
		SwitchArg hiddenSwitch(L"H",L"hidden",L"Make the XML files hidden (only valid for --export)",false);
		cmd.add( hiddenSwitch );

		// Define target file
		UnlabeledMultiArg<wstring> fileArg(L"file",L"Names of target files or folders", true,L"file name",false);
		cmd.add( fileArg );

		// Parse the args, calling the program FileMeta in messages rather than by its full path
		vector<wstring> args(argv, argv + argc);
		if (!args.empty())
			args[0] = L"FileMeta";
		cmd.parse( args );

		prompt = promptSwitch.getValue();
		vector<wstring> targetFiles(fileArg.getValue());

		bool editing = setArg.isSet() || addArg.isSet() || removeArg.isSet();
		int functions = deleteSwitch.isSet() + importSwitch.isSet() + exportSwitch.isSet() + listSwitch.isSet() + getArg.isSet() + editing;
		if (functions != 1)
			throw ArgException(L"Choose one of -e, -i, -d, -l, -g, or -s, -a and -r", L"function");
		if (rawSwitch.isSet() && !listSwitch.isSet() && !getArg.isSet())
			throw ArgException(L"-w can only be used with -l or -g", L"raw");

		if (xmlFileArg.isSet())
		{
			if (targetFiles.size() > 1)
				throw ArgException(L"-x cannot be used with multiple files", L"xml");
			else if (xmlDirArg.isSet())
				throw ArgException(L"-x and -f cannot be used together", L"xml");
			else if (xmlConsoleSwitch.isSet())
				throw ArgException(L"-x and -c cannot be used together", L"xml");
		}
		else if (xmlDirArg.isSet())
		{
			if (!PathIsDirectory(xmlDirArg.getValue().c_str()))
				throw ArgException(L"Cannot find directory", L"f");
			else if (xmlConsoleSwitch.isSet())
				throw ArgException(L"-f and -c cannot be used together", L"console");
		}
		else if (xmlConsoleSwitch.isSet())
		{
			if (!exportSwitch.isSet())
				throw ArgException(L"-c can only be used with -e", L"console");
		}
		else if (explorerSwitch.isSet())
		{
			if (!exportSwitch.isSet())
				throw ArgException(L"-v can only be used with -e", L"explorer");
		}
		if (hiddenSwitch.isSet() && (!exportSwitch.isSet() || xmlConsoleSwitch.isSet()))
			throw ArgException(L"-H can only be used with -e, to write XML files", L"hidden");
		bool hideXml = hiddenSwitch.isSet() || FileMetaSettings::GetDword(FileMetaSettings::HideExportedXml, 0) != 0;

		// The property functions
		bool done = true;
		if (listSwitch.isSet())
		{
			result = ListProperties(targetFiles, rawSwitch.isSet());
		}
		else if (getArg.isSet())
		{
			result = GetProperties(targetFiles, getArg.getValue(), rawSwitch.isSet());
		}
		else if (editing)
		{
			// Values are set first, then removed, then added, so that -r and -a together replace one value with another
			vector<PropertyEdit> edits;
			const pair<PropertyEditKind, MultiArg<wstring>*> kinds[] = {
				{ PropertyEditKind::Set, &setArg }, { PropertyEditKind::Remove, &removeArg }, { PropertyEditKind::Add, &addArg } };
			for (const auto& kind : kinds)
			{
				for (const wstring& text : kind.second->getValue())
				{
					PropertyEdit edit;
					if (!ParsePropertyEdit(kind.first, text, edit))
						throw ArgException(L"Give a property and a value, as in Tags=red", kind.second->getName());
					edits.push_back(edit);
				}
			}
			result = EditProperties(targetFiles, edits);
		}
		else
			done = false;

		// Otherwise export, import or delete
		if (!done)

		for (auto pos = targetFiles.begin(); pos != targetFiles.end(); ++pos)
		{
			wstring targetFile(*pos);

			if (!FileExists(targetFile))
			{
				wcerr << L"Cannot find file \"" << targetFile.c_str() << L"\"" << endl;
				result = ERROR_FILE_NOT_FOUND;
				break;
			}
			else if (0 == checker.HasPropertyHandler(targetFile) ||
					 (-1 == checker.HasPropertyHandler(targetFile) && !explorerSwitch.isSet()))
			{
				// Skip files that do not have our property handler,
				// unless we were asked for the Explorer view
				continue;
			}
			else if (deleteSwitch.isSet())
			{
				// We need to check if metadata is present, to avoid adding an empty alternate stream by opening
				// r/w when no metadata stream is present
				if (S_OK != MetadataPresent(targetFile))
					continue;

				DeleteMetadata(targetFile);

				wcout << L"Removed all metadata from " << targetFile <<  endl;
			}
			else
			{
				wstring xmlFile;

				// Build XML file name 
				if (xmlFileArg.isSet())
				{
					// use specified file
					xmlFile = xmlFileArg.getValue();
				}
				else if (xmlDirArg.isSet())
				{
					// build from specified directory and target file name, which may together be longer than MAX_PATH
					xmlFile = xmlDirArg.getValue();
					if (!xmlFile.empty() && xmlFile.back() != L'\\' && xmlFile.back() != L'/')
						xmlFile += L'\\';
					xmlFile += PathFindFileName(targetFile.c_str());
					xmlFile += MetadataFileSuffix;
				}
				else
				{
					// build from full target file name
					xmlFile = targetFile + MetadataFileSuffix;
				}


				if (exportSwitch.isSet())
				{
					xml_document<WCHAR> doc;
					ExportMetadata(&doc, targetFile, explorerSwitch.isSet());

					if (xmlConsoleSwitch.isSet())
					{
						wstring s;
						print(std::back_inserter(s), doc, 0);
						wcout << s << endl;
					}
					else
					{
						WriteMetadataXmlFile(xmlFile, &doc, hideXml);
						wcout << L"Exported metadata to " << xmlFile << endl;
					}
				}
				// Must be import, so XML file needs to exist
				else if (!FileExists(xmlFile))
				{
					wcerr << L"Cannot find XML file \"" << xmlFile.c_str() << L"\"" << endl;
					result = ERROR_FILE_NOT_FOUND;
					break;
				}
				else
				{
					xml_document<WCHAR> doc;
					ReadMetadataXmlFile(xmlFile, &doc);
					ImportMetadata(&doc, targetFile);

					wcout << L"Imported metadata to " << targetFile << L" from " << xmlFile <<  endl;
				}
			}
		}
	}
	catch (ArgException &e)  // catch any exceptions
	{
		wcerr << L"error: " << e.error() << L" for arg " << e.argId() << endl; 
		result = ERROR_INVALID_PARAMETER;
	}
	catch (CPHException &e)
	{
		wcerr << e.GetMessage() << endl;
		result = e.GetError();
	}

	if (prompt)
	{
		wcout << L"Hit any key to continue...";
		_getwch();
	}

	CoUninitialize();

	return result;
}

// An implementation of this is required by XmlHelpers
int AccessResourceString(UINT uId, LPWSTR lpBuffer, int nBufferMax)
{
	return LoadStringW(GetModuleHandle(NULL), uId, lpBuffer, nBufferMax);
}

