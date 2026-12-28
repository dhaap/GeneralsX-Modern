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

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : ww3d                                                         *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/ww3d2/dx8renderer.cpp                        $*
 *                                                                                             *
 *              Original Author:: Greg Hjelstrom                                               *
 *                                                                                             *
 *                       Author : Kenny Mitchell                                               *
 *                                                                                             *
 *                     $Modtime:: 06/27/02 1:27p                                              $*
 *                                                                                             *
 *                    $Revision:: 111                                                         $*
 *                                                                                             *
 * 06/27/02 KM Changes to max texture stage caps																*
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

//#define ENABLE_CATEGORY_LOG
//#define ENABLE_STRIPING

#include "dx8renderer.h"
#include "firelight.h"	// GeneralsX @bugfix dhaap 26/12/2026 
#include "colourtune.h"
#include <stdio.h>
#include "dx8wrapper.h"
#include "Renderer.h"
#include "dx8polygonrenderer.h"
#include "dx8vertexbuffer.h"
#include "dx8indexbuffer.h"
#include "dx8fvf.h"
#include "dx8caps.h"
#include "dx8rendererdebugger.h"
#include "WWDebug/wwdebug.h"
#include "WWDebug/wwprofile.h"
#include "WWDebug/wwmemlog.h"
#include "rinfo.h"
#include "statistics.h"
#include "meshmdl.h"
#include "WWMath/vp.h"
#include "decalmsh.h"
#include "matpass.h"
#include "camera.h"
#include "stripoptimizer.h"
#include "meshgeometry.h"
// GeneralsX @feature dhaap 27/11/2026 SM3 per-pixel mesh lighting
#include "shaderprogram.h"
#include "sunshadowmap.h"
#include "gxframestats.h"	// GeneralsX @perf dhaap 29/11/2026 GX_FRAMESTATS section timing
#include "lightenvironment.h"
#include "vertmaterial.h"
#include "texture.h"
#include "ww3d.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include <bit>
#include <unordered_set>
#include <set>
// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps sidecar lookup
#include "assetmgr.h"
#include "WWLib/ffactory.h"
#include <cctype>
#include <cstdlib>	// GeneralsX @feature dhaap 30/11/2026 getenv (GX_MAT_DEBUG)
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

/*
** Global Instance of the DX8MeshRender
*/
DX8MeshRendererClass TheDX8MeshRenderer;
bool DX8TextureCategoryClass::m_gForceMultiply = false; // Forces opaque materials to use the multiply blend - pseudo transparent effect.  jba.
// ----------------------------------------------------------------------------

static DynamicVectorClass<Vector3>				_TempVertexBuffer;
static DynamicVectorClass<Vector3>				_TempNormalBuffer;

static MultiListClass<MeshModelClass>			_RegisteredMeshList;
static TextureCategoryList							texture_category_delete_list;
static FVFCategoryList								fvf_category_container_delete_list;

// ----------------------------------------------------------------------------
// GeneralsX @feature dhaap 27/11/2026 SM3 per-pixel lighting of WW3D meshes (graphics modernization Phase 2,
// task 2b). When LightEnvironmentClass::Is_Per_Pixel_Lighting() and DX8Wrapper::Supports_SM3(), the common case
// of a lit, opaque/alpha-test, single-texture mesh with normals is drawn with MeshLitVS/MeshLitPS instead of
// D3D fixed-function vertex lighting. The program consumes exactly the D3D state fixed function would use
// (DX8Wrapper lights from Set_Light_Environment, D3DRS_AMBIENT, the vertex material, fog render states), so
// the brightness range is unchanged. Everything unusual keeps the fixed-function path. With the toggle off
// none of this code runs.
// ----------------------------------------------------------------------------

namespace
{
	enum
	{
		MESHLIT_VS_WORLD_VIEW	= SM3_VS_FEATURE_BASE,		// c36-39
		MESHLIT_VS_PROJECTION	= SM3_VS_FEATURE_BASE + 4,	// c40-43
		MESHLIT_VS_FOG_MODE		= SM3_VS_FEATURE_BASE + 8,	// c44

		MESHLIT_PS_MATERIAL		= SM3_PS_FEATURE_BASE,		// c16-18 diffuse, ambient, emissive
		MESHLIT_PS_FLAGS			= SM3_PS_FEATURE_BASE + 3,	// c19
		MESHLIT_PS_EYE				= SM3_PS_FEATURE_BASE + 4,	// c20
		MESHLIT_PS_HEMI			= SM3_PS_FEATURE_BASE + 5,	// c21-22 sky, ground
		MESHLIT_PS_LIGHTS			= SM3_PS_FEATURE_BASE + 8,	// c24-39 4 lights x 4
		MESHLIT_PS_LIGHT_STRIDE	= 4,
		MESHLIT_MAX_LIGHTS		= 4,
		// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps (MeshLitNrmPS) constants, free in every MeshLit PS
		MESHLIT_PS_DETAIL			= SM3_PS_FEATURE_BASE + 7,	// c23    texel size, bump strength, sidecar bound
		MESHLIT_PS_SPEC_MASK		= SM3_PS_FEATURE_BASE + 24,	// c40    specular mask min/max, power min/max
		// GeneralsX @feature dhaap 30/11/2026 ModernMaterials (MeshLitMatPS) constants
		MESHLIT_PS_MAT_CLASS		= SM3_PS_FEATURE_BASE + 25,	// c41    metal scale, parallax depth, 1/base gradient height, base z
		MESHLIT_PS_MAT_ENV		= SM3_PS_FEATURE_BASE + 26,	// c42-43 sky / ground reflection colour, rim / metal reflection strength
		MESHLIT_PS_MAT_TUNE		= SM3_PS_FEATURE_BASE + 28,	// c44    wrap, sheen, specular strength, debug
		// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting (MeshLitMatCommon.hlsli) constants
		MESHLIT_PS_FACADE			= SM3_PS_FEATURE_BASE + 29,	// c45    base darkening (0 = off), 1/gradient height, 1/bounce height, edge lift
		MESHLIT_PS_FACADE_BOUNCE	= SM3_PS_FEATURE_BASE + 30,	// c46    rgb = ground bounce light, w = top lift
		MESHLIT_PS_FACADE_CONTACT	= SM3_PS_FEATURE_BASE + 31,	// c47    contact darkening, 1/contact height
		// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor (MeshLitMatCommon.hlsli) constants
		MESHLIT_PS_TEAM			= SM3_PS_FEATURE_BASE + 32,	// c48    value modulation (0 = off), desaturation, value reduction, clearcoat specular
		MESHLIT_PS_TEAM2			= SM3_PS_FEATURE_BASE + 33,	// c49    edge wear, clearcoat env rim, clearcoat power
		// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact (MeshLitMatCommon.hlsli) constant
		MESHLIT_PS_UNIT			= SM3_PS_FEATURE_BASE + 34,	// c50    unit rim (0 = off), metal reflection boost, metal specular boost
		MESHLIT_SAMPLER_NORMAL	= 1,								// s1     _nrm sidecar
		// GeneralsX @feature dhaap 07/12/2026 ModernReflections (MeshLitMatCommon.hlsli)
		MESHLIT_PS_ENV			= SM3_PS_FEATURE_BASE + 35,	// c51-52 environment cube on, max mip, cube share, metal boost / glass, G-buffer SSR weight, diffuse energy
		MESHLIT_SAMPLER_ENV		= 4,								// s4     environment cube
		// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (MeshLitMatCommon.hlsli)
		MESHLIT_PS_SPEC_AA		= SM3_PS_FEATURE_BASE + 37,	// c53    normal variance scale (0 = off), variance clamp, env share
		// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps (MeshLitMatCommon.hlsli)
		MESHLIT_PS_PBR			= SM3_PS_FEATURE_BASE + 38,	// c54    sidecar weight (0 = off), roughness / metal / AO strength
		MESHLIT_SAMPLER_RMA		= 2,								// s2     _rma sidecar (R roughness, G metal, B AO)
		// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay (MeshLitMatCommon.hlsli)
		MESHLIT_PS_NIGHT_WIN		= SM3_PS_FEATURE_BASE + 39,	// c55    night window emissive strength (0 = off), mask low / high luminance, warmth
		// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage (MeshLitMatCommon.hlsli)
		MESHLIT_PS_BATTLE			= SM3_PS_FEATURE_BASE + 40,	// c56    char / soot amount, ember amount (both 0 = off), time (s), structure
		// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation (MeshLitMatCommon.hlsli)
		MESHLIT_PS_VARIATION		= SM3_PS_FEATURE_BASE + 41,	// c57    albedo multiplier rgb (1,1,1 = off)
		// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage (MeshLitMatCommon.hlsli)
		MESHLIT_PS_HOLES			= SM3_PS_FEATURE_BASE + 94,	// c110   x = hole count (0 = off); c111-c118 centre + radius, c119-c126 normal + scorch (above the shared c60-c107 blocks)
		MESHLIT_MAX_HOLES			= 8,
		MESHLIT_PS_CHIPS			= MESHLIT_PS_HOLES + 17,	// c127-c150 bullet chips, 6 sets of 4: x, y, z, 1 / radius^2; c110.z = chip count
		MESHLIT_MAX_CHIPS			= 24,
		MESHLIT_PS_HOLE_SETS		= MESHLIT_PS_CHIPS + 24,	// c151-c158 the holes in the same 4-wide layout (early reject)
		MESHLIT_PS_SHROUD			= MESHLIT_PS_HOLE_SETS + 9,	// c160-c164 fog of war (ShroudObject.hlsli); c160.x = 0: off
		MESHLIT_SAMPLER_SHROUD	= 5,
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction (MeshLitMatCommon.hlsli HOLE_CUT)
		MESHLIT_PS_VOXEL			= MESHLIT_PS_SHROUD + 6,	// c166-c168 world -> grid cell rows, c169 tiles x / y / slices / noise, c170 cells x / y, cell size, 1 = on
		MESHLIT_SAMPLER_VOXEL	= 6,								// s6     carve density atlas								// s5     shroud texture
	};
	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA tuning (Kaplanyan & Hoffman 2016: sigma^2 = 0.25 -> scale 2 sigma^2 = 0.5, kappa = 0.18)
	const float MESHLIT_SPEC_AA_SCALE	= 0.5f;
	const float MESHLIT_SPEC_AA_CLAMP	= 0.18f;
	const float MESHLIT_SPEC_AA_ENV		= 0.5f;
	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps look: share of the sidecar in the material estimate, and how strongly its roughness / metal / AO apply
	const float MESHLIT_PBR_WEIGHT		= 1.0f;
	const float MESHLIT_PBR_ROUGH		= 1.0f;
	const float MESHLIT_PBR_METAL		= 1.0f;
	const float MESHLIT_PBR_AO			= 1.0f;

	// Look tuning: subtle highlight; sky/ground ambient tint averaging ~1 so overall brightness is preserved.
	// GeneralsX @feature dhaap 27/11/2026 Stronger look after first in-game review ("barely visible")
	const float MESHLIT_SPECULAR_STRENGTH	= 0.35f;
	const float MESHLIT_SPECULAR_POWER		= 32.0f;
	const Vector4 MESHLIT_SKY_TINT		(1.18f, 1.18f, 1.26f, MESHLIT_SPECULAR_POWER);
	const Vector4 MESHLIT_GROUND_TINT	(0.80f, 0.76f, 0.70f, 0.0f);

	// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps look: procedural bump strength (tangent-space slope per unit of
	// albedo luminance difference) and the albedo-derived specular mask (scale of MESHLIT_SPECULAR_STRENGTH and
	// Blinn-Phong power for dark/saturated .. bright/desaturated texels).
	const float MESHLIT_BUMP_STRENGTH	= 4.0f;
	const Vector4 MESHLIT_SPEC_MASK		(1.0f, 1.8f, 24.0f, 64.0f);

	// GeneralsX @feature dhaap 30/11/2026 ModernMaterials look (MeshLitMatCommon.hlsli). Metal scale: greys on buildings and
	// props are mostly concrete/plaster, on vehicles mostly metal. Parallax depth in texels (static meshes only).
	const float MESHLIT_MAT_METAL_STATIC		= 0.45f;
	const float MESHLIT_MAT_METAL_DYNAMIC	= 1.0f;
	const float MESHLIT_MAT_PARALLAX_TEXELS	= 3.0f;
	const float MESHLIT_MAT_BASE_HEIGHT		= 30.0f;	// world units over which the ambient brightens above a static object's base
	const float MESHLIT_MAT_RIM				= 2.2f;		// dielectric Fresnel rim strength
	const float MESHLIT_MAT_METAL_REFLECT	= 1.25f;
	const float MESHLIT_MAT_WRAP				= 0.15f;
	const float MESHLIT_MAT_SHEEN			= 0.15f;
	const float MESHLIT_MAT_SPECULAR			= 1.0f;		// Fresnel-weighted, F0 = 0.04 for dielectrics

	// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting look (world units; houses ~30-60 tall). The light on a static
	// object goes from (1 - darkening) at its base to (1 + top lift) at the gradient height; vertical faces near the base
	// pick up sunlight bounced off the (warm, sandy) ground; smooth-shaded convex edges get a small lift.
	const float MESHLIT_FACADE_DARKEN		= 0.24f;
	const float MESHLIT_FACADE_TOP_LIFT		= 0.06f;
	const float MESHLIT_FACADE_HEIGHT		= 40.0f;
	const float MESHLIT_FACADE_CONTACT		= 0.22f;	// extra darkening right at the base
	const float MESHLIT_FACADE_CONTACT_HEIGHT	= 7.0f;
	const float MESHLIT_FACADE_BOUNCE_HEIGHT	= 20.0f;
	const Vector3 MESHLIT_FACADE_BOUNCE		(0.16f, 0.10f, 0.04f);	// x sun colour: sunlit ground albedo x bounce fraction
	const float MESHLIT_FACADE_EDGE			= 0.10f;

	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor look: painted house colour gets its texture's luminance detail back,
	// sits a little lower in saturation / value, and carries a thin clearcoat (tight white lobe + modest Fresnel rim).
	const float MESHLIT_TEAM_DETAIL			= 0.22f;	// +- value modulation from the albedo high-pass
	const float MESHLIT_TEAM_DARKEN			= 0.10f;
	const float MESHLIT_TEAM_COAT_SPEC		= 1.5f;
	const float MESHLIT_TEAM_COAT_POWER		= 256.0f;

	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch look (explosion point lights on the material program). The
	// legacy D3D attenuation 1/(1 + 0.1 d/inner + 8 (d/range)^2) is nearly flat inside a building's size, and its ambient
	// term lights every face alike. Point-source version: (1 - (d/range)^4)^2 / (1 + K (d/range)^2), plain N.L, specular.
	const float PUNCH_FALLOFF_K				= 24.0f;	// half intensity at d = 0.2 range
	const float PUNCH_DIFFUSE_GAIN			= 4.5f;	// the steeper falloff needs a brighter core
	const float PUNCH_LINEAR_GAIN			= 4.0f;	// ModernHDR: in linear light
	const float PUNCH_WHITE					= 0.5f;	// ModernHDR: share of warm white in the light colour
	const float PUNCH_AMBIENT_SCALE			= 0.15f;
	const float PUNCH_SPECULAR				= 1.0f;
	const float PUNCH_LIFT					= 0.12f;	// light raised by this fraction of its range (fireball centre)
	const float PUNCH_MAX_LIFT				= 15.0f;

	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact look (vehicles / infantry / aircraft textures only): a sky-coloured Fresnel rim
	// (fr^3) lifts the silhouettes off the sand, and metal hulls reflect and highlight a little more.
	const float UNIT_RIM					= 0.10f;	// x sky reflection colour at grazing view
	const float UNIT_METAL_REFLECT			= 0.35f;	// + fraction of the metal reflection strength
	const float UNIT_METAL_SPEC				= 0.6f;	// + fraction of the specular on metal
}

static ShaderProgramClass*					_MeshLitProgram = nullptr;
// GeneralsX @feature dhaap 27/11/2026 MeshLitVS + MeshLitShadowPS, used while SunShadowMapClass::Is_Active()
static ShaderProgramClass*					_MeshLitShadowProgram = nullptr;

// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps variants (MeshLitVS + MeshLitNrmPS / MeshLitNrmShadowPS)
static ShaderProgramClass*					_MeshLitNrmProgram = nullptr;
static ShaderProgramClass*					_MeshLitNrmShadowProgram = nullptr;
static bool										_MeshLitNormalMaps = false;
// GeneralsX @feature dhaap 30/11/2026 ModernMaterials variants (MeshLitVS + MeshLitMatPS / MeshLitMatShadowPS)
static ShaderProgramClass*					_MeshLitMatProgram = nullptr;
static ShaderProgramClass*					_MeshLitMatShadowProgram = nullptr;
static bool										_MeshLitMaterials = false;
static bool										_MeshLitFacade = false;	// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting
static bool										_MeshLitTeamColor = false;	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor
static bool										_MeshLitCategoryUntexturedPaint = false;	// untextured house-colour category on the material program
static bool										_MeshLitUnitSeparation = false;	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact
static bool										_MeshLitCategoryInfantry = false;	// GeneralsX @bugfix dhaap 08/12/2026 infantry texture: no ModernTeamColor coat
static bool										_MeshLitCategoryUnit = false;	// unit (vehicle / infantry) texture on the material program
static bool										_MeshLitExplosionPunch = false;	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch
static bool										_MeshLitPBRMaps = false;	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps
// GeneralsX @feature dhaap 07/12/2026 ModernHDR: linear-light twins (HDR_LINEAR) of the six programs above, used while
// ShaderProgramClass::Is_HDR_Linear(): index = (material ? 4 : detail ? 2 : 0) + sun shadows
enum { MESHLIT_HDR_VARIANTS = 6 };
static ShaderProgramClass*					_MeshLitHDRPrograms[MESHLIT_HDR_VARIANTS] = {};

// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: G-buffer twins (GBUF_OUT) of the six gamma and six HDR programs, used while
// ShaderProgramClass::Is_GBuffer(): index = (hdr ? 6 : 0) + the HDR index above
enum { MESHLIT_GBUF_VARIANTS = 12 };
static ShaderProgramClass*					_MeshLitGBufPrograms[MESHLIT_GBUF_VARIANTS] = {};
static ShaderProgramClass*					_MeshLitVoxPrograms[8] = {};	// GeneralsX @bugfix dhaap 28/12/2026 MeshLitVox* [gbuf * 4 + hdr * 2 + shadow]

// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: MeshLitMat twins that clip the wall inside holes [gbuf * 4 + hdr * 2 + shadow]
static ShaderProgramClass*					_MeshLitCutPrograms[8] = {};

static bool MeshLit_Is_HDR_Program(ShaderProgramClass* p)
{
	for (int i = 0; i < 8; ++i) {
		if (p == _MeshLitCutPrograms[i] || p == _MeshLitVoxPrograms[i]) return true;	// (all of both sets count as bound MeshLit programs)
	}
	for (int i = 0; i < MESHLIT_HDR_VARIANTS; ++i) {
		if (p == _MeshLitHDRPrograms[i]) return true;
	}
	for (int i = 0; i < MESHLIT_GBUF_VARIANTS; ++i) {	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
		if (p == _MeshLitGBufPrograms[i]) return true;
	}
	return false;
}

static bool MeshLit_Is_Bound()
{
	ShaderProgramClass* p = DX8Wrapper::Get_Program();
	return p != nullptr && (p == _MeshLitProgram || p == _MeshLitShadowProgram ||
		p == _MeshLitNrmProgram || p == _MeshLitNrmShadowProgram ||
		p == _MeshLitMatProgram || p == _MeshLitMatShadowProgram || MeshLit_Is_HDR_Program(p));
}

static float _MeshLitMeshAO = 0.0f;	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO
void DX8MeshRendererClass::Set_Mesh_AO(float strength)
{
	_MeshLitMeshAO = (strength < 0.0f) ? 0.0f : ((strength > 1.0f) ? 1.0f : strength);
}

void DX8MeshRendererClass::Set_Normal_Maps(bool onoff)
{
	_MeshLitNormalMaps = onoff;
}

bool DX8MeshRendererClass::Is_Normal_Maps()
{
	return _MeshLitNormalMaps;
}

// GeneralsX @feature dhaap 30/11/2026 ModernMaterials toggle
void DX8MeshRendererClass::Set_Materials(bool onoff)
{
	_MeshLitMaterials = onoff;
}

bool DX8MeshRendererClass::Is_Materials()
{
	return _MeshLitMaterials;
}

// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting toggle
void DX8MeshRendererClass::Set_Facade_Lighting(bool onoff)
{
	_MeshLitFacade = onoff;
}

bool DX8MeshRendererClass::Is_Facade_Lighting()
{
	return _MeshLitFacade;
}

// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor toggle
void DX8MeshRendererClass::Set_Team_Color(bool onoff)
{
	_MeshLitTeamColor = onoff;
}

bool DX8MeshRendererClass::Is_Team_Color()
{
	return _MeshLitTeamColor;
}

// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact toggle (unit rim + metal separation on the material program)
void DX8MeshRendererClass::Set_Unit_Separation(bool onoff)
{
	_MeshLitUnitSeparation = onoff;
}

static int										_MeshLitCategoryNightTex = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
static float									_MeshLitNightWindows = 0.0f;		// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
static std::string MeshLit_Sidecar_Name(const char* albedo, const char* suffix);

// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay night window glow strength (0 = off)
void DX8MeshRendererClass::Set_Night_Windows(float strength)
{
	_MeshLitNightWindows = strength;
}

// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: a building's night texture is its day texture name + 'n'
// ("cboffice01_e" -> "cboffice01_en", "nbconyardi" -> "nbconyardin"): a pre-darkened copy whose lit windows / lamps are the
// only bright texels. Only names whose day twin exists count (cached per name), so ordinary textures ending in 'n' are left alone.
static bool MeshLit_Is_Night_Texture(const char* albedo)
{
	static std::unordered_map<std::string, bool>* s_cache = nullptr;
	if (albedo == nullptr) return false;
	if (s_cache == nullptr) s_cache = new std::unordered_map<std::string, bool>();
	auto it = s_cache->find(albedo);
	if (it != s_cache->end()) return it->second;
	bool night = false;
	const std::string dds = MeshLit_Sidecar_Name(albedo, "");	// lower case "<base>.dds"
	if (dds.size() > 6 && dds[dds.size() - 5] == 'n' && _TheFileFactory != nullptr) {
		// "<day>n" (civilian: cboffice01_en) or "<day>_n" (faction: atcemwall02_n)
		std::string bases[2] = { dds.substr(0, dds.size() - 5), std::string() };
		if (dds.size() > 7 && dds[dds.size() - 6] == '_') bases[1] = dds.substr(0, dds.size() - 6);
		const char* exts[2] = { ".dds", ".tga" };
		for (int b = 0; b < 2 && !night; ++b) {
			if (bases[b].empty()) continue;
			for (int e = 0; e < 2 && !night; ++e) {
				const std::string day = bases[b] + exts[e];
				file_auto_ptr file(_TheFileFactory, day.c_str());
				night = file->Is_Available();
			}
		}
	}
	{ static const bool s_log = getenv("GX_TOD_LOG") != nullptr; if (s_log || night) fprintf(stderr, "[WW3D] MeshLit night window texture: %s -> %d\n", albedo, night ? 1 : 0); }
	(*s_cache)[albedo] = night;
	return night;
}

// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps toggle
void DX8MeshRendererClass::Set_PBR_Maps(bool onoff)
{
	_MeshLitPBRMaps = onoff;
}

bool DX8MeshRendererClass::Is_PBR_Maps()
{
	return _MeshLitPBRMaps;
}

// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch toggle
void DX8MeshRendererClass::Set_Explosion_Punch(bool onoff)
{
	_MeshLitExplosionPunch = onoff;
}

bool DX8MeshRendererClass::Is_Explosion_Punch()
{
	return _MeshLitExplosionPunch;
}

// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: an untextured, lit category whose material diffuse is a strongly
// saturated colour (house colour on "HOUSECOLOR" meshes, recoloured per player). Vertex-coloured diffuse is not considered.
static bool MeshLit_Is_Untextured_Team_Paint(VertexMaterialClass* vmaterial, const ShaderClass& shader)
{
	if (shader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE || vmaterial == nullptr) return false;
	if (vmaterial->Get_Diffuse_Color_Source() != VertexMaterialClass::MATERIAL) return false;
	Vector3 d;
	vmaterial->Get_Diffuse(&d);
	const float maxc = std::max(d.X, std::max(d.Y, d.Z));
	const float minc = std::min(d.X, std::min(d.Y, d.Z));
	return maxc > 0.05f && (maxc - minc) / maxc > 0.5f;
}

// GeneralsX @feature dhaap 30/11/2026 ModernMaterials: does this albedo belong to a static object (building, structure
// detail texture or prop)? Decided by the art naming convention: cb/cm/ca civilian buildings, ab/nb/ub/zb faction
// buildings, at/nt/ut/ct/zt structure detail textures, pm/pa props. Vehicles (av/nv/uv/cv/..) and infantry are not
// static: no parallax, and their greys are treated as metal. House-colour copies "#<color>#name" use "name".
static bool MeshLit_Is_Static_Texture(const char* name)
{
	if (name == nullptr) return false;
	if (name[0] == '#') {
		const char* second = strchr(name + 1, '#');
		if (second == nullptr) return false;
		name = second + 1;
	}
	if (name[0] == '\0' || name[1] == '\0') return false;
	const char a = (char)tolower((unsigned char)name[0]);
	const char b = (char)tolower((unsigned char)name[1]);
	static const char* const kStaticPrefixes[] = { "cb", "cm", "ca", "ab", "nb", "ub", "zb", "at", "nt", "ut", "ct", "zt", "pm", "pa" };
	for (const char* prefix : kStaticPrefixes) {
		if (a == prefix[0] && b == prefix[1]) return true;
	}
	return false;
}

// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact: unit art follows the <faction><v|i> naming (AV/NV/UV vehicles and aircraft, AI/NI/UI
// infantry, CV civilian vehicles), after an optional house-colour "#<colour>#" and "zhca_" prefix.
// GeneralsX @bugfix dhaap 08/12/2026 infantry (optional out): second letter 'i' (AI / NI / UI / CI art)
static bool MeshLit_Is_Unit_Texture(const char* name, bool* infantry = nullptr)
{
	if (infantry) *infantry = false;
	if (name == nullptr) return false;
	if (name[0] == '#') {
		const char* second = strchr(name + 1, '#');
		if (second == nullptr) return false;
		name = second + 1;
	}
	// Zero Hour general variants prefix the art with "zhca_" (e.g. "#<colour>#zhca_nithunter")
	if (tolower((unsigned char)name[0]) == 'z' && tolower((unsigned char)name[1]) == 'h' && tolower((unsigned char)name[2]) == 'c' &&
		tolower((unsigned char)name[3]) == 'a' && name[4] == '_') {
		name += 5;
	}
	if (name[0] == '\0' || name[1] == '\0') return false;
	const char a = (char)tolower((unsigned char)name[0]);
	const char b = (char)tolower((unsigned char)name[1]);
	const bool unit = (a == 'a' || a == 'n' || a == 'u' || a == 'c') && (b == 'v' || b == 'i');
	if (infantry) *infantry = unit && b == 'i';
	return unit;
}

static float MeshLit_Material_Debug()
{
	static int s_debug = -1;
	if (s_debug < 0) {
		const char* env = getenv("GX_MAT_DEBUG");
		s_debug = (env != nullptr) ? atoi(env) : 0;
	}
	return (float)s_debug;
}

// GeneralsX @feature dhaap 29/11/2026 Optional "<base>_nrm.dds" sidecar per albedo texture. Resolved once per texture
// name (house-colour copies "#<color>#name" share the sidecar of "name") and cached, including misses, so no file
// lookups happen per frame. Heap allocated: TheDX8MeshRenderer's static destructor runs Shutdown() again.
static std::unordered_map<std::string, TextureClass*>* _MeshLitSidecars = nullptr;
// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps: "<base>_rma.dds" sidecars, same lookup / cache rules, own cache
static std::unordered_map<std::string, TextureClass*>* _MeshLitRmaSidecars = nullptr;

static std::string MeshLit_Sidecar_Name(const char* albedo, const char* suffix = "_nrm")
{
	if (albedo == nullptr || albedo[0] == '\0' || albedo[0] == '!') return std::string();
	if (albedo[0] == '#') {
		const char* second = strchr(albedo + 1, '#');
		if (second == nullptr) return std::string();
		albedo = second + 1;
	}
	std::string base(albedo);
	const size_t bang = base.find('!');
	if (bang != std::string::npos) base.resize(bang);
	for (char& c : base) c = (char)tolower((unsigned char)c);
	const size_t dot = base.rfind('.');
	if (dot != std::string::npos) base.resize(dot);
	if (base.empty() || base.size() > 200) return std::string();
	if (base.size() > 4 && (base.compare(base.size() - 4, 4, "_nrm") == 0 || base.compare(base.size() - 4, 4, "_rma") == 0)) return std::string();
	return base + suffix + ".dds";
}

static TextureClass* MeshLit_Find_Sidecar(TextureClass* albedo, bool rma = false)
{
	if (albedo == nullptr) return nullptr;
	std::unordered_map<std::string, TextureClass*>*& cache = rma ? _MeshLitRmaSidecars : _MeshLitSidecars;
	if (cache == nullptr) cache = new std::unordered_map<std::string, TextureClass*>();

	const char* albedo_name = albedo->Get_Texture_Name();
	auto it = cache->find(albedo_name ? albedo_name : "");
	if (it != cache->end()) return it->second;

	TextureClass* sidecar = nullptr;
	const std::string name = MeshLit_Sidecar_Name(albedo_name, rma ? "_rma" : "_nrm");
	if (!name.empty() && _TheFileFactory != nullptr && WW3DAssetManager::Get_Instance() != nullptr) {
		bool exists = false;
		{
			file_auto_ptr file(_TheFileFactory, name.c_str());
			exists = file->Is_Available();
		}
		if (exists) {
			sidecar = WW3DAssetManager::Get_Instance()->Get_Texture(name.c_str());
			if (sidecar != nullptr && sidecar->Is_Missing_Texture()) {
				REF_PTR_RELEASE(sidecar);
			}
			if (sidecar != nullptr) {
				if (!rma) fprintf(stderr, "[WW3D] MeshLit normal map sidecar: %s\n", name.c_str());
			}
		}
	}
	(*cache)[albedo_name ? albedo_name : ""] = sidecar;
	return sidecar;
}

static void MeshLit_Release_Sidecars()
{
	std::unordered_map<std::string, TextureClass*>* caches[2] = { _MeshLitSidecars, _MeshLitRmaSidecars };
	for (auto* cache : caches) {
		if (cache == nullptr) continue;
		for (auto& entry : *cache) {
			REF_PTR_RELEASE(entry.second);
		}
		cache->clear();
	}
}

// Per-category state for MeshLit_Begin (set by DX8TextureCategoryClass::Render before its draw loop).
static bool										_MeshLitCategoryDetail = false;
static TextureClass*							_MeshLitCategorySidecar = nullptr;
static Vector2									_MeshLitCategoryTexel(1.0f / 256.0f, 1.0f / 256.0f);
static bool										_MeshLitSidecarBound = false;
static TextureClass*							_MeshLitCategoryRma = nullptr;	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps
static bool										_MeshLitRmaBound = false;
// GeneralsX @feature dhaap 30/11/2026 ModernMaterials per-category state
static bool										_MeshLitCategoryMaterial = false;
static bool										_MeshLitCategoryStatic = false;
static float									_MeshLitBaseZ = 0.0f;	// world z of the drawn object's base (static meshes)
static float									_MeshLitBattleChar = 0.0f;	// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: top-level object's char / ember amounts (RenderObjClass)
static float									_MeshLitBattleEmber = 0.0f;
static bool									_MeshLitMarkedWall = false;	// GeneralsX @bugfix dhaap 26/12/2026 this mesh is a two-pass wall drawn opaque
static const float *							_MeshLitHoles = nullptr;	// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage: top-level object's impact holes
static int										_MeshLitHoleCount = 0;
static const float *							_MeshLitChips = nullptr;
static int										_MeshLitChipCount = 0;
static void *									_MeshLitVoxelTex = nullptr;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: top-level object's carve atlas + 20 floats
static const float *							_MeshLitVoxelParams = nullptr;
static bool										_MeshLitVoxelBound = false;
static bool										_MeshLitTwoSided = false;	// the draw in hand shows its back faces as the inner side of the walls (cut program + carved object)
static float									_MeshLitVariation[3] = { 1.0f, 1.0f, 1.0f };	// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation: top-level object's albedo multiplier
static bool										_MeshLitPlayerUnit = true;	// GeneralsX @feature dhaap 09/12/2026 ModernReadability: top-level object owned by a playable side

// GeneralsX @feature dhaap 07/12/2026 ModernReflections: environment cube for the material programs (W3DPostProcess env probe)
static IDirect3DBaseTexture8*				_MeshLitEnvCube = nullptr;
static Vector4									_MeshLitEnvParams[2];
static bool										_MeshLitEnvBound = false;
static bool										_MeshLitSpecularAA = false;	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA

static IDirect3DBaseTexture8*				_MeshLitShroudTex = nullptr;	// GeneralsX @bugfix dhaap 24/12/2026 fog of war in the program
static Vector4									_MeshLitShroudParams[5];
static bool										_MeshLitShroudBound = false;
static bool										_MeshLitShrouded = false;		// the mesh being drawn takes the shroud in the program

static void MeshLit_Unbind_Sidecar()
{
	if (_MeshLitVoxelBound) {	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
		DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_VOXEL, nullptr);
		_MeshLitVoxelBound = false;
	}
	if (_MeshLitShroudBound) {
		DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_SHROUD, nullptr);
		_MeshLitShroudBound = false;
	}
	if (_MeshLitSidecarBound) {
		DX8Wrapper::Set_Texture(MESHLIT_SAMPLER_NORMAL, nullptr);
		_MeshLitSidecarBound = false;
	}
	if (_MeshLitRmaBound) {	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps
		DX8Wrapper::Set_Texture(MESHLIT_SAMPLER_RMA, nullptr);
		_MeshLitRmaBound = false;
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernReflections: stage 4 is empty again for whatever is drawn next
	if (_MeshLitEnvBound) {
		DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_ENV, nullptr);
		_MeshLitEnvBound = false;
	}
}

