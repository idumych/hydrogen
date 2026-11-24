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

#include "SongActions.h"

#include <Catalog.h>

#include <core/Basics/Drumkit.h>
#include <core/Basics/GridPoint.h>
#include <core/AudioEngine/AudioEngine.h>
#include <core/Basics/Instrument.h>
#include <core/Basics/InstrumentComponent.h>
#include <core/Basics/InstrumentList.h>
#include <core/Basics/Note.h>
#include <core/Basics/Pattern.h>
#include <core/Basics/PatternList.h>
#include <core/Basics/Song.h>
#include <core/CoreActionController.h>
#include <core/EventQueue.h>
#include <core/Helpers/Filesystem.h>
#include <core/Hydrogen.h>
#include <core/SoundLibrary/SoundLibraryDatabase.h>

#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "SongActions"

using namespace H2Core;

namespace SongActions
{

static std::shared_ptr<Song> song()
{
	return Hydrogen::get_instance()->getSong();
}

static std::shared_ptr<Pattern> patternAt( int nRow )
{
	auto pSong = song();
	if ( pSong == nullptr || nRow < 0 || nRow >= pSong->getPatternList()->size() ) {
		return nullptr;
	}
	return pSong->getPatternList()->get( nRow );
}

/** Where @a pPattern is in the song now (rows move as patterns are added
 * and removed), or -1. */
static int rowOf( const std::shared_ptr<Pattern>& pPattern )
{
	auto pSong = song();
	return pSong != nullptr && pPattern != nullptr ? pSong->getPatternList()->index( pPattern ) : -1;
}

/** Bars that pattern @a nRow plays in. */
static std::vector<int> columnsOf( int nRow )
{
	std::vector<int> columns;
	auto pSong = song();
	auto pPattern = patternAt( nRow );
	if ( pPattern == nullptr ) {
		return columns;
	}
	auto pColumns = pSong->getPatternGroupVector();
	for ( int i = 0; i < (int) pColumns->size(); i++ ) {
		if ( ( *pColumns )[ i ]->index( pPattern ) != -1 ) {
			columns.push_back( i );
		}
	}
	return columns;
}

// Toggling is its own inverse, like upstream's Toggle action.
class CellCommand : public UndoCommand
{
public:
	CellCommand( int nColumn, int nRow )
		: UndoCommand( B_TRANSLATE( "toggle cell" ) ), m_nColumn( nColumn ), m_nRow( nRow ) {}

	void redo() override { CoreActionController::toggleGridCell( GridPoint( m_nColumn, m_nRow ) ); }
	void undo() override { redo(); }

private:
	int m_nColumn, m_nRow;
};

std::unique_ptr<UndoCommand> toggleCell( int nColumn, int nRow )
{
	return std::make_unique<CellCommand>( nColumn, nRow );
}

/** Inserts a copy of a pattern at a position; undo removes it. */
class InsertCommand : public UndoCommand
{
public:
	InsertCommand( const char* sName, int nPosition, std::shared_ptr<Pattern> pPattern )
		: UndoCommand( sName ), m_nPosition( nPosition ), m_pPattern( pPattern ) {}

	void redo() override
	{
		CoreActionController::setPattern( std::make_shared<Pattern>( m_pPattern ), m_nPosition, false );
	}
	void undo() override { CoreActionController::removePattern( m_nPosition ); }

private:
	int m_nPosition;
	std::shared_ptr<Pattern> m_pPattern;
};

/** Removes a pattern; undo puts a copy back at its position. */
class RemoveCommand : public UndoCommand
{
public:
	RemoveCommand( int nPosition, std::shared_ptr<Pattern> pPattern )
		: UndoCommand( B_TRANSLATE( "delete pattern" ) )
		, m_nPosition( nPosition ), m_pPattern( std::make_shared<Pattern>( pPattern ) ) {}

