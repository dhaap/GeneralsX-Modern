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

// FILE: GlobalData.h /////////////////////////////////////////////////////////////////////////////
// Global data used by both the client and logic
// Author: trolfs, Michae Booth, Colin Day, April 2001
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Common/GameCommon.h"	// ensure we get DUMP_PERF_STATS, or not
#include "Common/AsciiString.h"
#include "Common/GameType.h"
#include "Common/GameMemory.h"
#include "Common/SubsystemInterface.h"
#include "GameClient/Color.h"
#include "Common/STLTypedefs.h"
#include "Common/Money.h"

// FORWARD DECLARATIONS ///////////////////////////////////////////////////////////////////////////
struct FieldParse;
enum _TerrainLOD CPP_11(: Int);
class CommandLine;
class GlobalData;
class INI;
class WeaponBonusSet;
enum BodyDamageType CPP_11(: Int);
enum AIDebugOptions CPP_11(: Int);

// PUBLIC /////////////////////////////////////////////////////////////////////////////////////////

constexpr const Int MAX_GLOBAL_LIGHTS = 3;
constexpr const Int SIMULATE_REPLAYS_SEQUENTIAL = -1;

//-------------------------------------------------------------------------------------------------
// Command-line parsing state is stored here instead of in CommandLine because
// the parsing result belongs to the GlobalData instance created during startup.
class CommandLineData
{
	friend class CommandLine;
	friend class GlobalData;

	CommandLineData()
		: m_hasParsedCommandLineForStartup(false)
		, m_hasParsedCommandLineForEngineInit(false)
	{}

	Bool m_hasParsedCommandLineForStartup;
	Bool m_hasParsedCommandLineForEngineInit;
	BoolVector m_parsedArguments;
};

//-------------------------------------------------------------------------------------------------
/** Global data container class
  *	Defines all global game data used by the system
	* @todo Change this entire system. Otherwise this will end up a huge class containing tons of variables,
	* and will cause re-compilation dependencies throughout the code base.
  * OOPS -- TOO LATE! :) */
//-------------------------------------------------------------------------------------------------
class GlobalData : public SubsystemInterface
{

public:

	GlobalData();
	virtual ~GlobalData() override;

	virtual void init() override;
	virtual void reset() override;
	virtual void update() override { }

	Bool setTimeOfDay( TimeOfDay tod );		///< Use this function to set the Time of day;

	static void parseGameDataDefinition( INI* ini );
	void parseCustomDefinition();

	//-----------------------------------------------------------------------------------------------
	struct TerrainLighting
	{
		RGBColor ambient;
		RGBColor diffuse;
		Coord3D lightPos;
	};

	//-----------------------------------------------------------------------------------------------
	//-----------------------------------------------------------------------------------------------
	//-----------------------------------------------------------------------------------------------

	CommandLineData m_commandLineData;

	AsciiString m_mapName;  ///< hack for now, this whole this is going away
	AsciiString m_moveHintName;
	Bool m_useTrees;
	Bool m_useTreeSway;
	Bool m_useDrawModuleLOD;
	Bool m_useHeatEffects;
	Bool m_useFpsLimit;
	Bool m_dumpAssetUsage;
	Int m_framesPerSecondLimit;
	// GeneralsX @feature felipebraz 17/09/2026 Skirmish simulation tick rate configuration (#281)
	Int m_skirmishTickRate;
	Int	m_chipSetType;	///<See W3DShaderManager::ChipsetType for options

	// TheSuperHackers @feature helmutbuhler 11/04/2025
	// Run game without graphics, input or audio.
	Bool m_headless;

	// GeneralsX @feature BenderAI 21/04/2026 Opt-out toggle for the in-game update checker.
	Bool m_checkForUpdates;

