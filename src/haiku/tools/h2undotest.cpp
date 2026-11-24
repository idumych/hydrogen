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

// h2undotest SONG
//
// Checks the native GUI's undo commands (PatternActions, SongActions,
// UndoStack) against the core, headless, on a copy of SONG (a demo song
// with at least two instruments and two patterns). Prints one line per
// check and exits 1 if any failed. Set H2_SYS_DATA to use a data folder
// other than the installed one.

#include <cstdio>
#include <cstdlib>

#include <QCoreApplication>
#include <QFileInfo>

#include <core/AudioEngine/AudioEngine.h>
#include <core/Basics/Drumkit.h>
#include <core/Basics/Instrument.h>
#include <core/Basics/InstrumentComponent.h>
#include <core/Basics/InstrumentList.h>
#include <core/Basics/Pattern.h>
#include <core/Basics/PatternList.h>
#include <core/Basics/Song.h>
#include <core/CoreActionController.h>
#include <core/EventQueue.h>
#include <core/Helpers/Filesystem.h>
#include <core/Hydrogen.h>
#include <core/Logger.h>
#include <core/Preferences/Preferences.h>

#include "../PatternActions.h"
#include "../SongActions.h"
#include "../UndoStack.h"

using namespace H2Core;

static int sFailures = 0;

static void check( bool bOk, const char* sWhat )
{
	printf( "%s  %s\n", bOk ? "ok  " : "FAIL", sWhat );
	if ( ! bOk ) {
		sFailures++;
	}
}

static std::shared_ptr<Song> song()
{
	return Hydrogen::get_instance()->getSong();
}

static std::shared_ptr<Instrument> instrument( int n )
{
	return song()->getDrumkit()->getInstruments()->get( n );
}

static int noteCount( int nPattern )
{
	return (int) song()->getPatternList()->get( nPattern )->getNotes()->size();
}

static void testNotes()
{
	PatternActions::NoteSpec spec;
	spec.nPosition = 7;
	spec.id = instrument( 0 )->getId();
	spec.sType = instrument( 0 )->getType();
	const int nBefore = noteCount( 0 );
	UndoStack::get().push( PatternActions::addNote( 0, spec ) );
	check( noteCount( 0 ) == nBefore + 1, "add note" );
	UndoStack::get().undo();
	check( noteCount( 0 ) == nBefore, "undo add note" );
	UndoStack::get().redo();
	check( noteCount( 0 ) == nBefore + 1, "redo add note" );

	UndoStack::get().push( PatternActions::setVelocity( 0, spec, 0.25f ) );
	auto velocityAt7 = [&]() {
		for ( const auto& [ nPos, pNote ] : *song()->getPatternList()->get( 0 )->getNotes() ) {
			if ( nPos == 7 && pNote->getInstrumentId() == spec.id ) {
				return pNote->getVelocity();
			}
		}
		return -1.0f;
	};
	check( velocityAt7() == 0.25f, "set velocity" );
	UndoStack::get().undo();
	check( velocityAt7() == spec.fVelocity, "undo set velocity" );
}

static void testInstrumentRename()
{
	auto pInstrument = instrument( 0 );
	const QString sOld = pInstrument->getName();
	UndoStack::get().push( SongActions::renameInstrument( static_cast<int>( pInstrument->getId() ), "Renamed" ) );
	check( instrument( 0 )->getName() == "Renamed", "rename instrument" );
	// Not undoable, made after the rename: undoing the rename keeps it.
	instrument( 0 )->setGain( 0.5f );
	UndoStack::get().undo();
	check( instrument( 0 )->getName() == sOld, "undo rename instrument" );
	check( instrument( 0 )->getGain() == 0.5f, "undo rename keeps a later gain change" );
}

static void testComponentRename()
{
	auto pHydrogen = Hydrogen::get_instance();
	pHydrogen->setSelectedInstrumentNumber( 0 );
	const QString sOld0 = instrument( 0 )->getComponent( 0 )->getName();
	const QString sOld1 = instrument( 1 )->getComponent( 0 )->getName();
	UndoStack::get().push( SongActions::renameComponent( 0, sOld0.toUtf8().constData(), "Top" ) );
	check( instrument( 0 )->getComponent( 0 )->getName() == "Top", "rename component" );
	pHydrogen->setSelectedInstrumentNumber( 1 );
	UndoStack::get().undo();
	check( instrument( 0 )->getComponent( 0 )->getName() == sOld0, "undo rename component: its instrument" );
	check( instrument( 1 )->getComponent( 0 )->getName() == sOld1, "undo rename component: not the selected one" );
}

static void testPatternRename()
{
	auto pPatterns = song()->getPatternList();
	auto pRenamed = pPatterns->get( 1 );
	const QString sOld = pRenamed->getName();
	UndoStack::get().push( SongActions::renamePattern( 1, "Moved" ) );
	check( pRenamed->getName() == "Moved", "rename pattern" );
	// Rows move without an undo step (e.g. a MIDI action).
	auto pNew = std::make_shared<Pattern>();
	pNew->setName( "Inserted" );
	pPatterns->insert( 0, pNew );
	UndoStack::get().undo();
	check( pRenamed->getName() == sOld, "undo rename pattern after its row moved" );
	check( pPatterns->get( 1 )->getName() != sOld, "undo rename pattern: not the row it had" );
}

static void testPropertiesOfOtherSong()
{
	SongActions::Properties p = SongActions::songProperties();
	p.sName = "Stale";
	auto pCommand = SongActions::setSongProperties( song(), p );
	const auto pOld = song();
	CoreActionController::setSong( Song::getEmptySong() );
	UndoStack::get().push( std::move( pCommand ) );
	check( song()->getName() != "Stale", "song properties for a song no longer open do nothing" );
	CoreActionController::setSong( pOld );
}

int main( int argc, char** argv )
{
	if ( argc < 2 ) {
		fprintf( stderr, "usage: %s SONG\n", argv[ 0 ] );
		return 2;
	}
	const QString sSong = QFileInfo( QString::fromLocal8Bit( argv[ 1 ] ) ).absoluteFilePath();

	QCoreApplication app( argc, argv );
	Logger* pLogger = Logger::bootstrap( Logger::Error, "", true, false );
	Base::bootstrap( pLogger, false );
	const char* sSysData = getenv( "H2_SYS_DATA" );
	Filesystem::bootstrap( pLogger, sSysData != nullptr ? sSysData : "", "", "", "" );
	Preferences::create_instance();
	Preferences::get_instance()->m_audioDriver = Preferences::AudioDriver::Fake;
	Hydrogen::create_instance( -1 );
	auto pHydrogen = Hydrogen::get_instance();

	auto pSong = CoreActionController::loadSong( sSong, "" );
	if ( pSong == nullptr || ! CoreActionController::setSong( pSong ) ||
		 pSong->getDrumkit()->getInstruments()->size() < 2 || pSong->getPatternList()->size() < 2 ) {
		fprintf( stderr, "unable to load song [%s] with two instruments and patterns\n",
				 sSong.toLocal8Bit().data() );
		delete pHydrogen;
		return 2;
	}
	pSong = nullptr;

	testNotes();
	testInstrumentRename();
	testComponentRename();
	testPatternRename();
	testPropertiesOfOtherSong();

	UndoStack::get().clear();
	delete pHydrogen;
	delete EventQueue::get_instance();
	printf( "%s\n", sFailures == 0 ? "PASS" : "FAIL" );
	return sFailures == 0 ? 0 : 1;
}