// GeneralsX @feature dhaap 07/12/2026 ModernReflections: cube (nullptr = off: c51 = 0, the old reflection path) and c51-c52
void DX8MeshRendererClass::Set_Env_Map(IDirect3DBaseTexture8* cube, const float params[8])
{
	_MeshLitEnvCube = cube;
	if (cube != nullptr && params != nullptr) {
		_MeshLitEnvParams[0].Set(params[0], params[1], params[2], params[3]);
		_MeshLitEnvParams[1].Set(params[4], params[5], params[6], params[7]);
	} else {
		_MeshLitEnvParams[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
		_MeshLitEnvParams[1].Set(0.0f, 0.0f, 0.0f, 0.0f);
	}
}

// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (c53.x = 0 keeps the shader's old path)
void DX8MeshRendererClass::Set_Specular_AA(bool onoff)
{
	_MeshLitSpecularAA = onoff;
}

void DX8MeshRendererClass::Set_Object_Shroud(IDirect3DBaseTexture8* shroud, const float params[20])
{
	_MeshLitShroudTex = shroud;
	for (int i = 0; shroud != nullptr && i < 5; ++i)
		_MeshLitShroudParams[i].Set(params[i * 4], params[i * 4 + 1], params[i * 4 + 2], params[i * 4 + 3]);
}

// Meshes that get procedural material passes (shroud, heat vision, ...) this flush. Those passes re-draw the
// geometry with fixed function and LEQUAL/EQUAL depth tests, so their base pass must stay fixed function to
// produce identical depth.
static std::unordered_set<const MeshClass*>	_MeshLitMaterialPassMeshes;

static bool MeshLit_Enabled()
{
	return LightEnvironmentClass::Is_Per_Pixel_Lighting() && DX8Wrapper::Supports_SM3();
}

// GeneralsX @bugfix dhaap 24/12/2026 meshes whose only extra pass is the shroud: the material program applies it itself, and the
// polygons it drew are left out of the pass (Is_Shroud_Drawn). What the program cannot draw keeps fixed function plus the pass.
static std::unordered_set<const MeshClass*>	_MeshLitShroudMeshes;
static std::set<std::pair<const MeshClass*, const DX8PolygonRendererClass*> >	_MeshLitShroudDrawn;	// nullptr polygons: all of the mesh (two-pass walls)

bool DX8MeshRendererClass::Is_Shroud_Drawn(const MeshClass* mesh, const DX8PolygonRendererClass* polys)
{
	return !_MeshLitShroudDrawn.empty() && (_MeshLitShroudDrawn.count(std::make_pair(mesh, polys)) != 0 ||
		_MeshLitShroudDrawn.count(std::make_pair(mesh, (const DX8PolygonRendererClass*)nullptr)) != 0);
}

static void MeshLit_Note_Material_Pass(const MeshClass* mesh, const MaterialPassClass* pass)
{
	if (MeshLit_Enabled()) {
		if (_MeshLitShroudTex != nullptr && _MeshLitMaterials && pass->Is_Shroud()) {
			_MeshLitShroudMeshes.insert(mesh);
			return;
		}
		_MeshLitMaterialPassMeshes.insert(mesh);
	}
}

static Vector4 MeshLit_Color(DWORD c)
{
	return Vector4(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, ((c >> 24) & 0xFF) / 255.0f);
}

/*
** Material/shader/texture level test, done once per texture category. Conservative: anything the program does
** not reproduce exactly (multi-texture, detail/specular stages, texture transforms and env mappers, prelit or
** unlit materials, blending, COLOR2 material sources) stays fixed function.
*/
// GeneralsX @feature dhaap 24/12/2026 ModernBuildingDamage: 0 = not a two-pass wall, 1 = opaque + additive light, 2 = reflection + blended texture
int MeshLit_Two_Pass_Kind(MeshModelClass* model)
{
	if (model == nullptr || model->Get_Pass_Count() != 2 || model->Get_Flag(MeshGeometryClass::SORT) || model->Has_Shader_Array(0) || model->Has_Shader_Array(1)) return 0;
	const ShaderClass s0 = model->Get_Single_Shader(0), s1 = model->Get_Single_Shader(1);
	if (s0.Get_Src_Blend_Func() != ShaderClass::SRCBLEND_ONE || s0.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO) return 0;
	if (s1.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE && s1.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE) return 1;
	if (s1.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_SRC_ALPHA && s1.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA) return 2;
	return 0;
}

static bool MeshLit_Category_Supported(DX8TextureCategoryClass* category, VertexMaterialClass* vmaterial,
	const ShaderClass& shader, bool force_multiply)
{
	if (force_multiply || WW3D::Is_Coloring_Enabled()) return false;
	// GeneralsX @bugfix dhaap 27/11/2026 debug/extra-pass modes with texturing off bind null textures (TextureClass::Apply)
	if (!WW3D::Is_Texturing_Enabled()) return false;
#ifdef WWDEBUG
	if (WW3D::Expose_Prelit()) return false;
#endif

	if (vmaterial == nullptr || !vmaterial->Get_Lighting()) return false;
	for (int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; ++stage) {
		if (vmaterial->Peek_Mapper(stage) != nullptr) return false;
	}
	if (vmaterial->Get_UV_Source(0) != 0) return false;
	if (vmaterial->Get_Diffuse_Color_Source() == VertexMaterialClass::COLOR2 ||
		vmaterial->Get_Ambient_Color_Source() == VertexMaterialClass::COLOR2 ||
		vmaterial->Get_Emissive_Color_Source() == VertexMaterialClass::COLOR2) {
		return false;
	}

	const unsigned fvf = category->Get_Container()->Get_FVF();
	if ((fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZ || !(fvf & D3DFVF_NORMAL)) return false;

	if (shader.Get_Color_Mask() != ShaderClass::COLOR_WRITE_ENABLE) return false;
	if (shader.Get_Src_Blend_Func() != ShaderClass::SRCBLEND_ONE || shader.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO) return false;
	if (shader.Get_Primary_Gradient() != ShaderClass::GRADIENT_MODULATE) return false;
	if (shader.Get_Secondary_Gradient() != ShaderClass::SECONDARY_GRADIENT_DISABLE) return false;
	if (shader.Get_Post_Detail_Color_Func() != ShaderClass::DETAILCOLOR_DISABLE ||
		shader.Get_Post_Detail_Alpha_Func() != ShaderClass::DETAILALPHA_DISABLE) {
		return false;
	}

	for (int stage = 1; stage < MeshMatDescClass::MAX_TEX_STAGES; ++stage) {
		if (category->Peek_Texture(stage) != nullptr) return false;
	}
	if (shader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE) {
		TextureClass* tex = category->Peek_Texture(0);
		if (tex == nullptr || tex->Get_Asset_Type() != TextureBaseClass::TEX_REGULAR) return false;
		if (((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT) < 1) return false;
		if (((fvf >> 16) & 3) != 0) return false;	// TEXCOORD0 must be 2D
	}
	return true;
}

// GeneralsX @feature dhaap 24/12/2026 ModernBuildingDamage: two-pass building walls. Many civilian buildings draw their walls as an
// environment reflection plus the alpha blended wall texture, and night models as the wall plus additive window light; both are
// fixed function, which cannot show impact marks. Once such a mesh belongs to an object with marks it is drawn with the material
// program: the reflection pass is dropped (the program has its own reflections) and the wall texture drawn opaque; the
// additive light pass stays fixed function, pulled slightly forward because the two pipelines' depths differ in the last bits.
enum MeshLitTwoPassKind { MESHLIT_TWO_PASS_NONE, MESHLIT_TWO_PASS_LIGHT, MESHLIT_TWO_PASS_REFLECTION };

static MeshLitTwoPassKind MeshLit_Marked_Two_Pass(const MeshClass* mesh)
{
	const RenderObjClass* top = mesh;
	while (top->Get_Container() != nullptr) top = top->Get_Container();
	int holes = 0, chips = 0;
	top->Get_Holes(holes);
	top->Get_Chips(chips);
	const float *vox = nullptr;
	if (holes + chips == 0 && top->Get_Voxel_Cut(vox) == nullptr) return MESHLIT_TWO_PASS_NONE;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
	return (MeshLitTwoPassKind)MeshLit_Two_Pass_Kind(((MeshClass*)mesh)->Peek_Model());
}

/*
** Binds the program for the current mesh and uploads its constants. Must be called after the mesh's light
** environment and world transform are set; fvf is the format of the bound vertex buffer. Returns false (with
** fixed function restored) when the program cannot be used, the caller then draws with fixed function.
*/
static bool MeshLit_Begin(VertexMaterialClass* vmaterial, const ShaderClass& shader, unsigned fvf,
	bool* projection_valid, Matrix4x4* projection)
{
	if (_MeshLitProgram == nullptr) {
		_MeshLitProgram = ShaderProgramClass::Create("MeshLit", W3DShaderBytecode::MeshLitVS, W3DShaderBytecode::MeshLitPS);
	}
	// GeneralsX @feature dhaap 27/11/2026 sun shadow map receiver variant while the map is active this frame
	ShaderProgramClass* program = _MeshLitProgram;
	const bool sunShadows = SunShadowMapClass::Is_Active();
	if (sunShadows) {
		if (_MeshLitShadowProgram == nullptr) {
			_MeshLitShadowProgram = ShaderProgramClass::Create("MeshLitShadow", W3DShaderBytecode::MeshLitVS, W3DShaderBytecode::MeshLitShadowPS);
		}
		program = _MeshLitShadowProgram;
	}
	// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps variants (detail normal + specular mask), textured meshes only
	const bool detail = _MeshLitCategoryDetail;
	const bool material = _MeshLitCategoryMaterial;
	if (material) {
		// GeneralsX @feature dhaap 30/11/2026 ModernMaterials variants (they include the detail normal)
		if (sunShadows) {
			if (_MeshLitMatShadowProgram == nullptr) {
				_MeshLitMatShadowProgram = ShaderProgramClass::Create("MeshLitMatShadow", W3DShaderBytecode::MeshLitVS, W3DShaderBytecode::MeshLitMatShadowPS);
			}
			program = _MeshLitMatShadowProgram;
		} else {
			if (_MeshLitMatProgram == nullptr) {
				_MeshLitMatProgram = ShaderProgramClass::Create("MeshLitMat", W3DShaderBytecode::MeshLitVS, W3DShaderBytecode::MeshLitMatPS);
			}
			program = _MeshLitMatProgram;
		}
	}
	else if (detail) {
		if (sunShadows) {
			if (_MeshLitNrmShadowProgram == nullptr) {
				_MeshLitNrmShadowProgram = ShaderProgramClass::Create("MeshLitNrmShadow", W3DShaderBytecode::MeshLitVS, W3DShaderBytecode::MeshLitNrmShadowPS);
			}
			program = _MeshLitNrmShadowProgram;
		} else {
			if (_MeshLitNrmProgram == nullptr) {
				_MeshLitNrmProgram = ShaderProgramClass::Create("MeshLitNrm", W3DShaderBytecode::MeshLitVS, W3DShaderBytecode::MeshLitNrmPS);
			}
			program = _MeshLitNrmProgram;
		}
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: same inputs and constants, lighting in linear light (albedo read with sRGB decode)
	if (ShaderProgramClass::Is_HDR_Linear()) {
		const int idx = (material ? 4 : (detail ? 2 : 0)) + (sunShadows ? 1 : 0);
		if (_MeshLitHDRPrograms[idx] == nullptr) {
			static const char* const names[MESHLIT_HDR_VARIANTS] = {
				"MeshLitHDR", "MeshLitShadowHDR", "MeshLitNrmHDR", "MeshLitNrmShadowHDR", "MeshLitMatHDR", "MeshLitMatShadowHDR" };
			static const DWORD* const pss[MESHLIT_HDR_VARIANTS] = {
				W3DShaderBytecode::MeshLitHDRPS, W3DShaderBytecode::MeshLitShadowHDRPS,
				W3DShaderBytecode::MeshLitNrmHDRPS, W3DShaderBytecode::MeshLitNrmShadowHDRPS,
				W3DShaderBytecode::MeshLitMatHDRPS, W3DShaderBytecode::MeshLitMatShadowHDRPS };
			_MeshLitHDRPrograms[idx] = ShaderProgramClass::Create(names[idx], W3DShaderBytecode::MeshLitVS, pss[idx]);
			if (_MeshLitHDRPrograms[idx] != nullptr) {
				_MeshLitHDRPrograms[idx]->Set_SRGB_Mask(1u << 0);	// s0 albedo (the s1 normal map stays raw)
			}
		}
		if (_MeshLitHDRPrograms[idx] != nullptr && !_MeshLitHDRPrograms[idx]->Has_Failed()) {
			program = _MeshLitHDRPrograms[idx];
		}
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: the twin that also writes the G-buffer (same inputs and constants + c13)
	if (ShaderProgramClass::Is_GBuffer()) {
		const bool hdr = (program != nullptr && MeshLit_Is_HDR_Program(program));
		const int gidx = (hdr ? 6 : 0) + (material ? 4 : (detail ? 2 : 0)) + (sunShadows ? 1 : 0);
		if (_MeshLitGBufPrograms[gidx] == nullptr) {
			static const char* const names[MESHLIT_GBUF_VARIANTS] = {
				"MeshLitGBuf", "MeshLitShadowGBuf", "MeshLitNrmGBuf", "MeshLitNrmShadowGBuf", "MeshLitMatGBuf", "MeshLitMatShadowGBuf",
				"MeshLitHDRGBuf", "MeshLitShadowHDRGBuf", "MeshLitNrmHDRGBuf", "MeshLitNrmShadowHDRGBuf", "MeshLitMatHDRGBuf", "MeshLitMatShadowHDRGBuf" };
			static const DWORD* const pss[MESHLIT_GBUF_VARIANTS] = {
				W3DShaderBytecode::MeshLitGBufPS, W3DShaderBytecode::MeshLitShadowGBufPS,
				W3DShaderBytecode::MeshLitNrmGBufPS, W3DShaderBytecode::MeshLitNrmShadowGBufPS,
				W3DShaderBytecode::MeshLitMatGBufPS, W3DShaderBytecode::MeshLitMatShadowGBufPS,
				W3DShaderBytecode::MeshLitHDRGBufPS, W3DShaderBytecode::MeshLitShadowHDRGBufPS,
				W3DShaderBytecode::MeshLitNrmHDRGBufPS, W3DShaderBytecode::MeshLitNrmShadowHDRGBufPS,
				W3DShaderBytecode::MeshLitMatHDRGBufPS, W3DShaderBytecode::MeshLitMatShadowHDRGBufPS };
			_MeshLitGBufPrograms[gidx] = ShaderProgramClass::Create(names[gidx], W3DShaderBytecode::MeshLitVS, pss[gidx]);
			if (_MeshLitGBufPrograms[gidx] != nullptr) {
				_MeshLitGBufPrograms[gidx]->Set_GBuffer_Writer(true);
				if (hdr) _MeshLitGBufPrograms[gidx]->Set_SRGB_Mask(1u << 0);
			}
		}
		if (_MeshLitGBufPrograms[gidx] != nullptr && !_MeshLitGBufPrograms[gidx]->Has_Failed()) {
			program = _MeshLitGBufPrograms[gidx];
		}
	}
	bool cutProgram = false;
	// GeneralsX @feature dhaap 24/12/2026 ModernWallBreach: only an object with a cut hole (scorch + 2) pays for the clip
	if (material && (_MeshLitHoles != nullptr || _MeshLitVoxelTex != nullptr)) {
		bool cut = _MeshLitVoxelTex != nullptr;	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: the carved volume is clipped by the same twins
		for (int h = 0; _MeshLitHoles != nullptr && h < _MeshLitHoleCount; ++h) cut = cut || _MeshLitHoles[h * 8 + 7] > 1.5f;
		if (cut) {
			const bool hdr = MeshLit_Is_HDR_Program(program), gbuf = ShaderProgramClass::Is_GBuffer();
			const int c = (gbuf ? 4 : 0) + (hdr ? 2 : 0) + (sunShadows ? 1 : 0);
			if (_MeshLitCutPrograms[c] == nullptr) {
				static const char* const names[8] = { "MeshLitMatCut", "MeshLitMatCutShadow", "MeshLitMatCutHDR", "MeshLitMatCutShadowHDR",
					"MeshLitMatCutGBuf", "MeshLitMatCutShadowGBuf", "MeshLitMatCutHDRGBuf", "MeshLitMatCutShadowHDRGBuf" };
				static const DWORD* const pss[8] = { W3DShaderBytecode::MeshLitMatCutPS, W3DShaderBytecode::MeshLitMatCutShadowPS,
					W3DShaderBytecode::MeshLitMatCutHDRPS, W3DShaderBytecode::MeshLitMatCutShadowHDRPS, W3DShaderBytecode::MeshLitMatCutGBufPS,
					W3DShaderBytecode::MeshLitMatCutShadowGBufPS, W3DShaderBytecode::MeshLitMatCutHDRGBufPS, W3DShaderBytecode::MeshLitMatCutShadowHDRGBufPS };
				_MeshLitCutPrograms[c] = ShaderProgramClass::Create(names[c], W3DShaderBytecode::MeshLitVS, pss[c]);
				if (_MeshLitCutPrograms[c] != nullptr) {
					_MeshLitCutPrograms[c]->Set_GBuffer_Writer(gbuf);
					if (hdr) _MeshLitCutPrograms[c]->Set_SRGB_Mask(1u << 0);
				}
			}
			if (_MeshLitCutPrograms[c] != nullptr && !_MeshLitCutPrograms[c]->Has_Failed()) {
				program = _MeshLitCutPrograms[c];
				cutProgram = true;
			}
		}
	}
	_MeshLitTwoSided = cutProgram && _MeshLitVoxelTex != nullptr && _MeshLitVoxelParams != nullptr;
	// GeneralsX @bugfix dhaap 28/12/2026 ModernVoxelDestruction: the plain program's clip twin for team-colour panels of a carved building
	bool plainVox = false;
	if (!material && !detail && _MeshLitVoxelTex != nullptr && _MeshLitVoxelParams != nullptr) {
		const bool hdr = ShaderProgramClass::Is_HDR_Linear(), gbuf = ShaderProgramClass::Is_GBuffer();
		const int c = (gbuf ? 4 : 0) + (hdr ? 2 : 0) + (sunShadows ? 1 : 0);
		if (_MeshLitVoxPrograms[c] == nullptr) {
			static const char* const names[8] = { "MeshLitVox", "MeshLitVoxShadow", "MeshLitVoxHDR", "MeshLitVoxShadowHDR",
				"MeshLitVoxGBuf", "MeshLitVoxShadowGBuf", "MeshLitVoxHDRGBuf", "MeshLitVoxShadowHDRGBuf" };
			static const DWORD* const pss[8] = { W3DShaderBytecode::MeshLitVoxPS, W3DShaderBytecode::MeshLitVoxShadowPS,
				W3DShaderBytecode::MeshLitVoxHDRPS, W3DShaderBytecode::MeshLitVoxShadowHDRPS, W3DShaderBytecode::MeshLitVoxGBufPS,
				W3DShaderBytecode::MeshLitVoxShadowGBufPS, W3DShaderBytecode::MeshLitVoxHDRGBufPS, W3DShaderBytecode::MeshLitVoxShadowHDRGBufPS };
			_MeshLitVoxPrograms[c] = ShaderProgramClass::Create(names[c], W3DShaderBytecode::MeshLitVS, pss[c]);
			if (_MeshLitVoxPrograms[c] != nullptr) {
				_MeshLitVoxPrograms[c]->Set_GBuffer_Writer(gbuf);
				if (hdr) _MeshLitVoxPrograms[c]->Set_SRGB_Mask(1u << 0);
			}
		}
		if (_MeshLitVoxPrograms[c] != nullptr && !_MeshLitVoxPrograms[c]->Has_Failed()) {
			program = _MeshLitVoxPrograms[c];
			plainVox = true;
		}
	}
	if (!DX8Wrapper::Set_Program(program)) return false;
	if (plainVox) {
		DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_VOXEL, (IDirect3DBaseTexture8*)_MeshLitVoxelTex);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		_MeshLitVoxelBound = true;
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_VOXEL, (const Vector4*)_MeshLitVoxelParams, 5);
	}
	bool sidecar = false;
	if (detail && _MeshLitNormalMaps && _MeshLitCategorySidecar != nullptr) {
		// Loads on first use like any texture; until it is ready the procedural bump is used.
		if (!_MeshLitCategorySidecar->Is_Initialized()) {
			_MeshLitCategorySidecar->Init();
		}
		if (_MeshLitCategorySidecar->Is_Initialized() && _MeshLitCategorySidecar->Peek_D3D_Base_Texture() != nullptr) {
			DX8Wrapper::Set_Texture(MESHLIT_SAMPLER_NORMAL, _MeshLitCategorySidecar);
			_MeshLitSidecarBound = true;
			sidecar = true;
		}
	}

	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps: roughness / metal / AO sidecar on s2 (material programs only; missing -> the albedo estimate)
	bool rmaMap = false;
	if (material && _MeshLitPBRMaps && _MeshLitCategoryRma != nullptr) {
		if (!_MeshLitCategoryRma->Is_Initialized()) {
			_MeshLitCategoryRma->Init();
		}
		if (_MeshLitCategoryRma->Is_Initialized() && _MeshLitCategoryRma->Peek_D3D_Base_Texture() != nullptr) {
			DX8Wrapper::Set_Texture(MESHLIT_SAMPLER_RMA, _MeshLitCategoryRma);
			_MeshLitRmaBound = true;
			rmaMap = true;
		}
	}

	// GeneralsX @feature dhaap 07/12/2026 ModernReflections: stage 4 goes through the wrapper's texture state as empty first,
	// so the raw cube bound after the flush never hides a TextureClass another draw sets on stage 4 later
	const bool envCube = material && _MeshLitEnvCube != nullptr;
	if (envCube) {
		DX8Wrapper::Set_Texture(MESHLIT_SAMPLER_ENV, nullptr);
	}

	// Flush shader/material/light/fog state now so the render states read below are the ones of this draw,
	// and bind the program (it is dropped here if this vertex format is not usable).
	DX8Wrapper::Apply_Render_State_Changes();
	if (DX8Wrapper::Get_Program() != program) return false;
	if (envCube && !_MeshLitEnvBound) {
		DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_ENV, _MeshLitEnvCube);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_ENV, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_ENV, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_ENV, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_ENV, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_ENV, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		_MeshLitEnvBound = true;
	}

	// Fog: only linear vertex fog (what WW3D sets up) is reproduced.
	const bool fog_on = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGENABLE) != FALSE;
	if (fog_on && (DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGTABLEMODE) != D3DFOG_NONE ||
		DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGVERTEXMODE) != D3DFOG_LINEAR)) {
		DX8Wrapper::Clear_Program();
		return false;
	}

	// Lights: the exact D3DLIGHT8 data DX8Wrapper::Set_Light_Environment produced (world space).
	Vector4 lights[MESHLIT_MAX_LIGHTS * MESHLIT_PS_LIGHT_STRIDE];
	// GeneralsX @feature dhaap 27/11/2026 the directional light closest to the shadow map's sun direction
	// gets d.w = 1 (shadowed by the map), see MeshLitPS SUN_SHADOWS
	const bool hdrLinear = ShaderProgramClass::Is_HDR_Linear();
	int sunLight = -1;
	float sunDot = 0.9f;
	for (int i = 0; i < MESHLIT_MAX_LIGHTS; ++i) {
		Vector4* l = &lights[i * MESHLIT_PS_LIGHT_STRIDE];
		// Disabled light: directional, black, no attenuation (contributes nothing, no division by zero)
		l[0].Set(0.0f, 0.0f, 1.0f, 0.0f);
		l[1].Set(0.0f, 0.0f, 0.0f, 0.0f);
		l[2].Set(0.0f, 0.0f, 0.0f, 1.0f);
		l[3].Set(0.0f, 0.0f, 0.0f, 0.0f);
		if (!DX8Wrapper::Is_Light_Enabled(i)) continue;

		const D3DLIGHT8& light = DX8Wrapper::Peek_Light(i);
		if (light.Type == D3DLIGHT_DIRECTIONAL) {
			Vector3 to_light(-light.Direction.x, -light.Direction.y, -light.Direction.z);
			const float len2 = to_light.Length2();
			if (len2 > 0.0f) to_light /= sqrtf(len2);
			l[0].Set(to_light.X, to_light.Y, to_light.Z, 0.0f);
			if (sunShadows) {
				const float d = Vector3::Dot_Product(to_light, SunShadowMapClass::Get_Sun_Direction());
				if (d > sunDot) { sunDot = d; sunLight = i; }
			}
		}
		else if (light.Type == D3DLIGHT_POINT) {
			l[0].Set(light.Position.x, light.Position.y, light.Position.z, 1.0f);
		}
		else {
			// Spot lights are never produced by Set_Light_Environment; not reproduced.
			DX8Wrapper::Clear_Program();
			return false;
		}
		const float spec_weight = (light.Specular.r + light.Specular.g + light.Specular.b) * (1.0f / 3.0f);
		l[1].Set(light.Diffuse.r, light.Diffuse.g, light.Diffuse.b, light.Range);
		l[2].Set(light.Ambient.r, light.Ambient.g, light.Ambient.b, light.Attenuation0);
		l[3].Set(light.Attenuation1, light.Attenuation2, spec_weight, 0.0f);
		// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch (material program only, MeshLitMatCommon EvalLight): a point
		// light is marked with d.x < 0 and lit as a point source: windowed inverse-square falloff (d.y = k / range^2),
		// plain N.L, full specular, little ambient, a brighter core, and the light lifted to the fireball's centre.
		if (_MeshLitExplosionPunch && material && light.Type == D3DLIGHT_POINT && light.Range > 0.0f) {
			const float range = light.Range;
			l[0].Z += std::min(range * PUNCH_LIFT, PUNCH_MAX_LIFT);
			// GeneralsX @bugfix dhaap 26/12/2026 ModernHDR: gain and colour in linear light (firelight.h). GX_PUNCH=gain,white; gain 0 = before
			static float s_gain = -1.0f, s_white = PUNCH_WHITE;
			if (s_gain < 0.0f) {
				s_gain = PUNCH_LINEAR_GAIN;
				if (const char* env = getenv("GX_PUNCH")) sscanf(env, "%f,%f", &s_gain, &s_white);
			}
			if (hdrLinear && s_gain > 0.0f) {
				const Vector3 c = FireLight::Linear_Color(Vector3(l[1].X, l[1].Y, l[1].Z), s_white) * s_gain;
				l[1].X = FireLight::To_Gamma(c.X); l[1].Y = FireLight::To_Gamma(c.Y); l[1].Z = FireLight::To_Gamma(c.Z);
			} else {
				l[1].X *= PUNCH_DIFFUSE_GAIN; l[1].Y *= PUNCH_DIFFUSE_GAIN; l[1].Z *= PUNCH_DIFFUSE_GAIN;
			}
			l[2].X *= PUNCH_AMBIENT_SCALE; l[2].Y *= PUNCH_AMBIENT_SCALE; l[2].Z *= PUNCH_AMBIENT_SCALE;
			l[3].Set(-1.0f, PUNCH_FALLOFF_K / (range * range), PUNCH_SPECULAR, 0.0f);
		}
	}
	// GeneralsX @feature dhaap 29/11/2026 SunStrength balance (same multipliers as the terrain's c8/c9): the sun's
	// diffuse/specular colour gets the warm sun scale, every other directional light and all ambient terms the
	// cool ambient scale. Only with a shadowed sun, so the legacy look without sun shadows is unchanged.
	Vector3 ambient_scale(1.0f, 1.0f, 1.0f);
	if (sunLight >= 0) {
		lights[sunLight * MESHLIT_PS_LIGHT_STRIDE + 3].W = 1.0f;
		const Vector3& sun_scale = SunShadowMapClass::Get_Sun_Scale();
		ambient_scale = SunShadowMapClass::Get_Ambient_Scale();
		for (int i = 0; i < MESHLIT_MAX_LIGHTS; ++i) {
			Vector4* l = &lights[i * MESHLIT_PS_LIGHT_STRIDE];
			if (i == sunLight) {
				l[1].X *= sun_scale.X; l[1].Y *= sun_scale.Y; l[1].Z *= sun_scale.Z;
			} else if (l[0].W == 0.0f) {
				l[1].X *= ambient_scale.X; l[1].Y *= ambient_scale.Y; l[1].Z *= ambient_scale.Z;
			}
			l[2].X *= ambient_scale.X; l[2].Y *= ambient_scale.Y; l[2].Z *= ambient_scale.Z;
		}
	}

	// Transforms (Westwood convention, column vectors). Position = Projection * (WorldView * p), the same
	// two-step order as DXVK's fixed-function vertex shader.
	Matrix4x4 world;
	Matrix4x4 view;
	DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	if (!*projection_valid) {
		DX8Wrapper::Get_Transform(D3DTS_PROJECTION, *projection);
		*projection_valid = true;
	}
	const Matrix4x4 world_view = view * world;

	// Eye position from the rigid view matrix: eye = -R^T * t
	const Vector3 eye(
		-(view[0][0] * view[0][3] + view[1][0] * view[1][3] + view[2][0] * view[2][3]),
		-(view[0][1] * view[0][3] + view[1][1] * view[1][3] + view[2][1] * view[2][3]),
		-(view[0][2] * view[0][3] + view[1][2] * view[1][3] + view[2][2] * view[2][3]));

	// Fog parameters (DXVK: factor = saturate((end - depth) / (end - start)))
	const float fog_start = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART));
	const float fog_end = std::bit_cast<float>((unsigned)DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND));
	const float fog_range = fog_end - fog_start;
	const float fog_scale = (fabsf(fog_range) > 1e-6f) ? 1.0f / fog_range : 0.0f;
	const Vector4 fog_params(fog_start, fog_end, fog_scale, fog_on ? 1.0f : 0.0f);
	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: y = strength of the baked occlusion, only when the vertex buffer carries it (second colour)
	const Vector4 fog_mode(DX8Wrapper::Get_DX8_Render_State(D3DRS_RANGEFOGENABLE) ? 1.0f : 0.0f, ((fvf & D3DFVF_SPECULAR) != 0) ? _MeshLitMeshAO : 0.0f, 0.0f, 0.0f);

	DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, world);
	DX8Wrapper::Set_VS_Matrix(MESHLIT_VS_WORLD_VIEW, world_view);
	DX8Wrapper::Set_VS_Matrix(MESHLIT_VS_PROJECTION, *projection);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fog_params, 1);
	DX8Wrapper::Set_VS_Constants(MESHLIT_VS_FOG_MODE, &fog_mode, 1);

	// Pixel constants
	const bool has_vertex_color = (fvf & D3DFVF_DIFFUSE) != 0;
	Vector4 ps_globals[2];
	ps_globals[0] = MeshLit_Color(DX8Wrapper::Get_DX8_Render_State(D3DRS_AMBIENT));
	ps_globals[0].X *= ambient_scale.X; ps_globals[0].Y *= ambient_scale.Y; ps_globals[0].Z *= ambient_scale.Z;	// GeneralsX @feature dhaap 29/11/2026 balance
	ps_globals[1] = MeshLit_Color(DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGCOLOR));
	ps_globals[1].W = fog_on ? 1.0f : 0.0f;

	Vector3 diffuse;
	Vector3 ambient;
	Vector3 emissive;
	vmaterial->Get_Diffuse(&diffuse);
	vmaterial->Get_Ambient(&ambient);
	vmaterial->Get_Emissive(&emissive);
	Vector4 ps_material[MESHLIT_PS_HEMI + 2 - MESHLIT_PS_MATERIAL];
	ps_material[0].Set(diffuse.X, diffuse.Y, diffuse.Z, vmaterial->Get_Opacity());
	ps_material[1].Set(ambient.X, ambient.Y, ambient.Z, 1.0f);
	ps_material[2].Set(emissive.X, emissive.Y, emissive.Z, 0.0f);
	// D3D falls back to the material colour when the source vertex colour is missing
	ps_material[3].Set(
		(has_vertex_color && vmaterial->Get_Diffuse_Color_Source() == VertexMaterialClass::COLOR1) ? 1.0f : 0.0f,
		(has_vertex_color && vmaterial->Get_Ambient_Color_Source() == VertexMaterialClass::COLOR1) ? 1.0f : 0.0f,
		(has_vertex_color && vmaterial->Get_Emissive_Color_Source() == VertexMaterialClass::COLOR1) ? 1.0f : 0.0f,
		(shader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE) ? 1.0f : 0.0f);
	ps_material[4].Set(eye.X, eye.Y, eye.Z, MESHLIT_SPECULAR_STRENGTH);
	ps_material[5] = MESHLIT_SKY_TINT;
	ps_material[6] = MESHLIT_GROUND_TINT;

	DX8Wrapper::Set_PS_Constants(SM3_PS_AMBIENT, ps_globals, 2);
	DX8Wrapper::Set_PS_Constants(MESHLIT_PS_MATERIAL, ps_material, MESHLIT_PS_HEMI + 2 - MESHLIT_PS_MATERIAL);
	DX8Wrapper::Set_PS_Constants(MESHLIT_PS_LIGHTS, lights, MESHLIT_MAX_LIGHTS * MESHLIT_PS_LIGHT_STRIDE);
	if (detail) {
		// GeneralsX @feature dhaap 30/11/2026 without ModernNormalMaps the material variant gets no bump (bump strength 0, no sidecar)
		// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: untextured paint has no albedo to bump from (stage 0 may hold a stale texture)
		const Vector4 detail_params(_MeshLitCategoryTexel.X, _MeshLitCategoryTexel.Y,
			(_MeshLitNormalMaps && !_MeshLitCategoryUntexturedPaint) ? MESHLIT_BUMP_STRENGTH : 0.0f, sidecar ? 1.0f : 0.0f);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_DETAIL, &detail_params, 1);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_SPEC_MASK, &MESHLIT_SPEC_MASK, 1);
	}
	if (material) {
		// GeneralsX @feature dhaap 30/11/2026 ModernMaterials constants. Reflection colours follow the time-of-day ambient
		// (D3DRS_AMBIENT, balanced) with the MeshLit sky/ground tints plus a little of the main sun colour.
		const Vector4* sun = nullptr;
		for (int i = 0; i < MESHLIT_MAX_LIGHTS && sun == nullptr; ++i) {
			const Vector4* l = &lights[i * MESHLIT_PS_LIGHT_STRIDE];
			if ((sunLight >= 0) ? (i == sunLight) : (l[0].W == 0.0f && (l[1].X + l[1].Y + l[1].Z) > 0.0f)) sun = &l[1];
		}
		const Vector3 sun_col = sun ? Vector3(sun->X, sun->Y, sun->Z) : Vector3(0.0f, 0.0f, 0.0f);
		const Vector4& amb = ps_globals[0];
		Vector4 mat[4];
		mat[0].Set(_MeshLitCategoryStatic ? MESHLIT_MAT_METAL_STATIC : MESHLIT_MAT_METAL_DYNAMIC,
			_MeshLitCategoryStatic ? MESHLIT_MAT_PARALLAX_TEXELS : 0.0f,
			_MeshLitCategoryStatic ? 1.0f / MESHLIT_MAT_BASE_HEIGHT : 0.0f,
			_MeshLitBaseZ);
		mat[1].Set(amb.X * MESHLIT_SKY_TINT.X + sun_col.X * 0.30f, amb.Y * MESHLIT_SKY_TINT.Y + sun_col.Y * 0.30f,
			amb.Z * MESHLIT_SKY_TINT.Z + sun_col.Z * 0.30f, MESHLIT_MAT_RIM);
		mat[2].Set(amb.X * MESHLIT_GROUND_TINT.X * 0.7f + sun_col.X * 0.12f, amb.Y * MESHLIT_GROUND_TINT.Y * 0.7f + sun_col.Y * 0.12f,
			amb.Z * MESHLIT_GROUND_TINT.Z * 0.7f + sun_col.Z * 0.12f, MESHLIT_MAT_METAL_REFLECT);
		mat[3].Set(MESHLIT_MAT_WRAP, MESHLIT_MAT_SHEEN, MESHLIT_MAT_SPECULAR, MeshLit_Material_Debug());
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_MAT_CLASS, mat, 4);
		// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting (static meshes only; c45.x = 0 keeps the shader's old path)
		Vector4 facade[3];
		if (_MeshLitFacade && _MeshLitCategoryStatic) {
			facade[0].Set(MESHLIT_FACADE_DARKEN, 1.0f / MESHLIT_FACADE_HEIGHT, 1.0f / MESHLIT_FACADE_BOUNCE_HEIGHT, MESHLIT_FACADE_EDGE);
			facade[1].Set(sun_col.X * MESHLIT_FACADE_BOUNCE.X, sun_col.Y * MESHLIT_FACADE_BOUNCE.Y, sun_col.Z * MESHLIT_FACADE_BOUNCE.Z,
				MESHLIT_FACADE_TOP_LIFT);
			facade[2].Set(MESHLIT_FACADE_CONTACT, 1.0f / MESHLIT_FACADE_CONTACT_HEIGHT, 0.0f, 0.0f);
		} else {
			facade[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
			facade[1].Set(0.0f, 0.0f, 0.0f, 0.0f);
			facade[2].Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_FACADE, facade, 3);
		// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor (c48.x = 0 keeps the shader's old path)
		Vector4 team[2];
		// GeneralsX @bugfix dhaap 08/12/2026 not on infantry: a few pixels tall, the desaturated / coated paint read as one pale
		// salmon tone on every soldier (GLA RPG troopers looked like US infantry); infantry keeps the original saturated colour
		if (_MeshLitTeamColor && !(_MeshLitCategoryUnit && _MeshLitCategoryInfantry)) {
			// GeneralsX @feature dhaap 25/12/2026 the colour cuts (were 0.18 desaturation, 2.5 rim, 0.35 wear) come from ColourTune
			const ColourTune &colour = ColourTune::get();
			team[0].Set(MESHLIT_TEAM_DETAIL, colour.teamDesat, MESHLIT_TEAM_DARKEN, MESHLIT_TEAM_COAT_SPEC);
			team[1].Set(colour.teamWear, colour.teamRim, MESHLIT_TEAM_COAT_POWER, 0.0f);
		} else {
			team[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
			team[1].Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_TEAM, team, 2);
		// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact (c50.x = 0 keeps the shader's old path)
		Vector4 unit;
		if (_MeshLitCategoryUnit) {
			// GeneralsX @feature dhaap 08/12/2026 w = ModernUnitReveal unit mask (G-buffer class + 4); GeneralsX @feature dhaap
			// 09/12/2026 ModernReadability: only for objects of a playable side (civilian / neutral props keep the unit shading, no mask)
			unit.Set(UNIT_RIM, UNIT_METAL_REFLECT, UNIT_METAL_SPEC, _MeshLitPlayerUnit ? 1.0f : 0.0f);
		} else {
			unit.Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_UNIT, &unit, 1);
		// GeneralsX @feature dhaap 07/12/2026 ModernReflections (c51.x = 0 keeps the shader's old path)
		if (envCube) {
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_ENV, _MeshLitEnvParams, 2);
		} else {
			const Vector4 off[2] = { Vector4(0.0f, 0.0f, 0.0f, 0.0f), Vector4(0.0f, 0.0f, 0.0f, 0.0f) };
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_ENV, off, 2);
		}
		// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (c53.x = 0 keeps the shader's old path)
		const Vector4 specAA = _MeshLitSpecularAA ? Vector4(MESHLIT_SPEC_AA_SCALE, MESHLIT_SPEC_AA_CLAMP, MESHLIT_SPEC_AA_ENV, 0.0f) :
			Vector4(0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_SPEC_AA, &specAA, 1);
		// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps (c54.x = 0 keeps the shader's albedo estimate)
		const Vector4 pbr = rmaMap ? Vector4(MESHLIT_PBR_WEIGHT, MESHLIT_PBR_ROUGH, MESHLIT_PBR_METAL, MESHLIT_PBR_AO) :
			Vector4(0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_PBR, &pbr, 1);
		// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay (c55.x = 0: no window glow)
		const Vector4 nightWin = (_MeshLitCategoryNightTex == 1) ? Vector4(_MeshLitNightWindows, 0.30f, 0.62f, 0.0f) :
			(_MeshLitCategoryNightTex == 2) ? Vector4(_MeshLitNightWindows * 0.7f, 0.78f, 0.92f, 1.0f) : Vector4(0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_NIGHT_WIN, &nightWin, 1);
		// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage (c56.x = c56.y = 0: unchanged). Sync time (frozen with the game) wrapped so the
		// shader's flicker noise keeps precision; w = 1 on static textures (buildings), 0 on unit / hulk textures.
		const float battleTime = (float)(WW3D::Get_Sync_Time() % 600000u) * 0.001f;
		const Vector4 battle(_MeshLitBattleChar, _MeshLitBattleEmber, battleTime, _MeshLitCategoryStatic ? 1.0f : 0.0f);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_BATTLE, &battle, 1);
		// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation (c57 = 1,1,1: unchanged)
		// GeneralsX @feature dhaap 12/12/2026 ModernPBRMaps: w = 1 GGX / Smith specular lobe (dev GX_GGX=0 keeps Blinn-Phong for A/B)
		static const bool s_ggxOff = getenv("GX_GGX") != nullptr && atoi(getenv("GX_GGX")) == 0;
		const Vector4 variation(_MeshLitVariation[0], _MeshLitVariation[1], _MeshLitVariation[2], (_MeshLitPBRMaps && !s_ggxOff) ? 1.0f : 0.0f);
		DX8Wrapper::Set_PS_Constants(MESHLIT_PS_VARIATION, &variation, 1);
		// GeneralsX @bugfix dhaap 24/12/2026 fog of war (ShroudObject.hlsli)
		if (_MeshLitShrouded) {
			if (!_MeshLitShroudBound) {
				DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_SHROUD, _MeshLitShroudTex);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_SHROUD, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_SHROUD, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_SHROUD, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_SHROUD, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_SHROUD, D3DTSS_MIPFILTER, D3DTEXF_NONE);
				_MeshLitShroudBound = true;
			}
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_SHROUD, _MeshLitShroudParams, 5);
		} else {
			const Vector4 off(0.0f, 0.0f, 0.0f, 0.0f);
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_SHROUD, &off, 1);
		}
		// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage (c110.x = 0: no holes, the old path)
		{
			const int n = (_MeshLitHoles != nullptr) ? std::min(_MeshLitHoleCount, (int)MESHLIT_MAX_HOLES) : 0;
			static const float holeDbg = (getenv("GX_HOLE_DEBUG") && atoi(getenv("GX_HOLE_DEBUG")) > 0) ? (float)atoi(getenv("GX_HOLE_DEBUG")) : 0.0f;	// dev: holes drawn magenta
			const int nc = (_MeshLitChips != nullptr) ? std::min(_MeshLitChipCount, (int)MESHLIT_MAX_CHIPS) : 0;
			const Vector4 info((float)n, holeDbg, (float)nc, _MeshLitMarkedWall ? 1.0f : 0.0f);	// GeneralsX @bugfix dhaap 26/12/2026 w: wall texture blended over a reflection
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_HOLES, &info, 1);
			if (n > 0) {
				Vector4 hp[MESHLIT_MAX_HOLES], hn[MESHLIT_MAX_HOLES];
				for (int h = 0; h < n; ++h) {
					const float *f = _MeshLitHoles + h * 8;
					hp[h].Set(f[0], f[1], f[2], f[3]);
					hn[h].Set(f[4], f[5], f[6], f[7]);
				}
				DX8Wrapper::Set_PS_Constants(MESHLIT_PS_HOLES + 1, hp, n);
				DX8Wrapper::Set_PS_Constants(MESHLIT_PS_HOLES + 1 + MESHLIT_MAX_HOLES, hn, n);
			}
			// four marks per register set: x, y, z, 1 / radius^2 (unused slots far away)
			auto packSets = [](const float *f, int stride, int count, int sets, Vector4 *out) {
				for (int m = 0; m < sets * 4; ++m) {
					Vector4 *g = out + (m / 4) * 4;
					const bool used = m < count;
					g[0][m % 4] = used ? f[m * stride] : 1.0e6f;
					g[1][m % 4] = used ? f[m * stride + 1] : 1.0e6f;
					g[2][m % 4] = used ? f[m * stride + 2] : 1.0e6f;
					g[3][m % 4] = used ? 1.0f / (f[m * stride + 3] * f[m * stride + 3]) : 1.0f;
				}
			};
			if (nc > 0) {
				Vector4 cp[MESHLIT_MAX_CHIPS];
				packSets(_MeshLitChips, 4, nc, MESHLIT_MAX_CHIPS / 4, cp);
				DX8Wrapper::Set_PS_Constants(MESHLIT_PS_CHIPS, cp, MESHLIT_MAX_CHIPS);
			}
			if (n > 0) {
				Vector4 hg[MESHLIT_MAX_HOLES];
				packSets(_MeshLitHoles, 8, n, MESHLIT_MAX_HOLES / 4, hg);
				DX8Wrapper::Set_PS_Constants(MESHLIT_PS_HOLE_SETS, hg, MESHLIT_MAX_HOLES);
			}
		}
		// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction (c170.w = 0: nothing carved)
		if (_MeshLitVoxelTex != nullptr && _MeshLitVoxelParams != nullptr) {
			DX8Wrapper::Set_DX8_Texture(MESHLIT_SAMPLER_VOXEL, (IDirect3DBaseTexture8*)_MeshLitVoxelTex);
			if (!_MeshLitVoxelBound) {
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(MESHLIT_SAMPLER_VOXEL, D3DTSS_MIPFILTER, D3DTEXF_NONE);
				_MeshLitVoxelBound = true;
			}
			// c170.w: the sign VFACE has on front faces (D3D calls clockwise the front; the meshes are counter-clockwise unless mirrored)
			Vector4 vox[5];
			memcpy(vox, _MeshLitVoxelParams, sizeof(vox));
			vox[4].W = ShaderClass::Is_Backface_Culling_Inverted() ? 1.0f : -1.0f;
if (shader.Get_Cull_Mode() == ShaderClass::CULL_MODE_DISABLE) vox[4].W *= 2.0f;	// drawn two-sided anyway (fences, flags): no inner side
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_VOXEL, vox, 5);
		} else {
			const Vector4 off[5] = { Vector4(0, 0, 0, 0), Vector4(0, 0, 0, 0), Vector4(0, 0, 0, 0), Vector4(1, 1, 1, 0), Vector4(1, 1, 1, 0) };
			DX8Wrapper::Set_PS_Constants(MESHLIT_PS_VOXEL, off, 5);
		}
	}
	if (sunShadows) {
		SunShadowMapClass::Apply_Receiver();
	}
	return true;
}

