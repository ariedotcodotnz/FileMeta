// Copyright (c) 2013, Dijji, and released under Ms-PL.  This, with other relevant licenses, can be found in the root of this distribution.

#include "stdafx.h"
#include "XmlHelpers.h"
#include "tclap/CmdLine.h"
#include "resource.h"
#include "..\Common\FileMetaSettings.h"
#include <iostream>
#include <algorithm>
#include <strsafe.h>
#include <direct.h>

using namespace rapidxml;
using namespace TCLAP;
using namespace std;

// PathFileExists, used before, fails for paths longer than MAX_PATH
static bool FileExists(const wstring& path)
{
	return GetFileAttributesW(FileMetaPaths::ToExtendedPath(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

int wmain(int argc, WCHAR* argv[])
{
	int result = 0;
	bool prompt = false;
	CoInitialize(NULL);

	try
	{  
		CExtensionChecker checker;

		// Define the command line object.
		CmdLine cmd(L"Export, import or delete File Meta metadata properties", L'=', L"0.1");

		// Define function switches
		SwitchArg deleteSwitch(L"d",L"delete",L"Remove all metadata from file", false);
		SwitchArg importSwitch(L"i",L"import",L"Import metadata from XML", false);
		SwitchArg exportSwitch(L"e",L"export",L"Export metadata to XML", true);
		vector<Arg*> functions;
		functions.push_back(&deleteSwitch);
		functions.push_back(&importSwitch);
		functions.push_back(&exportSwitch);
		cmd.xorAdd(functions);

		// Define prompt switch
		SwitchArg promptSwitch(L"p",L"prompt",L"After execution, prompt to continue", false);
		cmd.add(promptSwitch);

		// Define Explorer view of meta data switch
		SwitchArg explorerSwitch(L"v", L"explorer", L"Export metadata thisExplorer sees", false);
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
		UnlabeledMultiArg<wstring> fileArg(L"file",L"Names of target files", true,L"file name",false);
		cmd.add( fileArg );

		// Parse the args.
		cmd.parse( argc, argv );

		prompt = promptSwitch.getValue();
		vector<wstring> targetFiles(fileArg.getValue());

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

