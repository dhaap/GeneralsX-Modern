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
// FILE: OptionPreferences.h
// Author: Matthew D. Campbell, April 2002
// Description: Saving/Loading of option preferences
///////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "WW3D2/ww3d.h"
#include "WW3D2/texturefilter.h"

#include "Common/UserPreferences.h"

typedef UnsignedInt CursorCaptureMode;
typedef UnsignedInt ScreenEdgeScrollMode;

//-----------------------------------------------------------------------------
// OptionsPreferences options menu class
//-----------------------------------------------------------------------------
class OptionPreferences : public UserPreferences
{
public:
	OptionPreferences();
	virtual ~OptionPreferences() override;

	enum AntiAliasingMode CPP_11(: Int)
	{
		AntiAliasingMode_OFF = 0,
		AntiAliasingMode_MSAA_2X,
		AntiAliasingMode_MSAA_4X,
		AntiAliasingMode_MSAA_8X,
		AntiAliasingMode_Count
	};

	Bool loadFromIniFile();

	WW3D::MultiSampleModeEnum getAntiAliasing() const;
	TextureFilterClass::TextureFilterMode getTextureFilterMode() const;
	TextureFilterClass::AnisotropicFilterMode getTextureAnisotropyLevel() const;
	UnsignedInt getLANIPAddress();
	UnsignedInt getOnlineIPAddress();
	void setLANIPAddress(AsciiString IP);
	void setOnlineIPAddress(AsciiString IP);
	void setLANIPAddress(UnsignedInt IP);
	void setOnlineIPAddress(UnsignedInt IP);
	Bool getArchiveReplaysEnabled() const;
	Bool getAlternateMouseModeEnabled();
	Bool getRightMouseScrollWithAlternateMouseEnabled() const;
	// GeneralsX @feature fbraz3 20/11/2026 Option to enable/disable Command+Left-Click-Drag map panning on macOS
	Bool getCommandDragScrollEnabled() const;
	void setCommandDragScrollEnabled(Bool val);
	// GeneralsX @feature ClaudeCode 22/11/2026 Hor+ camera projection options for displays wider than 16:9
	Bool getUltrawideHorPlusEnabled() const;
	void setUltrawideHorPlusEnabled(Bool val);
	Real getUltrawideMaxHorizontalFOV() const;
	void setUltrawideMaxHorizontalFOV(Real val);
	// GeneralsX @feature ClaudeCode 22/11/2026 Centred 16:9 UI layout on displays wider than 16:9
	Bool getUltrawideUIEnabled() const;
	void setUltrawideUIEnabled(Bool val);
	Bool getRetaliationModeEnabled();
	Bool getDoubleClickAttackMoveEnabled();
	Int getJpegQuality() const;
	Real getScrollFactor();
	Bool getDrawScrollAnchor();
	Bool getMoveScrollAnchor();
	Bool getCursorCaptureEnabledInWindowedGame() const;
	Bool getCursorCaptureEnabledInWindowedMenu() const;
	Bool getCursorCaptureEnabledInFullscreenGame() const;
	Bool getCursorCaptureEnabledInFullscreenMenu() const;
	CursorCaptureMode getCursorCaptureMode() const;
	Bool getScreenEdgeScrollEnabledInWindowedApp() const;
	Bool getScreenEdgeScrollEnabledInFullscreenApp() const;
	ScreenEdgeScrollMode getScreenEdgeScrollMode() const;
	Int getFirewallBehavior();
	Short getFirewallPortAllocationDelta();
	UnsignedShort getFirewallPortOverride();
	Bool getFirewallNeedToRefresh();
	Bool usesSystemMapDir();
	AsciiString getPreferred3DProvider();
	AsciiString getSpeakerType();
	Real getSoundVolume();
	Real get3DSoundVolume();
	Real getSpeechVolume();
	Real getMusicVolume();
	Real getMoneyTransactionVolume() const;
	Bool saveCameraInReplays();
	Bool useCameraInReplays();
	Bool getPlayerObserverEnabled() const;
	Int getStaticGameDetail();
	Int getIdealStaticGameDetail();
	Real getGammaValue();
	Int getTextureReduction();
	void getResolution(Int *xres, Int *yres);
	Bool get3DShadowsEnabled();
	Bool get2DShadowsEnabled();
	Bool getCloudShadowsEnabled();
	Bool getLightmapEnabled();
	Bool getSmoothWaterEnabled();
	Bool getTreesEnabled();
	Bool getExtraAnimationsDisabled();
	Bool getUseHeatEffects();
	Bool getDynamicLODEnabled();
	Bool getFPSLimitEnabled();
	Bool getBuildingOcclusionEnabled();
	Int getParticleCap();