// helper data structure
class PolyRemover : public MultiListObjectClass
{
public:
	DX8TextureCategoryClass *	src;
	DX8TextureCategoryClass *	dest;
	DX8PolygonRendererClass *  pr;
};

typedef MultiListClass<PolyRemover>			PolyRemoverList;
typedef MultiListIterator<PolyRemover>		PolyRemoverListIterator;

#define VERTEX_BUFFER_OVERFLOW	0xffff		//'Generals' flag to signal when a mesh didn't fit in streaming vertex buffer.

/**
** PolyRenderTaskClass
** This is a record of a polyrendere that needs to be rendered
** for this frame.  Since MeshClass instances can share meshmodels
** (and therefore their dx8 polygon renderers) this record contains
** a pointer to the polygon renderer and the MeshClass instance that
** it is being rendered for.
*/
class PolyRenderTaskClass : public AutoPoolClass<PolyRenderTaskClass, 256>
{
public:
	PolyRenderTaskClass(DX8PolygonRendererClass * p_renderer,MeshClass * p_mesh) :
		Renderer(p_renderer),
		Mesh(p_mesh),
		NextVisible(nullptr)
	{
		WWASSERT(Renderer != nullptr);
		WWASSERT(Mesh != nullptr);
		Mesh->Add_Ref();
	}

	~PolyRenderTaskClass()
	{
		Mesh->Release_Ref();
	}

	DX8PolygonRendererClass *	Peek_Polygon_Renderer()							{ return Renderer; }
	MeshClass *						Peek_Mesh()											{ return Mesh; }

	PolyRenderTaskClass *		Get_Next_Visible()									{ return NextVisible; }
	void								Set_Next_Visible(PolyRenderTaskClass * prtc)		{ NextVisible = prtc; }

protected:

	DX8PolygonRendererClass *	Renderer;
	MeshClass *						Mesh;
	PolyRenderTaskClass *		NextVisible;

};

DEFINE_AUTO_POOL(PolyRenderTaskClass, 256);

/**
** MatPassTaskClass
** This is the record of a material pass that needs to be rendered on
** a particular mesh.  These are linked into the FVF container which
** contains the mesh model.  They are also pooled to remove memory
** allocation overhead.
*/
class MatPassTaskClass : public AutoPoolClass<MatPassTaskClass, 256>
{
public:
	MatPassTaskClass(MaterialPassClass * pass,MeshClass * mesh) :
		MaterialPass(pass),
		Mesh(mesh),
		NextVisible(nullptr)
	{
		WWASSERT(MaterialPass != nullptr);
		WWASSERT(Mesh != nullptr);
		MaterialPass->Add_Ref();
		Mesh->Add_Ref();
	}

	~MatPassTaskClass()
	{
		MaterialPass->Release_Ref();
		Mesh->Release_Ref();
	}

	MaterialPassClass *	Peek_Material_Pass()							{ return MaterialPass; }
	MeshClass *				Peek_Mesh()										{ return Mesh; }

	MatPassTaskClass *	Get_Next_Visible()								{ return NextVisible; }
	void						Set_Next_Visible(MatPassTaskClass * mpr)		{ NextVisible = mpr; }

private:

	MaterialPassClass *	MaterialPass;
	MeshClass *				Mesh;
	MatPassTaskClass *	NextVisible;
};

DEFINE_AUTO_POOL(MatPassTaskClass, 256);


// ----------------------------------------------------------------------------


inline static bool Equal_Material(const VertexMaterialClass* mat1,const VertexMaterialClass* mat2)
{
	int crc0 = mat1 ? mat1->Get_CRC() : 0;
	int crc1 = mat2 ? mat2->Get_CRC() : 0;
	return (crc0 == crc1);
}


DX8TextureCategoryClass::DX8TextureCategoryClass(
	DX8FVFCategoryContainer* container_,
	TextureClass** texs,
	ShaderClass shd,
	VertexMaterialClass* mat,
	int pass_)
	:
	pass(pass_),
	shader(shd),
	render_task_head(nullptr),
	material(mat),
	container(container_)
{
	WWASSERT(pass>=0);
	WWASSERT(pass<DX8FVFCategoryContainer::MAX_PASSES);

	for (int a=0;a<MeshMatDescClass::MAX_TEX_STAGES;++a)
	{
		textures[a]=nullptr;
		REF_PTR_SET(textures[a],texs[a]);
	}

	if (material) material->Add_Ref();
}

DX8TextureCategoryClass::~DX8TextureCategoryClass()
{
	// Unregistering the mesh where polygon renderers are connected to kills all polygon renderers
	while (DX8PolygonRendererClass* p_renderer=PolygonRendererList.Get_Head()) {
		TheDX8MeshRenderer.Unregister_Mesh_Type(p_renderer->Get_Mesh_Model_Class());
	}
	for (int a=0;a<MeshMatDescClass::MAX_TEX_STAGES;++a)
	{
		REF_PTR_RELEASE(textures[a]);
	}

	REF_PTR_RELEASE(material);

	DEBUG_ASSERTCRASH(render_task_head == nullptr, ("~DX8TextureCategoryClass: Leaking render tasks"));
}

void DX8TextureCategoryClass::Add_Render_Task(DX8PolygonRendererClass * p_renderer,MeshClass * p_mesh)
{
	PolyRenderTaskClass * new_prt = new PolyRenderTaskClass(p_renderer,p_mesh);
	new_prt->Set_Next_Visible(render_task_head);
	render_task_head = new_prt;

	container->Add_Visible_Texture_Category(this,pass);
}

void DX8TextureCategoryClass::Add_Polygon_Renderer(DX8PolygonRendererClass* p_renderer,DX8PolygonRendererClass* add_after_this)
{
	WWASSERT(p_renderer!=nullptr);
	WWASSERT(!PolygonRendererList.Contains(p_renderer));

	if (add_after_this != nullptr) {
		bool res = PolygonRendererList.Add_After(p_renderer,add_after_this,false);
		(void)res;
		WWASSERT(res);
	} else {
		PolygonRendererList.Add(p_renderer);
	}

	p_renderer->Set_Texture_Category(this);
}

void DX8TextureCategoryClass::Remove_Polygon_Renderer(DX8PolygonRendererClass* p_renderer)
{
	PolygonRendererList.Remove(p_renderer);
	p_renderer->Set_Texture_Category(nullptr);
	if (PolygonRendererList.Peek_Head() == nullptr) {
		container->Remove_Texture_Category(this);
		texture_category_delete_list.Add_Tail(this);
	}
}


void DX8FVFCategoryContainer::Remove_Texture_Category(DX8TextureCategoryClass* tex_category)
{
	unsigned pass=0;
	for (;pass<passes;++pass) {
		texture_category_list[pass].Remove(tex_category);
	}
	for (pass=0; pass<passes; pass++) {
		// If any of the texture category lists has anything in it, no need to delete this container
		if (texture_category_list[pass].Peek_Head() != nullptr) return;
	}
	fvf_category_container_delete_list.Add_Tail(this);
}

void DX8FVFCategoryContainer::Add_Visible_Material_Pass(MaterialPassClass * pass,MeshClass * mesh)
{
	// GeneralsX @feature dhaap 27/11/2026 keep this mesh's base pass fixed function (identical depth for the pass)
	MeshLit_Note_Material_Pass(mesh, pass);

	MatPassTaskClass * new_mpr = new MatPassTaskClass(pass,mesh);

	if (visible_matpass_head == nullptr) {
		WWASSERT(visible_matpass_tail == nullptr);
		visible_matpass_head = new_mpr;
	} else {
		WWASSERT(visible_matpass_tail != nullptr);
		visible_matpass_tail->Set_Next_Visible(new_mpr);
	}

	visible_matpass_tail = new_mpr;
	AnythingToRender=true;
}

void DX8FVFCategoryContainer::Render_Procedural_Material_Passes()
{
	// additional passes
	MatPassTaskClass * mpr = visible_matpass_head;
	MatPassTaskClass * last_mpr = nullptr;
   	bool renderTasksRemaining=false;

	while (mpr != nullptr) {
		SNAPSHOT_SAY(("Render_Procedural_Material_Pass"));

   		MeshClass * mesh = mpr->Peek_Mesh();

   		if (mesh->Get_Base_Vertex_Offset() == VERTEX_BUFFER_OVERFLOW)	//check if this mesh is valid
   		{
	        //skip this mesh so it gets rendered later after vertices are filled in.
	        last_mpr = mpr;
   			mpr = mpr->Get_Next_Visible();
   			renderTasksRemaining = true;
   			continue;
   		}

		mpr->Peek_Mesh()->Render_Material_Pass(mpr->Peek_Material_Pass(),index_buffer);
		MatPassTaskClass * next_mpr = mpr->Get_Next_Visible();

		// remove from list, then delete
		if (last_mpr == nullptr) {
			visible_matpass_head = next_mpr;
		} else {
	       last_mpr->Set_Next_Visible(next_mpr);
	    }

		delete mpr;
		mpr = next_mpr;
	}

	visible_matpass_tail = renderTasksRemaining ? last_mpr : nullptr;
}

void DX8RigidFVFCategoryContainer::Add_Delayed_Visible_Material_Pass(MaterialPassClass * pass, MeshClass * mesh)
{
	// GeneralsX @feature dhaap 27/11/2026 keep this mesh's base pass fixed function (identical depth for the pass)
	MeshLit_Note_Material_Pass(mesh, pass);

	MatPassTaskClass * new_mpr = new MatPassTaskClass(pass,mesh);

	if (delayed_matpass_head == nullptr) {
		WWASSERT(delayed_matpass_tail == nullptr);
		delayed_matpass_head = new_mpr;
	} else {
		WWASSERT(delayed_matpass_tail != nullptr);
		delayed_matpass_tail->Set_Next_Visible(new_mpr);
	}

	delayed_matpass_tail = new_mpr;
	AnyDelayedPassesToRender=true;
}

void DX8RigidFVFCategoryContainer::Render_Delayed_Procedural_Material_Passes()
{
	if (!Any_Delayed_Passes_To_Render()) return;
	AnyDelayedPassesToRender=false;

	DX8Wrapper::Set_Vertex_Buffer(vertex_buffer);
	DX8Wrapper::Set_Index_Buffer(index_buffer,0);

	SNAPSHOT_SAY(("DX8RigidFVFCategoryContainer::Render_Delayed_Procedural_Material_Passes()"));

	// additional passes
	MatPassTaskClass * mpr = delayed_matpass_head;
	while (mpr != nullptr) {

		mpr->Peek_Mesh()->Render_Material_Pass(mpr->Peek_Material_Pass(),index_buffer);
		MatPassTaskClass * next_mpr = mpr->Get_Next_Visible();

		delete mpr;
		mpr = next_mpr;
	}

	delayed_matpass_head = delayed_matpass_tail = nullptr;
}


void DX8TextureCategoryClass::Log(bool only_visible)
{
#ifdef ENABLE_CATEGORY_LOG
	StringClass work(255,true);
	work.Format("	DX8TextureCategoryClass");

	StringClass work2(255,true);
	for (int stage=0;stage<MeshMatDescClass::MAX_TEX_STAGES;++stage) {
		work2.Format("\n	texture[%d]: %x (%s)", stage, textures[stage], textures[stage] ? textures[stage]->Get_Name() : "-");
		work+=work2;
	}
	work2.Format("\n	material: %x (%s)\n	shader: %x", material, material ? material->Get_Name() : "-", shader);
	work+=work2;
	WWDEBUG_SAY(("%s", work.str()));

	WWDEBUG_SAY(("\t%8s %8s %6s %6s %6s %5s %s",
		"idx_cnt",
		"poly_cnt",
		"i_offs",
		"min_vi",
		"vi_rng",
		"ident",
		"name"));

	DX8PolygonRendererListIterator it(&PolygonRendererList);
	while (!it.Is_Done()) {

		DX8PolygonRendererClass* p_renderer = it.Peek_Obj();

		PolyRenderTaskClass * prtc=render_task_head;
		while (prtc) {
			if (prtc->Peek_Polygon_Renderer()==p_renderer) break;
			prtc = prtc->Get_Next_Visible();
		}

		if (prtc != nullptr) {
			WWDEBUG_SAY(("+"));
			p_renderer->Log();
		} else {
			if (!only_visible) {
				WWDEBUG_SAY(("-"));
				p_renderer->Log();
			}
		}
		it.Next();
	}
#endif
}

// ----------------------------------------------------------------------------

