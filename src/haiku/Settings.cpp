/*
 * Hydrogen
 * Copyright(c) 2008-2026 The hydrogen development team [hydrogen-devel@lists.sourceforge.net]
 * Haiku port: Copyright(c) 2026 idumych (https://github.com/idumych)
 *
 * http://www.hydrogen-music.org
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY, without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see https://www.gnu.org/licenses
 *
 */

#include "Settings.h"

#include <Autolock.h>
#include <Directory.h>
#include <File.h>
#include <FindDirectory.h>
#include <Locker.h>
#include <Message.h>
#include <Screen.h>
#include <String.h>

#include <cstdio>

namespace Settings
{

static BMessage sSettings;
static bool sLoaded = false;
static BLocker sLock( "settings" );

static BPath appDirectory( directory_which which )
{
	BPath path;
	if ( find_directory( which, &path, true ) == B_OK ) {
		path.Append( "Hydrogen" );
		create_directory( path.Path(), 0755 );
	}
	return path;
}

BPath directory()
{
	return appDirectory( B_USER_SETTINGS_DIRECTORY );
}

BPath userDataDirectory()
{
	// ~/config/data belongs to the read-only package tree, so user songs,
	// kits and patterns live with the settings, like upstream's macOS
	// "Application Support/Hydrogen/data".
	BPath path = directory();
	path.Append( "data" );
	create_directory( path.Path(), 0755 );
	return path;
}

BPath logFile()
{
	BPath path;
	if ( find_directory( B_USER_LOG_DIRECTORY, &path, true ) == B_OK ) {
		path.Append( "Hydrogen.log" );
	}
	return path;
}

static BPath settingsFile()
{
	BPath path = directory();
	path.Append( "Window settings" );
	return path;
}

static BPath settingsFile();

/** The settings, loaded on first use; the caller holds sLock. */
static BMessage& settings()
{
	if ( ! sLoaded ) {
		BFile file( settingsFile().Path(), B_READ_ONLY );
		if ( file.InitCheck() != B_OK || sSettings.Unflatten( &file ) != B_OK ) {
			sSettings.MakeEmpty();
		}
		sLoaded = true;
	}
	return sSettings;
}

bool getBool( const char* sName, bool bFallback )
{
	BAutolock lock( sLock );
	return settings().GetBool( sName, bFallback );
}

void setBool( const char* sName, bool bValue )
{
	BAutolock lock( sLock );
	settings().SetBool( sName, bValue );
}

int32 getInt32( const char* sName, int32 nFallback )
{
	BAutolock lock( sLock );
	return settings().GetInt32( sName, nFallback );
}

void setInt32( const char* sName, int32 nValue )
{
	BAutolock lock( sLock );
	settings().SetInt32( sName, nValue );
}

std::vector<float> getFloats( const char* sName )
{
	BAutolock lock( sLock );
	std::vector<float> values;
	float fValue = 0;
	for ( int32 i = 0; settings().FindFloat( sName, i, &fValue ) == B_OK; i++ ) {
		values.push_back( fValue );
	}
	return values;
}

void setFloats( const char* sName, const std::vector<float>& values )
{
	BAutolock lock( sLock );
	settings().RemoveName( sName );
	for ( float fValue : values ) {
		settings().AddFloat( sName, fValue );
	}
}

bool hasFrame( const char* sName )
{
	BAutolock lock( sLock );
	return settings().HasRect( sName );
}

void save()
{
	BAutolock lock( sLock );
	// Written aside and renamed over the old file, so a crash mid-write
	// doesn't leave an empty one behind.
	const BPath path = settingsFile();
	BString sTemp( path.Path() );
	sTemp << "~";
	BFile file( sTemp.String(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE );
	if ( file.InitCheck() != B_OK || settings().Flatten( &file ) != B_OK || file.Sync() != B_OK ) {
		return;
	}
	rename( sTemp.String(), path.Path() );
}

BRect frame( const char* sName, BRect fallback )
{
	BRect stored;
	{
		BAutolock lock( sLock );
		if ( settings().FindRect( sName, &stored ) != B_OK || ! stored.IsValid() ) {
			return fallback;
		}
	}
	// Keep at least part of the window, title tab included, on screen.
	const BRect screen = BScreen().Frame();
	if ( ! screen.Intersects( stored ) || stored.top < screen.top ||
		 stored.top > screen.bottom - 20 ) {
		return fallback;
	}
	return stored;
}

void setFrame( const char* sName, BRect frame )
{
	BAutolock lock( sLock );
	settings().SetRect( sName, frame );
}

};
