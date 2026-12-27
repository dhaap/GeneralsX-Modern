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


// FILE: W3DWeather.h /////////////////////////////////////////////////////////
// GeneralsX @feature dhaap 10/12/2026 ModernWeather.
// Option ModernWeather = off | auto | rain | sandstorm. auto: snow maps stay as they are (snow is a later stage); desert
// maps (>= 35 % of the terrain cells from desert / sand / dune texture classes) get a sandstorm in 35 % of the matches
// and rarely rain (10 %), other maps rain in 40 %; rain / sandstorm: every match. Stage 2 (sandstorm): WeatherSandPS
// (rolling dust banks, height-limited, blown with the wind) + WeatherRainPS with grit constants (near-horizontal sand
// streaks); the dust dims the sun like the rain overcast. GX_WEATHER_SAND=density,height,maxFog,noiseScale,windSpeed
// Stage 3 (snow): winter maps (stock snowfall or >= 30 % snow / ice / winter terrain classes) get snow cover on roofs,
// trees, props and vehicles (WeatherSnowPS, in the scene); ModernWeather = snow forces cover + falling snow (WeatherRainPS
// with flake constants) + a light overcast on any map. GX_WEATHER_SNOW=amount,terrain,props,units,noiseScale
// Client-side state only (never touches game logic): rain intensity varies in slow showers, surface wetness follows
// it (gets wet in about half a minute, dries over minutes). W3DPostProcess draws it: WeatherWetPS (wet darkening,
// puddles with SSR reflections and rain ripples, in the scene before water / particles) and WeatherRainPS (falling
// rain streaks and the rain curtain, post). Dev: GX_WEATHER=intensity,wetness (fixed values), GX_WEATHER_LOG=1,
// GX_WEATHER_DEBUG=1 (wet / puddle / reflection weights) | 2 (rain alpha / curtain), GX_WEATHER_WET=darkening,
// reflectance,ripple,puddleScale,puddleAmount  GX_WEATHER_RAIN=alpha,cellPx,widthPx,length,speed
// Lightning: GX_LIGHTNING=threshold,minGap,maxGap,gain (defaults 0.55,7,22,1); GX_LIGHTNING_TEST=1 strikes every ~3 s, =2 holds a constant flash of gain.
// Splashes: GX_WEATHER_SPLASH=strength,cell,rate (defaults 1.0,3.5,3.0).

#pragma once

class W3DWeather
{
public:
	static void reset();	///< new map: the auto roll is made again on the next update
	static void update();	///< once per rendered frame
	static float rain();	///< rain intensity 0..1 (0 = no rain)
	static float sand();	///< sandstorm intensity 0..1 (0 = none)
	static float snowCover();	///< snow lying on up-facing surfaces 0..1
	static float snowFall();	///< falling snow intensity 0..1 (forced snow only; winter maps keep their own)
	static void wind(float &x, float &y);	///< wind direction of the match (unit xy)
	static float wetness();	///< surface wetness 0..1
	static float overcast();	///< rain cloud cover 0..1: dims the sun (SunShadowMapClass::Set_Overcast), sun shafts, cloud shadows
	static float lightning();	///< lightning flash 0..1 this frame (heavy rain only; lifts the sky fill, lights the rain and the sky)
	static float time();	///< animation time in seconds (wraps every 10 min)
	static int debugMode();
};
