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

// GeneralsX @feature dhaap 24/12/2026 Classic / modern graphics master switch (see GraphicsMaster.h)

#include "PreRTS.h"

#include "Common/GraphicsMaster.h"
#include "Common/GlobalData.h"
#include "Common/INI.h"
#include "GameClient/InGameUI.h"

#include <chrono>
#include <cstring>
#include <unordered_set>
#include <vector>

Bool GraphicsMaster::s_classic = FALSE;
Bool GraphicsMaster::s_warmPass = FALSE;
Real GraphicsMaster::s_stockScorchRadius = -1.0f;
UnsignedInt GraphicsMaster::s_serial = 0;

namespace
{
	struct SavedField { Int offset; Bool isInt; Int value; };
	std::vector<SavedField> s_saved;	///< the user's Modern* values while the classic view has cleared them
	std::chrono::steady_clock::time_point s_switchTime;
	Bool s_switched = FALSE;
	Bool s_quiet = FALSE;
	std::unordered_set<UnsignedInt> s_stockOnly;	///< stock particle systems replaced in the modern view (this match)
	std::unordered_set<UnsignedInt> s_modernOnly;	///< particle systems of modern-only effects (this match)

	// Options that are consumed once when the device / assets load. Clearing them changes nothing on screen, so they
	// keep their value (code that reads them later still sees what was loaded).
	const char *const LoadTimeOptions[] = { "ModernMeshSmoothing", "ModernMeshSmoothingLevel" };

	Bool isLoadTimeOption(const char *token)
	{
		for (const char *name : LoadTimeOptions)
			if (strcmp(name, token) == 0)
				return TRUE;
		return FALSE;
	}
}

void GraphicsMaster::setClassic(Bool classic)
{
	classic = classic != FALSE;
	if (classic == s_classic || TheWritableGlobalData == nullptr)
		return;
	apply(classic);
	++s_serial;
	s_switchTime = std::chrono::steady_clock::now();
	s_switched = TRUE;
	if (TheInGameUI != nullptr && !s_quiet)
		TheInGameUI->messageNoFormat(UnicodeString(classic ? L"Graphics: Classic" : L"Graphics: Modern"));
}

void GraphicsMaster::beginWarmPass()
{
	if (!s_classic && TheWritableGlobalData != nullptr)
	{
		apply(TRUE);
		s_warmPass = TRUE;
	}
}

void GraphicsMaster::endWarmPass()
{
	if (s_warmPass && TheWritableGlobalData != nullptr)
		apply(FALSE);
	s_warmPass = FALSE;
}

void GraphicsMaster::apply(Bool classic)
{
	char *base = (char *)TheWritableGlobalData;
	if (classic)
	{
		s_saved.clear();
		for (const FieldParse *p = GlobalData::getFieldParseTable(); p->token != nullptr; ++p)
		{
			if (strncmp(p->token, "Modern", 6) != 0 || isLoadTimeOption(p->token))
				continue;
			SavedField f;
			f.offset = p->offset;
			if (p->parse == (INIFieldParseProc)INI::parseBool)
			{
				Bool *v = (Bool *)(base + p->offset);
				f.isInt = FALSE;
				f.value = *v;
				*v = FALSE;
			}
			else if (p->parse == (INIFieldParseProc)INI::parseInt)
			{
				Int *v = (Int *)(base + p->offset);
				f.isInt = TRUE;
				f.value = *v;
				*v = 0;
			}
			else
				continue;
			s_saved.push_back(f);
		}
	}
	else
	{
		for (const SavedField &f : s_saved)
		{
			if (f.isInt)
				*(Int *)(base + f.offset) = f.value;
			else
				*(Bool *)(base + f.offset) = (Bool)f.value;
		}
		s_saved.clear();
	}
	s_classic = classic;
}

Int GraphicsMaster::savedValue(const void *field, Int current)
{
	const Int offset = (Int)((const char *)field - (const char *)TheGlobalData);
	for (const SavedField &f : s_saved)
		if (f.offset == offset)
			return f.value;
	return current;
}

Bool GraphicsMaster::userModern(const Bool &field)
{
	return TheGlobalData != nullptr && userOn(TheGlobalData->m_modernRenderer) && userOn(field);
}

void GraphicsMaster::markModernOnly(UnsignedInt particleSystemID)
{
	s_modernOnly.insert(particleSystemID);
}

Bool GraphicsMaster::isModernOnly(UnsignedInt particleSystemID)
{
	return s_modernOnly.find(particleSystemID) != s_modernOnly.end();
}

// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon
Bool GraphicsMaster::s_hideStockCannon = FALSE;

void GraphicsMaster::markStockOnly(UnsignedInt particleSystemID)
{
	s_stockOnly.insert(particleSystemID);
}

Bool GraphicsMaster::isStockOnly(UnsignedInt particleSystemID)
{
	return s_stockOnly.find(particleSystemID) != s_stockOnly.end();
}

Bool GraphicsMaster::isStockCannonSystem(const char *templateName)
{
	if (templateName == nullptr)
		return FALSE;
	if (strncmp(templateName, "SupW_", 5) == 0)
		templateName += 5;
	static const char *const names[] = { "ParticleCannonUplink_HitFlare", "ParticleUplinkCannon_HitFlare", "ParticleUplinkCannon_Magma", "ParticleUplinkCannon_Sparks",
		"ParticleUplinkCannon_Shockwave", "ParticleUplinkCannon_Fire", "ParticleUplinkCannon_LaunchFlare" };
	for (const char *name : names)
		if (strcmp(name, templateName) == 0)
			return TRUE;
	return FALSE;
}

void GraphicsMaster::resetMatch()
{
	// every match loads in the modern view: load-time code reads the user's options directly
	if (s_classic)
	{
		s_quiet = TRUE;	// no message while the UI resets
		setClassic(FALSE);
		s_quiet = FALSE;
	}
	s_modernOnly.clear();
	s_stockOnly.clear();
	s_hideStockCannon = FALSE;
}

UnsignedInt GraphicsMaster::msSinceSwitch()
{
	if (!s_switched)
		return 0xFFFFFFFFu;
	return (UnsignedInt)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s_switchTime).count();
}