	void redo() override { CoreActionController::removePattern( m_nPosition ); }
	void undo() override
	{
		CoreActionController::setPattern( std::make_shared<Pattern>( m_pPattern ), m_nPosition, false );
	}

private:
	int m_nPosition;
	std::shared_ptr<Pattern> m_pPattern;
};

std::unique_ptr<UndoCommand> newPattern()
{
	auto pSong = song();
	if ( pSong == nullptr ) {
		return nullptr;
	}
	auto pPatterns = pSong->getPatternList();
	// Upstream names new patterns "Pattern N" and takes author and licence
	// from the song (its properties dialog comes later in the port).
	auto pPattern = std::make_shared<Pattern>();
	pPattern->setName( pPatterns->findUnusedPatternName(
		QString( "Pattern %1" ).arg( pPatterns->size() + 1 ) ) );
	pPattern->setAuthor( pSong->getAuthor() );
	pPattern->setLicense( pSong->getLicense() );
	const int nSelected = Hydrogen::get_instance()->getSelectedPatternNumber();
	const int nPosition = nSelected >= 0 ? nSelected + 1 : pPatterns->size();
	return std::make_unique<InsertCommand>( B_TRANSLATE( "new pattern" ), nPosition, pPattern );
}

std::unique_ptr<UndoCommand> duplicatePattern( int nRow )
{
	auto pOriginal = patternAt( nRow );
	if ( pOriginal == nullptr ) {
		return nullptr;
	}
	auto pMacro = std::make_unique<MacroCommand>( B_TRANSLATE( "duplicate pattern" ) );
	auto pCopy = std::make_shared<Pattern>( pOriginal );
	pMacro->add( std::make_unique<InsertCommand>( "", nRow + 1, pCopy ) );
	for ( int nColumn : columnsOf( nRow ) ) {
		pMacro->add( toggleCell( nColumn, nRow + 1 ) );
	}
	return pMacro;
}

std::unique_ptr<UndoCommand> deletePattern( int nRow )
{
	auto pPattern = patternAt( nRow );
	if ( pPattern == nullptr ) {
		return nullptr;
	}
	auto pMacro = std::make_unique<MacroCommand>( B_TRANSLATE( "delete pattern" ) );
	for ( int nColumn : columnsOf( nRow ) ) {
		pMacro->add( toggleCell( nColumn, nRow ) );
	}
	pMacro->add( std::make_unique<RemoveCommand>( nRow, pPattern ) );
	return pMacro;
}

class RenameCommand : public UndoCommand
{
public:
	RenameCommand( std::shared_ptr<Pattern> pPattern, const QString& sOld, const QString& sNew )
		: UndoCommand( B_TRANSLATE( "rename pattern" ) ), m_pPattern( pPattern ), m_sOld( sOld ), m_sNew( sNew ) {}

	void redo() override { apply( m_sNew ); }
	void undo() override { apply( m_sOld ); }

private:
	void apply( const QString& sName )
	{
		const int nRow = rowOf( m_pPattern );
		if ( nRow < 0 ) {
			return;
		}
		CoreActionController::setPatternProperties(
			m_pPattern->getPath(), m_pPattern->getVersion(), sName, m_pPattern->getAuthor(),
			m_pPattern->getInfo(), m_pPattern->getLicense(), m_pPattern->getTags(), nRow );
	}

