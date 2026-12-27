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

// W3DDynamicLight.cpp
// Class to handle dynamic lights.
// Author: John Ahlquist, April 2001
#include <stdlib.h>

#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "WW3D2/ww3d.h"	// GeneralsX @feature dhaap 27/11/2026 logic time for the modern pulse envelope

W3DDynamicLight::W3DDynamicLight():
LightClass(LightClass::POINT)
{

	m_priorEnable = false;
	m_enabled = true;

	// GeneralsX @feature dhaap 27/11/2026 modern explosion pulse state (off by default)
	m_modernPulse = false;
	m_pulseStartMs = 0;
	m_pulseAttackMs = 0.0f;
	m_pulseDecayMs = 0.0f;
	m_pulseIntensity = 0.0f;
	m_pulseColor.Set(0.0f, 0.0f, 0.0f);
	m_externalGlow = false;	// GeneralsX @feature dhaap 08/12/2026 ModernFireLights
}

W3DDynamicLight::~W3DDynamicLight()
{
}

void W3DDynamicLight::On_Frame_Update()
{
	if (!m_enabled) {
		return;
	}
	// GeneralsX @feature dhaap 27/11/2026 modern explosion pulse uses its own time-based envelope
	if (m_externalGlow) {
		return;	// GeneralsX @feature dhaap 08/12/2026 ModernFireLights: set by the owner every frame
	}
	if (m_modernPulse) {
		updateModernPulse();
		return;
	}
	Real factor = 1.0f;
	if (m_curIncreaseFrameCount>0 && m_increaseFrameCount>0) {
		// increasing
		m_curIncreaseFrameCount--;
		factor = (m_increaseFrameCount-m_curIncreaseFrameCount)/(Real)m_increaseFrameCount;

	}	else if (m_decayFrameCount==0) {
		factor = 1.0;  // never decays,
	}	else {
		m_curDecayFrameCount--;
		if (m_curDecayFrameCount == 0) {
			m_enabled = false;
			return;
		}
		factor = m_curDecayFrameCount/(Real)m_decayFrameCount;
	}
	if (m_decayRange) {
		this->FarAttenEnd = factor*m_targetRange;
		if (FarAttenEnd < FarAttenStart) {
			FarAttenEnd = FarAttenStart;
		}
	}
	if (m_decayColor) {
		this->Ambient = m_targetAmbient*factor;
		this->Diffuse = m_targetDiffuse*factor;
	}
}

void W3DDynamicLight::setFrameFade(UnsignedInt frameIncreaseTime, UnsignedInt decayFrameTime)
{
	m_decayFrameCount = decayFrameTime;
	m_curDecayFrameCount = decayFrameTime;
	m_curIncreaseFrameCount = frameIncreaseTime;
	m_increaseFrameCount = frameIncreaseTime;
	m_targetAmbient = Ambient;
	m_targetDiffuse = Diffuse;
	m_targetRange = FarAttenEnd;
}

//=============================================================================
// GeneralsX @feature dhaap 27/11/2026 Modern explosion light pulse (client visuals only).
// The legacy pulse ramps linearly per *render* frame (so it runs twice as fast at 60 FPS than the INI
// frame counts say). The modern pulse runs on WW3D logic time (pauses with the game, follows replay speed)
// with an ease-out cubic attack and a (1-d)^2 (1+d) falloff: a quick flash, then a soft tail that reaches
// zero with zero slope. The range follows the envelope less strongly so the glow shrinks while it fades.
//=============================================================================
void W3DDynamicLight::setModernPulse(const Vector3 &baseColor, Real attackMs, Real decayMs)
{
	m_modernPulse = true;
	m_pulseStartMs = WW3D::Get_Logic_Time_Milliseconds();
	m_pulseAttackMs = attackMs > 0.0f ? attackMs : 0.0f;
	m_pulseDecayMs = decayMs > 0.0f ? decayMs : 0.0f;
	m_pulseIntensity = (m_pulseAttackMs > 0.0f) ? 0.0f : 1.0f;
	m_pulseColor = baseColor;
}

void W3DDynamicLight::updateModernPulse()
{
	const Real elapsed = (Real)(WW3D::Get_Logic_Time_Milliseconds() - m_pulseStartMs);
	Real intensity;
	Real rangeFactor;
	if (elapsed < m_pulseAttackMs) {
		// fast attack: ease-out cubic
		const Real a = elapsed / m_pulseAttackMs;
		const Real inv = 1.0f - a;
		intensity = 1.0f - inv * inv * inv;
		rangeFactor = 0.6f + 0.4f * intensity;
	} else if (m_pulseDecayMs <= 0.0f) {
		intensity = 1.0f;	// never decays (legacy decayFrameTime == 0)
		rangeFactor = 1.0f;
	} else {
		const Real d = (elapsed - m_pulseAttackMs) / m_pulseDecayMs;
		if (d >= 1.0f) {
			m_enabled = false;
			m_pulseIntensity = 0.0f;
			return;
		}
		// smooth falloff: starts at slope -1, ends at 0 with zero slope
		const Real inv = 1.0f - d;
		intensity = inv * inv * (1.0f + d);
		rangeFactor = 0.4f + 0.6f * inv;
	}
	m_pulseIntensity = intensity;

	if (m_decayRange) {
		this->FarAttenEnd = rangeFactor * m_targetRange;
		if (FarAttenEnd < FarAttenStart) {
			FarAttenEnd = FarAttenStart;
		}
	}
	if (m_decayColor) {
		this->Ambient = m_targetAmbient * intensity;
		this->Diffuse = m_targetDiffuse * intensity;
	}
}