DX8FVFCategoryContainer::DX8FVFCategoryContainer(unsigned FVF_,bool sorting_)
	:
	FVF(FVF_),
	sorting(sorting_),
	visible_matpass_head(nullptr),
	visible_matpass_tail(nullptr),
	index_buffer(nullptr),
	used_indices(0),
	passes(MAX_PASSES),
	uv_coordinate_channels(0),
	AnythingToRender(false),
	AnyDelayedPassesToRender(false)
{
	if ((FVF&D3DFVF_TEX1)==D3DFVF_TEX1) uv_coordinate_channels=1;
	if ((FVF&D3DFVF_TEX2)==D3DFVF_TEX2) uv_coordinate_channels=2;
	if ((FVF&D3DFVF_TEX3)==D3DFVF_TEX3) uv_coordinate_channels=3;
	if ((FVF&D3DFVF_TEX4)==D3DFVF_TEX4) uv_coordinate_channels=4;
	if ((FVF&D3DFVF_TEX5)==D3DFVF_TEX5) uv_coordinate_channels=5;
	if ((FVF&D3DFVF_TEX6)==D3DFVF_TEX6) uv_coordinate_channels=6;
	if ((FVF&D3DFVF_TEX7)==D3DFVF_TEX7) uv_coordinate_channels=7;
	if ((FVF&D3DFVF_TEX8)==D3DFVF_TEX8) uv_coordinate_channels=8;
}

// ----------------------------------------------------------------------------

DX8FVFCategoryContainer::~DX8FVFCategoryContainer()
{
	REF_PTR_RELEASE(index_buffer);

	for (unsigned p=0;p<passes;++p) {
		while (DX8TextureCategoryClass * tex = texture_category_list[p].Remove_Head()) {
			delete tex;
		}
	}
}

// ----------------------------------------------------------------------------

DX8TextureCategoryClass* DX8FVFCategoryContainer::Find_Matching_Texture_Category(
	TextureClass* texture,
	unsigned pass,
	unsigned stage,
	DX8TextureCategoryClass* ref_category)
{
	// Find texture category which matches ref_category's properties but has 'texture' on given pass and stage.
	DX8TextureCategoryClass* dest_tex_category=nullptr;
	TextureCategoryListIterator dest_it(&texture_category_list[pass]);
	while (!dest_it.Is_Done()) {
		if (dest_it.Peek_Obj()->Peek_Texture(stage)==texture) {
			// Compare all stage's textures
			dest_tex_category=dest_it.Peek_Obj();
			bool all_textures_same = true;
			for (unsigned int s = 0; s < MeshMatDescClass::MAX_TEX_STAGES; s++) {
				if (stage!=s) {
					all_textures_same = all_textures_same && (dest_tex_category->Peek_Texture(s) == ref_category->Peek_Texture(s));
				}
			}
			if (all_textures_same &&
				Equal_Material(dest_tex_category->Peek_Material(),ref_category->Peek_Material()) &&
				dest_tex_category->Get_Shader()==ref_category->Get_Shader()) {
				return dest_tex_category;
			}
		}
		dest_it.Next();
	}
	return nullptr;
}

DX8TextureCategoryClass* DX8FVFCategoryContainer::Find_Matching_Texture_Category(
		VertexMaterialClass* vmat,
		unsigned pass,
		DX8TextureCategoryClass* ref_category)
{
	// Find texture category which matches ref_category's properties but has 'vmat' on given pass
	DX8TextureCategoryClass* dest_tex_category=nullptr;
	TextureCategoryListIterator dest_it(&texture_category_list[pass]);
	while (!dest_it.Is_Done()) {
		if (Equal_Material(dest_it.Peek_Obj()->Peek_Material(),vmat)) {
			// Compare all stage's textures
			dest_tex_category=dest_it.Peek_Obj();
			bool all_textures_same = true;
			for (unsigned int s = 0; s < MeshMatDescClass::MAX_TEX_STAGES; s++)
				all_textures_same = all_textures_same && (dest_tex_category->Peek_Texture(s) == ref_category->Peek_Texture(s));
			if (all_textures_same &&
				dest_tex_category->Get_Shader()==ref_category->Get_Shader()) {
				return dest_tex_category;
			}
		}
		dest_it.Next();
	}
	return nullptr;
}

void DX8FVFCategoryContainer::Change_Polygon_Renderer_Texture(
	DX8PolygonRendererList& polygon_renderer_list,
	TextureClass* texture,
	TextureClass* new_texture,
	unsigned pass,
	unsigned stage)
{
	WWASSERT(pass<passes);

	PolyRemoverList prl;

	bool foundtexture=false;

	if (texture==new_texture) return;

	// Find source texture category, then find all polygon renderers who belong to that category
	// and move them to destination category.
	TextureCategoryListIterator src_it(&texture_category_list[pass]);
	while (!src_it.Is_Done()) {
		DX8TextureCategoryClass* src_tex_category=src_it.Peek_Obj();
		if (src_tex_category->Peek_Texture(stage)==texture) {
			foundtexture=true;
			DX8PolygonRendererListIterator poly_it(&polygon_renderer_list);
			while (!poly_it.Is_Done()) {
				// If source texture category contains polygon renderer, move to destination category
				DX8PolygonRendererClass* polygon_renderer=poly_it.Peek_Obj();
				DX8TextureCategoryClass *prc=polygon_renderer->Get_Texture_Category();

				if (prc==src_tex_category) {
					DX8TextureCategoryClass* dest_tex_category=Find_Matching_Texture_Category(new_texture,pass,stage,src_tex_category);

					if (!dest_tex_category) {
						TextureClass * tmp_textures[MeshMatDescClass::MAX_TEX_STAGES];
						for (int s=0;s<MeshMatDescClass::MAX_TEX_STAGES;++s) {
							tmp_textures[s]=src_tex_category->Peek_Texture(s);
						}
						tmp_textures[stage]=new_texture;

						DX8TextureCategoryClass * new_tex_category=W3DNEW DX8TextureCategoryClass(
							this,
							tmp_textures,
							src_tex_category->Get_Shader(),
							const_cast<VertexMaterialClass*>(src_tex_category->Peek_Material()),
							pass);

						/*
						** Add the texture category object into the list, immediately after any existing
						** texture category object which uses the same texture.  This will result in
						** the list always having matching texture categories next to each other.
						*/
						bool found_similar_category = false;
						TextureCategoryListIterator tex_it(&texture_category_list[pass]);
						while (!tex_it.Is_Done()) {
							// Categorize according to first stage's texture for now
							if (tex_it.Peek_Obj()->Peek_Texture(0) == tmp_textures[0]) {
								texture_category_list[pass].Add_After(new_tex_category,tex_it.Peek_Obj());
								found_similar_category = true;
								break;
							}
							tex_it.Next();
						}

						if (!found_similar_category) {
							texture_category_list[pass].Add_Tail(new_tex_category);
						}
						dest_tex_category=new_tex_category;
					}
					PolyRemover *rem=W3DNEW PolyRemover;
					rem->src=src_tex_category;
					rem->dest=dest_tex_category;
					rem->pr=polygon_renderer;
					prl.Add(rem);
				}
				poly_it.Next();
			}
		}
		else
			// quit loop if we've got a texture change
			if (foundtexture) break;
		src_it.Next();
	}

	PolyRemoverListIterator prli(&prl);

	while (!prli.Is_Done())
	{
		PolyRemover *rem=prli.Peek_Obj();
		rem->src->Remove_Polygon_Renderer(rem->pr);
		rem->dest->Add_Polygon_Renderer(rem->pr);
		prli.Remove_Current_Object();
		delete rem;
	}
}

void DX8FVFCategoryContainer::Change_Polygon_Renderer_Material(
		DX8PolygonRendererList& polygon_renderer_list,
		VertexMaterialClass* vmat,
		VertexMaterialClass* new_vmat,
		unsigned pass)
{
	WWASSERT(pass<passes);

	PolyRemoverList prl;

	bool foundtexture=false;

	if (vmat==new_vmat) return;

	// Find source texture category, then find all polygon renderers who belong to that category
	// and move them to destination category.
	TextureCategoryListIterator src_it(&texture_category_list[pass]);
	while (!src_it.Is_Done()) {
		DX8TextureCategoryClass* src_tex_category=src_it.Peek_Obj();
		if (src_tex_category->Peek_Material()==vmat) {
			DX8PolygonRendererListIterator poly_it(&polygon_renderer_list);
			while (!poly_it.Is_Done()) {
				// If source texture category contains polygon renderer, move to destination category
				DX8PolygonRendererClass* polygon_renderer=poly_it.Peek_Obj();
				DX8TextureCategoryClass *prc=polygon_renderer->Get_Texture_Category();
				if (prc==src_tex_category) {
					foundtexture=true;
					DX8TextureCategoryClass* dest_tex_category=Find_Matching_Texture_Category(new_vmat,pass,src_tex_category);

					if (!dest_tex_category) {
						TextureClass * tmp_textures[MeshMatDescClass::MAX_TEX_STAGES];
						for (int s=0;s<MeshMatDescClass::MAX_TEX_STAGES;++s) {
							tmp_textures[s]=src_tex_category->Peek_Texture(s);
						}

						DX8TextureCategoryClass * new_tex_category=W3DNEW DX8TextureCategoryClass(
							this,
							tmp_textures,
							src_tex_category->Get_Shader(),
							const_cast<VertexMaterialClass*>(new_vmat),
							pass);

						/*
						** Add the texture category object into the list, immediately after any existing
						** texture category object which uses the same texture.  This will result in
						** the list always having matching texture categories next to each other.
						*/
						bool found_similar_category = false;
						TextureCategoryListIterator tex_it(&texture_category_list[pass]);
						while (!tex_it.Is_Done()) {
							// Categorize according to first stage's texture for now
							if (tex_it.Peek_Obj()->Peek_Texture(0) == tmp_textures[0]) {
								texture_category_list[pass].Add_After(new_tex_category,tex_it.Peek_Obj());
								found_similar_category = true;
								break;
							}
							tex_it.Next();
						}

						if (!found_similar_category) {
							texture_category_list[pass].Add_Tail(new_tex_category);
						}
						dest_tex_category=new_tex_category;
					}
					PolyRemover *rem=W3DNEW PolyRemover;
					rem->src=src_tex_category;
					rem->dest=dest_tex_category;
					rem->pr=polygon_renderer;
					prl.Add(rem);
				}
				poly_it.Next();
			}
		}
		else
			if (foundtexture) break;
		src_it.Next();
	}

	PolyRemoverListIterator prli(&prl);

	while (!prli.Is_Done())
	{
		PolyRemover *rem=prli.Peek_Obj();
		rem->src->Remove_Polygon_Renderer(rem->pr);
		rem->dest->Add_Polygon_Renderer(rem->pr);
		prli.Remove_Current_Object();
		delete rem;
	}
}

// ----------------------------------------------------------------------------

unsigned DX8FVFCategoryContainer::Define_FVF(MeshModelClass* mmc,bool enable_lighting)
{
	if ((!!mmc->Get_Flag(MeshGeometryClass::SORT)) && WW3D::Is_Sorting_Enabled()) {
		return dynamic_fvf_type;
	}

	unsigned fvf=D3DFVF_XYZ;

	int tex_coord_count=mmc->Get_UV_Array_Count();

	if (mmc->Get_Color_Array(0,false)) {
		fvf|=D3DFVF_DIFFUSE;
	}
	if (mmc->Get_Color_Array(1,false)) {
		fvf|=D3DFVF_SPECULAR;
	}

	switch (tex_coord_count) {
	default:
	case 0:
		break;
	case 1: fvf|=D3DFVF_TEX1; break;
	case 2: fvf|=D3DFVF_TEX2; break;
	case 3: fvf|=D3DFVF_TEX3; break;
	case 4: fvf|=D3DFVF_TEX4; break;
	case 5: fvf|=D3DFVF_TEX5; break;
	case 6: fvf|=D3DFVF_TEX6; break;
	case 7: fvf|=D3DFVF_TEX7; break;
	case 8: fvf|=D3DFVF_TEX8; break;
	}

	if (!mmc->Needs_Vertex_Normals()) {
		//enable_lighting || mmc->Get_Flag(MeshModelClass::PRELIT_MASK)) {
		return fvf;
	}

	fvf|=D3DFVF_NORMAL;	// Realtime-lit
	return fvf;
}

// ----------------------------------------------------------------------------

DX8RigidFVFCategoryContainer::DX8RigidFVFCategoryContainer(unsigned FVF,bool sorting_)
	:
	DX8FVFCategoryContainer(FVF,sorting_),
	vertex_buffer(nullptr),
	used_vertices(0),
	delayed_matpass_head(nullptr),
	delayed_matpass_tail(nullptr)
{
}

// ----------------------------------------------------------------------------

DX8RigidFVFCategoryContainer::~DX8RigidFVFCategoryContainer()
{
	REF_PTR_RELEASE(vertex_buffer);
}

// ----------------------------------------------------------------------------

void DX8RigidFVFCategoryContainer::Log(bool only_visible)
{
#ifdef ENABLE_CATEGORY_LOG
	WWDEBUG_SAY(("DX8RigidFVFCategoryContainer --------------"));
	if (vertex_buffer) {
		StringClass fvfname(255,true);
		vertex_buffer->FVF_Info().Get_FVF_Name(fvfname);
		WWDEBUG_SAY(("VB size (used/total): %d/%d FVF: %s",used_vertices,vertex_buffer->Get_Vertex_Count(),fvfname.str()));
	}
	else {
		WWDEBUG_SAY(("EMPTY VB"));
	}
	if (index_buffer) {
		WWDEBUG_SAY(("IB size (used/total): %d/%d",used_indices,index_buffer->Get_Index_Count()));
	}
	else {
		WWDEBUG_SAY(("EMPTY IB"));
	}

	for (unsigned p=0;p<passes;++p) {
		WWDEBUG_SAY(("Pass: %d",p));

		TextureCategoryListIterator it(&texture_category_list[p]);
		while (!it.Is_Done()) {
			it.Peek_Obj()->Log(only_visible);
			it.Next();
		}
	}
#endif
}

// ----------------------------------------------------------------------------
//
// Generic render function for rigid meshes
//
// ----------------------------------------------------------------------------

void DX8RigidFVFCategoryContainer::Render()
{
	if (!Anything_To_Render()) return;
	AnythingToRender=false;

	DX8Wrapper::Set_Vertex_Buffer(vertex_buffer);
	DX8Wrapper::Set_Index_Buffer(index_buffer,0);

	SNAPSHOT_SAY(("DX8RigidFVFCategoryContainer::Render()"));
	for (unsigned p=0;p<passes;++p) {
		SNAPSHOT_SAY(("Pass: %d",p));
		while (DX8TextureCategoryClass * tex = visible_texture_category_list[p].Remove_Head()) {
			tex->Render();
		}
	}

	Render_Procedural_Material_Passes();
}

// ----------------------------------------------------------------------------

bool DX8RigidFVFCategoryContainer::Check_If_Mesh_Fits(MeshModelClass* mmc)
{
	if (!vertex_buffer) return true;	// No VB created - mesh will fit as a new vb will be created when inserting
	unsigned required_vertices=mmc->Get_Vertex_Count();
	unsigned available_vertices=vertex_buffer->Get_Vertex_Count()-used_vertices;
	unsigned required_polygons=mmc->Get_Polygon_Count();
	if (mmc->Get_Gap_Filler()) {
		required_polygons+=mmc->Get_Gap_Filler()->Get_Polygon_Count();
	}
	required_polygons+=mmc->Get_Stock_Polygon_Count();	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: authored triangles too
	unsigned required_indices=required_polygons*3*mmc->Get_Pass_Count();
	unsigned available_indices=index_buffer->Get_Index_Count()-used_indices;
	if (
		required_vertices<=available_vertices &&
		(required_indices)<=available_indices) {
		return true;
	}
	return false;
}

// ----------------------------------------------------------------------------

class Vertex_Split_Table
{
	MeshModelClass* mmc;
	bool npatch_enable;
	unsigned polygon_count;
	TriIndex* polygon_array;

	bool allocated_polygon_array;

public:
	Vertex_Split_Table(MeshModelClass* mmc_)
		:
		mmc(mmc_),
		npatch_enable(false),
		allocated_polygon_array(false)
	{
		if (DX8Wrapper::Get_Current_Caps()->Support_NPatches() && mmc->Needs_Vertex_Normals()) {
			if (mmc->Get_Flag(MeshGeometryClass::ALLOW_NPATCHES)) {
				npatch_enable=true;
			}
		}

		const GapFillerClass* gap_filler=mmc->Get_Gap_Filler();
		polygon_count=mmc->Get_Polygon_Count();
		if (gap_filler) polygon_count+=gap_filler->Get_Polygon_Count();
//		if (mmc->Get_Gap_Filler_Polygon_Count()) {
			allocated_polygon_array=true;
			polygon_array=W3DNEWARRAY TriIndex[polygon_count];
			memcpy(
				polygon_array,
				mmc->Get_Polygon_Array(),
				mmc->Get_Polygon_Count()*sizeof(TriIndex));
			if (gap_filler) {
				memcpy(
					polygon_array+mmc->Get_Polygon_Count(),
					gap_filler->Get_Polygon_Array(),
					gap_filler->Get_Polygon_Count()*sizeof(TriIndex));
			}
//		}
//		else {
//			polygon_array=const_cast<TriIndex*>(mmc->Get_Polygon_Array());
//		}

	}

	~Vertex_Split_Table()
	{
		if (allocated_polygon_array) {
			delete[] polygon_array;
		}
	}

	const Vector3* Get_Vertex_Array() const
	{
		return mmc->Get_Vertex_Array();
	}

	const Vector3* Get_Vertex_Normal_Array() const
	{
		return mmc->Get_Vertex_Normal_Array();
	}

	const unsigned* Get_Color_Array(unsigned index) const
	{
		return mmc->Get_Color_Array(index,false);
	}

	const Vector2* Get_UV_Array(unsigned uv_array_index) const
	{
		return mmc->Get_UV_Array_By_Index(uv_array_index);
	}

	unsigned Get_Vertex_Count() const
	{
		return mmc->Get_Vertex_Count();
	}

	unsigned Get_Polygon_Count() const
	{
		return polygon_count;
	}

	unsigned Get_Pass_Count() const
	{
		return mmc->Get_Pass_Count();
	}

	TextureClass* Peek_Texture(unsigned idx,unsigned pass,unsigned stage)
	{
		if (mmc->Has_Texture_Array(pass,stage)) {
			if (idx>=unsigned(mmc->Get_Polygon_Count())) {
				WWASSERT(mmc->Get_Gap_Filler());
				return mmc->Get_Gap_Filler()->Get_Texture_Array(pass,stage)[idx-mmc->Get_Polygon_Count()];
			}
			return mmc->Peek_Texture(idx,pass,stage);
		}
		return mmc->Peek_Single_Texture(pass,stage);
	}

	VertexMaterialClass* Peek_Material(unsigned idx,unsigned pass)
	{
		if (mmc->Has_Material_Array(pass)) {
			if (idx>=unsigned(mmc->Get_Polygon_Count())) {
				WWASSERT(mmc->Get_Gap_Filler());
				return mmc->Get_Gap_Filler()->Get_Material_Array(pass)[idx-mmc->Get_Polygon_Count()];
			}
			return mmc->Peek_Material(mmc->Get_Polygon_Array()[idx][0],pass);
		}
		return mmc->Peek_Single_Material(pass);
	}

	ShaderClass Peek_Shader(unsigned idx,unsigned pass)
	{
		if (mmc->Has_Shader_Array(pass)) {
			ShaderClass shader;

			if (idx>=unsigned(mmc->Get_Polygon_Count())) {
				WWASSERT(mmc->Get_Gap_Filler());
				shader=mmc->Get_Gap_Filler()->Get_Shader_Array(pass)[idx-mmc->Get_Polygon_Count()];
			}
			else shader=mmc->Get_Shader(idx,pass);

			if (npatch_enable) {
				shader.Set_NPatch_Enable(ShaderClass::NPATCH_ENABLE);
			}

			return shader;
		}
		if (!npatch_enable) return mmc->Get_Single_Shader(pass);
		ShaderClass shader=mmc->Get_Single_Shader(pass);
		shader.Set_NPatch_Enable(ShaderClass::NPATCH_ENABLE);
		return shader;

	}

	MeshModelClass* Get_Mesh_Model_Class()
	{
		return mmc;
	}

	unsigned short* Get_Polygon_Array(unsigned pass)
	{
		return (unsigned short*)polygon_array;
	}
};

// ----------------------------------------------------------------------------

void DX8RigidFVFCategoryContainer::Add_Mesh(MeshModelClass* mmc_)
{
	WWASSERT(Check_If_Mesh_Fits(mmc_));

	Vertex_Split_Table split_table(mmc_);
	int needed_vertices=split_table.Get_Vertex_Count();

	/*
	** This FVFCategoryContainer doesn't have a vertex buffer yet so allocate one big
	** enough to contain this mesh.
	*/
	if (!vertex_buffer) {
		int vb_size=4000;
		if (vb_size<needed_vertices) vb_size=needed_vertices;
		if (sorting) {
			vertex_buffer=NEW_REF(SortingVertexBufferClass,(vb_size));
			WWASSERT(vertex_buffer->FVF_Info().Get_FVF()==FVF);	// Only one sorting FVF type!
		}
		else {
			vertex_buffer=NEW_REF(DX8VertexBufferClass,(
				FVF,
				vb_size,
				(DX8Wrapper::Get_Current_Caps()->Support_NPatches() && WW3D::Get_NPatches_Level()>1) ? DX8VertexBufferClass::USAGE_NPATCHES : DX8VertexBufferClass::USAGE_DEFAULT));
		}
	}

	/*
	** Append this mesh's vertices to the vertex buffer.
	*/

	VertexBufferClass::AppendLockClass l(vertex_buffer,used_vertices,split_table.Get_Vertex_Count());
	const FVFInfoClass fi=vertex_buffer->FVF_Info();
	unsigned char *vb=(unsigned char*) l.Get_Vertex_Array();
	unsigned int i;
	const Vector3 *locs=split_table.Get_Vertex_Array();
	const Vector3 *norms=split_table.Get_Vertex_Normal_Array();
	const unsigned *diffuse=split_table.Get_Color_Array(0);
	const unsigned *specular=split_table.Get_Color_Array(1);
	for (i=0; i<split_table.Get_Vertex_Count(); i++)
	{
		*(Vector3*)(vb+fi.Get_Location_Offset())=locs[i];

		if ((FVF&D3DFVF_NORMAL)==D3DFVF_NORMAL && norms) {
			*(Vector3*)(vb+fi.Get_Normal_Offset())=norms[i];
		}

		if ((FVF&D3DFVF_DIFFUSE)==D3DFVF_DIFFUSE) {
			if (diffuse) {
				*(unsigned int*)(vb+fi.Get_Diffuse_Offset())=diffuse[i];
			} else {
				*(unsigned int*)(vb+fi.Get_Diffuse_Offset()) = 0xFFFFFFFF;
			}
		}

		if ((FVF&D3DFVF_SPECULAR)==D3DFVF_SPECULAR) {
			if (specular) {
				*(unsigned int*)(vb+fi.Get_Specular_Offset())=specular[i];
			} else {
				*(unsigned int*)(vb+fi.Get_Specular_Offset()) = 0xFFFFFFFF;
			}
		}

		vb+=fi.Get_FVF_Size();
	}


	/*
	** Append the UV coordinates to the vertex buffer
	*/
	int uvcount = 0;
	if ((FVF&D3DFVF_TEX1) == D3DFVF_TEX1) {
		uvcount = 1;
	}
	if ((FVF&D3DFVF_TEX2) == D3DFVF_TEX2) {
		uvcount = 2;
	}
	if ((FVF&D3DFVF_TEX3) == D3DFVF_TEX3) {
		uvcount = 3;
	}
	if ((FVF&D3DFVF_TEX4) == D3DFVF_TEX4) {
		uvcount = 4;
	}
	if ((FVF&D3DFVF_TEX5) == D3DFVF_TEX5) {
		uvcount = 5;
	}
	if ((FVF&D3DFVF_TEX6) == D3DFVF_TEX6) {
		uvcount = 6;
	}
	if ((FVF&D3DFVF_TEX7) == D3DFVF_TEX7) {
		uvcount = 7;
	}
	if ((FVF&D3DFVF_TEX8) == D3DFVF_TEX8) {
		uvcount = 8;
	}

	for (int j=0; j<uvcount; j++) {
		unsigned char *vb=(unsigned char*) l.Get_Vertex_Array();
		const Vector2*uvs=split_table.Get_UV_Array(j);
		if (uvs) {
			for (i=0; i<split_table.Get_Vertex_Count(); i++)
			{
				*(Vector2*)(vb+fi.Get_Tex_Offset(j))=uvs[i];
				vb+=fi.Get_FVF_Size();
			}
		}
	}

	Generate_Texture_Categories(split_table,used_vertices);

	used_vertices+=needed_vertices;//vertex_count;
}

