/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: W3DTracerDraw.cpp ////////////////////////////////////////////////////////////////////////
// Author: Colin Day, December 2001
// Desc:   Tracer drawing
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include <stdlib.h>
#include <math.h>
#include <algorithm>

#include "Common/Thing.h"
#include "Common/ThingTemplate.h"
#include "Common/Xfer.h"
#include "Common/GlobalData.h"	// GeneralsX @feature dhaap 11/12/2026 ModernMotion stage 3
#include "Common/FramePacer.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameLogic/GameLogic.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/Module/W3DTracerDraw.h"
#include "WW3D2/line3d.h"
#include "W3DDevice/GameClient/W3DScene.h"


///////////////////////////////////////////////////////////////////////////////////////////////////
// PUBLIC FUNCTIONS ///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
W3DTracerDraw::W3DTracerDraw( Thing *thing, const ModuleData* moduleData ) : DrawModule( thing, moduleData )
{

	// set opacity
	m_opacity = 1.0f;
	m_length = 20.0f;
	m_width = 0.5f;
	m_color.red = 0.9f;
	m_color.green = 0.8f;
	m_color.blue = 0.7f;
	m_speedInDistPerFrame = 1.0f;
	m_theTracer = nullptr;
	m_modernSeg[0] = m_modernSeg[1] = m_modernSeg[2] = nullptr;	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles

}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void W3DTracerDraw::setTracerParms(Real speed, Real length, Real width, const RGBColor& color, Real initialOpacity)
{
	m_speedInDistPerFrame = speed;
	m_length = length;
	m_width = width;
	m_color = color;
	m_opacity = initialOpacity;
	if (m_theTracer)
	{
		Vector3 start( 0.0f, 0.0f, 0.0f );
		Vector3 stop( m_length, 0.0f, 0.0f );
		m_theTracer->Reset(start, stop, m_width);
		m_theTracer->Re_Color(m_color.red, m_color.green, m_color.blue);
		m_theTracer->Set_Opacity( m_opacity );
		// these calls nuke the internal transform, so re-set it here
		m_theTracer->Set_Transform( *getDrawable()->getTransformMatrix() );
	}
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
W3DTracerDraw::~W3DTracerDraw()
{
	releaseModernTracer();	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles
	// remove tracer from the scene and delete
	if( m_theTracer )
	{
		W3DDisplay::m_3DScene->Remove_Render_Object( m_theTracer );
		REF_PTR_RELEASE( m_theTracer );
	}
}

//-------------------------------------------------------------------------------------------------
void W3DTracerDraw::reactToTransformChange( const Matrix3D *oldMtx,
																							 const Coord3D *oldPos,
																							 Real oldAngle )
{
	if( m_theTracer )
		m_theTracer->Set_Transform( *getDrawable()->getTransformMatrix() );
	for (Int i = 0; i < 3; ++i)	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles
		if (m_modernSeg[i])
			m_modernSeg[i]->Set_Transform( *getDrawable()->getTransformMatrix() );
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void W3DTracerDraw::doDrawModule(const Matrix3D* transformMtx)
{

	// create tracer
	if( m_theTracer == nullptr )
	{

		Vector3 start( 0.0f, 0.0f, 0.0f );
		Vector3 stop( m_length, 0.0f, 0.0f );

		// create tracer render object for us to manipulate
		// poolify
		m_theTracer = NEW Line3DClass( start,
																	 stop,
																	 m_width,  // width
																	 m_color.red,  // red
																	 m_color.green,  // green
																	 m_color.blue,  // blue
																	 m_opacity );  // transparency
		W3DDisplay::m_3DScene->Add_Render_Object( m_theTracer );

		// set the transform for the tracer to that of the drawable
		m_theTracer->Set_Transform( *transformMtx );

	}

	// GeneralsX @feature dhaap 11/12/2026 ModernMotion stage 3: fade and speed are per logic frame, but this runs every render frame,
	// so above 30 fps tracers flew 2-4x too fast and faded early, stepping with the frame rate. Scale both by the
	// share of a logic frame one render frame covers (1 at 30 fps: unchanged).
	const Real motionStep = TheGlobalData->isModernMotion() ? TheFramePacer->getActualLogicTimeScaleOverFpsRatio() : 1.0f;

	UnsignedInt expDate = getDrawable()->getExpirationDate();
	if (expDate != 0)
	{
		Real decay = m_opacity / (expDate - TheGameLogic->getFrame());
		m_opacity -= decay * motionStep;
		m_theTracer->Set_Opacity( m_opacity );
	}

	// set the position for the tracer
	if (m_speedInDistPerFrame != 0.0f)
	{
		Matrix3D pos = m_theTracer->Get_Transform();
		pos.Translate( Vector3( m_speedInDistPerFrame * motionStep, 0.0f, 0.0 ) );
		m_theTracer->Set_Transform( pos );
	}

	// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles: thin streak with a hot head and a fading tail
	if (TheGlobalData->isModernProjectiles())
		updateModernTracer(fabsf(m_speedInDistPerFrame) * TheFramePacer->getActualLogicTimeScaleOverFpsRatio());
	else if (m_modernSeg[0] != nullptr)
	{
		releaseModernTracer();
		const Matrix3D xf = m_theTracer->Get_Transform();
		m_theTracer->Reset( Vector3( 0.0f, 0.0f, 0.0f ), Vector3( m_length, 0.0f, 0.0f ), m_width );
		m_theTracer->Re_Color( m_color.red, m_color.green, m_color.blue );
		m_theTracer->Set_Opacity( m_opacity );
		m_theTracer->Set_Transform( xf );
	}
}

// GeneralsX @feature dhaap 17/12/2026 ModernProjectiles ------------------------------------------------------------------
// A tracer round is a burning pellet: what the eye (and a camera) sees is a short hot dot smeared by motion into a streak,
// brightest and whitest at the head, cooling and fading behind it. The stock line is a flat-coloured box of fixed length.
// Here the main line becomes the head (whitened INI colour) and two more lines the middle and tail (warmer, fading); the
// length is at least ~1.5x the distance flown per render frame (motion smear), so it reads the same at any frame rate.
void W3DTracerDraw::releaseModernTracer()
{
	for (Int i = 0; i < 3; ++i)
	{
		if (m_modernSeg[i])
		{
			W3DDisplay::m_3DScene->Remove_Render_Object( m_modernSeg[i] );
			REF_PTR_RELEASE( m_modernSeg[i] );
		}
	}
}

void W3DTracerDraw::updateModernTracer(Real step)
{
	static Real s_tracerGain = -1.0f;
	if (s_tracerGain < 0.0f)
	{
		const char *e = getenv("GX_TRACER_GAIN");
		s_tracerGain = e ? (Real)atof(e) : 1.2f;
	}
	if (m_theTracer == nullptr)
		return;
	const Real len = std::max(m_length, 2.5f * step);
	const Real w = std::min(std::max(m_width * 1.5f, 0.35f), 0.6f);	// a glowing pellet smears wider than the stock box
	// heat: the head is near white whatever the tint, the tail is the burning compound (orange, or the INI tint if coloured)
	const Bool tinted = (m_color.red + m_color.green + m_color.blue) < 2.7f;
	const Real hr = m_color.red + (1.0f - m_color.red) * 0.7f;
	const Real hg = (m_color.green + (1.0f - m_color.green) * 0.7f) * 0.93f;
	const Real hb = (m_color.blue + (1.0f - m_color.blue) * 0.55f) * 0.78f;
	const Real tr = tinted ? std::min(1.0f, m_color.red + 0.05f) : 1.0f;
	const Real tg = tinted ? m_color.green * 0.72f : 0.55f;
	const Real tb = tinted ? m_color.blue * 0.45f : 0.22f;
	const Real op = std::max(0.0f, std::min(1.0f, m_opacity));
	static const Real START[3] = { 0.75f, 0.4f, 0.0f };
	static const Real END[3] = { 1.0f, 0.75f, 0.4f };
	static const Real OPACITY[3] = { 1.0f, 0.75f, 0.35f };
	static const Real WIDTH[3] = { 1.0f, 0.85f, 0.7f };
	// GeneralsX @bugfix dhaap 25/12/2026 heroic red: a red tracer (heroic units) marks the shooter's level. Whitened and added to pale sand it looked like
	// any other, so it keeps the INI colour, drawn solid, only its very head is a little hotter
	const Bool red = m_color.red > 0.5f && m_color.green < 0.25f && m_color.blue < 0.25f;
	const Matrix3D xf = m_theTracer->Get_Transform();
	for (Int i = 0; i < 3; ++i)
	{
		Line3DClass *line = (i == 0) ? m_theTracer : m_modernSeg[i - 1];
		if (line == nullptr)
		{
			line = NEW Line3DClass( Vector3( 0.0f, 0.0f, 0.0f ), Vector3( 1.0f, 0.0f, 0.0f ), w, tr, tg, tb, 0.5f );
			W3DDisplay::m_3DScene->Add_Render_Object( line );
			m_modernSeg[i - 1] = line;
		}
		const Real k = (Real)i / 2.0f;	// 0 head .. 1 tail
		line->Reset( Vector3( len * START[i], 0.0f, 0.0f ), Vector3( len * END[i], 0.0f, 0.0f ), w * WIDTH[i] );
		if (red)
		{
			static const Real GREEN[3] = { 0.45f, 0.08f, 0.03f };
			static const Real TAPER[3] = { 1.25f, 0.95f, 0.5f };
			line->Reset( Vector3( len * START[i], 0.0f, 0.0f ), Vector3( len * END[i], 0.0f, 0.0f ), w * TAPER[i] );
			line->Re_Color( 1.0f, GREEN[i], GREEN[i] * 0.7f );
			line->Set_Opacity( i < 2 && op > 0.35f ? 1.0f : 0.7f * op );
		}
		else if (i == 0 && op > 0.5f)
		{
			// the hot head reads as a solid point of light (opaque, unsorted)
			line->Re_Color( hr, hg, hb );
			line->Set_Opacity( 1.0f );
		}
		else
		{
			// the cooling smear is light added to the scene (additive, unsorted: no dark alpha-sorted boxes)
			const Real a = op * OPACITY[i] * s_tracerGain;
			line->Re_Color( (hr + (tr - hr) * k) * a, (hg + (tg - hg) * k) * a, (hb + (tb - hb) * k) * a );
			line->Set_Additive();
		}
		line->Set_Transform( xf );	// Reset nukes the transform
	}
	if (red)
	{
		// GeneralsX @bugfix dhaap 25/12/2026 heroic red: a faint wide glow around the solid streak
		if (m_modernSeg[2] == nullptr)
		{
			m_modernSeg[2] = NEW Line3DClass( Vector3( 0.0f, 0.0f, 0.0f ), Vector3( 1.0f, 0.0f, 0.0f ), w, 1.0f, 0.0f, 0.0f, 0.5f );
			W3DDisplay::m_3DScene->Add_Render_Object( m_modernSeg[2] );
		}
		m_modernSeg[2]->Reset( Vector3( len * 0.3f, 0.0f, 0.0f ), Vector3( len * 1.03f, 0.0f, 0.0f ), w * 2.6f );
		m_modernSeg[2]->Re_Color( 0.5f * op, 0.03f * op, 0.02f * op );
		m_modernSeg[2]->Set_Additive();
		m_modernSeg[2]->Set_Transform( xf );
	}
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void W3DTracerDraw::crc( Xfer *xfer )
{

	// extend base class
	DrawModule::crc( xfer );

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void W3DTracerDraw::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// extend base class
	DrawModule::xfer( xfer );

	// no data to save here, nobody will ever notice

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void W3DTracerDraw::loadPostProcess()
{

	// extend base class
	DrawModule::loadPostProcess();

}