	Bool m_windowed;
	Int m_xResolution;
	Int m_yResolution;
	Int m_maxShellScreens;  ///< this many shells layouts can be loaded at once
	Bool m_useCloudMap;
	Int  m_use3WayTerrainBlends;	///< 0 is none, 1 is normal, 2 is debug.
	Bool m_useLightMap;
	Bool m_bilinearTerrainTex;
	Bool m_trilinearTerrainTex;
	Bool m_multiPassTerrain;
	Bool m_adjustCliffTextures;
	Bool m_stretchTerrain; // TheSuperHackers @info Legacy, unused
	Bool m_useHalfHeightMap; // TheSuperHackers @info Legacy, unused
	Bool m_drawEntireTerrain;
	_TerrainLOD m_terrainLOD;
	Bool m_enableDynamicLOD;
	Bool m_enableStaticLOD;
	Int m_terrainLODTargetTimeMS;
	Bool m_useAlternateMouse;
	Bool m_useRightMouseScrollWithAlternateMouse; // TheSuperHackers @feature User option for RMB scroll in Alternate Mouse mode.
	// GeneralsX @feature fbraz3 20/11/2026 Enable Command+Left-Click-Drag map panning on macOS
	Bool m_useCommandDragScroll;
	// GeneralsX @feature ClaudeCode 22/11/2026 Hor+ camera projection for displays wider than 16:9 (client only, never part of the simulation)
	Bool m_ultrawideHorPlus;						///< Keep the 16:9 vertical fov on wider displays and widen the horizontal fov instead
	Bool m_ultrawideUI;									///< Lay out menus and the HUD in a centred 16:9 rect on wider displays instead of stretching them
	Real m_ultrawideMaxHorizontalFOV;		///< Upper limit in degrees for the widened horizontal fov; the rest is covered by camera height
	Bool m_clientRetaliationModeEnabled;
	Bool m_doubleClickAttackMove;
	Bool m_rightMouseAlwaysScrolls;
	Int m_jpegQuality; // TheSuperHackers @feature Quality for JPEG screenshots.
	Bool m_useWaterPlane;
	Bool m_useCloudPlane;
	Bool m_useShadowVolumes;
	// GeneralsX @feature Olcay Seygan / Ilyas Akin 08/10/2026 Also cast volume shadows off skinned meshes
	Bool m_useShadowVolumesForSkins;
	// GeneralsX @feature Olcay Seygan / Ilyas Akin 08/10/2026 Missiles and bombs get decal shadows
	Bool m_shadowsForProjectiles;
	// GeneralsX @feature Olcay Seygan / Ilyas Akin 08/10/2026 Scenery and props without shadows get one
	Bool m_shadowsForProps;
	// GeneralsX @feature fbraz3 08/10/2026 Enhanced graphics & lighting toggleable options
	Bool m_advancedShadows;
	Bool m_advancedLighting;
	Bool m_extendedShadowFrustumCulling;
	Bool m_naturalSunElevation;
	Bool m_bridgeShadows;
	Bool m_waterReflections;
	Bool m_explosionDynamicLights;
	Bool m_vehicleHeadlights;
	Bool m_enablePostProcessing;
	Bool m_postProcessBloom;
	Bool m_postProcessHDR;
	Bool m_postProcessFXAA;
	Bool m_postProcessColorGrade; // GeneralsX @feature dhaap 27/11/2026 SM3 color grading
	Bool m_terrainHighPrecision; // GeneralsX @feature dhaap 27/11/2026 8888 terrain atlas
	// GeneralsX @feature dhaap 27/11/2026 Phase 2 SM3 renderer options. m_modernRenderer is the master switch; use sites
	// must also check DX8Wrapper::Supports_SM3().
	Bool m_modernRenderer;
	Bool m_modernPerPixelLighting;
	Bool m_modernTerrainShader;
	Bool m_modernSunShadows;
	Real m_cameraShakeScale; // GeneralsX @feature dhaap 27/11/2026 camera shake multiplier
	Real m_sunStrength; // GeneralsX @feature dhaap 29/11/2026 sun vs ambient balance with sun shadow maps (0..2, 0 = original)
	Bool m_modernWater; // GeneralsX @feature dhaap 27/11/2026 Phase 3 effects
	Bool m_modernExplosionLights; // GeneralsX @feature dhaap 27/11/2026 Phase 3 effects
	Bool m_shockwaveDistortion; // GeneralsX @feature dhaap 27/11/2026 Phase 3 effects
	Bool m_modernNormalMaps; // GeneralsX @feature dhaap 29/11/2026 Phase 5 model detail: MeshLit detail normals (needs per-pixel lighting)
	Bool m_modernMaterials; // GeneralsX @feature dhaap 30/11/2026 MeshLit material look (needs per-pixel lighting)
	Bool m_modernAO; // GeneralsX @feature dhaap 30/11/2026 screen-space AO + cavity from a camera depth prepass (W3DPostProcess)
	Bool m_modernTerrainSlopes; // GeneralsX @feature dhaap 30/11/2026 SM3 terrain rock/strata on steep faces + curvature (needs ModernTerrainShader)
	Bool m_modernTerrainVariation; // GeneralsX @feature dhaap 30/11/2026 SM3 terrain macro variation + soft cloud shade (needs ModernTerrainShader)
	Bool m_modernFacadeLighting; // GeneralsX @feature dhaap 30/11/2026 MeshLit facade height gradient + ground bounce, AO footprint contact (needs ModernMaterials)
	Bool m_modernTeamColor; // GeneralsX @feature dhaap 30/11/2026 MeshLit painted house colour detail + clearcoat (needs ModernMaterials)
	Bool m_modernExplosionPunch; // GeneralsX @feature dhaap 30/11/2026 point-source explosion light on MeshLit materials, flash core, shockwave glint (needs ModernExplosionLights)
	Bool m_modernUnitContact; // GeneralsX @feature dhaap 30/11/2026 contact occlusion blobs under units + vehicle rim/metal (rim needs ModernMaterials)
	Bool m_modernContactShadows; // GeneralsX @feature dhaap 30/11/2026 ModernContactShadows: screen-space contact shadows (depth ray march toward the sun, multiplied into the in-scene AO)
	Bool m_modernSSGI; // GeneralsX @feature dhaap 30/11/2026 ModernSSGI: one-bounce screen-space diffuse GI (half res, opaque scene copy, bilateral upsample)
	Bool m_modernSSR; // GeneralsX @feature dhaap 30/11/2026 ModernSSR: screen-space reflections on water (opaque scene copy, sky fallback)
	Bool m_modernWaterSurface; // GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface: ripples, sky Fresnel, sun glints, contact foam on water
	Bool m_modernBloom; // GeneralsX @feature dhaap 30/11/2026 ModernBloom: HDR bloom of additive effects
	Bool m_modernHDR; // GeneralsX @feature dhaap 07/12/2026 ModernHDR: RGBA16F linear-light scene + auto exposure + ACES tonemap + HDR bloom
	Bool m_modernGBuffer; // GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: G-buffer-lite normals (MRT) for AO / cavity / contact shadows / SSGI / SSR
	Bool m_modernReflections; // GeneralsX @feature dhaap 07/12/2026 ModernReflections: per-map environment cubemap + metal/glass SSR
	Bool m_modernSpecularAA; // GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA: Kaplanyan-style lobe widening from the screen-space normal variance (MeshLitMat, water)
	Bool m_modernLitParticles; // GeneralsX @feature dhaap 07/12/2026 ModernLitParticles: alpha-blended soft particles lit by sun / shadow / sky / explosion lights
	Bool m_modernUIAfterPost; // GeneralsX @feature dhaap 08/12/2026 ModernUIAfterPost: health bars, icons and unit text drawn after the post chain
	Bool m_modernUnitReveal; // GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal: smoke / fire / flashes thin out over units (G-buffer unit mask)
	Bool m_modernWind; // GeneralsX @feature dhaap 08/12/2026 ModernWind: natural sway for batched trees / palms / bushes (W3DTreeBuffer)
	Bool m_modernFireLights; // GeneralsX @feature dhaap 08/12/2026 ModernFireLights: burning buildings / damage fires and muzzle flashes as short-lived point lights (W3DFireLights)
	Bool m_modernHeightFog; // GeneralsX @feature dhaap 08/12/2026 ModernHeightFog: exponential height fog (W3DPostProcess, AtmosphereFogPS)
	Bool m_modernSunShafts; // GeneralsX @feature dhaap 08/12/2026 ModernSunShafts: sun shafts through the low air (W3DPostProcess, SunShafts*PS)
	Bool m_modernCloudShadows; // GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows: moving cloud shadows (W3DCloudShadows, CloudShadow.hlsli)
	Bool m_modernDustTrails; // GeneralsX @feature dhaap 08/12/2026 ModernDustTrails: vehicle dust trails (W3DDustTrails) + softer, longer track marks
	Bool m_modernJetVapor; // GeneralsX @feature dhaap 10/12/2026 ModernJetVapor: jets sometimes form wing vapor / tip streaks in hard turns (W3DJetVapor)
	Bool m_modernProjectiles; // GeneralsX  dhaap 17/12/2026 ModernProjectiles: missile flame / smoke, tracers, shell slugs, muzzle dust (W3DProjectileFX)
	Bool m_modernSmoke; // GeneralsX  dhaap 24/12/2026 ModernSmoke: every soft cloud-sprite smoke / dust system (wrecks, buildings, slaves) animated
	Bool m_modernSmokeLighting; // GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: smoke and dust flipbooks lit from the sun, sky and fire through baked light vectors
	Bool m_modernFlames; // GeneralsX @feature dhaap 28/12/2026 ModernFlames: stock flame sprites (flame throwers, building and wreck fires) drawn as burning gas from the fire flipbook
	Bool m_modernFireballLights; // GeneralsX @feature dhaap 28/12/2026 ModernFireballLights: the burning gas of an explosion and the flames of a flame thrower light the ground and what stands around them, flickering and dying with the fire
	Bool m_modernParticleVariation; // GeneralsX @feature dhaap 28/12/2026 ModernParticleVariation: every smoke, dust and fire emitter gets its own size, lifetime, tint and turn, so repeated effects are not clones
	Bool m_modernFireballs; // GeneralsX @feature dhaap 24/12/2026 ModernFireballs: explosions burst as a fireball rolling into its own black smoke, flash, burning fragments, embers
	Bool m_modernEffekseer; // GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1: Effekseer particle effects through the D3D9 bridge (no gameplay hooks yet: GX_DEV "efk" only)
	Bool m_modernNuke; // GeneralsX @feature dhaap 25/12/2026 ModernNuke: nuclear detonations with a rolling mushroom cloud (W3DNukeFX)
	Bool m_modernParticleCannon; // GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: orbital beam, molten furrow and light of the particle cannon (W3DParticleCannonFX)
	Bool m_modernCookOff; // GeneralsX @feature dhaap 27/12/2026 ModernCookOff: a knocked-out tank may burn its ammunition off: a jet of flame out of the hull, pops, sparks (W3DProjectileFX)
	Bool m_modernMotionBlur; // GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur: camera + fast-object motion blur in HDR before the tonemap (W3DMotionBlur)
	Bool m_modernHUD; // GeneralsX @feature dhaap 26/12/2026 ModernHUD: sharp HUD images made from the installed art (W3DHudArt)
	Bool m_modernMissileLaunch; // GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch: a missile eases off its launcher and then catches up hard (drawn only)
	Bool m_modernCraters; // GeneralsX @feature dhaap 11/12/2026 ModernCraters: lit crater decals (bowl, rim, debris) under big blast scorches (W3DScorch, visual only)
	Bool m_modernLightCones; // GeneralsX @feature dhaap 11/12/2026 ModernLightCones: volumetric headlight / searchlight cones (W3DLightCones)
	Bool m_modernDestruction; // GeneralsX @feature dhaap 11/12/2026 ModernDestruction: collapse dust surge + long smoke columns at destroyed structures (W3DDestruction)
	Bool m_modernBuildingDamage; // GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage: chunk sprays, dust and grit where heavy hits land on living structures (W3DBuildingDamage)
	Bool m_modernWallBreach; // GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: holes cut through walls (needs ModernBuildingDamage)
	Bool m_modernVoxelDestruction; // GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: buildings break apart where they are hit (voxel grid; needs ModernBuildingDamage)
	Bool m_modernVehicleDust; // GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust: realistic wheel / track dust: low lingering terrain-coloured billows drifting with the wind (W3DDustTrails)
	Bool m_modernBlastWaves; // GeneralsX @feature dhaap 11/12/2026 ModernBlastWaves: blast fronts push nearby smoke, dust and fire particles (ParticleSys, client-only)
	Bool m_modernCloudGaps; // GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps: broken cloud cover with gaps; sun shafts through the gaps (W3DCloudShadows, SunShaftsMaskPS)
	Bool m_modernGroundCover; // GeneralsX @feature dhaap 10/12/2026 ModernGroundCover: procedural grass / pebbles / scrub / twigs / small rocks on the terrain (W3DGroundCover)
	Bool m_modernGroundBlend; // GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend
	Bool m_modernTerrainRelief; // GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief: parallax occlusion + height-field sun self-shadow on the terrain materials
	Bool m_modernWeathering; // GeneralsX @feature dhaap 10/12/2026 ModernWeathering: edge wear, crease grime and rain streaks on buildings / props
	Bool m_modernMeshAO; // GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: per-vertex ambient occlusion of the original models, traced at load
	Real m_modernMeshAOStrength; // GeneralsX @feature dhaap 27/12/2026 ModernMeshAO (0..1)
	Bool m_modernTerrainMesh; // GeneralsX @feature dhaap 10/12/2026 ModernTerrainMesh: 2x2 refined terrain render mesh (smooth silhouettes)
	Bool m_modernTerrainTransitions; // GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions: gritty noise-broken transitions between terrain tiles
	Bool m_modernTerrainBorders; // GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: natural ground-type borders: per-map cell map + world-space warp of the blend mask
	Bool m_modernCoverGrounding; // GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding: ground cover sits in the ground: contact shade under scatter, base tinted to the ground
	Bool m_modernPropVariation; // GeneralsX @feature dhaap 10/12/2026 ModernPropVariation: per-instance yaw / scale / tint of palms, shrubs and rocks
	Bool m_modernShadowSoftness; // GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness: PCSS contact-hardening sun shadows (needs ModernSunShadows + ModernTAA)
	Bool m_modernMotion; // GeneralsX @feature dhaap 11/12/2026 ModernMotion: render transforms interpolated between 30 Hz logic frames (smooth motion above 30 fps)
	Int m_modernWeather; // GeneralsX @feature dhaap 10/12/2026 ModernWeather: 0 off, 1 auto (map / random per match), 2 rain, 3 sandstorm, 4 snow (W3DWeather)
	Bool m_modernPBRMaps; // GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps: roughness / metal / AO sidecars (<name>_rma.dds) feed the MeshLit material estimate
	Bool m_modernSky; // GeneralsX @feature dhaap 08/12/2026 ModernSky: gradient atmosphere sky + procedural cloud layer (W3DModernSky, SkyCommon.hlsli)
	Bool m_modernLensFinish; // GeneralsX @feature dhaap 08/12/2026 ModernLensFinish: end-of-chain vignette + subtle edge chromatic aberration (W3DPostProcess, LensFinishPS)
	Bool m_modernTiltShift; // GeneralsX @feature dhaap 08/12/2026 ModernTiltShift: optional tilt-shift DoF from the depth prepass in the lens finish pass (LensFinishTiltPS)
	Bool m_modernTimeOfDay; // GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: time of day drives exposure, sky, fog, cloud shadows; night lights (W3DTimeOfDay)
	Bool m_modernTerrainMaterials; // GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: PBR material sets on the SM3 terrain
	Bool m_modernDunes; // GeneralsX @feature dhaap 08/12/2026 ModernDunes: procedural dune shading on sand (SM3 terrain material path)
	Bool m_modernHeatHaze; // GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: heat shimmer / explosion refraction post pass (W3DHeatHaze, HeatHazeMaskPS / HeatHazePS)
	Bool m_modernBattleDamage; // GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: damage-state char / soot / embers on the MeshLit material (W3DModelDraw -> RenderObjClass battle damage, c56)
	Bool m_modernShroud; // GeneralsX @feature dhaap 08/12/2026 ModernShroud: modern fog of war (ShroudModernPS in the shroud pass, paused-aware reveal fade in W3DShroud)
	Bool m_modernReadability; // GeneralsX @feature dhaap 08/12/2026 ModernReadability: contrast-adaptive sharpening + unit contour (W3DPostProcess::applyReadability, ReadabilityPS)
	Bool m_modernWater2; // GeneralsX @feature dhaap 09/12/2026 ModernWater2: refraction, caustics, shore foam bands, wakes (WaterSM3PS Water2.hlsli, W3DWater wake points)
	Bool m_modernTAA; // GeneralsX @feature dhaap 07/12/2026 ModernTAA: jittered projection + history reprojection of the opaque scene at the AO split
	Bool m_modernTonemap; // GeneralsX @feature dhaap 30/11/2026 filmic highlight shoulder in the SM3 lighting shaders (Tonemap.hlsli)
	Bool m_modernAtmosphere; // GeneralsX @feature dhaap 30/11/2026 aerial-perspective haze from the camera depth prepass (W3DPostProcess)
	Bool m_modernWaterDepth; // GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth: water thickness from the camera depth prepass (absorption, shore alpha/foam)
	Bool m_modernFoliageAA; // GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: alpha-to-coverage foliage + close-zoom terrain filtering
	Bool m_modernSoftParticles; // GeneralsX @feature dhaap 30/11/2026 particles fade against the camera depth prepass (SoftParticlesClass)
	Bool m_modernMeshSmoothing; // GeneralsX @feature dhaap 30/11/2026 ModernMeshSmoothing: PN-triangle refinement of smooth mesh edges at load
	Int m_modernMeshSmoothingLevel; // GeneralsX @feature dhaap 30/11/2026 ModernMeshSmoothing refinement passes (1..2)
	// GeneralsX @feature Mr. Meeseeks 16/10/2026 Tactical ground indicator for airborne units (C&C3 style ground ring)
	Bool m_airUnitGroundIndicator;