	std::shared_ptr<Pattern> m_pPattern;
	QString m_sOld, m_sNew;
};

std::unique_ptr<UndoCommand> renamePattern( int nRow, const BString& sName )
{
	auto pPattern = patternAt( nRow );
	if ( pPattern == nullptr ) {
		return nullptr;
	}
	const QString sNew = song()->getPatternList()->findUnusedPatternName(
		QString::fromUtf8( sName.String() ), nRow );
	if ( sNew == pPattern->getName() ) {
		return nullptr;
	}
	return std::make_unique<RenameCommand>( pPattern, pPattern->getName(), sNew );
}

std::unique_ptr<UndoCommand> clearSequence()
{
	auto pSong = song();
	if ( pSong == nullptr ) {
		return nullptr;
	}
	auto pMacro = std::make_unique<MacroCommand>( B_TRANSLATE( "clear pattern sequence" ) );
	auto pColumns = pSong->getPatternGroupVector();
	auto pPatterns = pSong->getPatternList();
	// Last bar first, so removing cells never shifts a bar still to come.
	for ( int nColumn = (int) pColumns->size() - 1; nColumn >= 0; nColumn-- ) {
		for ( int nRow = 0; nRow < pPatterns->size(); nRow++ ) {
			if ( ( *pColumns )[ nColumn ]->index( pPatterns->get( nRow ) ) != -1 ) {
				pMacro->add( toggleCell( nColumn, nRow ) );
			}
		}
	}
	return pMacro->isEmpty() ? nullptr : std::move( pMacro );
}

class DrumkitCommand : public UndoCommand
{
public:
	DrumkitCommand( std::shared_ptr<Drumkit> pNew, std::shared_ptr<Drumkit> pOld,
					const char* sName = B_TRANSLATE( "load drumkit" ) )
		: UndoCommand( sName ), m_pNew( pNew ), m_pOld( pOld ) {}

	void redo() override
	{
		CoreActionController::setDrumkit( m_pNew );
		setTypes( true );
	}
	void undo() override
	{
		setTypes( false );
		CoreActionController::setDrumkit( m_pOld );
	}

	/** Notes to give @a sType on redo and no type on undo. */
	std::vector<std::pair<std::shared_ptr<Note>, Instrument::Type>> m_types;

private:
	void setTypes( bool bNew )
	{
		if ( m_types.empty() ) {
			return;
		}
		auto pAudioEngine = Hydrogen::get_instance()->getAudioEngine();
		pAudioEngine->lock( RIGHT_HERE );
		for ( auto& [ pNote, sType ] : m_types ) {
			pNote->setType( bNew ? sType : Instrument::Type() );
		}
		pAudioEngine->unlock();
	}

	std::shared_ptr<Drumkit> m_pNew, m_pOld;
};

std::unique_ptr<UndoCommand> replaceDrumkit( std::shared_ptr<Drumkit> pNew, const char* sName )
{
	auto pSong = song();
	if ( pSong == nullptr || pNew == nullptr ) {
		return nullptr;
	}
	return std::make_unique<DrumkitCommand>( pNew, pSong->getDrumkit(), sName );
}

std::unique_ptr<UndoCommand> newDrumkit()
{
	return replaceDrumkit( Drumkit::getEmptyDrumkit(), B_TRANSLATE( "new drumkit" ) );
}

std::unique_ptr<UndoCommand> editDrumkit( std::shared_ptr<Drumkit> pNew, const char* sName )
{
	auto pSong = song();
	if ( pSong == nullptr || pNew == nullptr || pSong->getDrumkit() == nullptr ) {
		return nullptr;
	}
	auto pOld = pSong->getDrumkit();
	auto pCommand = std::make_unique<DrumkitCommand>( pNew, pOld, sName );
	for ( const auto& pInstrument : *pNew->getInstruments() ) {
		auto pBefore = pInstrument != nullptr ? pOld->getInstruments()->find( pInstrument->getId() ) : nullptr;
		if ( pBefore == nullptr || ! pBefore->getType().isEmpty() || pInstrument->getType().isEmpty() ) {
			continue;
		}
		for ( const auto& pPattern : *pSong->getPatternList() ) {
			for ( const auto& [ nPosition, pNote ] : *pPattern->getNotes() ) {
				if ( pNote != nullptr && pNote->getType().isEmpty() &&
					 pNote->getInstrumentId() == pInstrument->getId() ) {
					pCommand->m_types.emplace_back( pNote, pInstrument->getType() );
				}
			}
		}
	}
	return pCommand;
}

std::unique_ptr<UndoCommand> switchDrumkit( const BString& sPath )
{
	auto pHydrogen = Hydrogen::get_instance();
	auto pSong = song();
	if ( pSong == nullptr ) {
		return nullptr;
	}
	auto pKit = pHydrogen->getSoundLibraryDatabase()->getDrumkit( QString::fromUtf8( sPath.String() ) );
	if ( pKit == nullptr ) {
		return nullptr;
	}
	// Like upstream: the song gets its own copy, in the song's context.
	auto pCopy = std::make_shared<Drumkit>( pKit );
	pCopy->setContext( Filesystem::Context::Song );
	return std::make_unique<DrumkitCommand>( pCopy, pSong->getDrumkit() );
}

class InstrumentCommand : public UndoCommand
{
public:
	InstrumentCommand( const char* sName, std::shared_ptr<Instrument> pNew,
					   std::shared_ptr<Instrument> pOld )
		: UndoCommand( sName ), m_pNew( pNew ), m_pOld( pOld ) {}

