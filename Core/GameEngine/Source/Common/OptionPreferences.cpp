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

///////////////////////////////////////////////////////////////////////////////////////
// FILE: OptionPreferences.cpp
// Author: Matthew D. Campbell, April 2002
// Description: Saving/Loading of option preferences
///////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/AudioSettings.h"
#include "Common/GameAudio.h"
#include "Common/GameLOD.h"
#include "Common/GlobalData.h"
#include "Common/OptionPreferences.h"

#include "GameClient/ClientInstance.h"
#include "GameClient/Display.h"
#include "GameClient/LookAtXlat.h"
#include "GameClient/Mouse.h"

#include "GameLogic/ScriptEngine.h"

#include "GameNetwork/IPEnumeration.h"

OptionPreferences::OptionPreferences()
{
	loadFromIniFile();
}

OptionPreferences::~OptionPreferences()
{
}

Bool OptionPreferences::loadFromIniFile()
{
	if (rts::ClientInstance::getInstanceId() > 1u)
	{
		AsciiString fname;
		fname.format("Options_Instance%.2u.ini", rts::ClientInstance::getInstanceId());
		// GeneralsX @feature dhaap 09/12/2026 side-by-side check: name the option file once when GX_INSTANCE_ID picks it
		static Bool s_logged = FALSE;
		if (!s_logged && getenv("GX_INSTANCE_ID") != nullptr)
		{
			s_logged = TRUE;
			fprintf(stderr, "[GX] options file: %s\n", fname.str());
		}
		return load(fname);
	}

	return load("Options.ini");
}

WW3D::MultiSampleModeEnum OptionPreferences::getAntiAliasing() const
{
	OptionPreferences::const_iterator it = find("AntiAliasing");
	if (it == end())
		return WW3D::MULTISAMPLE_MODE_NONE;

	WW3D::MultiSampleModeEnum level = (WW3D::MultiSampleModeEnum)atoi(it->second.str());
	level = clamp(WW3D::MULTISAMPLE_MODE_NONE, level, WW3D::MULTISAMPLE_MODE_8X);
	level = highestBit(level);

	return level;
}

TextureFilterClass::TextureFilterMode OptionPreferences::getTextureFilterMode() const
{
	OptionPreferences::const_iterator it = find("TextureFilter");
	if (it == end())
		return TextureFilterClass::TEXTURE_FILTER_BILINEAR;

	return TextureFilterClass::getTextureFilterMode(it->second.str());
}

TextureFilterClass::AnisotropicFilterMode OptionPreferences::getTextureAnisotropyLevel() const
{
	OptionPreferences::const_iterator it = find("AnisotropyLevel");
	if (it == end())
		return TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC_2X;

	TextureFilterClass::AnisotropicFilterMode level = (TextureFilterClass::AnisotropicFilterMode)atoi(it->second.str());
	level = clamp(TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC_2X, level, TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC_16X);
	level = highestBit(level);

	return level;
}

Int OptionPreferences::getCampaignDifficulty()
{
	OptionPreferences::const_iterator it = find("CampaignDifficulty");
	if (it == end())
		return TheScriptEngine->getGlobalDifficulty();

	Int factor = atoi(it->second.str());
	if (factor < DIFFICULTY_EASY)
		factor = DIFFICULTY_EASY;
	if (factor > DIFFICULTY_HARD)
		factor = DIFFICULTY_HARD;

	return factor;
}

void OptionPreferences::setCampaignDifficulty(Int diff)
{
	AsciiString prefString;
	prefString.format("%d", diff);
	(*this)["CampaignDifficulty"] = prefString;
}

UnsignedInt OptionPreferences::getLANIPAddress()
{
	AsciiString selectedIP = (*this)["IPAddress"];
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	while (IPlist)
	{
		if (selectedIP.compareNoCase(IPlist->getIPstring()) == 0)
		{
			return IPlist->getIP();
		}
		IPlist = IPlist->getNext();
	}
	return TheGlobalData->m_defaultIP;
}

void OptionPreferences::setLANIPAddress(AsciiString IP)
{
	(*this)["IPAddress"] = IP;
}

void OptionPreferences::setLANIPAddress(UnsignedInt IP)
{
	AsciiString tmp;
	tmp.format("%d.%d.%d.%d", PRINTF_IP_AS_4_INTS(IP));
	(*this)["IPAddress"] = tmp;
}

UnsignedInt OptionPreferences::getOnlineIPAddress()
{
	AsciiString selectedIP = (*this)["GameSpyIPAddress"];
	IPEnumeration IPs;
	EnumeratedIP *IPlist = IPs.getAddresses();
	while (IPlist)
	{
		if (selectedIP.compareNoCase(IPlist->getIPstring()) == 0)
		{
			return IPlist->getIP();
		}
		IPlist = IPlist->getNext();
	}
	return TheGlobalData->m_defaultIP;
}

void OptionPreferences::setOnlineIPAddress(AsciiString IP)
{
	(*this)["GameSpyIPAddress"] = IP;
}

void OptionPreferences::setOnlineIPAddress(UnsignedInt IP)
{
	AsciiString tmp;
	tmp.format("%d.%d.%d.%d", PRINTF_IP_AS_4_INTS(IP));
	(*this)["GameSpyIPAddress"] = tmp;
}