	Int getCampaignDifficulty();
	void setCampaignDifficulty(Int diff);

	Int getNetworkLatencyFontSize();
	Int getRenderFpsFontSize();
	Int getSystemTimeFontSize();
	Int getGameTimeFontSize();
	Int getPlayerInfoListFontSize();

	Real getResolutionFontAdjustment();

	Bool getShowMoneyPerMinute() const;

	Real getMaxCameraHeight() const;
	Real getMinCameraHeight() const;
	Real getCameraPitch() const;
	Real getTerrainDrawDistanceScale() const;
	// GeneralsX @feature fbraz3 14/10/2026 Camera height and terrain draw distance preference setters
	void setMaxCameraHeight(Real val);
	void setTerrainDrawDistanceScale(Real val);
	Real getGameWindowTransitionSpeedMultiplier() const;
	// GeneralsX @feature felipebraz 17/09/2026 Skirmish simulation tick rate configuration (#281)
	Int getSkirmishTickRate() const;

	// GeneralsX @feature fbraz3 08/10/2026 Enhanced graphics & lighting options
	Bool getAdvancedShadows(Bool defaultVal = TRUE) const;
	Bool getAdvancedLighting(Bool defaultVal = TRUE) const;
	Bool getUseShadowVolumesForSkins(Bool defaultVal = TRUE) const;
	Bool getExtendedShadowFrustumCulling(Bool defaultVal = TRUE) const;
	Bool getNaturalSunElevation(Bool defaultVal = TRUE) const;
	Bool getShadowsForProjectiles(Bool defaultVal = TRUE) const;
	Bool getShadowsForProps(Bool defaultVal = TRUE) const;
	Bool getBridgeShadows(Bool defaultVal = TRUE) const;
	Bool getWaterReflections(Bool defaultVal = TRUE) const;
	Bool getExplosionDynamicLights(Bool defaultVal = TRUE) const;
	Bool getVehicleHeadlights(Bool defaultVal = TRUE) const;
	Bool getEnablePostProcessing(Bool defaultVal = TRUE) const;
	Bool getPostProcessBloom(Bool defaultVal = TRUE) const;
	Bool getPostProcessHDR(Bool defaultVal = TRUE) const;
	Bool getPostProcessFXAA(Bool defaultVal = FALSE) const;
	// GeneralsX @feature dhaap 27/11/2026 SM3 color grading pass
	Bool getPostProcessColorGrade(Bool defaultVal = FALSE) const;
	// GeneralsX @feature dhaap 27/11/2026 Phase 1 graphics options
	Bool getTerrainHighPrecision(Bool defaultVal = FALSE) const;
	// GeneralsX @feature dhaap 27/11/2026 Phase 2 SM3 renderer options (master switch + per-feature)
	Bool getModernRenderer(Bool defaultVal = TRUE) const;
	Bool getModernPerPixelLighting(Bool defaultVal = FALSE) const;
	Bool getModernTerrainShader(Bool defaultVal = FALSE) const;
	Bool getModernSunShadows(Bool defaultVal = FALSE) const;
	Real getCameraShakeScale(Real defaultVal = 1.0f) const;
	Real getSunStrength(Real defaultVal = 1.0f) const; // GeneralsX @feature dhaap 29/11/2026 sun vs ambient balance (0..2)
	// GeneralsX @feature dhaap 27/11/2026 Phase 3 effects options
	Bool getModernWater(Bool defaultVal = FALSE) const;
	Bool getModernExplosionLights(Bool defaultVal = FALSE) const;
	Bool getShockwaveDistortion(Bool defaultVal = FALSE) const;
	// GeneralsX @feature dhaap 29/11/2026 Phase 5 model detail: detail normals + specular mask (needs ModernPerPixelLighting)
	Bool getModernNormalMaps(Bool defaultVal = FALSE) const;
	Bool getModernAO(Bool defaultVal = FALSE) const;
	Bool getModernAtmosphere(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 aerial-perspective haze
	Bool getModernTonemap(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 filmic highlight shoulder in the SM3 lighting shaders
	Bool getModernTerrainSlopes(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 SM3 terrain cliff rock/strata + curvature
	Bool getModernTerrainVariation(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 SM3 terrain macro variation + soft cloud shade + grade desaturation
	Bool getModernTeamColor(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 painted house colour: texture detail, tonal range, clearcoat
	Bool getModernExplosionPunch(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 point-source explosion light, flash core, shockwave glint
	Bool getModernUnitContact(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 unit contact occlusion blobs, vehicle rim + metal separation
	Bool getModernContactShadows(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 screen-space contact shadows (depth ray march toward the sun, multiplied into the in-scene AO)
	Bool getModernSSGI(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 one-bounce screen-space diffuse GI (half res, opaque scene copy, bilateral upsample)
	Bool getModernSSR(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 screen-space reflections on water (opaque scene copy, sky fallback)
	Bool getModernBloom(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 HDR bloom of additive effects (explosions, muzzle flashes, tracers)
	Bool getModernGBuffer(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: MRT normals for AO / contact shadows / SSGI / SSR
	Bool getModernSpecularAA(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA: specular antialiasing from normal variance
	Bool getModernLitParticles(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 07/12/2026 ModernLitParticles: smoke / dust lit by sun, shadow, sky and explosion lights
	Bool getModernUIAfterPost(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernUIAfterPost: health bars, icons and unit text drawn after the post chain
	Bool getModernUnitReveal(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: smoke / fire / flashes thin out over units (G-buffer unit mask)
	Bool getModernWind(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernWind: natural sway for batched trees / palms / bushes
	Bool getModernFireLights(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernFireLights: fire / muzzle flash point lights
	Bool getModernHeightFog(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernHeightFog: low exponential height fog in the post chain
	Bool getModernSunShafts(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernSunShafts: shadowed / sunlit air shafts in the post chain
	Bool getModernCloudShadows(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: moving cloud shadows on the sun term
	Bool getModernDustTrails(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernDustTrails: vehicle dust trails + softer track marks
	Bool getModernJetVapor(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernJetVapor: wing vapor / tip streaks on jets in hard turns
	Bool getModernSmoke(Bool defaultVal = FALSE) const; // GeneralsX  dhaap 24/12/2026 ModernSmoke
	Bool getModernSmokeLighting(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: smoke and dust flipbooks lit from the sun, sky and fire through baked light vectors
	Bool getModernFlames(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernFlames: stock flame sprites (flame throwers, building and wreck fires) drawn as burning gas from the fire flipbook
	Bool getModernFireballLights(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernFireballLights: the burning gas of an explosion and the flames of a flame thrower light the ground and what stands around them, flickering and dying with the fire
	Bool getModernParticleVariation(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernParticleVariation: every smoke, dust and fire emitter gets its own size, lifetime, tint and turn, so repeated effects are not clones
	Bool getModernMissileLaunch(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch
	Bool getModernEffekseer(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 27/12/2026 ModernEffekseer
	Bool getModernFireballs(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 24/12/2026 ModernFireballs
	Bool getModernNuke(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 25/12/2026 ModernNuke: nuclear detonations with a rolling mushroom cloud (W3DNukeFX)
	Bool getModernParticleCannon(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: orbital beam, molten furrow and light of the particle cannon (W3DParticleCannonFX)
	Bool getModernCookOff(Bool defaultVal = TRUE) const; // GeneralsX @feature dhaap 27/12/2026 ModernCookOff
	Bool getModernMotionBlur(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur: camera + fast-object motion blur
	Bool getModernHUD(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 25/12/2026 ModernHUD: nuclear detonations with a rolling mushroom cloud (W3DNukeFX)
	Bool getModernProjectiles(Bool defaultVal = FALSE) const; // GeneralsX  dhaap 17/12/2026 ModernProjectiles
	Bool getModernCraters(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernCraters: lit crater decals (bowl, rim, debris) under big blast scorches (W3DScorch, visual only)
	Bool getModernDustRing(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 12/12/2026 ModernDustRing: low expanding terrain-coloured dust ring under big blasts (W3DDustTrails)
	Bool getModernLightCones(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernLightCones: volumetric headlight / searchlight cones
	Bool getModernDestruction(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernDestruction: collapse dust surge + smoke columns
	Bool getModernBuildingDamage(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage
	Bool getModernWallBreach(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: holes cut through walls (needs ModernBuildingDamage)
	Bool getModernVoxelDestruction(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: buildings break apart where they are hit (voxel grid; needs ModernBuildingDamage)
	Bool getModernVehicleDust(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: realistic wheel / track dust: low lingering terrain-coloured billows drifting with the wind (W3DDustTrails)
	Bool getModernBlastWaves(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernBlastWaves: blast fronts push nearby smoke, dust and fire particles (ParticleSys, client-only)
	Bool getModernCloudGaps(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: broken cloud cover with gaps; sun shafts through the gaps (W3DCloudShadows, SunShaftsMaskPS)
	Bool getModernGroundCover(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernGroundCover: procedural ground scatter
	Bool getModernGroundBlend(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend: objects blend into the terrain at their base
	Bool getModernTerrainRelief(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief: terrain parallax occlusion + micro self-shadow
	Bool getModernWeathering(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernWeathering: building / prop weathering
	Bool getModernMeshAO(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 27/12/2026 ModernMeshAO
	Bool getModernTerrainMesh(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernTerrainMesh: refined terrain mesh
	Bool getModernTerrainTransitions(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions
	Bool getModernTerrainBorders(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders
	Bool getModernCoverGrounding(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding
	Bool getModernPropVariation(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 10/12/2026 ModernPropVariation
	Bool getModernShadowSoftness(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
	Bool getModernMotion(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 11/12/2026 ModernMotion
	Int getModernWeather(Int defaultVal = 0) const; // GeneralsX @feature dhaap 10/12/2026 ModernWeather: off | auto | rain | sandstorm | snow -> 0 | 1 | 2 | 3 | 4
	void setModernWeather(Int mode); // GeneralsX @feature dhaap 12/12/2026 writes off | auto | rain | sandstorm | snow
	Bool getModernPBRMaps(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps: per-texel roughness / metal / AO sidecars (<name>_rma.dds) on MeshLit materials
	Bool getModernSky(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernSky: gradient atmosphere sky + procedural cloud layer
	Bool getModernLensFinish(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernLensFinish: end-of-chain vignette + edge chromatic aberration
	Bool getModernTiltShift(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernTiltShift: gentle depth-based tilt-shift DoF in the lens finish pass
	Bool getModernTimeOfDay(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: time-of-day consistent exposure / sky / fog / night lights
	Bool getModernTerrainMaterials(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: PBR material sets on the SM3 terrain (generalsx_hd_terrain.big)
	Bool getModernDunes(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernDunes: procedural dune shading on sand (lighting only)
	Bool getModernHeatHaze(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: screen-space heat shimmer above fires / exhausts / explosions + explosion refraction ring
	Bool getModernBattleDamage(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: char / soot / embers on damaged buildings and wrecks, bigger scorch marks
	Bool getModernShroud(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernShroud: soft noise-eroded, drifting fog-of-war edges, smoky shroud, animated reveal
	Bool getModernReadability(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 08/12/2026 ModernReadability: CAS sharpening after TAA + subtle unit contour from the G-buffer unit mask
	Bool getModernWater2(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 09/12/2026 ModernWater2: refraction, caustics, shore foam bands, wakes on map water
	Bool getModernTAA(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 07/12/2026 ModernTAA: temporal antialiasing of the opaque scene
	Bool getModernReflections(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 07/12/2026 ModernReflections: env cubemap + metal/glass SSR
	Bool getModernHDR(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 07/12/2026 ModernHDR: RGBA16F linear-light scene, auto exposure, ACES tonemap, HDR bloom
	Bool getModernWaterSurface(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 water ripples, sky Fresnel, sun glints, contact foam
	Bool getModernFacadeLighting(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 building facade height gradient, ground bounce, footprint contact AO
	Bool getModernWaterDepth(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 water thickness from the camera depth (absorption, shore alpha/foam)
	Bool getModernFoliageAA(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 alpha-to-coverage foliage, close-zoom terrain atlas filtering
	Bool getModernSoftParticles(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 depth-faded particles
	Bool getModernMeshSmoothing(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 PN-triangle mesh smoothing at load
	Int getModernMeshSmoothingLevel(Int defaultVal = 2) const; // GeneralsX @feature dhaap 30/11/2026 1..2 refinement passes
	Bool getModernMaterials(Bool defaultVal = FALSE) const; // GeneralsX @feature dhaap 30/11/2026 MeshLit material estimation + gloss/Fresnel/env/parallax // GeneralsX @feature dhaap 30/11/2026 screen-space AO + cavity
	// GeneralsX @feature Mr. Meeseeks 16/10/2026 Option to toggle air unit ground indicator
	Bool getAirUnitGroundIndicator(Bool defaultVal = TRUE) const;

	void setAdvancedShadows(Bool val);
	void setAdvancedLighting(Bool val);
	void setUseShadowVolumesForSkins(Bool val);
	void setExtendedShadowFrustumCulling(Bool val);
	void setNaturalSunElevation(Bool val);
	void setShadowsForProjectiles(Bool val);
	void setShadowsForProps(Bool val);
	void setBridgeShadows(Bool val);
	void setWaterReflections(Bool val);
	void setExplosionDynamicLights(Bool val);
	void setVehicleHeadlights(Bool val);
	void setEnablePostProcessing(Bool val);
	void setPostProcessBloom(Bool val);
	void setPostProcessHDR(Bool val);
	void setPostProcessFXAA(Bool val);
	void setAirUnitGroundIndicator(Bool val);
};
