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

#include "PropertiesWindow.h"

#include <Alert.h>
#include <Button.h>
#include <Catalog.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>

#if __has_include(<Spinner.h>)
#	include <Spinner.h>
#else
#	include <private/interface/Spinner.h>
#endif

#include <core/AudioEngine/AudioEngine.h>
#include <core/Basics/PatternList.h>
#include <core/Basics/Song.h>
#include <core/Hydrogen.h>
#include <core/License.h>

#include "LicenseField.h"
#include "Messages.h"
#include "SongActions.h"
#include "Strings.h"
#include "UndoStack.h"

#undef B_TRANSLATION_CONTEXT
#define B_TRANSLATION_CONTEXT "PropertiesWindow"

using namespace H2Core;

enum : uint32 {
	kMsgApply = 'PWap',
};

PropertiesWindow::PropertiesWindow( int nPattern, BRect parentFrame, BMessenger owner )
	: BWindow( BRect( 0, 0, 420, 360 ),
			   nPattern < 0 ? B_TRANSLATE( "Song properties" ) : B_TRANSLATE( "Pattern properties" ),
			   B_TITLED_WINDOW, B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE | B_NOT_ZOOMABLE )
	, m_owner( owner )
{
	m_pSong = Hydrogen::get_instance()->getSong();
	if ( nPattern >= 0 && m_pSong != nullptr ) {
		m_pPattern = m_pSong->getPatternList()->get( nPattern );
	}
	const SongActions::Properties p = nPattern < 0 ? SongActions::songProperties()
												   : SongActions::patternProperties( nPattern );

	m_pName = new BTextControl( "name", B_TRANSLATE( "Name:" ), toBString( p.sName ), nullptr );
	m_pVersion = new BSpinner( "version", B_TRANSLATE( "Version:" ), nullptr );
	m_pVersion->SetRange( 0, 300 );
	m_pVersion->SetValue( p.nVersion );
	m_pAuthor = new BTextControl( "author", B_TRANSLATE( "Author:" ), toBString( p.sAuthor ), nullptr );

	m_pLicense = std::make_unique<LicenseField>( "license", B_TRANSLATE( "License:" ), p.license );

	m_pNotes = new BTextView( "notes" );
	m_pNotes->SetText( toBString( p.sNotes ) );
	m_pNotes->SetWordWrap( true );
	BScrollView* pNotesScroll = new BScrollView( "notes scroll", m_pNotes, 0, false, true );
	pNotesScroll->SetExplicitMinSize( BSize( 200, 80 ) );
	m_pTags = new BTextControl( "tags", B_TRANSLATE( "Tags:" ), toBString( p.tags.join( ", " ) ), nullptr );
	m_pTags->SetToolTip( B_TRANSLATE( "Separate tags with commas" ) );

	BButton* pCancel = new BButton( "cancel", B_TRANSLATE( "Cancel" ), new BMessage( B_QUIT_REQUESTED ) );
	BButton* pApply = new BButton( "apply", B_TRANSLATE( "Apply" ), new BMessage( kMsgApply ) );
	SetDefaultButton( pApply );

	BStringView* pPathLabel = new BStringView( nullptr, B_TRANSLATE( "File:" ) );
	BStringView* pPath = new BStringView( "path", toBString( p.sPath ) );
	pPath->SetTruncation( B_TRUNCATE_MIDDLE );
	pPath->SetExplicitMaxSize( BSize( B_SIZE_UNLIMITED, B_SIZE_UNSET ) );

	BLayoutBuilder::Group<>( this, B_VERTICAL )
		.SetInsets( B_USE_WINDOW_INSETS )
		.AddGrid()
			.AddTextControl( m_pName, 0, 0 )
			.Add( m_pVersion->CreateLabelLayoutItem(), 0, 1 )
			.Add( m_pVersion->CreateTextViewLayoutItem(), 1, 1 )
			.AddTextControl( m_pAuthor, 0, 2 )
			.AddMenuField( m_pLicense->menuField(), 0, 3 )
			.Add( m_pLicense->textControl(), 1, 4 )
			.Add( new BStringView( nullptr, B_TRANSLATE( "Notes:" ) ), 0, 5 )
			.Add( pNotesScroll, 1, 5 )
			.AddTextControl( m_pTags, 0, 6 )
			.Add( pPathLabel, 0, 7 )
			.Add( pPath, 1, 7 )
		.End()
		.AddGroup( B_HORIZONTAL )
			.AddGlue()
			.Add( pCancel )
			.Add( pApply )
		.End();

	// Patterns that were never saved on their own have no file.
	if ( p.sPath.isEmpty() ) {
		pPathLabel->Hide();
		pPath->Hide();
	}
	m_pLicense->updateVisibility();
	m_pName->MakeFocus( true );
	CenterIn( parentFrame );
}

void PropertiesWindow::MessageReceived( BMessage* pMessage )
{
	switch ( pMessage->what ) {
	case LicenseField::kMsgChosen:
		m_pLicense->chosen( pMessage );
		break;
	case kMsgApply: {
		BString sName( m_pName->Text() );
		if ( sName.Trim().IsEmpty() ) {
			( new BAlert( B_TRANSLATE( "Properties" ), B_TRANSLATE( "Please enter a name." ),
						  B_TRANSLATE( "OK" ), nullptr, nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT ) )->Go( nullptr );
			m_pName->MakeFocus( true );
			return;
		}
		// The main window's thread changes the song under this lock.
		auto pAudioEngine = Hydrogen::get_instance()->getAudioEngine();
		pAudioEngine->lock( RIGHT_HERE );
		// Another song opened or the pattern deleted meanwhile: there's
		// nothing left to apply these to.
		const int nPattern = m_pPattern != nullptr && m_pSong != nullptr
			? m_pSong->getPatternList()->index( m_pPattern ) : -1;
		if ( Hydrogen::get_instance()->getSong() != m_pSong || ( m_pPattern != nullptr && nPattern < 0 ) ) {
			pAudioEngine->unlock();
			Quit();
			return;
		}
		SongActions::Properties p = m_pPattern == nullptr ? SongActions::songProperties()
														  : SongActions::patternProperties( nPattern );
		p.sName = toQString( sName );
		if ( m_pPattern != nullptr ) {
			// Pattern names are unique within a song.
			p.sName = m_pSong->getPatternList()->findUnusedPatternName( p.sName, nPattern );
		}
		p.nVersion = m_pVersion->Value();
		p.sAuthor = toQString( m_pAuthor->Text() );
		p.license = m_pLicense->license( p.sAuthor );
		p.sNotes = toQString( m_pNotes->Text() );
		p.tags.clear();
		for ( const QString& sTag : toQString( m_pTags->Text() ).split( ',' ) ) {
			if ( ! sTag.trimmed().isEmpty() ) {
				p.tags << sTag.trimmed();
			}
		}
		auto pCommand = m_pPattern == nullptr ? SongActions::setSongProperties( m_pSong, p )
											  : SongActions::setPatternProperties( m_pSong, m_pPattern, p );
		pAudioEngine->unlock();
		// Unlocked: the command runs on the main window's thread, which
		// takes the lock itself.
		UndoStack::get().push( std::move( pCommand ) );
		m_owner.SendMessage( kMsgPatternEdited );	// the Edit menu's undo label
		Quit();
		break;
	}
	default:
		BWindow::MessageReceived( pMessage );
	}
}

PropertiesWindow::~PropertiesWindow() = default;
