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

// W3DDynamicLight.h
// Class to generate texture for terrain.
// Author: John Ahlquist, April 2001

#pragma once

#include "WW3D2/light.h"
class HeightMapRenderObjClass;

/*************************************************************************
**                             W3DDynamicLight
***************************************************************************/
class W3DDynamicLight : public LightClass
{
friend class BaseHeightMapRenderObjClass;
friend class HeightMapRenderObjClass;
protected:
	/// Values used by HeightMapRenderObjClass to update the height map.
	Bool		m_priorEnable;
	Bool		m_processMe;


	Int			m_prevMinX, m_prevMinY, m_prevMaxX, m_prevMaxY;
	Int			m_minX, m_minY, m_maxX, m_maxY;

	Bool		m_enabled;

	Bool		m_decayRange;
	Bool		m_decayColor;
	UnsignedInt m_curDecayFrameCount;
	UnsignedInt m_curIncreaseFrameCount;
	UnsignedInt m_decayFrameCount;
	UnsignedInt m_increaseFrameCount;
	Real		m_targetRange;
	Vector3 m_targetAmbient;
	Vector3 m_targetDiffuse;

	// GeneralsX @feature dhaap 27/11/2026 Modern explosion light pulse (TheGlobalData->m_modernExplosionLights):
	// time-based envelope with a fast attack and a smooth falloff instead of the per-render-frame linear ramp.
	// Only set by W3DDisplay::createLightPulse; legacy pulses and headlights never take this path.
	Bool		m_modernPulse;
	UnsignedInt m_pulseStartMs;	///< WW3D logic time when the pulse started
	Real		m_pulseAttackMs;
	Real		m_pulseDecayMs;	///< 0 = never decays (same as the legacy decayFrameTime == 0)
	Real		m_pulseIntensity;	///< current envelope 0..1 (read by the ground light splats)
	Vector3	m_pulseColor;	///< un-boosted pulse colour (read by the ground light splats)
	Bool		m_externalGlow;	// GeneralsX @feature dhaap 08/12/2026 ModernFireLights: envelope driven from outside (W3DFireLights), no self update

	void updateModernPulse();


public:
	W3DDynamicLight();
	virtual ~W3DDynamicLight() override;

public:
	virtual void					On_Frame_Update() override;

	// GeneralsX @feature dhaap 27/11/2026 also clear the modern pulse state so a recycled light starts as a legacy light
	void setEnabled(Bool enabled) { m_enabled = enabled; m_decayRange = false; m_decayFrameCount = 0; m_decayColor = false; m_increaseFrameCount = 0; m_modernPulse = false; m_pulseIntensity = 0.0f; m_externalGlow = false;};
	Bool isEnabled() {return m_enabled;};


	/// 0 frameIncreaseTime means it starts out full size/intensity, 0 decay time means it lasts forever.
	void setFrameFade(UnsignedInt frameIncreaseTime, UnsignedInt decayFrameTime);
	void setDecayRange() {m_decayRange = true;};
	void setDecayColor() {m_decayColor = true;};
	// Cull returns true if the terrain vertex at x,y is outside of the light's influence.
	Bool cull(Int x, Int y ) {return (x<m_minX||y<m_minY||x>m_maxX||y>m_maxY);}

	// GeneralsX @feature dhaap 27/11/2026 Modern explosion light pulse. Call after setFrameFade/setDecayRange/
	// setDecayColor; attackMs/decayMs are in logic milliseconds (decayMs 0 = never decays).
	void setModernPulse(const Vector3 &baseColor, Real attackMs, Real decayMs);
	Bool isModernPulse() const { return m_modernPulse; }
	Real getPulseIntensity() const { return m_pulseIntensity; }
	const Vector3 &getPulseColor() const { return m_pulseColor; }
	UnsignedInt getPulseStartMs() const { return m_pulseStartMs; }	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch flash core
	// GeneralsX @feature dhaap 08/12/2026 ModernFireLights: a light whose colour / range / glow the caller sets every frame (fires, muzzle
	// flashes). It counts as a modern pulse for the ground glow splats and the terrain falloff, without the flash core.
	void setExternalGlow(const Vector3 &baseColor, Real intensity) { m_modernPulse = true; m_externalGlow = true; m_pulseColor = baseColor; m_pulseIntensity = intensity; m_pulseStartMs = 0; m_decayRange = false; m_decayColor = false; m_decayFrameCount = 0; m_increaseFrameCount = 0; }
	Bool isExternalGlow() const { return m_externalGlow; }
};