Bool OptionPreferences::getArchiveReplaysEnabled() const
{
	OptionPreferences::const_iterator it = find("ArchiveReplays");
	if (it == end())
		return FALSE;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getAlternateMouseModeEnabled()
{
	OptionPreferences::const_iterator it = find("UseAlternateMouse");
	if (it == end())
		return TheGlobalData->m_useAlternateMouse;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getRightMouseScrollWithAlternateMouseEnabled() const
{
	OptionPreferences::const_iterator it = find("UseRightMouseScrollWithAlternateMouse");
	if (it == end())
		return TheGlobalData->m_useRightMouseScrollWithAlternateMouse;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

// GeneralsX @feature fbraz3 20/11/2026 Option to enable/disable Command+Left-Click-Drag map panning on macOS
Bool OptionPreferences::getCommandDragScrollEnabled() const
{
	OptionPreferences::const_iterator it = find("UseCommandDragScroll");
	if (it == end())
		return TheGlobalData->m_useCommandDragScroll;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

void OptionPreferences::setCommandDragScrollEnabled(Bool val)
{
	(*this)["UseCommandDragScroll"] = val ? "yes" : "no";
}

// GeneralsX @feature ClaudeCode 22/11/2026 Hor+ camera projection switch for displays wider than 16:9.
// The GENERALSX_ULTRAWIDE_HORPLUS environment variable overrides the Options.ini key UltrawideHorPlus.
Bool OptionPreferences::getUltrawideHorPlusEnabled() const
{
	const char *value = getenv("GENERALSX_ULTRAWIDE_HORPLUS");
	if (value == nullptr || value[0] == '\0')
	{
		OptionPreferences::const_iterator it = find("UltrawideHorPlus");
		if (it == end())
			return TheGlobalData->m_ultrawideHorPlus;

		value = it->second.str();
	}

	if (stricmp(value, "no") == 0 || stricmp(value, "0") == 0 || stricmp(value, "false") == 0 || stricmp(value, "off") == 0)
		return FALSE;

	return TRUE;
}

void OptionPreferences::setUltrawideHorPlusEnabled(Bool val)
{
	(*this)["UltrawideHorPlus"] = val ? "yes" : "no";
}

// GeneralsX @feature ClaudeCode 22/11/2026 Upper limit in degrees for the Hor+ horizontal field of view.
// The GENERALSX_ULTRAWIDE_MAX_HFOV environment variable overrides the Options.ini key UltrawideMaxHorizontalFOV.
Real OptionPreferences::getUltrawideMaxHorizontalFOV() const
{
	constexpr const Real minFOV = 50.0f;
	constexpr const Real maxFOV = 170.0f;

	Real fov = TheGlobalData->m_ultrawideMaxHorizontalFOV;

	const char *value = getenv("GENERALSX_ULTRAWIDE_MAX_HFOV");
	if (value != nullptr && value[0] != '\0')
	{
		fov = (Real)atof(value);
	}
	else
	{
		OptionPreferences::const_iterator it = find("UltrawideMaxHorizontalFOV");
		if (it != end())
			fov = (Real)atof(it->second.str());
	}

	if (!(fov >= minFOV))
		fov = minFOV;
	else if (fov > maxFOV)
		fov = maxFOV;

	return fov;
}

void OptionPreferences::setUltrawideMaxHorizontalFOV(Real val)
{
	if (!(val >= 50.0f))
		val = 50.0f;
	else if (val > 170.0f)
		val = 170.0f;
	AsciiString s;
	s.format("%.1f", val);
	(*this)["UltrawideMaxHorizontalFOV"] = s;
}

// GeneralsX @feature ClaudeCode 22/11/2026 Centred 16:9 layout for menus and the HUD on displays wider than 16:9.
// The GENERALSX_ULTRAWIDE_UI environment variable overrides the Options.ini key UltrawideUI.
Bool OptionPreferences::getUltrawideUIEnabled() const
{
	const char *value = getenv("GENERALSX_ULTRAWIDE_UI");
	if (value == nullptr || value[0] == '\0')
	{
		OptionPreferences::const_iterator it = find("UltrawideUI");
		if (it == end())
			return TheGlobalData->m_ultrawideUI;

		value = it->second.str();
	}

	if (stricmp(value, "no") == 0 || stricmp(value, "0") == 0 || stricmp(value, "false") == 0 || stricmp(value, "off") == 0)
		return FALSE;

	return TRUE;
}

void OptionPreferences::setUltrawideUIEnabled(Bool val)
{
	(*this)["UltrawideUI"] = val ? "yes" : "no";
}

Bool OptionPreferences::getRetaliationModeEnabled()
{
	OptionPreferences::const_iterator it = find("Retaliation");
	if (it == end())
		return TheGlobalData->m_clientRetaliationModeEnabled;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getDoubleClickAttackMoveEnabled()
{
	OptionPreferences::const_iterator it = find("UseDoubleClickAttackMove");
	if( it == end() )
		return TheGlobalData->m_doubleClickAttackMove;

	if( stricmp( it->second.str(), "yes" ) == 0 )
		return TRUE;

	return FALSE;
}

Int OptionPreferences::getJpegQuality() const
{
	OptionPreferences::const_iterator it = find("JpegQuality");
	if (it == end())
		return DEFAULT_JPEG_QUALITY;

	// TheSuperHackers @info bobtista 14/07/2026 Clamp the quality to 50-95: above 95 the file
	// size increases significantly with no visible benefit, below 50 the image degrades visibly.
	const Int quality = atoi(it->second.str());
	return clamp(50, quality, 95);
}

Real OptionPreferences::getScrollFactor()
{
	OptionPreferences::const_iterator it = find("ScrollFactor");
	if (it == end())
		return TheGlobalData->m_keyboardDefaultScrollFactor;

	Int factor = atoi(it->second.str());

	// TheSuperHackers @tweak xezon 11/07/2025
	// No longer caps the upper limit to 100, because the options setting can go beyond that.
	// No longer caps the lower limit to 0, because that would mean standstill.
	if (factor < 1)
		factor = 1;

	return factor/100.0f;
}

Bool OptionPreferences::getDrawScrollAnchor()
{
	OptionPreferences::const_iterator it = find("DrawScrollAnchor");
	// TheSuperHackers @info this default is based on the same variable within InGameUi.ini
	if (it == end())
		return FALSE;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getMoveScrollAnchor()
{
	OptionPreferences::const_iterator it = find("MoveScrollAnchor");
	// TheSuperHackers @info this default is based on the same variable within InGameUi.ini
	if (it == end())
		return TRUE;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInWindowedGame() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInWindowedGame");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInWindowedGame) != 0;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInWindowedMenu() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInWindowedMenu");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInWindowedMenu) != 0;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInFullscreenGame() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInFullscreenGame");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInFullscreenGame) != 0;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getCursorCaptureEnabledInFullscreenMenu() const
{
	OptionPreferences::const_iterator it = find("CursorCaptureEnabledInFullscreenMenu");
	if (it == end())
		return (CursorCaptureMode_Default & CursorCaptureMode_EnabledInFullscreenMenu) != 0;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

CursorCaptureMode OptionPreferences::getCursorCaptureMode() const
{
	CursorCaptureMode mode = 0;
	mode |= getCursorCaptureEnabledInWindowedGame() ? CursorCaptureMode_EnabledInWindowedGame : 0;
	mode |= getCursorCaptureEnabledInWindowedMenu() ? CursorCaptureMode_EnabledInWindowedMenu : 0;
	mode |= getCursorCaptureEnabledInFullscreenGame() ? CursorCaptureMode_EnabledInFullscreenGame : 0;
	mode |= getCursorCaptureEnabledInFullscreenMenu() ? CursorCaptureMode_EnabledInFullscreenMenu : 0;
	return mode;
}

Bool OptionPreferences::getScreenEdgeScrollEnabledInWindowedApp() const
{
	OptionPreferences::const_iterator it = find("ScreenEdgeScrollEnabledInWindowedApp");
	if (it == end())
		return (ScreenEdgeScrollMode_Default & ScreenEdgeScrollMode_EnabledInWindowedApp) != 0;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

Bool OptionPreferences::getScreenEdgeScrollEnabledInFullscreenApp() const
{
	OptionPreferences::const_iterator it = find("ScreenEdgeScrollEnabledInFullscreenApp");
	if (it == end())
		return (ScreenEdgeScrollMode_Default & ScreenEdgeScrollMode_EnabledInFullscreenApp) != 0;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

ScreenEdgeScrollMode OptionPreferences::getScreenEdgeScrollMode() const
{
	ScreenEdgeScrollMode mode = 0;
	mode |= getScreenEdgeScrollEnabledInWindowedApp() ? ScreenEdgeScrollMode_EnabledInWindowedApp : 0;
	mode |= getScreenEdgeScrollEnabledInFullscreenApp() ? ScreenEdgeScrollMode_EnabledInFullscreenApp : 0;
	return mode;
}

Bool OptionPreferences::usesSystemMapDir()
{
	OptionPreferences::const_iterator it = find("UseSystemMapDir");
	if (it == end())
		return TRUE;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::saveCameraInReplays()
{
	OptionPreferences::const_iterator it = find("SaveCameraInReplays");
	if (it == end())
		return TRUE;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::useCameraInReplays()
{
	OptionPreferences::const_iterator it = find("UseCameraInReplays");
	if (it == end())
		return TRUE;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getPlayerObserverEnabled() const
{
	OptionPreferences::const_iterator it = find("PlayerObserverEnabled");
	if (it == end())
		return TRUE;

	if (it->second.compareNoCase("yes") == 0)
		return TRUE;

	return FALSE;
}

Int OptionPreferences::getIdealStaticGameDetail()
{
	OptionPreferences::const_iterator it = find("IdealStaticGameLOD");
	if (it == end())
		return STATIC_GAME_LOD_UNKNOWN;

	return TheGameLODManager->getStaticGameLODIndex(it->second);
}

Int OptionPreferences::getStaticGameDetail()
{
	OptionPreferences::const_iterator it = find("StaticGameLOD");
	if (it == end())
		return TheGameLODManager->getStaticLODLevel();

	return TheGameLODManager->getStaticGameLODIndex(it->second);
}

Int OptionPreferences::getFirewallBehavior()
{
	OptionPreferences::const_iterator it = find("FirewallBehavior");
	if (it == end())
		return TheGlobalData->m_firewallBehavior;

	Int behavior = atoi(it->second.str());
	if (behavior < 0)
	{
		behavior = 0;
	}
	return behavior;
}

Short OptionPreferences::getFirewallPortAllocationDelta()
{
	OptionPreferences::const_iterator it = find("FirewallPortAllocationDelta");
	if (it == end()) {
		return TheGlobalData->m_firewallPortAllocationDelta;
	}

	Short delta = atoi(it->second.str());
	return delta;
}

UnsignedShort OptionPreferences::getFirewallPortOverride()
{
	OptionPreferences::const_iterator it = find("FirewallPortOverride");
	if (it == end()) {
		return TheGlobalData->m_firewallPortOverride;
	}

	Int portOverride = atoi(it->second.str());
	if (portOverride < 0 || portOverride > 65535)
		portOverride = 0;
	return portOverride;
}

Bool OptionPreferences::getFirewallNeedToRefresh()
{
	OptionPreferences::const_iterator it = find("FirewallNeedToRefresh");
	if (it == end()) {
		return FALSE;
	}

	Bool retval = FALSE;
	AsciiString str = it->second;
	if (str.compareNoCase("TRUE") == 0) {
		retval = TRUE;
	}
	return retval;
}

AsciiString OptionPreferences::getPreferred3DProvider()
{
	OptionPreferences::const_iterator it = find("3DAudioProvider");
	if (it == end())
		return TheAudio->getAudioSettings()->m_preferred3DProvider[MAX_HW_PROVIDERS];
	return it->second;
}

AsciiString OptionPreferences::getSpeakerType()
{
	OptionPreferences::const_iterator it = find("SpeakerType");
	if (it == end())
		return TheAudio->translateUnsignedIntToSpeakerType(TheAudio->getAudioSettings()->m_defaultSpeakerType2D);
	return it->second;
}

Real OptionPreferences::getSoundVolume()
{
	OptionPreferences::const_iterator it = find("SFXVolume");
	if (it == end())
	{
		Real relative = TheAudio->getAudioSettings()->m_relative2DVolume;
		if( relative < 0 )
		{
			Real scale = 1.0f + relative;
			return TheAudio->getAudioSettings()->m_defaultSoundVolume * 100.0f * scale;
		}
		return TheAudio->getAudioSettings()->m_defaultSoundVolume * 100.0f;
	}

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::get3DSoundVolume()
{
	OptionPreferences::const_iterator it = find("SFX3DVolume");
	if (it == end())
	{
		Real relative = TheAudio->getAudioSettings()->m_relative2DVolume;
		if( relative > 0 )
		{
			Real scale = 1.0f - relative;
			return TheAudio->getAudioSettings()->m_default3DSoundVolume * 100.0f * scale;
		}
		return TheAudio->getAudioSettings()->m_default3DSoundVolume * 100.0f;
	}

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::getSpeechVolume()
{
	OptionPreferences::const_iterator it = find("VoiceVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultSpeechVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Bool OptionPreferences::getCloudShadowsEnabled()
{
	OptionPreferences::const_iterator it = find("UseCloudMap");
	if (it == end())
		return TheGlobalData->m_useCloudMap;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getLightmapEnabled()
{
	OptionPreferences::const_iterator it = find("UseLightMap");
	if (it == end())
		return TheGlobalData->m_useLightMap;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getSmoothWaterEnabled()
{
	OptionPreferences::const_iterator it = find("ShowSoftWaterEdge");
	if (it == end())
		return TheGlobalData->m_showSoftWaterEdge;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getTreesEnabled()
{
	OptionPreferences::const_iterator it = find("ShowTrees");
	if (it == end())
		return TheGlobalData->m_useTrees;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getExtraAnimationsDisabled()
{
	OptionPreferences::const_iterator it = find("ExtraAnimations");
	if (it == end())
		return TheGlobalData->m_useDrawModuleLOD;

	if (it->second.compareNoCase("yes") == 0) {
		return FALSE;	//we are enabling extra animations, so disabled LOD
	}
	return TRUE;
}

Bool OptionPreferences::getUseHeatEffects()
{
	OptionPreferences::const_iterator it = find("HeatEffects");
	if (it == end())
		return TheGlobalData->m_useHeatEffects;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getDynamicLODEnabled()
{
	OptionPreferences::const_iterator it = find("DynamicLOD");
	if (it == end())
		return TheGlobalData->m_enableDynamicLOD;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getFPSLimitEnabled()
{
	OptionPreferences::const_iterator it = find("FPSLimit");
	if (it == end())
	{
		// GeneralsX @bugfix Copilot 11/05/2026 Keep the FPS limiter enabled by default when no explicit preference exists.
		return TRUE;
	}

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::get3DShadowsEnabled()
{
	OptionPreferences::const_iterator it = find("UseShadowVolumes");
	if (it == end())
		return TheGlobalData->m_useShadowVolumes;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::get2DShadowsEnabled()
{
	OptionPreferences::const_iterator it = find("UseShadowDecals");
	if (it == end())
		return TheGlobalData->m_useShadowDecals;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Bool OptionPreferences::getBuildingOcclusionEnabled()
{
	OptionPreferences::const_iterator it = find("BuildingOcclusion");
	if (it == end())
		return TheGlobalData->m_enableBehindBuildingMarkers;

	if (it->second.compareNoCase("yes") == 0) {
		return TRUE;
	}
	return FALSE;
}

Int OptionPreferences::getParticleCap()
{
	OptionPreferences::const_iterator it = find("MaxParticleCount");
	if (it == end())
		return TheGlobalData->m_maxParticleCount;

	Int factor = (Int) atoi(it->second.str());
	if (factor < 100)	//clamp to at least 100 particles.
		factor = 100;

	return factor;
}

Int OptionPreferences::getTextureReduction()
{
	OptionPreferences::const_iterator it = find("TextureReduction");
	if (it == end())
		return -1;	//unknown texture reduction

	Int factor = (Int) atoi(it->second.str());
	if (factor > 2)	//clamp it.
		factor=2;
	return factor;
}

Real OptionPreferences::getGammaValue()
{
	OptionPreferences::const_iterator it = find("Gamma");
	if (it == end())
		return 50.0f;

	Real gamma = (Real) atoi(it->second.str());
	return gamma;
}

void OptionPreferences::getResolution(Int *xres, Int *yres)
{
	*xres = TheGlobalData->m_xResolution;
	*yres = TheGlobalData->m_yResolution;

	OptionPreferences::const_iterator it = find("Resolution");
	if (it == end())
		return;

	Int selectedXRes,selectedYRes;
	if (sscanf(it->second.str(),"%d%d", &selectedXRes, &selectedYRes) != 2)
		return;

	*xres=selectedXRes;
	*yres=selectedYRes;
}

Real OptionPreferences::getMusicVolume()
{
	OptionPreferences::const_iterator it = find("MusicVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultMusicVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
	{
		volume = 0.0f;
	}
	return volume;
}

Real OptionPreferences::getMoneyTransactionVolume() const
{
	OptionPreferences::const_iterator it = find("MoneyTransactionVolume");
	if (it == end())
		return TheAudio->getAudioSettings()->m_defaultMoneyTransactionVolume * 100.0f;

	Real volume = (Real) atof(it->second.str());
	if (volume < 0.0f)
		volume = 0.0f;

	return volume;
}

Int OptionPreferences::getNetworkLatencyFontSize()
{
	OptionPreferences::const_iterator it = find("NetworkLatencyFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getRenderFpsFontSize()
{
	OptionPreferences::const_iterator it = find("RenderFpsFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getSystemTimeFontSize()
{
	OptionPreferences::const_iterator it = find("SystemTimeFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getGameTimeFontSize()
{
	OptionPreferences::const_iterator it = find("GameTimeFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Int OptionPreferences::getPlayerInfoListFontSize()
{
	OptionPreferences::const_iterator it = find("PlayerInfoListFontSize");
	if (it == end())
		return 8;

	Int fontSize = atoi(it->second.str());
	if (fontSize < 0)
	{
		fontSize = 0;
	}
	return fontSize;
}

Real OptionPreferences::getResolutionFontAdjustment()
{
	OptionPreferences::const_iterator it = find("ResolutionFontAdjustment");
	if (it == end())
		return -1.0f;

	Real fontScale = (Real)atof(it->second.str()) / 100.0f;
	if (fontScale < 0.0f)
	{
		fontScale = -1.0f;
	}
	return fontScale;
}

Bool OptionPreferences::getShowMoneyPerMinute() const
{
	OptionPreferences::const_iterator it = find("ShowMoneyPerMinute");
	if (it == end())
		return TheGlobalData->m_showMoneyPerMinute;

	if (it->second.compareNoCase("yes") == 0)
	{
		return TRUE;
	}
	return FALSE;
}

// GeneralsX @bugfix fbraz3 15/10/2026 Guard against non-finite values for cross-platform determinism
Real OptionPreferences::getMaxCameraHeight() const
{
	OptionPreferences::const_iterator it = find("MaxCameraHeight");
	if (it == end())
	{
		return TheGlobalData ? TheGlobalData->m_maxCameraHeight : 300.0f;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 100.0f)
		val = 100.0f;
	else if (val > 1000.0f)
		val = 1000.0f;
	return val;
}

Real OptionPreferences::getMinCameraHeight() const
{
	OptionPreferences::const_iterator it = find("MinCameraHeight");
	if (it == end())
	{
		Real fallback = TheGlobalData ? TheGlobalData->m_minCameraHeight : 50.0f;
		if (!isFinite(fallback) || fallback < 50.0f)
			fallback = 50.0f;
		else if (fallback > 300.0f)
			fallback = 300.0f;
		return fallback;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 50.0f)
		val = 50.0f;
	else if (val > 300.0f)
		val = 300.0f;
	return val;
}

Real OptionPreferences::getCameraPitch() const
{
	OptionPreferences::const_iterator it = find("CameraPitch");
	if (it == end())
	{
		Real fallback = TheGlobalData ? TheGlobalData->m_cameraPitch : 37.5f;
		if (!isFinite(fallback) || fallback < 20.0f)
			fallback = 20.0f;
		else if (fallback > 60.0f)
			fallback = 60.0f;
		return fallback;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 20.0f)
		val = 20.0f;
	else if (val > 60.0f)
		val = 60.0f;
	return val;
}

Real OptionPreferences::getTerrainDrawDistanceScale() const
{
	OptionPreferences::const_iterator it = find("TerrainDrawDistanceScale");
	if (it == end())
	{
		return TheGlobalData ? TheGlobalData->m_terrainDrawDistanceScale : 1.0f;
	}

	Real val = (Real)atof(it->second.str());
	if (!isFinite(val) || val < 1.0f)
		val = 1.0f;
	else if (val > 2.0f)
		val = 2.0f;
	return val;
}

// GeneralsX @feature fbraz3 14/10/2026 Camera height preference setter
void OptionPreferences::setMaxCameraHeight(Real val)
{
	if (!isFinite(val) || val < 100.0f)
		val = 100.0f;
	else if (val > 1000.0f)
		val = 1000.0f;
	AsciiString s;
	s.format("%.1f", val);
	(*this)["MaxCameraHeight"] = s;
}

// GeneralsX @feature fbraz3 14/10/2026 Terrain draw distance scale preference setter
void OptionPreferences::setTerrainDrawDistanceScale(Real val)
{
	if (!isFinite(val) || val < 1.0f)
		val = 1.0f;
	else if (val > 2.0f)
		val = 2.0f;
	AsciiString s;
	s.format("%.2f", val);
	(*this)["TerrainDrawDistanceScale"] = s;
}

Real OptionPreferences::getGameWindowTransitionSpeedMultiplier() const
{
	OptionPreferences::const_iterator it = find("GameWindowTransitionSpeedMultiplier");
	if (it == end())
		return 1.0f;

	Real speed = (Real) atof(it->second.str());
	return clamp(1.0f, speed, 1000.0f);
}

// GeneralsX @feature felipebraz 17/09/2026 Skirmish simulation tick rate configuration (#281)
Int OptionPreferences::getSkirmishTickRate() const
{
	OptionPreferences::const_iterator it = find("TickRate");
	if (it == end())
	{
		it = find("GameSpeed");
	}
	if (it == end())
	{
		it = find("SkirmishTickRate");
	}
	if (it == end())
	{
		return LOGICFRAMES_PER_SECOND;
	}

	Int rate = atoi(it->second.str());
	if (rate <= 0)
	{
		return LOGICFRAMES_PER_SECOND;
	}

	return clamp(5, rate, 120);
}

// GeneralsX @feature fbraz3 08/10/2026 Enhanced graphics & lighting options helpers
static Bool parsePrefBool(OptionPreferences::const_iterator it, OptionPreferences::const_iterator endIt, Bool defaultVal)
{
	if (it == endIt)
		return defaultVal;
	AsciiString str = it->second;
	if (str.compareNoCase("yes") == 0 || str.compareNoCase("true") == 0 || str.compareNoCase("1") == 0)
		return TRUE;
	if (str.compareNoCase("no") == 0 || str.compareNoCase("false") == 0 || str.compareNoCase("0") == 0)
		return FALSE;
	return defaultVal;
}

Bool OptionPreferences::getAdvancedShadows(Bool defaultVal) const
{
	return parsePrefBool(find("AdvancedShadows"), end(), defaultVal);
}

Bool OptionPreferences::getAdvancedLighting(Bool defaultVal) const
{
	return parsePrefBool(find("AdvancedLighting"), end(), defaultVal);
}

Bool OptionPreferences::getUseShadowVolumesForSkins(Bool defaultVal) const
{
	return parsePrefBool(find("UseShadowVolumesForSkins"), end(), defaultVal);
}

Bool OptionPreferences::getExtendedShadowFrustumCulling(Bool defaultVal) const
{
	return parsePrefBool(find("ExtendedShadowFrustumCulling"), end(), defaultVal);
}

Bool OptionPreferences::getNaturalSunElevation(Bool defaultVal) const
{
	return parsePrefBool(find("NaturalSunElevation"), end(), defaultVal);
}

Bool OptionPreferences::getShadowsForProjectiles(Bool defaultVal) const
{
	return parsePrefBool(find("ShadowsForProjectiles"), end(), defaultVal);
}

Bool OptionPreferences::getShadowsForProps(Bool defaultVal) const
{
	return parsePrefBool(find("ShadowsForProps"), end(), defaultVal);
}

Bool OptionPreferences::getBridgeShadows(Bool defaultVal) const
{
	return parsePrefBool(find("BridgeShadows"), end(), defaultVal);
}

Bool OptionPreferences::getWaterReflections(Bool defaultVal) const
{
	return parsePrefBool(find("WaterReflections"), end(), defaultVal);
}

Bool OptionPreferences::getExplosionDynamicLights(Bool defaultVal) const
{
	return parsePrefBool(find("ExplosionDynamicLights"), end(), defaultVal);
}

Bool OptionPreferences::getVehicleHeadlights(Bool defaultVal) const
{
	return parsePrefBool(find("VehicleHeadlights"), end(), defaultVal);
}

Bool OptionPreferences::getEnablePostProcessing(Bool defaultVal) const
{
	return parsePrefBool(find("EnablePostProcessing"), end(), defaultVal);
}

Bool OptionPreferences::getPostProcessBloom(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessBloom"), end(), defaultVal);
}

Bool OptionPreferences::getPostProcessHDR(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessHDR"), end(), defaultVal);
}

Bool OptionPreferences::getPostProcessFXAA(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessFXAA"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 SM3 color grading pass (requires DXVK d3d8.modernShaders)
Bool OptionPreferences::getPostProcessColorGrade(Bool defaultVal) const
{
	return parsePrefBool(find("PostProcessColorGrade"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 A8R8G8B8 terrain atlas with full mip chain
Bool OptionPreferences::getTerrainHighPrecision(Bool defaultVal) const
{
	return parsePrefBool(find("TerrainHighPrecision"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 SM3 renderer master switch (the WW3D2 SM3 probe still has the final say)
Bool OptionPreferences::getModernRenderer(Bool defaultVal) const
{
	return parsePrefBool(find("ModernRenderer"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 SM3 per-pixel lighting for unit/building meshes
Bool OptionPreferences::getModernPerPixelLighting(Bool defaultVal) const
{
	return parsePrefBool(find("ModernPerPixelLighting"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 SM3 terrain shader
Bool OptionPreferences::getModernTerrainShader(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainShader"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 SM3 sun shadow maps
Bool OptionPreferences::getModernSunShadows(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSunShadows"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 Camera shake intensity multiplier (0 = off)
Real OptionPreferences::getCameraShakeScale(Real defaultVal) const
{
	OptionPreferences::const_iterator it = find("CameraShakeScale");
	if (it == end())
		return defaultVal;
	Real val = (Real)atof(it->second.str());
	if (val < 0.0f) val = 0.0f;
	if (val > 3.0f) val = 3.0f;
	return val;
}

// GeneralsX @feature dhaap 29/11/2026 Sun strength: stronger/warmer sun vs dimmer/cooler ambient while sun shadow
// maps are active (0 = original light balance, 1 = default, 2 = maximum)
Real OptionPreferences::getSunStrength(Real defaultVal) const
{
	OptionPreferences::const_iterator it = find("SunStrength");
	if (it == end())
		return defaultVal;
	Real val = (Real)atof(it->second.str());
	if (val < 0.0f) val = 0.0f;
	if (val > 2.0f) val = 2.0f;
	return val;
}

// GeneralsX @feature Mr. Meeseeks 16/10/2026 Option to toggle air unit ground indicator
Bool OptionPreferences::getAirUnitGroundIndicator(Bool defaultVal) const
{
	return parsePrefBool(find("AirUnitGroundIndicator"), end(), defaultVal);
}

void OptionPreferences::setAdvancedShadows(Bool val)
{
	(*this)["AdvancedShadows"] = val ? "yes" : "no";
}

void OptionPreferences::setAdvancedLighting(Bool val)
{
	(*this)["AdvancedLighting"] = val ? "yes" : "no";
}

void OptionPreferences::setUseShadowVolumesForSkins(Bool val)
{
	(*this)["UseShadowVolumesForSkins"] = val ? "yes" : "no";
}

void OptionPreferences::setExtendedShadowFrustumCulling(Bool val)
{
	(*this)["ExtendedShadowFrustumCulling"] = val ? "yes" : "no";
}

void OptionPreferences::setNaturalSunElevation(Bool val)
{
	(*this)["NaturalSunElevation"] = val ? "yes" : "no";
}

void OptionPreferences::setShadowsForProjectiles(Bool val)
{
	(*this)["ShadowsForProjectiles"] = val ? "yes" : "no";
}

void OptionPreferences::setShadowsForProps(Bool val)
{
	(*this)["ShadowsForProps"] = val ? "yes" : "no";
}

void OptionPreferences::setBridgeShadows(Bool val)
{
	(*this)["BridgeShadows"] = val ? "yes" : "no";
}

void OptionPreferences::setWaterReflections(Bool val)
{
	(*this)["WaterReflections"] = val ? "yes" : "no";
}

void OptionPreferences::setExplosionDynamicLights(Bool val)
{
	(*this)["ExplosionDynamicLights"] = val ? "yes" : "no";
}

void OptionPreferences::setVehicleHeadlights(Bool val)
{
	(*this)["VehicleHeadlights"] = val ? "yes" : "no";
}

void OptionPreferences::setEnablePostProcessing(Bool val)
{
	(*this)["EnablePostProcessing"] = val ? "yes" : "no";
}

void OptionPreferences::setPostProcessBloom(Bool val)
{
	(*this)["PostProcessBloom"] = val ? "yes" : "no";
}

void OptionPreferences::setPostProcessHDR(Bool val)
{
	(*this)["PostProcessHDR"] = val ? "yes" : "no";
}

void OptionPreferences::setPostProcessFXAA(Bool val)
{
	(*this)["PostProcessFXAA"] = val ? "yes" : "no";
}

void OptionPreferences::setAirUnitGroundIndicator(Bool val)
{
	(*this)["AirUnitGroundIndicator"] = val ? "yes" : "no";
}

// GeneralsX @feature dhaap 27/11/2026 Phase 3 effects option
Bool OptionPreferences::getModernWater(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWater"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 Phase 3 effects option
Bool OptionPreferences::getModernExplosionLights(Bool defaultVal) const
{
	return parsePrefBool(find("ModernExplosionLights"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/11/2026 Phase 3 effects option
Bool OptionPreferences::getShockwaveDistortion(Bool defaultVal) const
{
	return parsePrefBool(find("ShockwaveDistortion"), end(), defaultVal);
}

// GeneralsX @feature dhaap 29/11/2026 Phase 5 model detail: MeshLit detail normals / specular mask / _nrm sidecars
Bool OptionPreferences::getModernNormalMaps(Bool defaultVal) const
{
	return parsePrefBool(find("ModernNormalMaps"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 MeshLit material look (needs ModernPerPixelLighting)
Bool OptionPreferences::getModernMaterials(Bool defaultVal) const
{
	return parsePrefBool(find("ModernMaterials"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernAO option (screen-space AO + cavity, W3DPostProcess)
Bool OptionPreferences::getModernAO(Bool defaultVal) const
{
	return parsePrefBool(find("ModernAO"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere option (aerial-perspective haze, W3DPostProcess)
Bool OptionPreferences::getModernAtmosphere(Bool defaultVal) const
{
	return parsePrefBool(find("ModernAtmosphere"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernTonemap option (highlight shoulder in the SM3 lighting shaders, Tonemap.hlsli)
Bool OptionPreferences::getModernTonemap(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTonemap"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernTerrainSlopes option (SM3 terrain: procedural rock/strata on steep faces + curvature, TerrainSM3PS)
Bool OptionPreferences::getModernTerrainSlopes(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainSlopes"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernTerrainVariation option (SM3 terrain: large-scale albedo variation, softer cloud shade; milder grade)
Bool OptionPreferences::getModernTerrainVariation(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainVariation"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact option (soft contact occlusion under units, vehicle rim + metal reflection on MeshLit materials)
Bool OptionPreferences::getModernUnitContact(Bool defaultVal) const
{
	return parsePrefBool(find("ModernUnitContact"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch option (point-source explosion light on MeshLit materials, splat flash core, shockwave glint)
Bool OptionPreferences::getModernExplosionPunch(Bool defaultVal) const
{
	return parsePrefBool(find("ModernExplosionPunch"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernContactShadows option (screen-space contact shadows (depth ray march toward the sun, multiplied into the in-scene AO))
Bool OptionPreferences::getModernContactShadows(Bool defaultVal) const
{
	return parsePrefBool(find("ModernContactShadows"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernSSGI option (one-bounce screen-space diffuse GI (half res, opaque scene copy, bilateral upsample))
Bool OptionPreferences::getModernSSGI(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSSGI"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernSSR option (screen-space reflections on water (opaque scene copy, sky fallback))
Bool OptionPreferences::getModernSSR(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSSR"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernBloom option (HDR bloom of additive effects)
Bool OptionPreferences::getModernBloom(Bool defaultVal) const
{
	return parsePrefBool(find("ModernBloom"), end(), defaultVal);
}

// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer option (G-buffer-lite normals via MRT)
Bool OptionPreferences::getModernGBuffer(Bool defaultVal) const
{
	return parsePrefBool(find("ModernGBuffer"), end(), defaultVal);
}

// GeneralsX @feature dhaap 07/12/2026 ModernLitParticles option (alpha-blended soft particles lit as volumes)
Bool OptionPreferences::getModernLitParticles(Bool defaultVal) const
{
	return parsePrefBool(find("ModernLitParticles"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernUIAfterPost option
Bool OptionPreferences::getModernUIAfterPost(Bool defaultVal) const
{
	return parsePrefBool(find("ModernUIAfterPost"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal option
Bool OptionPreferences::getModernUnitReveal(Bool defaultVal) const
{
	return parsePrefBool(find("ModernUnitReveal"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernWind option
Bool OptionPreferences::getModernWind(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWind"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernFireLights option
Bool OptionPreferences::getModernFireLights(Bool defaultVal) const
{
	return parsePrefBool(find("ModernFireLights"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernHeightFog / ModernSunShafts options
Bool OptionPreferences::getModernHeightFog(Bool defaultVal) const
{
	return parsePrefBool(find("ModernHeightFog"), end(), defaultVal);
}

Bool OptionPreferences::getModernSunShafts(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSunShafts"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows option
Bool OptionPreferences::getModernCloudShadows(Bool defaultVal) const
{
	return parsePrefBool(find("ModernCloudShadows"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernDustTrails option
Bool OptionPreferences::getModernDustTrails(Bool defaultVal) const
{
	return parsePrefBool(find("ModernDustTrails"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernJetVapor option
Bool OptionPreferences::getModernJetVapor(Bool defaultVal) const
{
	return parsePrefBool(find("ModernJetVapor"), end(), defaultVal);
}

// GeneralsX  dhaap 24/12/2026 ModernSmoke option
Bool OptionPreferences::getModernSmoke(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSmoke"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: smoke and dust flipbooks lit from the sun, sky and fire through baked light vectors
Bool OptionPreferences::getModernSmokeLighting(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSmokeLighting"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernFlames: stock flame sprites (flame throwers, building and wreck fires) drawn as burning gas from the fire flipbook
Bool OptionPreferences::getModernFlames(Bool defaultVal) const
{
	return parsePrefBool(find("ModernFlames"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernFireballLights: the burning gas of an explosion and the flames of a flame thrower light the ground and what stands around them, flickering and dying with the fire
Bool OptionPreferences::getModernFireballLights(Bool defaultVal) const
{
	return parsePrefBool(find("ModernFireballLights"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernParticleVariation: every smoke, dust and fire emitter gets its own size, lifetime, tint and turn, so repeated effects are not clones
Bool OptionPreferences::getModernParticleVariation(Bool defaultVal) const
{
	return parsePrefBool(find("ModernParticleVariation"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/12/2026 ModernCookOff option
Bool OptionPreferences::getModernCookOff(Bool defaultVal) const
{
	return parsePrefBool(find("ModernCookOff"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur option
Bool OptionPreferences::getModernMotionBlur(Bool defaultVal) const
{
	return parsePrefBool(find("ModernMotionBlur"), end(), defaultVal);
}

// GeneralsX @feature dhaap 25/12/2026 ModernNuke option
Bool OptionPreferences::getModernNuke(Bool defaultVal) const
{
	return parsePrefBool(find("ModernNuke"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon option
Bool OptionPreferences::getModernParticleCannon(Bool defaultVal) const
{
	return parsePrefBool(find("ModernParticleCannon"), end(), defaultVal);
}

// GeneralsX @feature dhaap 26/12/2026 ModernHUD option
Bool OptionPreferences::getModernHUD(Bool defaultVal) const
{
	return parsePrefBool(find("ModernHUD"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/12/2026 ModernEffekseer option
Bool OptionPreferences::getModernEffekseer(Bool defaultVal) const
{
	return parsePrefBool(find("ModernEffekseer"), end(), defaultVal);
}

// GeneralsX @feature dhaap 24/12/2026 ModernFireballs option
Bool OptionPreferences::getModernFireballs(Bool defaultVal) const
{
	return parsePrefBool(find("ModernFireballs"), end(), defaultVal);
}

// GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch option
Bool OptionPreferences::getModernMissileLaunch(Bool defaultVal) const
{
	return parsePrefBool(find("ModernMissileLaunch"), end(), defaultVal);
}

// GeneralsX  dhaap 17/12/2026 ModernProjectiles option
Bool OptionPreferences::getModernProjectiles(Bool defaultVal) const
{
	return parsePrefBool(find("ModernProjectiles"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernCraters option
Bool OptionPreferences::getModernCraters(Bool defaultVal) const
{
	return parsePrefBool(find("ModernCraters"), end(), defaultVal);
}

// GeneralsX @feature dhaap 12/12/2026 ModernDustRing option
Bool OptionPreferences::getModernDustRing(Bool defaultVal) const
{
	return parsePrefBool(find("ModernDustRing"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernLightCones option
Bool OptionPreferences::getModernLightCones(Bool defaultVal) const
{
	return parsePrefBool(find("ModernLightCones"), end(), defaultVal);
}

// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage option
Bool OptionPreferences::getModernBuildingDamage(Bool defaultVal) const
{
	return parsePrefBool(find("ModernBuildingDamage"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: buildings break apart where they are hit (voxel grid; needs ModernBuildingDamage)
Bool OptionPreferences::getModernVoxelDestruction(Bool defaultVal) const
{
	return parsePrefBool(find("ModernVoxelDestruction"), end(), defaultVal);
}

// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach option
Bool OptionPreferences::getModernWallBreach(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWallBreach"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernDestruction option
Bool OptionPreferences::getModernDestruction(Bool defaultVal) const
{
	return parsePrefBool(find("ModernDestruction"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust option
Bool OptionPreferences::getModernVehicleDust(Bool defaultVal) const
{
	return parsePrefBool(find("ModernVehicleDust"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernBlastWaves option
Bool OptionPreferences::getModernBlastWaves(Bool defaultVal) const
{
	return parsePrefBool(find("ModernBlastWaves"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps option
Bool OptionPreferences::getModernCloudGaps(Bool defaultVal) const
{
	return parsePrefBool(find("ModernCloudGaps"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernGroundCover option
Bool OptionPreferences::getModernGroundCover(Bool defaultVal) const
{
	return parsePrefBool(find("ModernGroundCover"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend option
Bool OptionPreferences::getModernGroundBlend(Bool defaultVal) const
{
	return parsePrefBool(find("ModernGroundBlend"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief option
Bool OptionPreferences::getModernTerrainRelief(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainRelief"), end(), defaultVal);
}

// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO option
Bool OptionPreferences::getModernMeshAO(Bool defaultVal) const
{
	return parsePrefBool(find("ModernMeshAO"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernWeathering option
Bool OptionPreferences::getModernWeathering(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWeathering"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernTerrainMesh option
Bool OptionPreferences::getModernTerrainMesh(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainMesh"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions option
Bool OptionPreferences::getModernTerrainTransitions(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainTransitions"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders option
Bool OptionPreferences::getModernTerrainBorders(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainBorders"), end(), defaultVal);
}

// GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding option
Bool OptionPreferences::getModernCoverGrounding(Bool defaultVal) const
{
	return parsePrefBool(find("ModernCoverGrounding"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation option
Bool OptionPreferences::getModernPropVariation(Bool defaultVal) const
{
	return parsePrefBool(find("ModernPropVariation"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness option
Bool OptionPreferences::getModernShadowSoftness(Bool defaultVal) const
{
	return parsePrefBool(find("ModernShadowSoftness"), end(), defaultVal);
}

// GeneralsX @feature dhaap 11/12/2026 ModernMotion option
Bool OptionPreferences::getModernMotion(Bool defaultVal) const
{
	return parsePrefBool(find("ModernMotion"), end(), defaultVal);
}

// GeneralsX @feature dhaap 10/12/2026 ModernWeather option: off | auto | rain | sandstorm | snow (yes = auto)
Int OptionPreferences::getModernWeather(Int defaultVal) const
{
	OptionPreferences::const_iterator it = find("ModernWeather");
	if (it == end())
		return defaultVal;
	if (it->second.compareNoCase("rain") == 0)
		return 2;
	if (it->second.compareNoCase("sandstorm") == 0 || it->second.compareNoCase("sand") == 0)
		return 3;
	if (it->second.compareNoCase("snow") == 0)
		return 4;
	if (it->second.compareNoCase("auto") == 0 || it->second.compareNoCase("yes") == 0)
		return 1;
	return 0;
}

// GeneralsX @feature dhaap 12/12/2026 ModernWeather from the GeneralsX menu
void OptionPreferences::setModernWeather(Int mode)
{
	static const char *const names[5] = { "off", "auto", "rain", "sandstorm", "snow" };
	(*this)["ModernWeather"] = names[(mode >= 0 && mode <= 4) ? mode : 0];
}

// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps option
Bool OptionPreferences::getModernPBRMaps(Bool defaultVal) const
{
	return parsePrefBool(find("ModernPBRMaps"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernSky option
Bool OptionPreferences::getModernSky(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSky"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernLensFinish / ModernTiltShift options
Bool OptionPreferences::getModernLensFinish(Bool defaultVal) const
{
	return parsePrefBool(find("ModernLensFinish"), end(), defaultVal);
}

Bool OptionPreferences::getModernTiltShift(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTiltShift"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay option
Bool OptionPreferences::getModernTimeOfDay(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTimeOfDay"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials option
Bool OptionPreferences::getModernTerrainMaterials(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTerrainMaterials"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernDunes option
Bool OptionPreferences::getModernDunes(Bool defaultVal) const
{
	return parsePrefBool(find("ModernDunes"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze option
Bool OptionPreferences::getModernHeatHaze(Bool defaultVal) const
{
	return parsePrefBool(find("ModernHeatHaze"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage option
Bool OptionPreferences::getModernBattleDamage(Bool defaultVal) const
{
	return parsePrefBool(find("ModernBattleDamage"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernShroud option
Bool OptionPreferences::getModernShroud(Bool defaultVal) const
{
	return parsePrefBool(find("ModernShroud"), end(), defaultVal);
}

// GeneralsX @feature dhaap 08/12/2026 ModernReadability option
Bool OptionPreferences::getModernReadability(Bool defaultVal) const
{
	return parsePrefBool(find("ModernReadability"), end(), defaultVal);
}

// GeneralsX @feature dhaap 09/12/2026 ModernWater2 option
Bool OptionPreferences::getModernWater2(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWater2"), end(), defaultVal);
}

// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA / ModernTAA options (image stability)
Bool OptionPreferences::getModernSpecularAA(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSpecularAA"), end(), defaultVal);
}

Bool OptionPreferences::getModernTAA(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTAA"), end(), defaultVal);
}

// GeneralsX @feature dhaap 07/12/2026 ModernReflections option (env cubemap + metal/glass SSR)
Bool OptionPreferences::getModernReflections(Bool defaultVal) const
{
	return parsePrefBool(find("ModernReflections"), end(), defaultVal);
}

// GeneralsX @feature dhaap 07/12/2026 ModernHDR option (linear HDR pipeline)
Bool OptionPreferences::getModernHDR(Bool defaultVal) const
{
	return parsePrefBool(find("ModernHDR"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface option (water ripples, sky Fresnel, sun glints, contact foam)
Bool OptionPreferences::getModernWaterSurface(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWaterSurface"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor option (MeshLit painted house colour: albedo detail, tonal range, clearcoat)
Bool OptionPreferences::getModernTeamColor(Bool defaultVal) const
{
	return parsePrefBool(find("ModernTeamColor"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting option (MeshLit facade height gradient + ground bounce on static
// meshes, footprint contact occlusion in ModernAO)
Bool OptionPreferences::getModernFacadeLighting(Bool defaultVal) const
{
	return parsePrefBool(find("ModernFacadeLighting"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth option (WaterSM3PS reads the camera depth prepass: absorption colour, thickness alpha,
// shore foam, wet band, distance wave fade; needs ModernWater)
Bool OptionPreferences::getModernWaterDepth(Bool defaultVal) const
{
	return parsePrefBool(find("ModernWaterDepth"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA option (alpha-to-coverage for alpha-tested trees/foliage under MSAA,
// filtered close-zoom terrain atlas and magnification-aware detail relief)
Bool OptionPreferences::getModernFoliageAA(Bool defaultVal) const
{
	return parsePrefBool(find("ModernFoliageAA"), end(), defaultVal);
}

// GeneralsX @feature dhaap 30/11/2026 ModernMeshSmoothing option (PN-triangle refinement of smooth mesh edges
// when W3D meshes are loaded; read once at startup, needs a restart)
Bool OptionPreferences::getModernMeshSmoothing(Bool defaultVal) const
{
	return parsePrefBool(find("ModernMeshSmoothing"), end(), defaultVal);
}

Int OptionPreferences::getModernMeshSmoothingLevel(Int defaultVal) const
{
	OptionPreferences::const_iterator it = find("ModernMeshSmoothingLevel");
	if (it == end())
		return defaultVal;
	Int level = atoi(it->second.str());
	if (level < 1) level = 1;
	if (level > 2) level = 2;
	return level;
}

// GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles option (particles fade where they meet the camera depth, SoftParticlesClass)
Bool OptionPreferences::getModernSoftParticles(Bool defaultVal) const
{
	return parsePrefBool(find("ModernSoftParticles"), end(), defaultVal);
}