	Bool isUseShadowVolumesForSkins() const { return m_advancedShadows && m_useShadowVolumesForSkins; }
	Bool isShadowsForProjectiles() const { return m_advancedShadows && m_shadowsForProjectiles; }
	Bool isShadowsForProps() const { return m_advancedShadows && m_shadowsForProps; }
	Bool isExtendedShadowFrustumCulling() const { return m_advancedShadows && m_extendedShadowFrustumCulling; }
	Bool isNaturalSunElevation() const { return m_advancedShadows && m_naturalSunElevation; }
	Bool isBridgeShadows() const { return m_advancedShadows && m_bridgeShadows; }
	// GeneralsX @feature fbraz3 08/10/2026 Water reflection toggle via INI/Options
	Bool isWaterReflections() const { return m_waterReflections; }
	Bool isExplosionDynamicLights() const { return m_advancedLighting && m_explosionDynamicLights; }
	Bool isVehicleHeadlights() const { return m_advancedLighting && m_vehicleHeadlights; }
	// GeneralsX @feature dhaap 30/11/2026 ModernAO also runs inside the post-process scene target
	Bool isEnablePostProcessing() const { return m_enablePostProcessing && (m_postProcessBloom || m_postProcessHDR || m_postProcessFXAA || m_postProcessColorGrade || (m_modernRenderer && (m_modernAO || m_modernAtmosphere || m_modernSoftParticles || (m_modernWater && m_modernWaterDepth) || m_modernContactShadows || m_modernSSGI))); } // GeneralsX @feature dhaap 30/11/2026 + ModernAtmosphere
	Bool isPostProcessBloom() const { return m_enablePostProcessing && m_postProcessBloom; }
	Bool isPostProcessHDR() const { return m_enablePostProcessing && m_postProcessHDR; }
	Bool isPostProcessFXAA() const { return m_enablePostProcessing && m_postProcessFXAA; }
	Bool isPostProcessColorGrade() const { return m_enablePostProcessing && m_postProcessColorGrade; }
	// GeneralsX @feature dhaap 27/11/2026 SM3 feature accessors (gated by the ModernRenderer master switch)
	Bool isModernRenderer() const { return m_modernRenderer; }
	// GeneralsX @feature dhaap 08/12/2026 GXDevControl: the INI field table (key -> offset) for GX_DEV runtime option toggles
	static const FieldParse* getFieldParseTable() { return s_GlobalDataFieldParseTable; }
	Bool isModernPerPixelLighting() const { return m_modernRenderer && m_modernPerPixelLighting; }
	Bool isModernTerrainShader() const { return m_modernRenderer && m_modernTerrainShader; }
	Bool isModernTerrainSlopes() const { return isModernTerrainShader() && m_modernTerrainSlopes; } // GeneralsX @feature dhaap 30/11/2026
	Bool isModernTerrainVariation() const { return isModernTerrainShader() && m_modernTerrainVariation; } // GeneralsX @feature dhaap 30/11/2026
	Bool isModernFacadeLighting() const { return isModernMaterials() && m_modernFacadeLighting; } // GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting
	Bool isModernTeamColor() const { return isModernMaterials() && m_modernTeamColor; } // GeneralsX @feature dhaap 30/11/2026 ModernTeamColor
	Bool isModernExplosionPunch() const { return m_modernExplosionLights && m_modernExplosionPunch; } // GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch
	Bool isModernUnitContact() const { return m_modernRenderer && m_modernUnitContact; } // GeneralsX @feature dhaap 30/11/2026 ModernUnitContact
	Bool isModernContactShadows() const { return m_modernRenderer && m_modernContactShadows; } // GeneralsX @feature dhaap 30/11/2026 ModernContactShadows (SM3 + depth prepass)
	Bool isModernSSGI() const { return m_modernRenderer && m_modernSSGI; } // GeneralsX @feature dhaap 30/11/2026 ModernSSGI (SM3 + depth prepass)
	Bool isModernSSR() const { return m_modernRenderer && m_modernWater && m_modernWaterDepth && m_modernSSR; } // GeneralsX @feature dhaap 30/11/2026 ModernSSR (water; needs ModernWater + ModernWaterDepth)
	Bool isModernWater2() const { return isModernSSR() && m_modernWater2; } // GeneralsX @feature dhaap 09/12/2026 ModernWater2 (needs ModernSSR: opaque scene copy for the refraction)
	Bool isModernWaterSurface() const { return m_modernRenderer && m_modernWater && m_modernWaterSurface; } // GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface (needs ModernWater; foam also ModernWaterDepth)
	Bool isModernBloom() const { return m_modernRenderer && m_modernBloom && isPostProcessColorGrade(); } // GeneralsX @feature dhaap 30/11/2026 ModernBloom (composited in the SM3 grade)
	Bool isModernHDR() const { return m_modernRenderer && m_modernHDR && isPostProcessColorGrade(); } // GeneralsX @feature dhaap 07/12/2026 ModernHDR (tonemapped in the SM3 grade)
	Bool isModernGBuffer() const { return m_modernRenderer && m_modernGBuffer; } // GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (needs the D3D9 bridge, used only with the camera depth prepass)
	Bool isModernReflections() const { return isModernMaterials() && m_modernReflections; } // GeneralsX @feature dhaap 07/12/2026 ModernReflections (MeshLitMat programs only)
	Bool isModernSpecularAA() const { return m_modernRenderer && m_modernSpecularAA; } // GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA
	Bool isModernLitParticles() const { return isModernSoftParticles() && m_modernLitParticles; } // GeneralsX @feature dhaap 07/12/2026 ModernLitParticles (needs ModernSoftParticles)
	Bool isModernUIAfterPost() const { return m_modernUIAfterPost; } // GeneralsX @feature dhaap 08/12/2026 ModernUIAfterPost
	Bool isModernUnitReveal() const { return isModernSoftParticles() && m_modernUnitReveal; } // GeneralsX @feature dhaap 08/12/2026 ModernUnitReveal (needs ModernSoftParticles; ModernGBuffer at run time)
	Bool isModernWind() const { return m_modernRenderer && m_modernWind; } // GeneralsX @feature dhaap 08/12/2026 ModernWind
	Bool isModernFireLights() const { return m_modernRenderer && m_modernFireLights; } // GeneralsX @feature dhaap 08/12/2026 ModernFireLights
	Bool isModernHeightFog() const { return m_modernRenderer && m_modernHeightFog; } // GeneralsX @feature dhaap 08/12/2026 ModernHeightFog
	Bool isModernSunShafts() const { return m_modernRenderer && m_modernSunShafts; } // GeneralsX @feature dhaap 08/12/2026 ModernSunShafts
	Bool isModernCloudShadows() const { return m_modernRenderer && m_modernCloudShadows; } // GeneralsX @feature dhaap 08/12/2026 ModernCloudShadows
	Bool isModernDustTrails() const { return m_modernRenderer && m_modernDustTrails; } // GeneralsX @feature dhaap 08/12/2026 ModernDustTrails
	Bool isModernJetVapor() const { return m_modernRenderer && m_modernJetVapor; } // GeneralsX @feature dhaap 10/12/2026 ModernJetVapor
	Bool isModernProjectiles() const { return m_modernRenderer && m_modernProjectiles; } // GeneralsX  dhaap 17/12/2026 ModernProjectiles
	Bool isModernSmoke() const { return m_modernRenderer && m_modernSmoke; } // GeneralsX  dhaap 24/12/2026 ModernSmoke
	Bool isModernSmokeLighting() const { return m_modernRenderer && m_modernSmokeLighting; } // GeneralsX @feature dhaap 28/12/2026 ModernSmokeLighting: smoke and dust flipbooks lit from the sun, sky and fire through baked light vectors
	Bool isModernFlames() const { return m_modernRenderer && m_modernFlames; } // GeneralsX @feature dhaap 28/12/2026 ModernFlames: stock flame sprites (flame throwers, building and wreck fires) drawn as burning gas from the fire flipbook
	Bool isModernFireballLights() const { return m_modernRenderer && m_modernFireballLights; } // GeneralsX @feature dhaap 28/12/2026 ModernFireballLights: the burning gas of an explosion and the flames of a flame thrower light the ground and what stands around them, flickering and dying with the fire
	Bool isModernParticleVariation() const { return m_modernRenderer && m_modernParticleVariation; } // GeneralsX @feature dhaap 28/12/2026 ModernParticleVariation: every smoke, dust and fire emitter gets its own size, lifetime, tint and turn, so repeated effects are not clones
	Bool isModernFireballs() const { return m_modernRenderer && m_modernFireballs; } // GeneralsX @feature dhaap 24/12/2026 ModernFireballs
	Bool isModernEffekseer() const { return m_modernRenderer && m_modernEffekseer; } // GeneralsX @feature dhaap 27/12/2026 ModernEffekseer (the D3D9 bridge is checked where it is used: W3DEffekseer::isAvailable)
	Bool isModernNuke() const { return m_modernRenderer && m_modernNuke; } // GeneralsX @feature dhaap 25/12/2026 ModernNuke: nuclear detonations with a rolling mushroom cloud (W3DNukeFX)
	Bool isModernParticleCannon() const { return m_modernRenderer && m_modernParticleCannon; } // GeneralsX @feature dhaap 28/12/2026 ModernParticleCannon: orbital beam, molten furrow and light of the particle cannon (W3DParticleCannonFX)
	Bool isModernCookOff() const { return m_modernRenderer && m_modernCookOff; } // GeneralsX @feature dhaap 27/12/2026 ModernCookOff
	Bool isModernMotionBlur() const { return m_modernRenderer && m_modernMotionBlur; } // GeneralsX @feature dhaap 27/12/2026 ModernMotionBlur
	Bool isModernHUD() const { return m_modernRenderer && m_modernHUD; } // GeneralsX @feature dhaap 26/12/2026 ModernHUD: sharp HUD images made from the installed art (W3DHudArt)
	Bool isModernMissileLaunch() const { return m_modernRenderer && m_modernMissileLaunch; } // GeneralsX @feature dhaap 24/12/2026 ModernMissileLaunch
	Bool isModernCraters() const { return m_modernRenderer && m_modernCraters; } // GeneralsX @feature dhaap 11/12/2026 ModernCraters
	Bool m_modernDustRing; // GeneralsX @feature dhaap 12/12/2026 ModernDustRing: low expanding terrain-coloured dust ring under big blasts
	Bool isModernDustRing() const { return m_modernRenderer && m_modernDustRing; } // GeneralsX @feature dhaap 12/12/2026 ModernDustRing
	Bool isModernLightCones() const { return m_modernRenderer && m_modernLightCones; } // GeneralsX @feature dhaap 11/12/2026 ModernLightCones
	Bool isModernDestruction() const { return m_modernRenderer && m_modernDestruction; } // GeneralsX @feature dhaap 11/12/2026 ModernDestruction
	Bool isModernBuildingDamage() const { return m_modernRenderer && m_modernBuildingDamage; } // GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage
	Bool isModernWallBreach() const { return m_modernRenderer && m_modernWallBreach; } // GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: holes cut through walls (needs ModernBuildingDamage)
	Bool isModernVoxelDestruction() const { return m_modernRenderer && m_modernBuildingDamage && m_modernVoxelDestruction; } // GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: buildings break apart where they are hit (voxel grid; needs ModernBuildingDamage)
	Bool isModernVehicleDust() const { return m_modernRenderer && m_modernVehicleDust; } // GeneralsX @feature dhaap 11/12/2026 ModernVehicleDust
	Bool isModernBlastWaves() const { return m_modernRenderer && m_modernBlastWaves; } // GeneralsX @feature dhaap 11/12/2026 ModernBlastWaves
	Bool isModernCloudGaps() const { return m_modernRenderer && m_modernCloudGaps; } // GeneralsX @feature dhaap 11/12/2026 ModernCloudGaps
	Bool isModernGroundCover() const { return m_modernRenderer && m_modernGroundCover; } // GeneralsX @feature dhaap 10/12/2026 ModernGroundCover
	Bool isModernGroundBlend() const { return m_modernRenderer && m_modernGroundBlend; } // GeneralsX @feature dhaap 10/12/2026 ModernGroundBlend
	Bool isModernTerrainRelief() const { return m_modernRenderer && m_modernTerrainRelief; } // GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief
	Bool isModernWeathering() const { return m_modernRenderer && m_modernWeathering; } // GeneralsX @feature dhaap 10/12/2026 ModernWeathering
	Bool isModernMeshAO() const { return isModernPerPixelLighting() && m_modernMeshAO; } // GeneralsX @feature dhaap 27/12/2026 ModernMeshAO
	Bool isModernTerrainMesh() const { return m_modernRenderer && m_modernTerrainMesh; } // GeneralsX @feature dhaap 10/12/2026 ModernTerrainMesh
	Bool isModernTerrainTransitions() const { return m_modernRenderer && m_modernTerrainTransitions; } // GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions
	Bool isModernTerrainBorders() const { return m_modernRenderer && m_modernTerrainBorders; } // GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders
	Bool isModernCoverGrounding() const { return m_modernRenderer && m_modernCoverGrounding; } // GeneralsX @feature dhaap 28/12/2026 ModernCoverGrounding
	Bool isModernPropVariation() const { return m_modernRenderer && m_modernPropVariation; } // GeneralsX @feature dhaap 10/12/2026 ModernPropVariation
	Bool isModernShadowSoftness() const { return m_modernRenderer && m_modernShadowSoftness; } // GeneralsX @feature dhaap 11/12/2026 ModernShadowSoftness
	Bool isModernMotion() const { return m_modernRenderer && m_modernMotion; } // GeneralsX @feature dhaap 11/12/2026 ModernMotion
	Bool isModernWeather() const { return m_modernRenderer && m_modernWeather != 0; } // GeneralsX @feature dhaap 10/12/2026 ModernWeather
	Int getModernWeatherMode() const { return m_modernRenderer ? m_modernWeather : 0; } // GeneralsX @feature dhaap 10/12/2026 ModernWeather
	Bool isModernPBRMaps() const { return isModernMaterials() && m_modernPBRMaps; } // GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps (MeshLitMat programs only)
	Bool isModernSky() const { return m_modernRenderer && m_modernSky; } // GeneralsX @feature dhaap 08/12/2026 ModernSky
	Bool isModernLensFinish() const { return m_modernRenderer && m_modernLensFinish; } // GeneralsX @feature dhaap 08/12/2026 ModernLensFinish
	Bool isModernTiltShift() const { return isModernLensFinish() && m_modernTiltShift; } // GeneralsX @feature dhaap 08/12/2026 ModernTiltShift (part of the lens finish pass)
	Bool isModernTimeOfDay() const { return m_modernRenderer && m_modernTimeOfDay; } // GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
	Bool isModernTerrainMaterials() const { return m_modernRenderer && m_modernTerrainMaterials; } // GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials
	Bool isModernDunes() const { return isModernTerrainMaterials() && m_modernDunes; } // GeneralsX @feature dhaap 08/12/2026 ModernDunes (needs ModernTerrainMaterials)
	Bool isModernHeatHaze() const { return m_modernRenderer && m_modernHeatHaze; } // GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze
	Bool isModernBattleDamage() const { return m_modernRenderer && m_modernBattleDamage; } // GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage
	Bool isModernShroud() const { return m_modernRenderer && m_modernShroud; } // GeneralsX @feature dhaap 08/12/2026 ModernShroud
	Bool isModernReadability() const { return m_modernRenderer && m_modernReadability; } // GeneralsX @feature dhaap 08/12/2026 ModernReadability
	Bool isModernTAA() const { return m_modernRenderer && m_postProcessColorGrade && m_modernTAA; } // GeneralsX @feature dhaap 07/12/2026 ModernTAA (needs the post-process scene target)
	Bool isModernSunShadows() const { return m_modernRenderer && m_modernSunShadows; }
	// GeneralsX @feature dhaap 29/11/2026 Phase 5 model detail: only meaningful on top of the MeshLit path
	Bool isModernNormalMaps() const { return isModernPerPixelLighting() && m_modernNormalMaps; }
	Bool isModernMaterials() const { return isModernPerPixelLighting() && m_modernMaterials; } // GeneralsX @feature dhaap 30/11/2026 
	Bool isModernAO() const { return m_modernRenderer && m_modernAO; } // GeneralsX @feature dhaap 30/11/2026 ModernAO (needs SM3 post-processing)
	Bool isModernTonemap() const { return m_modernRenderer && m_modernTonemap; } // GeneralsX @feature dhaap 30/11/2026 ModernTonemap
	Bool isModernAtmosphere() const { return m_modernRenderer && m_modernAtmosphere; } // GeneralsX @feature dhaap 30/11/2026 ModernAtmosphere (needs SM3 post-processing)
	Bool isModernSoftParticles() const { return m_modernRenderer && m_modernSoftParticles; } // GeneralsX @feature dhaap 30/11/2026 ModernSoftParticles (needs SM3 + depth prepass)
	Bool isModernWaterDepth() const { return m_modernRenderer && m_modernWater && m_modernWaterDepth; } // GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth (needs ModernWater, SM3 + depth prepass)
	Bool isModernFoliageAA() const { return m_modernRenderer && m_modernFoliageAA; } // GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA
	Bool isModernMeshSmoothing() const { return m_modernRenderer && m_modernMeshSmoothing; } // GeneralsX @feature dhaap 30/11/2026 ModernMeshSmoothing (CPU, load time)
	Bool isSceneDepthNeeded() const { return isModernAO() || isModernAtmosphere() || isModernSoftParticles() || isModernWaterDepth() || isModernContactShadows() || isModernSSGI() || isModernTAA() || isModernHeightFog() || isModernSunShafts() || isModernWeather() || isModernParticleCannon(); } // GeneralsX @feature dhaap 30/11/2026 camera depth prepass users (+ ModernTAA 07/12/2026)
	Bool isAirUnitGroundIndicator() const { return m_airUnitGroundIndicator; }
	Bool m_useShadowDecals;
	Int  m_textureReductionFactor;	//how much to cut texture resolution: 2 is half, 3 is quarter, etc.
	Bool m_enableBehindBuildingMarkers;
	Real m_waterPositionX;
	Real m_waterPositionY;
	Real m_waterPositionZ;
	Real m_waterExtentX;
	Real m_waterExtentY;
	Int	m_waterType;
	Bool m_showSoftWaterEdge;
	Bool m_usingWaterTrackEditor;
	Bool m_isWorldBuilder;