	void redo() override { CoreActionController::replaceInstrument( m_pNew, m_pOld ); }
	void undo() override { CoreActionController::replaceInstrument( m_pOld, m_pNew ); }

private:
	std::shared_ptr<Instrument> m_pNew, m_pOld;
};

/** The song's instrument with @a id (other edits may have replaced the
 * object by a copy since), or nullptr. */
static std::shared_ptr<Instrument> instrumentWithId( Instrument::Id id )
{
	auto pSong = song();
	return pSong != nullptr && pSong->getDrumkit() != nullptr
		? pSong->getDrumkit()->getInstruments()->find( id ) : nullptr;
}

/** Only the name changes: replacing the instrument by a renamed copy, as
 * upstream does, made undo also revert the gains and mixer settings
 * changed after the rename. */
class InstrumentNameCommand : public UndoCommand
{
public:
	InstrumentNameCommand( Instrument::Id id, const QString& sOld, const QString& sNew )
		: UndoCommand( B_TRANSLATE( "rename instrument" ) ), m_id( id ), m_sOld( sOld ), m_sNew( sNew ) {}

	void redo() override { apply( m_sNew ); }
	void undo() override { apply( m_sOld ); }

private:
	void apply( const QString& sName )
	{
		auto pInstrument = instrumentWithId( m_id );
		if ( pInstrument == nullptr ) {
			return;
		}
		auto pHydrogen = Hydrogen::get_instance();
		pInstrument->setName( sName );
		pHydrogen->setDrumkitModified( true );
		EventQueue::get_instance()->pushEvent(
			Event::Type::InstrumentParametersChanged,
			pHydrogen->getSong()->getDrumkit()->getInstruments()->index( pInstrument ) );
	}

	Instrument::Id m_id;
	QString m_sOld, m_sNew;
};

std::unique_ptr<UndoCommand> renameInstrument( int nId, const BString& sName )
{
	const auto id = static_cast<Instrument::Id>( nId );
	auto pInstrument = instrumentWithId( id );
	if ( pInstrument == nullptr || pInstrument->getName() == QString::fromUtf8( sName.String() ) ) {
		return nullptr;
	}
	return std::make_unique<InstrumentNameCommand>( id, pInstrument->getName(), QString::fromUtf8( sName.String() ) );
}

std::unique_ptr<UndoCommand> replaceInstrument( std::shared_ptr<Instrument> pNew,
												std::shared_ptr<Instrument> pOld, const char* sName )
{
	return std::make_unique<InstrumentCommand>( sName, pNew, pOld );
}

class ComponentNameCommand : public UndoCommand
{
public:
	ComponentNameCommand( Instrument::Id id, int nComponent, const QString& sOld, const QString& sNew )
		: UndoCommand( B_TRANSLATE( "rename component" ) )
		, m_id( id ), m_nComponent( nComponent ), m_sOld( sOld ), m_sNew( sNew ) {}

	void redo() override { apply( m_sNew ); }
	void undo() override { apply( m_sOld ); }

private:
	// Not CoreActionController::renameComponent(): that renames the
	// selected instrument's, which may be another one by now.
	void apply( const QString& sName )
	{
		auto pInstrument = instrumentWithId( m_id );
		auto pComponent = pInstrument != nullptr ? pInstrument->getComponent( m_nComponent ) : nullptr;
		if ( pComponent == nullptr ) {
			return;
		}
		pComponent->setName( sName );
		Hydrogen::get_instance()->setDrumkitModified( true );
		EventQueue::get_instance()->pushEvent( Event::Type::SelectedInstrumentChanged, 0 );
	}