void DX8FVFCategoryContainer::Insert_To_Texture_Category(
	Vertex_Split_Table& split_table,
	TextureClass** texs,
	VertexMaterialClass* mat,
	ShaderClass shader,
	int pass,
	unsigned vertex_offset)
{
	/*
	** Try to find a DX8TextureCategoryClass in this FVF container which matches the
	** given textures(one per stage), material and shader combination.
	*/
	bool fit_in_existing_category = false;
	TextureCategoryListIterator it(&texture_category_list[pass]);
	while (!it.Is_Done()) {
		DX8TextureCategoryClass * tex_category=it.Peek_Obj();
		// Compare all stage's textures
		bool all_textures_same = true;
		for (unsigned int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; stage++) {
			all_textures_same = all_textures_same && (tex_category->Peek_Texture(stage) == texs[stage]);
		}
		if (all_textures_same && Equal_Material(tex_category->Peek_Material(),mat) && tex_category->Get_Shader()==shader) {
			used_indices+=tex_category->Add_Mesh(split_table,vertex_offset,used_indices,index_buffer,pass);
			fit_in_existing_category = true;
			break;
		}
		it.Next();
	}

	if (!fit_in_existing_category) {

		DX8TextureCategoryClass * new_tex_category=W3DNEW DX8TextureCategoryClass(this,texs,shader,mat,pass);
		used_indices+=new_tex_category->Add_Mesh(split_table,vertex_offset,used_indices,index_buffer,pass);

		/*
		** Add the texture category object into the list, immediately after any existing
		** texture category object which uses the same texture.  This will result in
		** the list always having matching texture categories next to each other.
		*/
		bool found_similar_category = false;
		TextureCategoryListIterator it(&texture_category_list[pass]);
		while (!it.Is_Done()) {
			// Categorize according to first stage's texture for now
			if (it.Peek_Obj()->Peek_Texture(0) == texs[0]) {
				texture_category_list[pass].Add_After(new_tex_category,it.Peek_Obj());
				found_similar_category = true;
				break;
			}
			it.Next();
		}

		if (!found_similar_category) {
			texture_category_list[pass].Add_Tail(new_tex_category);
		}
	}
}

const unsigned MAX_ADDED_TYPE_COUNT=64;
struct Textures_Material_And_Shader_Booking_Struct
{
	TextureClass* added_textures[MeshMatDescClass::MAX_TEX_STAGES][MAX_ADDED_TYPE_COUNT];
	VertexMaterialClass* added_materials[MAX_ADDED_TYPE_COUNT];
	ShaderClass added_shaders[MAX_ADDED_TYPE_COUNT];
	unsigned added_type_count;

	Textures_Material_And_Shader_Booking_Struct() : added_type_count(0) {}

	bool Add_Textures_Material_And_Shader(TextureClass** texs, VertexMaterialClass* mat, ShaderClass shd)
	{
		for (unsigned a=0;a<added_type_count;++a) {
			// Compare textures
			bool all_textures_same = true;
			for (unsigned int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; stage++) {
				all_textures_same = all_textures_same && (texs[stage] == added_textures[stage][a]);
			}
			if (all_textures_same && Equal_Material(mat,added_materials[a]) && shd==added_shaders[a]) {
				return false;
			}
		}
		WWASSERT(added_type_count<MAX_ADDED_TYPE_COUNT);
		for (unsigned int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; stage++) {
			added_textures[stage][added_type_count]=texs[stage];
		}
		added_materials[added_type_count]=mat;
		added_shaders[added_type_count]=shd;
		added_type_count++;
		return true;
	}
};

void DX8FVFCategoryContainer::Generate_Texture_Categories(Vertex_Split_Table& split_table,unsigned vertex_offset)
{
	int polygon_count=split_table.Get_Polygon_Count();
	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: the authored triangles of a refined mesh follow in the same buffer
	const int total_polygon_count=polygon_count+split_table.Get_Mesh_Model_Class()->Get_Stock_Polygon_Count();
	int index_count=total_polygon_count*3*split_table.Get_Pass_Count();

	/*
	** If we don't have an index buffer yet, allocate one.  Make it hold at least 12000 entries,
	** more if the mesh requires it.
	*/
	if (!index_buffer) {
		int ib_size=12000;
		if (ib_size<index_count) ib_size=index_count;
		if (sorting) {
			index_buffer=NEW_REF(SortingIndexBufferClass,(ib_size));
		}
		else {
			index_buffer=NEW_REF(DX8IndexBufferClass,(
				ib_size,
				(DX8Wrapper::Get_Current_Caps()->Support_NPatches() && WW3D::Get_NPatches_Level()>1) ? DX8IndexBufferClass::USAGE_NPATCHES : DX8IndexBufferClass::USAGE_DEFAULT));
		}
	}

	for (unsigned pass=0;pass<split_table.Get_Pass_Count();++pass) {
		Textures_Material_And_Shader_Booking_Struct textures_material_and_shader_booking;

#ifdef DEBUG_CRASHING
		unsigned old_used_indices=used_indices;
#endif

		for (int i=0;i<polygon_count;++i) {
			TextureClass* textures[MeshMatDescClass::MAX_TEX_STAGES];
			// disabled this assert as MAX_TEXTURE_STAGES is now 8, but legacy MeshMat::MAX_TEX_STAGES is still 2
	//		WWASSERT(MAX_TEXTURE_STAGES==MeshMatDescClass::MAX_TEX_STAGES);
			for (int stage=0;stage<MeshMatDescClass::MAX_TEX_STAGES;stage++)
			{
				textures[stage]=split_table.Peek_Texture(i,pass,stage);
			}
			VertexMaterialClass* mat=split_table.Peek_Material(i,pass);
			ShaderClass shader=split_table.Peek_Shader(i,pass);
			if (!textures_material_and_shader_booking.Add_Textures_Material_And_Shader(textures,mat,shader)) continue;

			Insert_To_Texture_Category(split_table,textures,mat,shader,pass,vertex_offset);
		}

#ifdef DEBUG_CRASHING
		int new_inds=used_indices-old_used_indices;
		WWASSERT(new_inds<=total_polygon_count*3);
#endif
	}
}

// ----------------------------------------------------------------------------

DX8SkinFVFCategoryContainer::DX8SkinFVFCategoryContainer(bool sorting)
	:
	DX8FVFCategoryContainer(DX8_FVF_XYZNUV1,sorting),
	VisibleVertexCount(0),
	VisibleSkinHead(nullptr),
	VisibleSkinTail(nullptr)
{
}

// ----------------------------------------------------------------------------

DX8SkinFVFCategoryContainer::~DX8SkinFVFCategoryContainer()
{
}

// ----------------------------------------------------------------------------

void DX8SkinFVFCategoryContainer::Log(bool only_visible)
{
#ifdef ENABLE_CATEGORY_LOG
	WWDEBUG_SAY(("DX8SkinFVFCategoryContainer --------------"));

	if (index_buffer) {
		WWDEBUG_SAY(("IB size (used/total): %d/%d",used_indices,index_buffer->Get_Index_Count()));
	}
	else {
		WWDEBUG_SAY(("EMPTY IB"));
	}

	for (unsigned pass=0;pass<passes;++pass) {
		TextureCategoryListIterator it(&texture_category_list[pass]);
		while (!it.Is_Done()) {
			it.Peek_Obj()->Log(only_visible);
			it.Next();
		}
	}
#endif
}

// ----------------------------------------------------------------------------

void DX8SkinFVFCategoryContainer::Render()
{
	SNAPSHOT_SAY(("DX8SkinFVFCategoryContainer::Render()"));
	if (!Anything_To_Render()) {
		SNAPSHOT_SAY(("Nothing to render"));
		return;
	}
	AnythingToRender=false;

	DX8Wrapper::Set_Vertex_Buffer(nullptr);	// Free up the reference to the current vertex buffer
														// (in case it is the dynamic, which may have to be resized)

	//'Generals' customization to allow more than 65535 vertices
	unsigned int maxVertexCount=VisibleVertexCount;
	if (maxVertexCount > 65535)
	{
		//clamp vertex count to maximum size that can be indexed by 16-bit index
		maxVertexCount = 65535;
	}

	DynamicVBAccessClass vb(
		sorting ? BUFFER_TYPE_DYNAMIC_SORTING : BUFFER_TYPE_DYNAMIC_DX8,
		dynamic_fvf_type,
		maxVertexCount);
	SNAPSHOT_SAY(("DynamicVBAccess - %s - %d vertices",sorting ? "sorting" : "non-sorting",VisibleVertexCount));

	unsigned int renderedVertexCount=0;

	MeshClass * mesh = VisibleSkinHead;
	MeshClass * remainingMesh = VisibleSkinHead;
	while (renderedVertexCount < VisibleVertexCount)
	{	mesh = remainingMesh;
		{	DynamicVBAccessClass::WriteLockClass l(&vb);
			VertexFormatXYZNDUV2 * dest_verts = l.Get_Formatted_Vertex_Array();
			unsigned vertex_offset=0;
			remainingMesh = nullptr;

			while (mesh != nullptr) {

				MeshModelClass * mmc = mesh->Peek_Model();
				int mesh_vertex_count=mmc->Get_Vertex_Count();
				//'Generals' mod to deal with cases where not all meshes fit in VB.
				if (vertex_offset+mesh_vertex_count > maxVertexCount || remainingMesh)
				{
					//flag mesh so we know it didn't fit in the vertex buffer
					mesh->Set_Base_Vertex_Offset(VERTEX_BUFFER_OVERFLOW);
					if (remainingMesh == nullptr)
						remainingMesh = mesh;	//start of meshes that didn't fit in buffer
					mesh = mesh->Peek_Next_Visible_Skin();	//skip rendering this mesh
					continue;
				}


		// If this assert hits, a skinned mesh has probably been added to the scene more than once.
		// Example: A skinned mesh was added to the scene then it was attached to a bone without being removed from the scene.
		WWASSERT((vertex_offset+mesh_vertex_count)<=VisibleVertexCount);
			DX8_RECORD_SKIN_RENDER(mesh->Get_Num_Polys(),mesh_vertex_count);

				if (_TempVertexBuffer.Length() < mesh_vertex_count) _TempVertexBuffer.Resize(mesh_vertex_count);
				if (_TempNormalBuffer.Length() < mesh_vertex_count) _TempNormalBuffer.Resize(mesh_vertex_count);

				Vector3* loc=&(_TempVertexBuffer[0]);
				Vector3* norm=&(_TempNormalBuffer[0]);
				const Vector2* uv0=mmc->Get_UV_Array_By_Index(0);
				const Vector2* uv1=mmc->Get_UV_Array_By_Index(1);
				const unsigned* diffuse=mmc->Get_Color_Array(0,false);

				VertexFormatXYZNDUV2* verts=dest_verts+vertex_offset;

				mesh->Get_Deformed_Vertices(loc,norm);

				for (int v=0;v<mesh_vertex_count;++v) {
					verts[v].x=(*loc)[0];
					verts[v].y=(*loc)[1];
					verts[v].z=(*loc)[2];
					verts[v].nx=(*norm)[0];
					verts[v].ny=(*norm)[1];
					verts[v].nz=(*norm)[2];
					// GeneralsX @bugfix Copilot 24/08/2026 Preserve authored skin colors and use white only when no color array exists.
					if (diffuse) {
						verts[v].diffuse=*diffuse++;
					}
					else {
						verts[v].diffuse=0xFFFFFFFF;
					}

					if (uv0) {
						verts[v].u1=(*uv0)[0];
						verts[v].v1=(*uv0)[1];
						uv0++;
					}
					else {
						verts[v].u1=0.0f;
						verts[v].v1=0.0f;
					}
					if (uv1) {
						verts[v].u2=(*uv1)[0];
						verts[v].v2=(*uv1)[1];
						uv1++;
					}
					else {
						verts[v].u2=0.0f;
						verts[v].v2=0.0f;
					}

					loc++;
					norm++;
				}

				mesh->Set_Base_Vertex_Offset(vertex_offset);
				vertex_offset+=mesh_vertex_count;
				renderedVertexCount += mesh_vertex_count;

				mesh = mesh->Peek_Next_Visible_Skin();
			}
		}

		SNAPSHOT_SAY(("Set vb: %x ib: %x",&vb.FVF_Info(),index_buffer));

		DX8Wrapper::Set_Vertex_Buffer(vb);
		DX8Wrapper::Set_Index_Buffer(index_buffer,0);

		//Flush the meshes which fit in the vertex buffer, applying all texture variations
		for (unsigned pass=0;pass<passes;++pass) {
			SNAPSHOT_SAY(("Pass: %d",pass));

			TextureCategoryListIterator it(&visible_texture_category_list[pass]);
			while (!it.Is_Done()) {
				it.Peek_Obj()->Render();
				it.Next();
			}
		}

		Render_Procedural_Material_Passes();
	}

	//remove all the rendered data from queues
	for (unsigned pass=0;pass<passes;++pass) {
		while (DX8TextureCategoryClass * tex = visible_texture_category_list[pass].Remove_Head()) {
		}
	}

	WWASSERT(renderedVertexCount==VisibleVertexCount);

	clearVisibleSkinList();
}

bool DX8SkinFVFCategoryContainer::Check_If_Mesh_Fits(MeshModelClass* mmc)
{
	if (!index_buffer) return true;	// No IB created - mesh will fit as a new ib will be created when inserting
	int required_polygons=mmc->Get_Polygon_Count();
	if (mmc->Get_Gap_Filler()) {
		required_polygons+=mmc->Get_Gap_Filler()->Get_Polygon_Count();
	}

	required_polygons+=mmc->Get_Stock_Polygon_Count();	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: authored triangles too

	if ((required_polygons*3*mmc->Get_Pass_Count())<=index_buffer->Get_Index_Count()-used_indices) {
		return true;
	}
	return false;
}

void DX8SkinFVFCategoryContainer::clearVisibleSkinList()
{
	while (VisibleSkinHead != nullptr)
	{
		MeshClass* next = VisibleSkinHead->Peek_Next_Visible_Skin();
		VisibleSkinHead->Set_Next_Visible_Skin(nullptr);
		VisibleSkinHead = next;
	}
	VisibleSkinHead = nullptr;
	VisibleSkinTail = nullptr;
	VisibleVertexCount = 0;
}

void DX8SkinFVFCategoryContainer::Add_Visible_Skin(MeshClass * mesh)
{
	if (mesh->Peek_Next_Visible_Skin() != nullptr || mesh == VisibleSkinTail)
	{
		DEBUG_CRASH(("Mesh %s is already a visible skin, and we tried to add it again... please notify Mark W or Steven J immediately!",mesh->Get_Name()));
		return;
	}
	if (VisibleSkinHead == nullptr)
		VisibleSkinTail = mesh;
	mesh->Set_Next_Visible_Skin(VisibleSkinHead);
	VisibleSkinHead = mesh;
	VisibleVertexCount += mesh->Peek_Model()->Get_Vertex_Count();
}


// ----------------------------------------------------------------------------

void DX8SkinFVFCategoryContainer::Reset()
{
	clearVisibleSkinList();

	for (unsigned pass=0;pass<passes;++pass) {
		while (DX8TextureCategoryClass* texture_category=texture_category_list[pass].Peek_Head()) {
			delete texture_category;
		}
	}

	REF_PTR_RELEASE(index_buffer);
	used_indices=0;
}

// ----------------------------------------------------------------------------

void DX8SkinFVFCategoryContainer::Add_Mesh(MeshModelClass* mmc)
{
	Vertex_Split_Table split_table(mmc);

	Generate_Texture_Categories(split_table,0);
}

// ----------------------------------------------------------------------------

// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster: append the authored triangles of a refined mesh that belong to this
// category behind the refined ones; returns the number of indices added.
unsigned DX8TextureCategoryClass::Add_Stock_Triangles(
	Vertex_Split_Table& split_table,
	DX8PolygonRendererClass* p_renderer,
	unsigned vertex_offset,
	unsigned index_offset,
	IndexBufferClass* index_buffer,
	unsigned pass)
{
	MeshModelClass* mmc=split_table.Get_Mesh_Model_Class();
	const int stock_count=mmc->Get_Stock_Polygon_Count();
	if (stock_count==0) return 0;
	const TriIndex* polys=mmc->Get_Stock_Polygon_Array();
	const int* child=mmc->Get_Stock_Child_Array();

	std::vector<unsigned short> indices;
	indices.reserve(stock_count*3);
	unsigned vmin=0xffff;
	unsigned vmax=0;
	for (int i=0;i<stock_count;++i) {
		// a refined triangle carries the texture, shader and material of the one it came from
		bool same=Equal_Material(split_table.Peek_Material(child[i],pass),material) && split_table.Peek_Shader(child[i],pass)==shader;
		for (unsigned stage=0;same && stage<MeshMatDescClass::MAX_TEX_STAGES;++stage)
			same=split_table.Peek_Texture(child[i],pass,stage)==textures[stage];
		if (!same) continue;
		for (int v=0;v<3;++v) {
			const unsigned idx=polys[i][v]+vertex_offset;
			vmin=MIN(vmin,idx);
			vmax=MAX(vmax,idx);
			indices.push_back((unsigned short)idx);
		}
	}
	if (indices.empty()) {
		p_renderer->Set_Stock_Range(index_offset,0,0,0);
		return 0;
	}
	IndexBufferClass::AppendLockClass l(index_buffer,index_offset,(unsigned)indices.size());
	memcpy(l.Get_Index_Array(),&indices[0],indices.size()*sizeof(unsigned short));
	p_renderer->Set_Stock_Range(index_offset,(unsigned)indices.size(),vmin,vmax-vmin+1);
	return (unsigned)indices.size();
}

// ----------------------------------------------------------------------------

unsigned DX8TextureCategoryClass::Add_Mesh(
	Vertex_Split_Table& split_table,
	unsigned vertex_offset,
	unsigned index_offset,
	IndexBufferClass* index_buffer,
	unsigned pass)
{
	int poly_count=split_table.Get_Polygon_Count();

	unsigned index_count=0;

	/*
	** Count the polygons in the given mesh in the given pass which match this texture category
	*/
	unsigned polygons=0;

	for (int i=0;i<poly_count;++i) {
		bool all_textures_same = true;
		for (unsigned int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; stage++) {
			all_textures_same = all_textures_same && (split_table.Peek_Texture(i, pass, stage) == textures[stage]);
		}
		VertexMaterialClass* mat=split_table.Peek_Material(i,pass);
		ShaderClass shd=split_table.Peek_Shader(i,pass);

		if (all_textures_same && Equal_Material(mat,material) && shd==shader) {
			polygons++;
		}
	}

	/*
	** Add the indices for the polygons that match into this renderer's dx8 index table.
	*/
	if (polygons) {

		index_count=polygons*3;
#ifndef ENABLE_STRIPING
		bool stripify=false;
#else
		bool stripify=true;
		if (index_buffer->Type()==BUFFER_TYPE_SORTING || index_buffer->Type()==BUFFER_TYPE_DYNAMIC_SORTING) {
			stripify=false;
		}
#endif // ;
		const TriIndex* src_indices=(const TriIndex*)split_table.Get_Polygon_Array(pass);//mmc->Get_Polygon_Array();

		if (stripify) {
			int* triangles=W3DNEWARRAY int[index_count];
			int triangle_index_count=0;
			for (int i=0;i<poly_count;++i) {
				bool all_textures_same = true;
				for (unsigned int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; stage++) {
					all_textures_same = all_textures_same && (split_table.Peek_Texture(i, pass, stage) == textures[stage]);
				}
				VertexMaterialClass* mat=split_table.Peek_Material(i,pass);
				ShaderClass shd=split_table.Peek_Shader(i,pass);

				if (all_textures_same && Equal_Material(mat,material) && shd==shader) {
					triangles[triangle_index_count++]=src_indices[i][0]+vertex_offset;
					triangles[triangle_index_count++]=src_indices[i][1]+vertex_offset;
					triangles[triangle_index_count++]=src_indices[i][2]+vertex_offset;
				}
			}

			int* strips=StripOptimizerClass::Stripify(triangles, triangle_index_count/3);
			delete[] triangles;
			int* strip=StripOptimizerClass::Combine_Strips(strips+1,strips[0]);
			delete[] strips;

			if (index_count<unsigned(strip[0])) {
				stripify=false;
			}
			else {
				index_count=strip[0];

				DX8PolygonRendererClass* p_renderer=W3DNEW DX8PolygonRendererClass(
					index_count,
					split_table.Get_Mesh_Model_Class(),
					this,
					vertex_offset,
					index_offset,
					true,
					pass);
				PolygonRendererList.Add_Tail(p_renderer);

				{
					IndexBufferClass::AppendLockClass l(index_buffer,index_offset,index_count);
					unsigned short* dst_indices=l.Get_Index_Array();

					unsigned short vmin=0xffff;
					unsigned short vmax=0;

					/*
					** Iterate over the polys for this pass, adding each one that matches this texture+material+shader
					*/
					for (unsigned i=0;i<index_count;++i) {
						unsigned short idx;

						idx=(unsigned short)(strip[i+1]);
						vmin=MIN(vmin,idx);
						vmax=MAX(vmax,idx);
						*dst_indices++=idx;
					}

					/*
					** Remember the min and max vertex indices that these polygons used (for optimization)
					*/
					p_renderer->Set_Vertex_Index_Range(vmin,vmax-vmin+1);
				}
			}
			delete[] strip;
		}

		// Need to check stripify again as it may be changed to false by the previous statement
		if (!stripify ) {
			DX8PolygonRendererClass* p_renderer=W3DNEW DX8PolygonRendererClass(
				index_count,
				split_table.Get_Mesh_Model_Class(),
				this,
				vertex_offset,
				index_offset,
				false,
				pass);
			PolygonRendererList.Add_Tail(p_renderer);

			IndexBufferClass::AppendLockClass l(index_buffer,index_offset,index_count);
			unsigned short* dst_indices=l.Get_Index_Array();

			unsigned short vmin=0xffff;
			unsigned short vmax=0;

			/*
			** Iterate over the polys for this pass, adding each one that matches this texture+material+shader
			*/
			for (int i=0;i<poly_count;++i) {
				bool all_textures_same = true;
				for (unsigned int stage = 0; stage < MeshMatDescClass::MAX_TEX_STAGES; stage++) {
					all_textures_same = all_textures_same && (split_table.Peek_Texture(i, pass, stage) == textures[stage]);
				}
				VertexMaterialClass* mat=split_table.Peek_Material(i,pass);
				ShaderClass shd=split_table.Peek_Shader(i,pass);

				if (all_textures_same && Equal_Material(mat,material) && shd==shader) {
					unsigned short idx;

					idx=(unsigned short)(src_indices[i][0]+vertex_offset);
					vmin=MIN(vmin,idx);
					vmax=MAX(vmax,idx);
					*dst_indices++=idx;
//					WWDEBUG_SAY(("%d, ",idx));

					idx=(unsigned short)(src_indices[i][1]+vertex_offset);
					vmin=MIN(vmin,idx);
					vmax=MAX(vmax,idx);
					*dst_indices++=idx;
//					WWDEBUG_SAY(("%d, ",idx));

					idx=(unsigned short)(src_indices[i][2]+vertex_offset);
					vmin=MIN(vmin,idx);
					vmax=MAX(vmax,idx);
					*dst_indices++=idx;
//					WWDEBUG_SAY(("%d",idx));
				}
			}

			WWASSERT((vmax-vmin)<split_table.Get_Mesh_Model_Class()->Get_Vertex_Count());

			/*
			** Remember the min and max vertex indices that these polygons used (for optimization)
			*/
			p_renderer->Set_Vertex_Index_Range(vmin,vmax-vmin+1);
			WWASSERT(index_count<=unsigned(split_table.Get_Polygon_Count()*3));

			index_count+=Add_Stock_Triangles(split_table,p_renderer,vertex_offset,index_offset+index_count,index_buffer,pass);
		}
	}

	return index_count;
}

