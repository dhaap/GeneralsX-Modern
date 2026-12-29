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

// GeneralsX @feature dhaap 24/12/2026 Classic / modern graphics master switch.
//
// One client-side switch over every Modern* option. "Classic" clears all Modern* flags in GlobalData (the original
// look), "modern" puts the user's own values back. Nothing is written to Options.ini and game logic never reads it,
// so it is safe in replays and network games.
//
// Effects that own state which outlives a switch (craters, building hit marks, weather, smoke columns ...) must keep
// simulating while the classic view hides them. They ask userOn() / userInt() for the user's option instead of the
// GlobalData accessor at the places that create or advance state, and keep the accessor where they draw.

#pragma once

#include "Lib/BaseType.h"

class GraphicsMaster
{
public:
	static Bool isClassic() { return s_classic; }
	static void setClassic(Bool classic);
	/// Swaps the flags for one hidden classic pass and back (pipeline warm-up at match start): no message, no serial.
	static void beginWarmPass();
	static void endWarmPass();
	static Bool isWarmPass() { return s_warmPass; }
	static void toggle() { setClassic(!s_classic); }

	/// The user's value of a Modern* Bool field of TheGlobalData, whatever the view (pass the field itself).
	static Bool userOn(const Bool &field) { return s_classic ? savedValue(&field, field) != 0 : field; }
	/// Same for an Int field (ModernWeather).
	static Int userInt(const Int &field) { return s_classic ? savedValue(&field, field) : field; }
	/// userOn() of ModernRenderer and of the field: what the isModernXxx() accessor would say in the modern view.
	static Bool userModern(const Bool &field);

	/// A particle system that only exists in the modern look (collapse dust, hit chunks ...): simulated in both views,
	/// drawn only in the modern one. The list is dropped with the match (resetMatch).
	static void markModernOnly(UnsignedInt particleSystemID);
	static Bool hidesSystem(UnsignedInt particleSystemID) { return s_classic ? isModernOnly(particleSystemID) : (s_hideStockCannon && isStockOnly(particleSystemID)); }
	// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: stock sprites of a particle cannon strike, simulated in both views and
	/// hidden while W3DParticleCannonFX draws the strike.
	static void markStockOnly(UnsignedInt particleSystemID);
	static Bool isStockCannonSystem(const char *templateName);
	static void setStockCannonHidden(Bool hidden) { s_hideStockCannon = hidden; }
	static void resetMatch();

	/// GeneralsX @bugfix dhaap 28/12/2026 While one lives, the scorches added are drawn with 'radius' in the classic view (0 = not at all),
	/// whatever radius they get in the modern one. Negative = no change.
	struct StockScorchRadius
	{
		explicit StockScorchRadius(Real radius) : m_before(s_stockScorchRadius) { s_stockScorchRadius = radius; }
		~StockScorchRadius() { s_stockScorchRadius = m_before; }
		Real m_before;
	};
	static Real stockScorchRadius() { return s_stockScorchRadius; }

	/// Milliseconds since the last switch (large before the first one); for the on-screen label.
	static UnsignedInt msSinceSwitch();
	/// Number of switches so far; render code that caches per-view state compares it.
	static UnsignedInt serial() { return s_serial; }

private:
	static void apply(Bool classic);
	static Int savedValue(const void *field, Int current);
	static Bool isModernOnly(UnsignedInt particleSystemID);
	static Bool isStockOnly(UnsignedInt particleSystemID);
	static Bool s_hideStockCannon;
	static Bool s_classic;
	static Bool s_warmPass;
	static Real s_stockScorchRadius;
	static UnsignedInt s_serial;
};