	Int m_featherWater;

	// these are for WATER_TYPE_3 vertex animated water
	enum { MAX_WATER_GRID_SETTINGS = 4 };
	AsciiString m_vertexWaterAvailableMaps[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterHeightClampLow[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterHeightClampHi[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterAngle[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterXPosition[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterYPosition[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterZPosition[ MAX_WATER_GRID_SETTINGS ];
	Int m_vertexWaterXGridCells[ MAX_WATER_GRID_SETTINGS ];
	Int m_vertexWaterYGridCells[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterGridSize[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterAttenuationA[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterAttenuationB[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterAttenuationC[ MAX_WATER_GRID_SETTINGS ];
	Real m_vertexWaterAttenuationRange[ MAX_WATER_GRID_SETTINGS ];

	Real m_downwindAngle;
	Real m_skyBoxPositionZ;
	Real m_drawSkyBox;
	Real m_skyBoxScale;
	Real m_viewportHeightScale; // The height scale of the tactical view ranging 0..1. Used to hide the world behind the Control Bar.
	Real m_cameraPitch;
	Real m_cameraYaw;
#if PRESERVE_RETAIL_SCRIPTED_CAMERA
	Real m_cameraHeight;
#endif
	Real m_maxCameraHeight;
	Real m_minCameraHeight;

	Real m_terrainDrawDistanceScale;

	Real m_terrainHeightAtEdgeOfMap;
	Real m_unitDamagedThresh;
	Real m_unitReallyDamagedThresh;
	Real m_groundStiffness;
	Real m_structureStiffness;
	Real m_gravity;	// acceleration due to gravity, in dist/frame^2
	Real m_stealthFriendlyOpacity;
	UnsignedInt m_defaultOcclusionDelay;	///<time to delay building occlusion after object is created.

	Bool m_preloadAssets;
	Bool m_preloadEverything;			///< Preload everything, everywhere (for debugging only)
	Bool m_preloadReport;					///< dump a log of all W3D assets that are being preloaded.

	Real m_partitionCellSize;

	Coord3D m_ammoPipWorldOffset;
	Coord3D m_containerPipWorldOffset;
	Coord2D m_ammoPipScreenOffset;
	Coord2D m_containerPipScreenOffset;
	Real m_ammoPipScaleFactor;
	Real m_containerPipScaleFactor;

	UnsignedInt m_historicDamageLimit;

	//Settings for terrain tracks left by vehicles with treads or wheels
	Int m_maxTerrainTracks; ///<maximum number of objects allowed to generate tracks.
	Int m_maxTankTrackEdges;	///<maximum length of tank track
	Int m_maxTankTrackOpaqueEdges;	///<maximum length of tank track before it starts fading.
	Int m_maxTankTrackFadeDelay;	///<maximum amount of time a tank track segment remains visible.

	AsciiString m_levelGainAnimationName; ///< The animation to play when a level is gained.
	Real m_levelGainAnimationDisplayTimeInSeconds;		///< time to play animation for
	Real m_levelGainAnimationZRisePerSecond;					///< rise animation up while playing

	AsciiString m_getHealedAnimationName; ///< The animation to play when emergency repair does its thing.
	Real m_getHealedAnimationDisplayTimeInSeconds;		///< time to play animation for
	Real m_getHealedAnimationZRisePerSecond;					///< rise animation up while playing

	TimeOfDay	m_timeOfDay;
	Weather m_weather;
	Bool m_makeTrackMarks;
	Bool m_hideGarrisonFlags;
	Bool m_forceModelsToFollowTimeOfDay;
	Bool m_forceModelsToFollowWeather;

	TerrainLighting	m_terrainLighting[TIME_OF_DAY_COUNT][MAX_GLOBAL_LIGHTS];
	TerrainLighting	m_terrainObjectsLighting[TIME_OF_DAY_COUNT][MAX_GLOBAL_LIGHTS];

	//Settings for each global light
	RGBColor m_terrainAmbient[MAX_GLOBAL_LIGHTS];
	RGBColor m_terrainDiffuse[MAX_GLOBAL_LIGHTS];
	Coord3D m_terrainLightPos[MAX_GLOBAL_LIGHTS];

	Real m_infantryLightScale[TIME_OF_DAY_COUNT];
	Real m_scriptOverrideInfantryLightScale;

	Real m_soloPlayerHealthBonusForDifficulty[PLAYERTYPE_COUNT][DIFFICULTY_COUNT];

	Int m_maxVisibleTranslucentObjects;
	Int m_maxVisibleOccluderObjects;
	Int m_maxVisibleOccludeeObjects;
	Int m_maxVisibleNonOccluderOrOccludeeObjects;
	Real m_occludedLuminanceScale;

	Int m_numGlobalLights;	//number of active global lights
	Int m_maxRoadSegments;
	Int m_maxRoadVertex;
	Int m_maxRoadIndex;
	Int m_maxRoadTypes;

	Bool m_audioOn;
	Bool m_musicOn;
	Bool m_soundsOn;
	Bool m_sounds3DOn;
	Bool m_speechOn;
	Bool m_videoOn;
	Bool m_disableCameraMovement;

	Bool m_useFX;									///< If false, don't render effects
	Bool m_showClientPhysics;
	Bool m_showTerrainNormals;

	UnsignedInt m_noDraw;					///< Used to disable drawing, to profile game logic code.
	AIDebugOptions m_debugAI;			///< Used to display AI debug information
	Bool m_debugSupplyCenterPlacement; ///< Dumps to log everywhere it thinks about placing a supply center
	Bool m_debugAIObstacles;			///< Used to display AI obstacle debug information
	Bool m_showObjectHealth;			///< debug display object health
	Bool m_scriptDebug;						///< Should we attempt to load the script debugger window (.DLL)
	Bool m_particleEdit;					///< Should we attempt to load the particle editor (.DLL)
	Bool m_displayDebug;					///< Used to display display debug info
	Bool m_winCursors;						///< Should we force use of windows cursors?
	Bool m_constantDebugUpdate;		///< should we update the debug stats constantly, vs every 2 seconds?
	Bool m_showTeamDot;						///< Shows the little colored team dot representing which team you are controlling.

#ifdef DUMP_PERF_STATS
	Bool m_dumpPerformanceStatistics;
  Bool  m_dumpStatsAtInterval;///< should I automatically dump stats every N frames
  Int   m_statsInterval;       ///< if so, how many is N?
#endif

	Bool m_forceBenchmark;	///<forces running of CPU detection benchmark, even on known cpu's.

	Int m_fixedSeed;							///< fixed random seed for game logic (less than 0 to disable)

	Real m_particleScale;					///< Global size modifier for particle effects.

	AsciiString m_autoFireParticleSmallPrefix;
	AsciiString m_autoFireParticleSmallSystem;
	Int m_autoFireParticleSmallMax;
	AsciiString m_autoFireParticleMediumPrefix;
	AsciiString m_autoFireParticleMediumSystem;
	Int m_autoFireParticleMediumMax;
	AsciiString m_autoFireParticleLargePrefix;
	AsciiString m_autoFireParticleLargeSystem;
	Int m_autoFireParticleLargeMax;
	AsciiString m_autoSmokeParticleSmallPrefix;
	AsciiString m_autoSmokeParticleSmallSystem;
	Int m_autoSmokeParticleSmallMax;
	AsciiString m_autoSmokeParticleMediumPrefix;
	AsciiString m_autoSmokeParticleMediumSystem;
	Int m_autoSmokeParticleMediumMax;
	AsciiString m_autoSmokeParticleLargePrefix;
	AsciiString m_autoSmokeParticleLargeSystem;
	Int m_autoSmokeParticleLargeMax;
	AsciiString m_autoAflameParticlePrefix;
	AsciiString m_autoAflameParticleSystem;
	Int m_autoAflameParticleMax;

	// Latency insertion, packet loss for network debugging
	Int m_netMinPlayers;					///< Min players needed to start a net game

	UnsignedInt m_defaultIP;			///< preferred IP address for LAN
	UnsignedInt m_firewallBehavior;	///< Last detected firewall behavior
	UnsignedInt m_firewallPortOverride;	///< User-specified port to be used
	Short m_firewallPortAllocationDelta; ///< the port allocation delta last detected.

	Int m_baseValuePerSupplyBox;
	Real m_BuildSpeed;
	Real m_MinDistFromEdgeOfMapForBuild;
	Real m_SupplyBuildBorder;
	Real m_allowedHeightVariationForBuilding;  ///< how "flat" is still flat enough to build on
	Real m_MinLowEnergyProductionSpeed;
	Real m_MaxLowEnergyProductionSpeed;
	Real m_LowEnergyPenaltyModifier;
	Real m_MultipleFactory;
	Real m_RefundPercent;

	Real m_commandCenterHealRange;		///< radius in which close by ally things are healed
	Real m_commandCenterHealAmount;   ///< health per logic frame close by things are healed
	Int m_maxLineBuildObjects;				///< line style builds can be no longer than this
	Int m_maxTunnelCapacity;					///< Max people in Player's tunnel network
	Real m_horizontalScrollSpeedFactor;	///< Factor applied to the game screen scrolling speed.
	Real m_verticalScrollSpeedFactor;		///< Separated because of our aspect ratio
	Real m_scrollAmountCutoff;				///< Scroll speed to not adjust camera height
	Real m_cameraAdjustSpeed;					///< Rate at which we adjust camera height
	Bool m_enforceMaxCameraHeight;		///< Enforce max camera height while scrolling?
	Bool m_buildMapCache;
	AsciiString m_initialFile;				///< If this is specified, load a specific map from the command-line
	AsciiString m_pendingFile;				///< If this is specified, use this map at the next game start
	AsciiString m_loadSaveGame;				///< If this is specified, load a save game file from the command-line
	AsciiString m_loadReplayGame;			///< If this is specified, play a replay file from the command-line

	std::vector<AsciiString> m_simulateReplays; ///< If not empty, simulate this list of replays and exit.
	Int m_simulateReplayJobs; ///< Maximum number of processes to use for simulation, or SIMULATE_REPLAYS_SEQUENTIAL for sequential simulation

	Int m_maxParticleCount;						///< maximum number of particles that can exist
	Int m_maxFieldParticleCount;			///< maximum number of field-type particles that can exist (roughly)
	WeaponBonusSet* m_weaponBonusSet;
	Real m_healthBonus[LEVEL_COUNT];			///< global bonuses to health for veterancy.
	Real m_defaultStructureRubbleHeight;	///< for rubbled structures, compress height to this if none specified

	AsciiString m_shellMapName;				///< Holds the shell map name
	Bool m_shellMapOn;								///< User can set the shell map not to load
	Bool m_playIntro;									///< Flag to say if we're to play the intro or not
	Bool m_playSizzle;								///< Flag to say whether we play the sizzle movie after the logo movie.

	Bool m_loadScreenRender;						///< flag to disallow rendering of almost everything during a loadscreen

	Real m_keyboardScrollFactor;			///< Factor applied to game scrolling speed via keyboard scrolling
	// GeneralsX @feature Gabriel Petry 30/09/2026 Add configurable mouse scrolling speed.
	Real m_mouseScrollFactor;				///< Factor applied to game scrolling speed via mouse scrolling
	Real m_keyboardDefaultScrollFactor;			///< Factor applied to game scrolling speed via keyboard scrolling
	Bool m_drawScrollAnchor;					///< Set that the scroll anchor should be enabled
	Bool m_moveScrollAnchor;					///< set that the scroll anchor should move

	Bool m_animateWindows;						///< Should we animate window transitions?

	Bool m_incrementalAGPBuf;

	UnsignedInt m_iniCRC;							///< CRC of important INI files
	UnsignedInt m_exeCRC;							///< CRC of the executable

	BodyDamageType m_movementPenaltyDamageState;	///< at this body damage state, we have movement penalties

	Int m_groupSelectMinSelectSize;		// min number of units to treat as group select for audio feedback
	Real m_groupSelectVolumeBase;			// base volume for group select sound
	Real m_groupSelectVolumeIncrement;// increment to volume for selecting more units
	Int m_maxUnitSelectSounds;				// max number of select sounds to play per selection

	Real m_selectionFlashSaturationFactor; /// how colorful should the selection flash be? 0-4
	Bool m_selectionFlashHouseColor ;  /// skip the house color and just use white.

	Real m_cameraAudibleRadius;				///< If the camera is being used as the position of audio, then how far can we hear?
	Real m_groupMoveClickToGatherFactor; /** if you take all the selected units and calculate the smallest possible rectangle
																			 that contains them all, and click within that, all the selected units will break
																			 formation and gather at the point the user clicked (if the value is 1.0). If it's 0.0,
																			 units will always keep their formation. If it's <1.0, then the user must click a
																			 smaller area within the rectangle to order the gather. */

	UnsignedInt m_antiAliasLevel;          ///< value of selected antialias level in the game options
	UnsignedInt m_textureFilteringMode;       ///< value related to TextureFilterClass::TextureFilterModeEnum
	UnsignedInt m_textureAnisotropyLevel;     ///< value related to TextureFilterClass::AnisotropicFilterMode

	Bool m_languageFilterPref;        ///< Bool if user wants to filter language
	Bool m_loadScreenDemo;						///< Bool if true, run the loadscreen demo movie
	Bool m_disableRender;							///< if true, no rendering!

	Bool m_saveCameraInReplay;
	Bool m_useCameraInReplay;

	// TheSuperHackers @feature xezon 09/09/2025 Enable the shroud and everything related for observing individual players in any game mode.
	// Enabling this does have a performance cost because the ghost object manager must keep track of all relevant objects for all players.
	Bool m_enablePlayerObserver;

	// TheSuperHackers @feature L3-M 05/09/2025 allow the network latency counter and render fps counter font size to be set, a size of zero disables them
	Int m_networkLatencyFontSize;
	Int m_renderFpsFontSize;
	// TheSuperHackers @feature Mauller 21/06/2025 allow the system time and game time font size to be set, a size of zero disables them
	Int m_systemTimeFontSize;
	Int m_gameTimeFontSize;
	// TheSuperHackers @feature L3-M 05/11/2025 allow the player info list font size to be set, a size of zero disables it
	Int m_playerInfoListFontSize;

	// TheSuperHackers @feature L3-M 21/08/2025 toggle the money per minute display, false shows only the original current money
	Bool m_showMoneyPerMinute;
	Bool m_allowMoneyPerMinuteForPlayer;

	// TheSuperHackers @feature bobtista 28/06/2026 user-configurable speed multiplier for game window transitions
	Real m_gameWindowTransitionSpeedMultiplier;

	Real m_shakeSubtleIntensity;			///< Intensity for shaking a camera with SHAKE_SUBTLE
	Real m_shakeNormalIntensity;			///< Intensity for shaking a camera with SHAKE_NORMAL
	Real m_shakeStrongIntensity;			///< Intensity for shaking a camera with SHAKE_STRONG
	Real m_shakeSevereIntensity;			///< Intensity for shaking a camera with SHAKE_SEVERE
	Real m_shakeCineExtremeIntensity; ///< Intensity for shaking a camera with SHAKE_CINE_EXTREME
	Real m_shakeCineInsaneIntensity;  ///< Intensity for shaking a camera with SHAKE_CINE_INSANE
	Real m_maxShakeIntensity;					///< The maximum shake intensity we can have
	Real m_maxShakeRange;							///< The maximum shake range we can have

	Real m_sellPercentage;						///< when objects are sold, you get this much of the cost it would take to build it back
	Real m_baseRegenHealthPercentPerSecond;	///< auto healing for bases
	UnsignedInt m_baseRegenDelay;			///< delay in frames we must be damage free before we can auto heal

#ifdef ALLOW_SURRENDER
	Real m_prisonBountyMultiplier;		///< the cost of the unit is multiplied by this and given to the player when prisoners are returned to the a prison with KINDOF_COLLECTS_PRISON_BOUNTY
	Color m_prisonBountyTextColor;		///< color of the text that displays the money acquired at the prison
#endif

	Color m_hotKeyTextColor;					///< standard color for all hotkeys.

  //THis is put on ice until later - M Lorenzen
  //	Int m_cheaterHasBeenSpiedIfMyLowestBitIsTrue; ///< says it all.. this lives near other "colors" cause it is masquerading as one

	AsciiString m_specialPowerViewObjectName;	///< Created when certain special powers are fired so players can watch.

	Real m_objectPlacementOpacity; ///< Sets the opacity of build preview objects.
	Bool m_objectPlacementShadows; ///< Enables or disables shadows of build preview objects.

	std::vector<AsciiString> m_standardPublicBones;

	Real m_standardMinefieldDensity;
	Real m_standardMinefieldDistance;


	Bool  m_showMetrics;								///< whether or not to show the metrics.
	Money m_defaultStartingCash;				///< The amount of cash a player starts with by default.

	Bool m_debugShowGraphicalFramerate;		///< Whether or not to show the graphical framerate bar.

	Int m_powerBarBase;										///< Logarithmic base for the power bar scale
	Real m_powerBarIntervals;							///< how many logarithmic intervals the width will be divided into
	Int m_powerBarYellowRange;						///< Red if consumption exceeds production, yellow if consumption this close but under, green if further under
	Real m_displayGamma;									///<display gamma that's adjusted with "brightness" control on options screen.

	UnsignedInt m_unlookPersistDuration;	///< How long after unlook until the sighting info executes the undo

	Bool m_shouldUpdateTGAToDDS;					///< Should we attempt to update old TGAs to DDS stuff on loadup?

	UnsignedInt m_doubleClickTimeMS;	///< What is the maximum amount of time that can separate two clicks in order
																		///< for us to generate a double click message?

	RGBColor m_shroudColor;						///< What color should the shroud be?  Remember, this is a lighting multiply, not an add
	UnsignedByte m_clearAlpha;				///< 255 means perfect visibility
	UnsignedByte m_fogAlpha;					///< 127 means fog is half as obscuring as shroud
	UnsignedByte m_shroudAlpha;				///< 0 makes this opaque, but they may get fancy

	// network timing values.
	UnsignedInt m_networkFPSHistoryLength;		      	///< The number of fps history entries
	UnsignedInt m_networkLatencyHistoryLength;      	///< The number of ping history entries.
	UnsignedInt m_networkCushionHistoryLength;      	///< The number of cushion values to keep.
	UnsignedInt m_networkRunAheadMetricsTime;	      	///< The number of miliseconds between run ahead metrics things
	UnsignedInt m_networkKeepAliveDelay;			      	///< The number of seconds between when the connections to each player send a keep-alive packet.
	UnsignedInt m_networkRunAheadSlack;				      	///< The amount of slack in the run ahead value. This is the percentage of the calculated run ahead that is added.
	UnsignedInt m_networkDisconnectTime;			      	///< The number of milliseconds between when the game gets stuck on a frame for a network stall and when the disconnect dialog comes up.
	UnsignedInt m_networkPlayerTimeoutTime;		      	///< The number of milliseconds between when a player's last keep alive command was received and when they are considered disconnected from the game.
	UnsignedInt	m_networkDisconnectScreenNotifyTime;  ///< The number of milliseconds between when the disconnect screen comes up and when the other players are notified that we are on the disconnect screen.

	Real				m_keyboardCameraRotateSpeed;    ///< How fast the camera rotates when rotated via keyboard controls.
  Int					m_playStats;									///< Int whether we want to log play stats or not, if <= 0 then we don't log

#if defined(RTS_DEBUG) || defined(_ALLOW_DEBUG_CHEATS_IN_RELEASE)
	Bool m_specialPowerUsesDelay ;
#endif
  Bool m_TiVOFastMode;            ///< When true, the client speeds up the framerate... set by HOTKEY!

#if defined(RTS_DEBUG) || ENABLE_CONFIGURABLE_SHROUD
	Bool m_shroudOn;
#endif

#if defined(RTS_DEBUG)
	Bool m_wireframe;
	Bool m_stateMachineDebug;
	Bool m_useCameraConstraints;
	Bool m_fogOfWarOn;
	Bool m_jabberOn;
	Bool m_munkeeOn;
	Bool m_allowUnselectableSelection;			///< Are we allowed to select things that are unselectable?
	Bool m_disableCameraFade;								///< if true, script commands affecting camera are disabled
	Bool m_disableScriptedInputDisabling;		///< if true, script commands can't disable input
	Bool m_disableMilitaryCaption;					///< if true, military briefings go fast
	Int m_benchmarkTimer;										///< how long to play the game in benchmark mode?
  Bool m_checkForLeaks;
	Bool m_vTune;
	Bool m_debugCamera;						///< Used to display Camera debug information
	Bool m_debugVisibility;						///< Should we actively debug the visibility
	Int m_debugVisibilityTileCount;		///< How many tiles we should show when debugging visibility
	Real m_debugVisibilityTileWidth;	///< How wide should these tiles be?
	Int m_debugVisibilityTileDuration;	///< How long should these tiles stay around, in frames?
	Bool m_debugThreatMap;						///< Should we actively debug the threat map
	UnsignedInt m_maxDebugThreat;			///< This value (and any values greater) will appear full RED.
	Int m_debugThreatMapTileDuration;	///< How long should these tiles stay around, in frames?
	Bool m_debugCashValueMap;					///< Should we actively debug the threat map
	UnsignedInt m_maxDebugValue;			///< This value (and any values greater) will appear full GREEN.
	Int m_debugCashValueMapTileDuration;	///< How long should these tiles stay around, in frames?
	RGBColor m_debugVisibilityTargettableColor;	///< What color should the targettable cells be?
	RGBColor m_debugVisibilityDeshroudColor;			///< What color should the deshrouding cells be?
	RGBColor m_debugVisibilityGapColor;					///< What color should the gap generator cells be?
	Bool m_debugProjectilePath;						///< Should we actively debug the bezier paths on projectiles
	Real m_debugProjectileTileWidth;			///< How wide should these tiles be?
	Int m_debugProjectileTileDuration;		///< How long should these tiles stay around, in frames?
	RGBColor m_debugProjectileTileColor;	///< What color should these tiles be?
	Bool m_showCollisionExtents;	///< Used to display collision extents
  Bool m_showAudioLocations;    ///< Used to display audio markers and ambient sound radii
	Bool m_saveStats;
	Bool m_saveAllStats;
	Bool m_useLocalMOTD;
	AsciiString m_baseStatsDir;
	AsciiString m_MOTDPath;
	Int m_latencyAverage;					///< Average latency to insert
	Int m_latencyAmplitude;				///< Amplitude of sinusoidal modulation of latency
	Int m_latencyPeriod;					///< Period of sinusoidal modulation of latency
	Int m_latencyNoise;						///< Max amplitude of jitter to throw in
	Int m_packetLoss;							///< Percent of packets to drop
	Bool m_extraLogging;					///< More expensive debug logging to catch crashes.
#endif

#ifdef DEBUG_CRASHING
	Bool m_debugIgnoreAsserts;						///< Ignore all asserts.
#endif

#ifdef DEBUG_STACKTRACE
	Bool m_debugIgnoreStackTrace;					///< No stacktraces for asserts.
#endif

	Bool				m_isBreakableMovie;							///< if we enter a breakable movie, set this flag
	Bool				m_breakTheMovie;								///< The user has hit escape!
	AsciiString m_modDir;
	AsciiString m_modBIG;
	// GeneralsX @feature felipebraz 13/11/2026 Runtime asset path overrides via command line (-assetPath / -generalsAssetPath)
	AsciiString m_assetPath;
	AsciiString m_generalsAssetPath;
	// GeneralsX @feature dogefly233/felipebraz 13/11/2026 Force loose files on disk to override mod archives (#397)
	Bool        m_looseFilesWin;

	//-allAdvice feature
	//Bool m_allAdvice;


	// the trailing '\' is included!
  const AsciiString &getPath_UserData() const { return m_userDataDir; }

private:

	static UnsignedInt generateExeCRC();

	static const FieldParse s_GlobalDataFieldParseTable[];

	// this is private, since we read the info from Windows and cache it for
	// future use. No one is allowed to change it, ever. (srj)
	AsciiString m_userDataDir;
	AsciiString BuildUserDataPathFromRegistry();

	static GlobalData *m_theOriginal;		///< the original global data instance (no overrides)
	GlobalData *m_next;									///< next instance (for overrides)
	virtual GlobalData *newOverride();		/** create a new override, copy data from previous
																			override, and return it */

#if defined(_MSC_VER) && _MSC_VER < 1300
	GlobalData(const GlobalData& that) { DEBUG_CRASH(("unimplemented")); }
	GlobalData& operator=(const GlobalData& that) { DEBUG_CRASH(("unimplemented")); return *this; }
#else
	GlobalData(const GlobalData& that) = delete;
	GlobalData& operator=(const GlobalData& that) = default;
#endif

};

// singleton
extern GlobalData* TheWritableGlobalData;

// use TheGlobalData for all read-only accesses
#if __cplusplus >= 201703L
inline const GlobalData* const& TheGlobalData = TheWritableGlobalData;
#else
#define TheGlobalData ((const GlobalData*)TheWritableGlobalData)
#endif