// ----------------------------------------------------------------------------


// GeneralsX @bugfix dhaap 09/12/2026 helicopter rotor sub-objects (Chinook PROPS01/02, Helix NVHELIX_PROPS01/02,
// Comanche AVCOMANCHE_PROP, cinematic plane PROPELLER0n): animated blades / blur discs that must not cast a hard sun shadow.
static bool Is_Rotor_Mesh(const MeshClass* mesh)
{
	const char* name = mesh ? mesh->Get_Name() : nullptr;
	if (name == nullptr)
		return false;
	const char* sub = strchr(name, '.');
	sub = sub ? sub + 1 : name;
	char up[64];
	size_t n = 0;
	for (; sub[n] != '\0' && n < sizeof(up) - 1; ++n)
		up[n] = (char)toupper((unsigned char)sub[n]);
	up[n] = '\0';
	if (strstr(up, "PROPS") != nullptr || strstr(up, "PROPELLER") != nullptr)
		return true;
	return n >= 5 && strcmp(up + n - 5, "_PROP") == 0;
}
void DX8TextureCategoryClass::Render()
{
	#ifdef WWDEBUG
	if (!WW3D::Expose_Prelit()) {
	#endif

		for (unsigned i=0;i<MeshMatDescClass::MAX_TEX_STAGES;++i)
		{
			SNAPSHOT_SAY(("Set_Texture(%d,%s)",i,Peek_Texture(i) ? Peek_Texture(i)->Get_Texture_Name().str() : "null"));
			DX8Wrapper::Set_Texture(i,Peek_Texture(i));
		}

	#ifdef WWDEBUG
	}
	#endif

	SNAPSHOT_SAY(("Set_Material(%s)",Peek_Material() ? Peek_Material()->Get_Name() : "null"));
	VertexMaterialClass *vmaterial=(VertexMaterialClass *)Peek_Material();	//ugly cast from const but we'll restore it after changes so okay. -MW
	DX8Wrapper::Set_Material(vmaterial);

	SNAPSHOT_SAY(("Set_Shader(%x)",Get_Shader().Get_Bits()));
	ShaderClass theShader = Get_Shader();

	//Setup an alpha blend version of this shader just in case it's needed. -MW
	ShaderClass theAlphaShader = theShader;
	theAlphaShader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_SRC_ALPHA);
	theAlphaShader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA);
	//if we want to allow other translucent polygons behind this mesh, we need to disable z-write but
	//this will cause sorting errors on this mesh.
	//theAlphaShader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);

	DX8Wrapper::Set_Shader(theShader);

	if (m_gForceMultiply && theShader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ZERO) {
		theShader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_SRC_COLOR);
		theShader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ZERO);
		DX8Wrapper::Set_Shader(theShader);
		//VertexMaterialClass *material = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		//DX8Wrapper::Set_Material(material);
		//REF_PTR_RELEASE(material);
		DX8Wrapper::Apply_Render_State_Changes();
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_DESTCOLOR);
	}

	// GeneralsX @feature dhaap 27/11/2026 sun shadow map depth pass: only the first pass of opaque or
	// alpha-tested categories casts, drawn with the ShadowDepth program (see SunShadowMapClass).
	const bool shadowDepthPass = SunShadowMapClass::Is_Depth_Pass();
	bool shadowCasterCategory = false;
	bool shadowCasterAlphaTest = false;
	if (shadowDepthPass) {
		shadowCasterAlphaTest = theShader.Get_Alpha_Test() == ShaderClass::ALPHATEST_ENABLE &&
			theShader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE && Peek_Texture(0) != nullptr;
		// GeneralsX @bugfix dhaap 09/12/2026 props pass: alpha-blended cloth / awnings cast through their texture alpha
		if (!shadowCasterAlphaTest && SunShadowMapClass::Is_Blend_Casters() &&
			theShader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_SRC_ALPHA &&
			theShader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA &&
			theShader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE && Peek_Texture(0) != nullptr)
			shadowCasterAlphaTest = true;
		shadowCasterCategory = pass == 0 && theShader.Get_Color_Mask() == ShaderClass::COLOR_WRITE_ENABLE &&
			(shadowCasterAlphaTest || (theShader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ZERO &&
				theShader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ONE));
		DX8Wrapper::Set_Shader(SunShadowMapClass::Make_Caster_Shader(theShader));
	}

	// GeneralsX @feature dhaap 27/11/2026 SM3 per-pixel lighting: can this category use the MeshLit program?
	// Always false with the toggle off or without SM3, which leaves the loop below exactly as before.
	bool meshLitCategory = !shadowDepthPass && MeshLit_Enabled() &&
		MeshLit_Category_Supported(this, vmaterial, theShader, m_gForceMultiply);
	// GeneralsX @feature dhaap 24/12/2026 ModernBuildingDamage: the blended wall pass of a reflective building, drawn opaque with
	// the program for meshes of objects with marks (only those; everything else in the category stays fixed function)
	ShaderClass markedShader = theShader;
	bool markedCategory = false;
	if (!meshLitCategory && !shadowDepthPass && pass == 1 && MeshLit_Enabled() && _MeshLitMaterials &&
		theShader.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_SRC_ALPHA && theShader.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA) {
		markedShader.Set_Src_Blend_Func(ShaderClass::SRCBLEND_ONE);
		markedShader.Set_Dst_Blend_Func(ShaderClass::DSTBLEND_ZERO);
		markedShader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_ENABLE);
		if (MeshLit_Category_Supported(this, vmaterial, markedShader, m_gForceMultiply)) {
			for (PolyRenderTaskClass* t = render_task_head; t != nullptr && !markedCategory; t = t->Get_Next_Visible())
				markedCategory = MeshLit_Marked_Two_Pass(t->Peek_Mesh()) == MESHLIT_TWO_PASS_REFLECTION;
			meshLitCategory = markedCategory;
		}
	}
	// GeneralsX @feature dhaap 27/11/2026 Coverage stats: how many categories take the SM3 path
	if (MeshLit_Enabled() && !shadowDepthPass)
	{
		static unsigned s_meshLitYes = 0, s_meshLitNo = 0;
		(meshLitCategory ? s_meshLitYes : s_meshLitNo)++;
		if ((s_meshLitYes + s_meshLitNo) == 1 || ((s_meshLitYes + s_meshLitNo) % 5000) == 0)
			fprintf(stderr, "[WW3D] MeshLit coverage: %u SM3 / %u fixed-function categories\n", s_meshLitYes, s_meshLitNo);
	}
	bool meshLitProjectionValid = false;
	Matrix4x4 meshLitProjection;
	// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps: per-category detail state (textured MeshLit categories only)
	_MeshLitCategoryDetail = false;
	_MeshLitCategorySidecar = nullptr;
	_MeshLitCategoryRma = nullptr;	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps
	_MeshLitCategoryNightTex = 0;	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
	_MeshLitCategoryMaterial = false;
	_MeshLitCategoryStatic = false;
	_MeshLitCategoryUntexturedPaint = false;	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor
	_MeshLitCategoryUnit = false;	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact
	_MeshLitCategoryInfantry = false;
	// GeneralsX @feature dhaap 30/11/2026 ModernMaterials uses the detail path too (its variant includes the detail normal)
	if (meshLitCategory && (_MeshLitNormalMaps || _MeshLitMaterials) && theShader.Get_Texturing() == ShaderClass::TEXTURING_ENABLE) {
		TextureClass* albedo = Peek_Texture(0);
		_MeshLitCategoryDetail = true;
		_MeshLitCategorySidecar = _MeshLitNormalMaps ? MeshLit_Find_Sidecar(albedo) : nullptr;
		_MeshLitCategoryMaterial = _MeshLitMaterials;
		_MeshLitCategoryRma = (_MeshLitMaterials && _MeshLitPBRMaps) ? MeshLit_Find_Sidecar(albedo, true) : nullptr;	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps
		// night texture: its bright texels are the lit windows (mode 1); other static building textures at night: only very
		// bright, pale warm texels (lamps, lit window paint) glow, by a colour heuristic (mode 2)
		_MeshLitCategoryNightTex = 0;
		if (_MeshLitMaterials && _MeshLitNightWindows > 0.0f) {
			if (MeshLit_Is_Night_Texture(albedo->Get_Texture_Name())) _MeshLitCategoryNightTex = 1;
			else if (_MeshLitCategoryStatic) _MeshLitCategoryNightTex = 2;
		}	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay
		_MeshLitCategoryStatic = _MeshLitMaterials && MeshLit_Is_Static_Texture(albedo->Get_Texture_Name());
		_MeshLitCategoryUnit = _MeshLitMaterials && _MeshLitUnitSeparation && !_MeshLitCategoryStatic &&
			MeshLit_Is_Unit_Texture(albedo->Get_Texture_Name(), &_MeshLitCategoryInfantry);	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact
		if (_MeshLitMaterials && MeshLit_Material_Debug() > 0.0f) {
			static std::unordered_set<std::string> s_logged;
			const char* n = albedo->Get_Texture_Name();
			if (n != nullptr && s_logged.insert(n).second) {
				fprintf(stderr, "[WW3D] MeshLit material texture: %s static=%d unit=%d\n", n, _MeshLitCategoryStatic ? 1 : 0, _MeshLitCategoryUnit ? 1 : 0);
			}
		}
		const int w = albedo->Get_Width();
		const int h = albedo->Get_Height();
		_MeshLitCategoryTexel.Set(w > 0 ? 1.0f / (float)w : 1.0f / 256.0f, h > 0 ? 1.0f / (float)h : 1.0f / 256.0f);
	}
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor: house colour on buildings is mostly untextured "HOUSECOLOR" meshes
	// whose material diffuse is the player colour (W3DAssetManager recolouring). With the option on, those (saturated
	// material colour, no texture) also take the ModernMaterials program so they get the painted / clearcoat look;
	// the shader sees Flags.w = 0 and uses procedural world-space variation instead of the texture high-pass.
	else if (meshLitCategory && _MeshLitMaterials && _MeshLitTeamColor && MeshLit_Is_Untextured_Team_Paint(vmaterial, theShader)) {
		_MeshLitCategoryDetail = true;
		_MeshLitCategoryMaterial = true;
		_MeshLitCategoryUntexturedPaint = true;
		_MeshLitCategoryTexel.Set(1.0f / 256.0f, 1.0f / 256.0f);
	}


	bool renderTasksRemaining=false;

	PolyRenderTaskClass * prt = render_task_head;
	PolyRenderTaskClass * last_prt = nullptr;

	while (prt) {

		/*
		** Dig out the parameters for this render task
		*/
		DX8PolygonRendererClass * renderer = prt->Peek_Polygon_Renderer();
		MeshClass * mesh = prt->Peek_Mesh();

		if (mesh->Get_Base_Vertex_Offset() == VERTEX_BUFFER_OVERFLOW)	//check if this mesh is valid
		{
			//skip this mesh so it gets rendered later after vertices are filled in.
			last_prt = prt;
			prt = prt->Get_Next_Visible();
			renderTasksRemaining = true;
			continue;
		}

		SNAPSHOT_SAY(("mesh = %s",mesh->Get_Name()));

		#ifdef WWDEBUG
		// Debug rendering: if it exists, expose prelighting on this mesh by disabling all base textures.
		if (WW3D::Expose_Prelit()) {
			switch (mesh->Peek_Model()->Get_Flag (MeshGeometryClass::PRELIT_MASK)) {

				unsigned i;

				case MeshGeometryClass::PRELIT_VERTEX:

					// Disable texturing on all stages and passes.
					for (i = 0; i < MeshMatDescClass::MAX_TEX_STAGES; i++)
					{
						DX8Wrapper::Set_Texture (i, nullptr);
					}
					break;

				case MeshGeometryClass::PRELIT_LIGHTMAP_MULTI_PASS:

					// Disable texturing on all but the last pass.
					if (pass == mesh->Peek_Model()->Get_Pass_Count() - 1) {
						for (i = 0; i < MeshMatDescClass::MAX_TEX_STAGES; i++)
						{
							DX8Wrapper::Set_Texture (i, Peek_Texture (i));
						}
					} else {
						for (i = 0; i < MAX_TEXTURE_STAGES; i++) {
							DX8Wrapper::Set_Texture (i, nullptr);
						}
					}
					break;

				case MeshGeometryClass::PRELIT_LIGHTMAP_MULTI_TEXTURE:

					// Disable texturing on all but the zeroth stage of each pass.
					DX8Wrapper::Set_Texture (0, Peek_Texture (0));
					for (i = 1; i < MeshMatDescClass::MAX_TEX_STAGES; i++)
					{
						DX8Wrapper::Set_Texture (i, nullptr);
					}
					break;

				default:
					for (i = 0; i < MeshMatDescClass::MAX_TEX_STAGES; i++)
					{
						DX8Wrapper::Set_Texture (i, Peek_Texture (i));
					}
					break;
			}
		}
		#endif

		/*
		** If the user is not installing LightEnvironmentClasses, we leave the lighting render
		** states untouched.  This way they can set a couple global lights that affect the entire scene.
		*/
		LightEnvironmentClass * lenv = mesh->Get_Lighting_Environment();
		if (lenv != nullptr) {
			SNAPSHOT_SAY(("LightEnvironment, lights: %d",lenv->Get_Light_Count()));
			Renderer::Set_Light_Environment(lenv);
		}
		else {
			SNAPSHOT_SAY(("No light environment"));
		}

		/*
		** Support for ALIGNED and ORIENTED camera modes
		*/
		const Matrix3D* world_transform = &mesh->Get_Transform();
		bool identity=mesh->Is_Transform_Identity();
		Matrix3D tmp_world;

		if (mesh->Peek_Model()->Get_Flag(MeshModelClass::ALIGNED)) {
			SNAPSHOT_SAY(("Camera mode ALIGNED"));

			Vector3 mesh_position;
			Vector3 camera_z_vector;

			TheDX8MeshRenderer.Peek_Camera()->Get_Transform().Get_Z_Vector(&camera_z_vector);
			mesh->Get_Transform().Get_Translation(&mesh_position);

			tmp_world.Obj_Look_At(mesh_position,mesh_position + camera_z_vector,0.0f);
			world_transform = &tmp_world;

		} else if (mesh->Peek_Model()->Get_Flag(MeshModelClass::ORIENTED)) {
			SNAPSHOT_SAY(("Camera mode ORIENTED"));

			Vector3 mesh_position;
			Vector3 camera_position;

			TheDX8MeshRenderer.Peek_Camera()->Get_Transform().Get_Translation(&camera_position);
			mesh->Get_Transform().Get_Translation(&mesh_position);

			tmp_world.Obj_Look_At(mesh_position,camera_position,0.0f);
			world_transform = &tmp_world;

		} else if (mesh->Peek_Model()->Get_Flag(MeshModelClass::SKIN)) {
			SNAPSHOT_SAY(("Set world identity (for skin)"));

			tmp_world.Make_Identity();
			world_transform = &tmp_world;
			identity=true;
		}


		if (identity) {
			SNAPSHOT_SAY(("Set_World_Identity"));
			Renderer::Set_World_Identity();
		}
		else {
			SNAPSHOT_SAY(("Set_World_Transform"));
			Renderer::Set_Transform(RenderTransform_World,*world_transform);
		}


//--------------------------------------------------------------------
		if (mesh->Get_ObjectScale() != 1.0f)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_NORMALIZENORMALS, TRUE);