	Instrument::Id m_id;
	int m_nComponent;
	QString m_sOld, m_sNew;
};

std::unique_ptr<UndoCommand> renameComponent( int nComponent, const BString& sOld, const BString& sNew )
{
	auto pInstrument = Hydrogen::get_instance()->getSelectedInstrument();
	if ( sOld == sNew || pInstrument == nullptr ) {
		return nullptr;
	}
	return std::make_unique<ComponentNameCommand>( pInstrument->getId(), nComponent, QString::fromUtf8( sOld.String() ),
												   QString::fromUtf8( sNew.String() ) );
}

std::unique_ptr<UndoCommand> appendPattern( const BString& sPath )
{
	auto pSong = song();
	if ( pSong == nullptr ) {
		return nullptr;
	}
	auto pPattern = CoreActionController::loadPattern( QString::fromUtf8( sPath.String() ) );
	if ( pPattern == nullptr ) {
		return nullptr;
	}
	return std::make_unique<InsertCommand>( B_TRANSLATE( "add pattern" ),
											pSong->getPatternList()->size(), pPattern );
}

Properties songProperties()
{
	Properties p;
	if ( auto pSong = song() ) {
		p.sPath = pSong->getPath();
		p.nVersion = pSong->getVersion();
		p.sName = pSong->getName();
		p.sAuthor = pSong->getAuthor();
		p.sNotes = pSong->getNotes();
		p.license = pSong->getLicense();
		p.tags = pSong->getTags();
	}
	return p;
}

Properties patternProperties( int nPattern )
{
	Properties p;
	if ( auto pPattern = patternAt( nPattern ) ) {
		p.sPath = pPattern->getPath();
		p.nVersion = pPattern->getVersion();
		p.sName = pPattern->getName();
		p.sAuthor = pPattern->getAuthor();
		p.sNotes = pPattern->getInfo();
		p.license = pPattern->getLicense();
		p.tags = pPattern->getTags();
	}
	return p;
}

class PropertiesCommand : public UndoCommand
{
public:
	/** For the song @a pSong, or its pattern @a pPattern. */
	PropertiesCommand( const char* sName, std::shared_ptr<Song> pSong, std::shared_ptr<Pattern> pPattern,
					   const Properties& oldValues, const Properties& newValues )
		: UndoCommand( sName ), m_pSong( pSong ), m_pPattern( pPattern ), m_old( oldValues ), m_new( newValues ) {}

	void redo() override { apply( m_new ); }
	void undo() override { apply( m_old ); }

private:
	void apply( const Properties& p )
	{
		// Another song is open by now: these values aren't its.
		if ( song() != m_pSong ) {
			return;
		}
		if ( m_pPattern == nullptr ) {
			CoreActionController::setSongProperties( p.sPath, p.nVersion, p.sName, p.sAuthor, p.sNotes,
													 p.license, p.tags );
		}
		else if ( const int nRow = rowOf( m_pPattern ); nRow >= 0 ) {
			CoreActionController::setPatternProperties( p.sPath, p.nVersion, p.sName, p.sAuthor, p.sNotes,
														p.license, p.tags, nRow );
		}
	}

	std::shared_ptr<Song> m_pSong;
	std::shared_ptr<Pattern> m_pPattern;
	Properties m_old, m_new;
};

std::unique_ptr<UndoCommand> setSongProperties( std::shared_ptr<Song> pSong, const Properties& properties )
{
	return std::make_unique<PropertiesCommand>( B_TRANSLATE( "change song properties" ), pSong, nullptr,
												songProperties(), properties );
}

std::unique_ptr<UndoCommand> setPatternProperties( std::shared_ptr<Song> pSong, std::shared_ptr<Pattern> pPattern,
												   const Properties& properties )
{
	return std::make_unique<PropertiesCommand>( B_TRANSLATE( "change pattern properties" ), pSong, pPattern,
												patternProperties( rowOf( pPattern ) ), properties );
}

};