//--------------------------------------------------------------------
		/*
		** Render mesh using either sorting or immediate pipeline
		*/
		//(gth) this if statement's contents are not tabbed to avoid perforce merge problems...
		if (!DX8RendererDebugger::Is_Enabled() || !mesh->Is_Disabled_By_Debugger()) {

		// GeneralsX @feature dhaap 27/11/2026 per-mesh SM3 per-pixel lighting decision. Only the plain immediate
		// draw below qualifies: a light environment, a single pass, no procedural material passes, no alpha/material
		// override and not sorted. Anything else is drawn with fixed function exactly as before.
		// GeneralsX @bugfix dhaap 28/12/2026 ModernVoxelDestruction: blended overlays of a carved building (damage decal planes,
		// glass) are not clipped by the cut programs' rules for walls: the carve shading painted the China Bunker's roof decal
		// plane into a white sheet. They keep their own program, and are left out where the building under them is gone.
		bool voxelBlended = false, voxelGone = false;
		// The same for untextured team-colour panels (HOUSECOLOR meshes): they are lit by the plain program, which has no
		// clip. That was the bright sheet: the bunker's roof panel in the neutral team's white, alone in the air.
		// Single-pass meshes only: the wall pass of a two-pass wall (reflecting windows under an alpha-blended wall texture)
		// is blended too, and that one is the wall itself and must be carved.
		if (!shadowDepthPass && mesh->Peek_Model()->Get_Pass_Count() == 1 &&
			// (blended walls that write depth are walls: only overlays that do not are left alone; untextured team-colour
			// panels are clipped per pixel by the MeshLitVox* twins)
			theShader.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO && theShader.Get_Depth_Mask() == ShaderClass::DEPTH_WRITE_DISABLE) {
			const RenderObjClass* blendTop = mesh;
			while (blendTop->Get_Container() != nullptr) blendTop = blendTop->Get_Container();
			const float* blendVox = nullptr;
			if (blendTop->Get_Voxel_Cut(blendVox) != nullptr && blendVox != nullptr) {
				voxelBlended = true;
				voxelGone = RenderObjClass::VoxelCarvedHook != nullptr && RenderObjClass::VoxelCarvedHook(blendVox, mesh->Get_Bounding_Sphere().Center);
			}
		}
		bool meshLitDraw = false;
		const MeshLitTwoPassKind twoPass = (!shadowDepthPass && MeshLit_Enabled() && _MeshLitMaterials && mesh->Peek_Model()->Get_Pass_Count() == 2 &&
			_MeshLitMaterialPassMeshes.find(mesh) == _MeshLitMaterialPassMeshes.end()) ?
			MeshLit_Marked_Two_Pass(mesh) : MESHLIT_TWO_PASS_NONE;	// GeneralsX @feature dhaap 24/12/2026 ModernBuildingDamage
		// fog of war: only the material variants know it, and the additive light pass of a night wall does not
		_MeshLitShrouded = !_MeshLitShroudMeshes.empty() && _MeshLitShroudMeshes.find(mesh) != _MeshLitShroudMeshes.end();
		const bool shroudOk = !_MeshLitShrouded || (_MeshLitCategoryMaterial && twoPass != MESHLIT_TWO_PASS_LIGHT);
		if (meshLitCategory && (!markedCategory || twoPass == MESHLIT_TWO_PASS_REFLECTION)) {
			const bool sorted = (!!mesh->Peek_Model()->Get_Flag(MeshGeometryClass::SORT)) && WW3D::Is_Sorting_Enabled();
			const bool overridden = mesh->Get_Alpha_Override() != 1.0 ||
				(mesh->Get_User_Data() && *(int *)mesh->Get_User_Data() == RenderObjClass::USER_DATA_MATERIAL_OVERRIDE);
			if (lenv != nullptr && !sorted && !overridden && shroudOk &&
				(mesh->Peek_Model()->Get_Pass_Count() == 1 || markedCategory || (pass == 0 && twoPass == MESHLIT_TWO_PASS_LIGHT)) &&
				_MeshLitMaterialPassMeshes.find(mesh) == _MeshLitMaterialPassMeshes.end()) {
				// Skins are drawn from the dynamic XYZNDUV2 buffer, not the container's nominal format
				const unsigned fvf = mesh->Peek_Model()->Get_Flag(MeshGeometryClass::SKIN) ? dynamic_fvf_type : container->Get_FVF();
				if (_MeshLitCategoryMaterial) {
					// GeneralsX @feature dhaap 30/11/2026 ModernMaterials base gradient: the position of the whole
					// object (top-level container; game objects stand on the terrain), not of this sub-mesh, so roofs and
					// upper parts are not darkened at their own lower edges. (Bounding boxes are unreliable here: skinned
					// and animated buildings report boxes far larger than the model.)
					const RenderObjClass* top = mesh;
					while (top->Get_Container() != nullptr) top = top->Get_Container();
					if (_MeshLitCategoryStatic) {
						_MeshLitBaseZ = top->Get_Transform().Get_Translation().Z;
					}
					// GeneralsX @feature dhaap 08/12/2026 ModernBattleDamage: the damage state lives on the top-level object (W3DModelDraw)
					_MeshLitBattleChar = top->Get_Battle_Char();
					_MeshLitBattleEmber = top->Get_Battle_Ember();
					// GeneralsX @feature dhaap 10/12/2026 ModernPropVariation: per-instance tint lives on the top-level object too
					_MeshLitChips = top->Get_Chips(_MeshLitChipCount);
					_MeshLitHoles = top->Get_Holes(_MeshLitHoleCount);	// GeneralsX @feature dhaap 22/12/2026 ModernBuildingDamage
					_MeshLitVoxelTex = top->Get_Voxel_Cut(_MeshLitVoxelParams);	// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction
					if (voxelBlended) { _MeshLitVoxelTex = nullptr; _MeshLitVoxelParams = nullptr; }
					const float *vt = top->Get_Variation_Tint();
					_MeshLitVariation[0] = vt[0]; _MeshLitVariation[1] = vt[1]; _MeshLitVariation[2] = vt[2];
				}
				// GeneralsX @feature dhaap 09/12/2026 ModernReadability: owner of the whole object decides the G-buffer unit class
				if (_MeshLitCategoryUnit) {
					const RenderObjClass* top = mesh;
					while (top->Get_Container() != nullptr) top = top->Get_Container();
					_MeshLitPlayerUnit = top->Is_Player_Unit();
				}
				if (!_MeshLitCategoryMaterial) {	// GeneralsX @bugfix dhaap 28/12/2026 plain program: the clip twin needs the carve too
					const RenderObjClass* voxTop = mesh;
					while (voxTop->Get_Container() != nullptr) voxTop = voxTop->Get_Container();
					_MeshLitVoxelTex = voxTop->Get_Voxel_Cut(_MeshLitVoxelParams);
					if (voxelBlended) { _MeshLitVoxelTex = nullptr; _MeshLitVoxelParams = nullptr; }
				}
				_MeshLitMarkedWall = markedCategory;
				meshLitDraw = MeshLit_Begin(vmaterial, markedCategory ? markedShader : theShader, fvf, &meshLitProjectionValid, &meshLitProjection);
			}
			// GeneralsX @feature dhaap 24/12/2026 dev (GX_HOLE_DEBUG): meshes of an object with holes that cannot show them
			static const bool s_holeLog = getenv("GX_HOLE_DEBUG") != nullptr && atoi(getenv("GX_HOLE_DEBUG")) > 0;
			if (s_holeLog && !shadowDepthPass) {
				const RenderObjClass* t = mesh;
				while (t->Get_Container() != nullptr) t = t->Get_Container();
				int hc = 0;
				if (t->Get_Holes(hc) == nullptr || hc == 0) t->Get_Chips(hc);
				const float* dbgVox = nullptr;
				if (hc == 0 && t->Get_Voxel_Cut(dbgVox) != nullptr) hc = 1;	// GeneralsX @feature dhaap 28/12/2026 carved objects too
				static std::unordered_set<std::string> s_seen;
				if (hc > 0 && s_seen.insert(std::string(mesh->Get_Name()) + "/" + (Peek_Texture(0) ? Peek_Texture(0)->Get_Texture_Name().str() : "-")).second)
					fprintf(stderr, "[HOLEPATH%s] %s pass %d two %d lit %d cat %d mat %d passes %d sort %d lenv %d tex %s\n", (meshLitDraw && _MeshLitCategoryMaterial) ? "-OK" : "", mesh->Get_Name(), (int)pass, (int)twoPass, (int)meshLitDraw,
						(int)meshLitCategory, (int)_MeshLitCategoryMaterial, mesh->Peek_Model()->Get_Pass_Count(),
						mesh->Peek_Model()->Get_Flag(MeshGeometryClass::SORT) != 0, lenv != nullptr, Peek_Texture(0) ? Peek_Texture(0)->Get_Texture_Name().str() : "-");
			}
			if (!meshLitDraw && MeshLit_Is_Bound()) {
				DX8Wrapper::Clear_Program();
			}
			if (!meshLitDraw) {
				MeshLit_Unbind_Sidecar();	// GeneralsX @feature dhaap 29/11/2026 fixed function draws see stage 1 empty
			}
		}

		if (voxelGone) {
			// nothing: the wall or roof this overlay lay on is carved away
		} else if (shadowDepthPass) {
			// GeneralsX @feature dhaap 27/11/2026 sun shadow map caster draw (nothing else in the depth pass)
			// GeneralsX @bugfix dhaap 09/12/2026 spinning rotors cast no sun shadow: a blade / prop disc frozen in the
			// shadow map drew a hard straight line (or bar) on the ground under helicopters
			if (shadowCasterCategory && !(SunShadowMapClass::Is_Sun_Depth_Pass() && Is_Rotor_Mesh(mesh))) {
				Matrix4x4 world;
				DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
				// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: the carved volume of the whole object clips its casters
				const RenderObjClass* casterTop = mesh;
				while (casterTop->Get_Container() != nullptr) casterTop = casterTop->Get_Container();
				const float* voxParams = nullptr;
				void* voxTex = casterTop->Get_Voxel_Cut(voxParams);
				if (SunShadowMapClass::Begin_Caster(world, shadowCasterAlphaTest, 96.0f / 255.0f, voxTex, voxParams)) {
					renderer->Render(mesh->Get_Base_Vertex_Offset());
				}
			}
		} else if (meshLitDraw) {
			if (markedCategory) DX8Wrapper::Set_Shader(markedShader);
			// GeneralsX @feature dhaap 27/12/2026 ModernVoxelDestruction: a carved building is drawn two-sided; the cut program
			// shades the back faces as the inner side of its walls (VFACE), so an opening never shows the terrain behind the house
			const bool twoSided = _MeshLitTwoSided;
			unsigned cullWas = D3DCULL_CW;
			if (twoSided) {
				DX8Wrapper::Apply_Render_State_Changes();
				cullWas = DX8Wrapper::Get_DX8_Render_State(D3DRS_CULLMODE);
				DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
			}
			renderer->Render(mesh->Get_Base_Vertex_Offset());
			if (twoSided) DX8Wrapper::Set_DX8_Render_State(D3DRS_CULLMODE, cullWas);
			if (markedCategory) DX8Wrapper::Set_Shader(theShader);
			if (_MeshLitShrouded) _MeshLitShroudDrawn.insert(std::make_pair((const MeshClass*)mesh, markedCategory ? (const DX8PolygonRendererClass*)nullptr : renderer));
		} else if (twoPass == MESHLIT_TWO_PASS_REFLECTION && pass == 0 && lenv != nullptr && mesh->Get_Alpha_Override() == 1.0f) {
			// GeneralsX @feature dhaap 24/12/2026 ModernBuildingDamage: replaced by the program's own reflections in pass 1
		} else if (twoPass == MESHLIT_TWO_PASS_LIGHT && pass == 1) {
			// GeneralsX @bugfix dhaap 28/12/2026 ModernVoxelDestruction: the additive pass (roof gloss, lit windows) is fixed
			// function and cannot be clipped: over a carved-away wall or roof it showed alone, as a bright flat sheet in the air
			// (China Bunker roof). A carved building goes without it: its lights are out.
			const RenderObjClass* lightTop = mesh;
			while (lightTop->Get_Container() != nullptr) lightTop = lightTop->Get_Container();
			const float* lightVox = nullptr;
			if (lightTop->Get_Voxel_Cut(lightVox) == nullptr) {
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ZBIAS, 2);
				renderer->Render(mesh->Get_Base_Vertex_Offset());
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ZBIAS, 0);
			}
		} else if ((!!mesh->Peek_Model()->Get_Flag(MeshGeometryClass::SORT)) && WW3D::Is_Sorting_Enabled()) {
			renderer->Render_Sorted(mesh->Get_Base_Vertex_Offset(),mesh->Get_Bounding_Sphere());
		} else {
			//non-transparent mesh that will be rendered immediately.  Okay to adjust the shader/material
			//if necessary
			if (mesh->Get_Alpha_Override() != 1.0 || (mesh->Get_User_Data() && *(int *)mesh->Get_User_Data() == RenderObjClass::USER_DATA_MATERIAL_OVERRIDE))
			{
				//mesh has material override of some kind
				//adjust the opacity of this model
				float oldOpacity=vmaterial->Get_Opacity();
				Vector3 oldDiffuse;
				Vector2 oldUVOffset;
				unsigned int oldUVOffsetSyncTime;
				vmaterial->Get_Diffuse(&oldDiffuse);
				LinearOffsetTextureMapperClass *oldMapper=(LinearOffsetTextureMapperClass *)vmaterial->Peek_Mapper();
				if ( mesh->Get_User_Data() && *(int *)mesh->Get_User_Data() == RenderObjClass::USER_DATA_MATERIAL_OVERRIDE && oldMapper && oldMapper->Mapper_ID() == TextureMapperClass::MAPPER_ID_LINEAR_OFFSET)
				{	RenderObjClass::Material_Override *matOverride=(RenderObjClass::Material_Override *)mesh->Get_User_Data();
					oldUVOffsetSyncTime = oldMapper->Get_LastUsedSyncTime();
					oldMapper->Set_LastUsedSyncTime(WW3D::Get_Sync_Time());	//make sure zero time passes for the mapper.
					oldMapper->Get_Current_UV_Offset(oldUVOffset);
					oldMapper->Set_Current_UV_Offset(matOverride->customUVOffset);
				}
				else
					oldMapper=nullptr;

				if (mesh->Get_Alpha_Override() != 1.0)
				{
					if (mesh->Is_Additive())
					{
						//additvie blended mesh can't switch to alpha or we will get a black outline.
						//so adjust diffuse color instead.
						vmaterial->Set_Diffuse(mesh->Get_Alpha_Override(),mesh->Get_Alpha_Override(),mesh->Get_Alpha_Override());
						theAlphaShader = theShader;	//keep using additive blending.
					}
					vmaterial->Set_Opacity(mesh->Get_Alpha_Override());
					DX8Wrapper::Set_Shader(theAlphaShader);
					DX8Wrapper::Apply_Render_State_Changes();
					DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF,(int)((float)0x60*mesh->Get_Alpha_Override()));

					renderer->Render(mesh->Get_Base_Vertex_Offset());

					DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF,0x60);
					vmaterial->Set_Opacity(oldOpacity);	//restore previous value
					vmaterial->Set_Diffuse(oldDiffuse.X,oldDiffuse.Y,oldDiffuse.Z);
					DX8Wrapper::Set_Shader(theShader);	//restore previous value
				}
				else
					renderer->Render(mesh->Get_Base_Vertex_Offset());

				if (oldMapper)	//did we override the uv offset?
				{	oldMapper->Set_LastUsedSyncTime(oldUVOffsetSyncTime);
					oldMapper->Set_Current_UV_Offset(oldUVOffset);
				}
				DX8Wrapper::Set_Material(nullptr);	//force a reset of vertex material since we secretly changed opacity
				DX8Wrapper::Set_Material(vmaterial);	//restore previous material.
			}
			else
				renderer->Render(mesh->Get_Base_Vertex_Offset());
		}
//--------------------------------------------------------------------
		if (mesh->Get_ObjectScale() != 1.0f)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_NORMALIZENORMALS, FALSE);
//--------------------------------------------------------------------




        }

		/*
		** Move to the next render task.  Note that the delete should be fast because prt's are pooled
		*/
		PolyRenderTaskClass * next_prt = prt->Get_Next_Visible();

		// remove from list, then delete
		if (last_prt == nullptr) {
		   render_task_head = next_prt;
		} else {
		  last_prt->Set_Next_Visible(next_prt);
		}

		delete prt;
		prt = next_prt;
	}

	// GeneralsX @feature dhaap 27/11/2026 back to fixed function for whatever is drawn next
	if (meshLitCategory && MeshLit_Is_Bound()) {
		DX8Wrapper::Clear_Program();
	}
	MeshLit_Unbind_Sidecar();	// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps
	_MeshLitCategoryMaterial = false;	// GeneralsX @feature dhaap 30/11/2026 ModernMaterials
	_MeshLitCategoryStatic = false;
	_MeshLitCategoryUnit = false;	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact
	_MeshLitCategoryUntexturedPaint = false;	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor
	_MeshLitCategoryDetail = false;
	_MeshLitCategorySidecar = nullptr;
	if (shadowDepthPass) {
		DX8Wrapper::Clear_Program();
	}

	if (!renderTasksRemaining)
	{
		WWASSERT(!render_task_head);
		Clear_Render_List();
	}
}

void DX8TextureCategoryClass::Clear_Render_List()
{
	while (render_task_head != nullptr)
	{
		PolyRenderTaskClass* next = render_task_head->Get_Next_Visible();
		delete render_task_head;
		render_task_head = next;
	}
}


DX8MeshRendererClass::DX8MeshRendererClass()
	:
	camera(nullptr),
	enable_lighting(true),
	texture_category_container_list_skin(nullptr),
	visible_decal_meshes(nullptr)
{
}

DX8MeshRendererClass::~DX8MeshRendererClass()
{
	Shutdown();
}

void DX8MeshRendererClass::Init()
{
	// DMS - Only allocate one if we have not already (leak fix)
	if(!texture_category_container_list_skin)
		texture_category_container_list_skin = W3DNEW FVFCategoryList;
}

void DX8MeshRendererClass::Shutdown()
{
	camera = nullptr;
	visible_decal_meshes = nullptr;
	Invalidate(true);
	Clear_Pending_Delete_Lists();
	_TempVertexBuffer.Clear();	//free memory
	_TempNormalBuffer.Clear();
	// GeneralsX @feature dhaap 27/11/2026 release the per-pixel lighting program (the material pass set is not
	// touched here: this also runs from TheDX8MeshRenderer's static destructor, after the set is destroyed)
	REF_PTR_RELEASE(_MeshLitProgram);
	REF_PTR_RELEASE(_MeshLitShadowProgram);
	// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps programs and cached sidecars
	REF_PTR_RELEASE(_MeshLitNrmProgram);
	REF_PTR_RELEASE(_MeshLitNrmShadowProgram);
	REF_PTR_RELEASE(_MeshLitMatProgram);	// GeneralsX @feature dhaap 30/11/2026 ModernMaterials
	REF_PTR_RELEASE(_MeshLitMatShadowProgram);
	for (int i = 0; i < MESHLIT_GBUF_VARIANTS; ++i) {	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
		REF_PTR_RELEASE(_MeshLitGBufPrograms[i]);
	}
	for (int i = 0; i < MESHLIT_HDR_VARIANTS; ++i) {	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
		REF_PTR_RELEASE(_MeshLitHDRPrograms[i]);
	}
	MeshLit_Release_Sidecars();
	SunShadowMapClass::Shutdown();
}

// ----------------------------------------------------------------------------

void DX8MeshRendererClass::Clear_Pending_Delete_Lists()
{
	while (DX8TextureCategoryClass* category=texture_category_delete_list.Remove_Head()) {
		delete category;
	}
	while (DX8FVFCategoryContainer* container=fvf_category_container_delete_list.Remove_Head()) {
		delete container;
	}
}

// ----------------------------------------------------------------------------

static void Add_Rigid_Mesh_To_Container(FVFCategoryList* container_list,unsigned fvf,MeshModelClass* mmc)
{
	WWASSERT(container_list);
	DX8FVFCategoryContainer * container = nullptr;
	bool sorting=((!!mmc->Get_Flag(MeshModelClass::SORT)) && WW3D::Is_Sorting_Enabled() && (mmc->Get_Sort_Level() == SORT_LEVEL_NONE));

	FVFCategoryListIterator it(container_list);
	while (!it.Is_Done()) {
		container = it.Peek_Obj();
		if (sorting==container->Is_Sorting() && container->Check_If_Mesh_Fits(mmc)) {
			container->Add_Mesh(mmc);
			return;
		}
		it.Next();
	}

	container=W3DNEW DX8RigidFVFCategoryContainer(fvf,sorting);
	container_list->Add_Tail(container);
	container->Add_Mesh(mmc);
}

// ----------------------------------------------------------------------------

void DX8MeshRendererClass::Unregister_Mesh_Type(MeshModelClass* mmc)
{
	while (DX8PolygonRendererClass* n=mmc->PolygonRendererList.Remove_Head()) {
		delete n;
	}
	_RegisteredMeshList.Remove(mmc);

	// Also remove the gap filler!
	if (mmc->GapFiller) {
		GapFillerClass* gf=mmc->GapFiller;
		mmc->GapFiller=nullptr;
		delete gf;
	}

}


void DX8MeshRendererClass::Register_Mesh_Type(MeshModelClass* mmc)
{
	WWMEMLOG(MEM_GEOMETRY);
#ifdef ENABLE_CATEGORY_LOG
	WWDEBUG_SAY(("Registering mesh: %s (%d polys, %d verts + %d gap polygons)",mmc->Get_Name(),mmc->Get_Polygon_Count(),mmc->Get_Vertex_Count(),mmc->Get_Gap_Filler_Polygon_Count()));
#endif
	bool skin=(mmc->Get_Flag(MeshModelClass::SKIN) && mmc->VertexBoneLink);
	bool sorting=((!!mmc->Get_Flag(MeshModelClass::SORT)) && WW3D::Is_Sorting_Enabled() && (mmc->Get_Sort_Level() == SORT_LEVEL_NONE));

	if (skin) {

		/*
		** This mesh is a skin.  Add it to a DX8SkinFVFCategoryContainer.
		*/
		WWASSERT(texture_category_container_list_skin);

		FVFCategoryListIterator it(texture_category_container_list_skin);
		while (!it.Is_Done()) {
			DX8FVFCategoryContainer * container = it.Peek_Obj();
			if (sorting==container->Is_Sorting() && container->Check_If_Mesh_Fits(mmc)) {
				container->Add_Mesh(mmc);
				return;
			}
			it.Next();
		}

		DX8FVFCategoryContainer * new_container=W3DNEW DX8SkinFVFCategoryContainer(sorting);
		texture_category_container_list_skin->Add_Tail(new_container);
		new_container->Add_Mesh(mmc);

	} else {

		/*
		** We should never try to add the same mesh model to the system twice.
		*/
		WWASSERT_PRINT(_RegisteredMeshList.Contains(mmc) == false,("Mesh name: %s",mmc->Get_Name()));

		/*
		** If the previous step didn't add the mesh, then we have to actually process this mesh
		*/
		if (!_RegisteredMeshList.Contains(mmc)) {

			unsigned fvf=DX8FVFCategoryContainer::Define_FVF(mmc,enable_lighting);

			/*
			** Search for an existing FVF Category Container that matches this mesh
			*/
			int i=0;
			for (;i<texture_category_container_lists_rigid.Count();++i) {
				FVFCategoryList * list=texture_category_container_lists_rigid[i];
				WWASSERT(list);
				DX8FVFCategoryContainer * container=list->Peek_Head();
				if (container && container->Get_FVF()!=fvf) continue;

				Add_Rigid_Mesh_To_Container(list,fvf,mmc);
				break;
			}

			if (i==texture_category_container_lists_rigid.Count()) {

				/*
				** We couldn't find an existing FVF category container so we have to add one.  Future
				** meshes that use this FVF will also be able to use this container.
				*/
				FVFCategoryList * new_fvf_category = W3DNEW FVFCategoryList();
				texture_category_container_lists_rigid.Add(new_fvf_category);
				Add_Rigid_Mesh_To_Container(new_fvf_category,fvf,mmc);
			}

			/*
			** Done processing the mesh, add its polygon renderers to the global registered mesh list
			*/
			if (mmc->PolygonRendererList.Is_Empty() == false) {
				_RegisteredMeshList.Add_Tail(mmc);
			}
			else {
				WWDEBUG_SAY(("Error: Register_Mesh_Type failed! file: %s line: %d",__FILE__,__LINE__));
			}
		}
	}
}

static unsigned statistics_requested=0;

void DX8MeshRendererClass::Request_Log_Statistics()
{
	statistics_requested=WW3D::Get_Frame_Count();
}


// ---------------------------------------------------------------------------
//
// Render all meshes that are added to visible lists
//
// ---------------------------------------------------------------------------

static void Render_FVF_Category_Container_List(FVFCategoryList& list)
{
	FVFCategoryListIterator it(&list);
	while (!it.Is_Done()) {
		it.Peek_Obj()->Render();
		it.Next();
	}
}

static void Render_FVF_Category_Container_List_Delayed_Passes(FVFCategoryList& list)
{
	FVFCategoryListIterator it(&list);
	while (!it.Is_Done()) {
		it.Peek_Obj()->Render_Delayed_Procedural_Material_Passes();
		it.Next();
	}
}

void DX8MeshRendererClass::Flush()
{
	int i;

	WWPROFILE("DX8MeshRenderer::Flush");
	if (!camera) return;
	GXFrameStatsScope meshScope(GXFS_MESH);	// GeneralsX @perf dhaap 29/11/2026 GX_FRAMESTATS section timing
	Log_Statistics_String(true);

	/*
	** Render the FVF categories.  Note that it is critical that skins be
	** rendered *after* the rigid meshes.  This is caused by the fact that an object may
	** have its base passes disabled and a translucent procedural material pass rendered
	** instead.  In this case, technically we have to delay rendering of the material pass but
	** for skins we just render these passes as we go because we can assume that the
	** bulk of the meshes have already been drawn (there would be extra overhead involved
	** in solving this for skins)
	*/
	for (i=0;i<texture_category_container_lists_rigid.Count();++i) {
		Render_FVF_Category_Container_List(*texture_category_container_lists_rigid[i]);
	}

	Render_FVF_Category_Container_List(*texture_category_container_list_skin);

	Render_Decal_Meshes();

	/*
	** Render the translucent procedural material passes that were applied to meshes that
	** had their base passes disabled.
	*/
	for (i=0;i<texture_category_container_lists_rigid.Count();++i) {
		Render_FVF_Category_Container_List_Delayed_Passes(*texture_category_container_lists_rigid[i]);
	}

	DX8Wrapper::Set_Vertex_Buffer(nullptr);
	DX8Wrapper::Set_Index_Buffer(nullptr,0);

	// GeneralsX @feature dhaap 27/11/2026 material passes registered for this flush have all been drawn
	if (!_MeshLitMaterialPassMeshes.empty()) {
		_MeshLitMaterialPassMeshes.clear();
	}
	_MeshLitShroudMeshes.clear();
	_MeshLitShroudDrawn.clear();
}


void DX8MeshRendererClass::Add_To_Render_List(DecalMeshClass * decalmesh)
{
	WWASSERT(decalmesh != nullptr);
	decalmesh->Set_Next_Visible(visible_decal_meshes);
	visible_decal_meshes = decalmesh;
}

void DX8MeshRendererClass::Render_Decal_Meshes()
{
	DecalMeshClass * decal_mesh = visible_decal_meshes;
	if (!decal_mesh) return;

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZBIAS,8);

	while (decal_mesh != nullptr) {
		decal_mesh->Render();
		decal_mesh = decal_mesh->Peek_Next_Visible();
	}
	visible_decal_meshes = nullptr;

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZBIAS,0);
}

// ----------------------------------------------------------------------------

static void Log_Container_List(FVFCategoryList& container_list,bool only_visible)
{
	FVFCategoryListIterator it(&container_list);
	while (!it.Is_Done()) {
		it.Peek_Obj()->Log(only_visible);
		it.Next();
	}
}

void DX8MeshRendererClass::Log_Statistics_String(bool only_visible)
{
	if (statistics_requested!=WW3D::Get_Frame_Count()) return;

	for (int i=0;i<texture_category_container_lists_rigid.Count();++i) {
		Log_Container_List(*texture_category_container_lists_rigid[i],only_visible);
	}
	Log_Container_List(*texture_category_container_list_skin,only_visible);

}

static void Invalidate_FVF_Category_Container_List(FVFCategoryList& list)
{
	while (DX8FVFCategoryContainer* fvf_category=list.Remove_Head()) {
		delete fvf_category;
	}
}

void DX8MeshRendererClass::Invalidate( bool shutdown)
{
	WWMEMLOG(MEM_RENDERER);
	_RegisteredMeshList.Reset_List();

	for (int i=0;i<texture_category_container_lists_rigid.Count();++i) {
		Invalidate_FVF_Category_Container_List(*texture_category_container_lists_rigid[i]);
		delete texture_category_container_lists_rigid[i];
	}
	if (texture_category_container_list_skin) {
		Invalidate_FVF_Category_Container_List(*texture_category_container_list_skin);
		delete texture_category_container_list_skin;
		texture_category_container_list_skin=nullptr;
	}

	if (!shutdown)
		texture_category_container_list_skin = W3DNEW FVFCategoryList;

	texture_category_container_lists_rigid.Delete_All();
}






