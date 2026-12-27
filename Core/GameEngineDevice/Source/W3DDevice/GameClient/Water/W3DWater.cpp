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

// FILE: W3DWater.cpp /////////////////////////////////////////////////////////////////////////////
// Created:   Mark Wilczynski, June 2001
// Desc:      Draw reflective water surface.  Also handles drawing of waves/ripples
//			  on the surface.
///////////////////////////////////////////////////////////////////////////////////////////////////

#define SCROLL_UV

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////

#include "W3DDevice/GameClient/W3DModernSky.h"	// GeneralsX @feature dhaap 08/12/2026 ModernSky
#include "W3DDevice/GameClient/W3DWater.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include "W3DDevice/GameClient/W3DWaterTracks.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "WW3D2/colourtune.h"
#include "WW3D2/texture.h"
#include "WW3D2/assetmgr.h"
#include "WW3D2/rinfo.h"
#include "WW3D2/camera.h"
#include "WW3D2/scene.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/Renderer.h"
#include "WW3D2/light.h"
#include "d3dx8math.h"
// GeneralsX @bugfix BenderAI 13/02/2026 Include d3dx8core.h for LPD3DXBUFFER
#include "d3dx8core.h"
#include "WWLib/simplevec.h"
#include "WW3D2/mesh.h"
#include "WW3D2/matinfo.h"

#include "Common/FramePacer.h"
#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "Common/PerfTimer.h"
#include "Common/Xfer.h"
#include "Common/GameLOD.h"

#include "GameClient/Color.h"
#include "GameClient/Water.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/PolygonTrigger.h"
#include "GameLogic/ScriptEngine.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "W3DDevice/GameClient/W3DPoly.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "W3DDevice/GameClient/W3DCustomScene.h"
// GeneralsX @feature dhaap 27/11/2026 SM3 water programs (ModernWater)
#include "WW3D2/shaderprogram.h"
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "WW3D2/sunshadowmap.h"	// GeneralsX @feature dhaap 29/11/2026 water receives the sun shadow
#include "WW3D2/scenedepth.h"	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth reads the camera depth prepass
#include "W3DDevice/GameClient/W3DPostProcess.h"	// GeneralsX @feature dhaap 30/11/2026 ModernSSR (opaque scene copy)
#include <cstring>
#include <cstdio>	// GeneralsX @feature dhaap 30/11/2026 GX_WATERDEPTH tuning override
#include <cstdlib>
#include "WW3D2/gxdevshaders.h"	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze
// GeneralsX @feature dhaap 09/12/2026 ModernWater2 wakes (read-only object positions)
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameClient/Drawable.h"
#include "GameLogic/Module/PhysicsUpdate.h"



#define MIPMAP_BUMP_TEXTURE

// DEFINES ////////////////////////////////////////////////////////////////////////////////////////
#define SKYPLANE_SIZE	(384.0f*MAP_XY_FACTOR)
#define SKYPLANE_HEIGHT	(30.0f)

#define SKYBODY_TEXTURE	"TSMoonLarg.tga"
#define SKYBODY_SIZE	45.0f		//extent or radius of sky body

#define SKYBODY_X	150.0f	//location of skybody
#define SKYBODY_Y	550.0f	//location of skybody

/* in the bay
#define SKYBODY_X	120.0f			//location of skybody
#define SKYBODY_Y	75.0f			//location of skybody
*/

#define SKYBODY_HEIGHT	SKYPLANE_HEIGHT	//altitude of sky body (z-buffer disabled, so can equal sky height).

//GeForce3 water system defines
#define PATCH_SIZE 15		//number of vertices on patch edge.  Large patches may waste vertices off edge of screen.
#define PATCH_UV_TILES	42	//number of times the bump map texture is tiled across patch (must be integer!).
#define PATCH_SCALE (4.0f * MAP_XY_FACTOR)	//horizontal scale factor. Adjust this and size to get desired vertex density.
#define SEA_REFLECTION_SIZE 256		//dimensions of reflection texture
// GeneralsX @feature BenderAI 08/10/2026 Water reflection constants from Reforged
#define WATER_REFLECTION_SIZE 512	//dimensions of the reflection texture laid over map water
#define WATER_REFLECTION_AREA_MARGIN 0.05f	//slack around the water's screen area, so filtering at its edge reads inside it
// GeneralsX @tweak fbraz3 08/10/2026 Softened reflection strength from 0.55f to 0.35f for natural translucent water
#define WATER_REFLECTION_STRENGTH 0.35f	//how far a reflected object darkens the water under it
#define WATER_REFLECTION_SKY_COLOR Vector3(1.0f,1.0f,1.0f)	//white, so where nothing stands the water keeps its own colour

#define SEA_BUMP_SCALE		(0.06f)		//scales the du/dv offsets stored in bump map (~ amount to perturb)
#define BUMP_SIZE (50.f)
#define REFLECTION_FACTOR 0.1f

#define PATCH_WIDTH (PATCH_SIZE-1)	//internal defines
#define PATCH_UV_SCALE	((Real)PATCH_UV_TILES/(Real)PATCH_WIDTH)

//3D Grid Mesh Water defines.
#define WATER_MESH_OPACITY		0.5f
#define WATER_MESH_X_VERTICES	128
#define WATER_MESH_Y_VERTICES	128
#define WATER_MESH_SPACING	MAP_XY_FACTOR	//same as terrain

#ifdef USE_MESH_NORMALS
#define WATER_MESH_FVF	DX8_FVF_XYZNDUV2
typedef VertexFormatXYZNDUV2 MaterMeshVertexFormat;
#else
#define WATER_MESH_FVF	DX8_FVF_XYZDUV2
typedef VertexFormatXYZDUV2 MaterMeshVertexFormat;
#endif

#define DRAW_WATER_WAKES
/// @todo: Fix clipping of objects that intersect the mirror surface
//#define CLIP_GEOMETRY_TO_PLANE	// this enables clipping of objects that intersect the mirror surfaces

// Some shader combinations that can be useful in rendering water:

// Modulate stage0 with stage1 texture.  Also modulate stage 0 with vertex color.
#define SC_DETAIL_BLEND ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_SRC_ALPHA,ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, 	ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_ENABLE, ShaderClass::DETAILCOLOR_DETAILBLEND, ShaderClass::DETAILALPHA_DISABLE) )

// Just a z-buffer fill, nothing is written to the color buffer.
#define SC_ZFILL_BLEND ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_DISABLE, ShaderClass::SRCBLEND_ZERO, \
	ShaderClass::DSTBLEND_ONE, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, ShaderClass::TEXTURING_ENABLE, \
	ShaderClass::DETAILCOLOR_SCALE, ShaderClass::DETAILALPHA_DISABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_SCALE, ShaderClass::DETAILALPHA_DISABLE) )

// No texturing, just vertex color with vertex alpha
#define SC_ZFILL_BLENDx ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE, \
	ShaderClass::SRCBLEND_ZERO, ShaderClass::DSTBLEND_SRC_COLOR, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_ENABLE, \
	ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Modulate blended with vertex alpha modulation
#define SC_ZFILL_MODULATE_TEX ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_ZERO, ShaderClass::DSTBLEND_SRC_COLOR, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Alpha blended with vertex alpha modulation
#define SC_ZFILL_ALPHA_TEX ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_SRC_ALPHA, ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_DISABLE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Alpha blended with vertex alpha modulation
#define SC_OPAQUE_TEXONLY ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_ONE, ShaderClass::DSTBLEND_ZERO, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_DISABLE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

// Alpha blended with vertex alpha modulation
#define SC_ZFILL_BLEND3 ( SHADE_CNST(ShaderClass::PASS_LEQUAL, ShaderClass::DEPTH_WRITE_ENABLE, ShaderClass::COLOR_WRITE_ENABLE,\
	ShaderClass::SRCBLEND_SRC_ALPHA, ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA, ShaderClass::FOG_DISABLE, ShaderClass::GRADIENT_MODULATE, ShaderClass::SECONDARY_GRADIENT_DISABLE, \
	ShaderClass::TEXTURING_ENABLE, ShaderClass::ALPHATEST_DISABLE, ShaderClass::CULL_MODE_DISABLE, ShaderClass::DETAILCOLOR_DISABLE, ShaderClass::DETAILALPHA_DISABLE) )

static ShaderClass zFillAlphaShader(SC_ZFILL_BLEND3);
static ShaderClass blendStagesShader(SC_DETAIL_BLEND);

WaterRenderObjClass *TheWaterRenderObj=nullptr; ///<global water rendering object

static Int getRiverVertexDiffuse(W3DShroud *shroud, Real x, Real y, Real shadeR, Real shadeG, Real shadeB, Int diffuse)
{
	if (!shroud)
		return diffuse;

	Int cellX = (Int)(x / shroud->getCellWidth());
	Int cellY = (Int)(y / shroud->getCellHeight());
	W3DShroudLevel level = shroud->getShroudLevel(cellX, cellY);
	Real shroudScale = (Real)level / 255.0f;
	return GameMakeColor(
		(Int)(shadeR * shroudScale),
		(Int)(shadeG * shroudScale),
		(Int)(shadeB * shroudScale),
		(diffuse >> 24) & 0xff);
}

void doSkyBoxSet(Bool startDraw)
{
	if (TheWritableGlobalData)
		TheWritableGlobalData->m_drawSkyBox = startDraw;
}


#define DONUT_SIDES	90
#define INNER_RADIUS 200.0f
#define OUTER_RADIUS 250.0f
#define TEXTURE_REPEAT_COUNT 16
#define DONUT_HEIGHT	15.0f
//#define DO_FLAT_DONUT
#define AMP_SCALE	(30.0f/120.0f)
#define WAVE_FREQ	0.3f
#define AMP_SCALE2	(10.0f/120.0f)
#define NOISE_FREQ	(2.0f*PI/WAVE_FREQ)

#define NOISE_REPEAT_FACTOR ((float)(1.0f/(16.0f)))


static Bool wireframeForDebug = 0;

void WaterRenderObjClass::setupJbaWaterShader()
{
	if (!TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);
	else
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAdditiveShader);

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	m_riverTexture->Get_Filter().Set_Mag_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Min_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_BEST);


//	Setting *setting=&m_settings[m_tod];


	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_ADD );
	if (!m_riverAlphaEdge->Is_Initialized())
		m_riverAlphaEdge->Init();
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(3,m_riverAlphaEdge->Peek_D3D_Texture());
	DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_TEXCOORDINDEX, 1);

	Bool doSparkles = true;

	if (m_riverWaterPixelShader && doSparkles) {
		if (!m_waterSparklesTexture->Is_Initialized())
			m_waterSparklesTexture->Init();
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(1,m_waterSparklesTexture->Peek_D3D_Texture());

		if (!m_waterNoiseTexture->Is_Initialized())
			m_waterNoiseTexture->Init();
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(2,m_waterNoiseTexture->Peek_D3D_Texture());

		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

		// GeneralsX @bugfix BenderAI 13/02/2026 Matrix4x4 for GLM compatibility (fighter19 pattern)
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);
		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);
		D3DXMATRIX scale;
		D3DXMatrixScaling(&scale, NOISE_REPEAT_FACTOR, NOISE_REPEAT_FACTOR,1);
		Matrix4x4 destMatrix;
		*((D3DXMATRIX*)&destMatrix) = inv * scale;
		D3DXMatrixTranslation(&scale, m_riverVOrigin, m_riverVOrigin,0);
		*((D3DXMATRIX*)&destMatrix) = *((D3DXMATRIX*)&destMatrix)*scale;
		DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, destMatrix);

	}
	m_pDev->SetTextureStageState( 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 1, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 2, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 3, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 3, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	if (m_riverWaterPixelShader){
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(0,   D3DXVECTOR4(REFLECTION_FACTOR, REFLECTION_FACTOR, REFLECTION_FACTOR, 1.0f), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_riverWaterPixelShader);
	}
}




//-------------------------------------------------------------------------------------------------
/** Destructor. Releases w3d assets. */
//-------------------------------------------------------------------------------------------------
WaterRenderObjClass::~WaterRenderObjClass()
{
	REF_PTR_RELEASE(m_meshVertexMaterialClass);
	REF_PTR_RELEASE(m_vertexMaterialClass);
	REF_PTR_RELEASE(m_meshLight);
	REF_PTR_RELEASE(m_alphaClippingTexture);
	REF_PTR_RELEASE (m_skyBox);

	REF_PTR_RELEASE (m_riverTexture);
	REF_PTR_RELEASE (m_whiteTexture);
	REF_PTR_RELEASE (m_waterNoiseTexture);
	REF_PTR_RELEASE (m_riverAlphaEdge);
	REF_PTR_RELEASE (m_waterSparklesTexture);
	// GeneralsX @feature dhaap 27/11/2026 SM3 water programs (device handles go with ShaderProgramClass::_Release_All)
	REF_PTR_RELEASE (m_modernWaterProgram);
	REF_PTR_RELEASE (m_modernSeaProgram);
	REF_PTR_RELEASE (m_modernWaterShadowProgram);	// GeneralsX @feature dhaap 29/11/2026

	Int i;

	for(i=0; i<TIME_OF_DAY_COUNT; i++)
	{	REF_PTR_RELEASE(m_settings[i].skyTexture);
		REF_PTR_RELEASE(m_settings[i].waterTexture);
	}

	i=NUM_BUMP_FRAMES;
	while (i--)
	{	SAFE_RELEASE( m_pBumpTexture[i]);
		SAFE_RELEASE( m_pBumpTexture2[i]);
	}

	delete [] m_meshData;
	m_meshData = nullptr;
	m_meshDataSize = 0;

	//Release strings allocated inside global water settings.
	for  (i=0; i<TIME_OF_DAY_COUNT; i++)
	{	WaterSettings[i].m_skyTextureFile.clear();
		WaterSettings[i].m_waterTextureFile.clear();
	}
	deleteInstance((WaterTransparencySetting*)TheWaterTransparency.getNonOverloadedPointer());
	TheWaterTransparency = nullptr;
	ReleaseResources();

	delete m_waterTrackSystem;
}

//-------------------------------------------------------------------------------------------------
/** Constructor. Just nulls out some variables. */
//-------------------------------------------------------------------------------------------------
WaterRenderObjClass::WaterRenderObjClass()
{
	memset( &m_settings, 0, sizeof( m_settings ) );
	m_dx=0;
	m_dy=0;
	m_indexBuffer=nullptr;
	m_waterTrackSystem = nullptr;
	m_doWaterGrid = FALSE;
	m_meshVertexMaterialClass=nullptr;
	m_meshLight=nullptr;
	m_vertexMaterialClass=nullptr;
	m_alphaClippingTexture=nullptr;
	m_useCloudLayer=true;
	m_waterType = WATER_TYPE_0_TRANSLUCENT;
	m_tod=TIME_OF_DAY_AFTERNOON;
	m_pReflectionTexture=nullptr;
	m_pReflectionZTexture=nullptr;
	m_reflectionLevel=0;
	m_reflectionAreaMin.Set(-1.0f, -1.0f);
	m_reflectionAreaMax.Set(1.0f, 1.0f);
	m_reflectionCameraTransform.Make_Identity();
	m_reflectionReused=FALSE;
	m_reflectionTextureValid=FALSE;
	m_skyBox=nullptr;
	m_vertexBufferD3D=nullptr;
	m_indexBufferD3D=nullptr;
	m_vertexBufferD3DOffset=0;

	m_dwWavePixelShader=0;
	m_dwWaveVertexShader=0;
	m_meshData=nullptr;
	m_meshDataSize = 0;
	m_meshInMotion = FALSE;
	m_gridOrigin=Vector2(0,0);
	m_gridDirectionX=Vector2(1.0f,0.0f);
	m_gridDirectionY=Vector2(1.0f,0.0f);

	m_gridCellSize=WATER_MESH_SPACING;
	m_gridCellsX=WATER_MESH_X_VERTICES;
	m_gridCellsY=WATER_MESH_Y_VERTICES;
	m_gridWidth = m_gridCellsX * m_gridCellSize;
	m_gridHeight = m_gridCellsY * m_gridCellSize;

	Int i=NUM_BUMP_FRAMES;
	while (i--)
		m_pBumpTexture[i]=nullptr;

	m_riverVOrigin=0;
	m_riverTexture=nullptr;
	m_whiteTexture=nullptr;
	m_waterNoiseTexture=nullptr;
	m_riverAlphaEdge=nullptr;
	m_waterPixelShader=0;		///<D3D handle to pixel shader.
	m_riverWaterPixelShader=0;		///<D3D handle to pixel shader.
	m_trapezoidWaterPixelShader=0;		///<D3D handle to pixel shader.
	m_reflectionPixelShader=0;
	m_waterSparklesTexture=nullptr;
	m_riverXOffset=0;
	m_riverYOffset=0;
	// GeneralsX @feature dhaap 27/11/2026 SM3 water programs, created in init()
	m_modernWaterProgram=nullptr;
	m_modernSeaProgram=nullptr;
	m_modernWaterShadowProgram=nullptr;	// GeneralsX @feature dhaap 29/11/2026
	m_modernWaterShadowBound=FALSE;
	m_modernWaterDepthBound=FALSE;	// GeneralsX @feature dhaap 30/11/2026
}

//-------------------------------------------------------------------------------------------------
/** WW3D method that returns object bounding sphere used in frustum culling*/
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::Get_Obj_Space_Bounding_Sphere(SphereClass & sphere) const
{
	//Since this object is more of a system (containing lots of water pieces),
	//let's disable culling by making bounds huge.  Let each piece do it's own cull.
	Vector3	ObjSpaceCenter(0,0,0);
//	Vector3	ObjSpaceRadius(m_dx,m_dy,0);
	Vector3	ObjSpaceRadius(50000,50000,0);

	sphere.Init(ObjSpaceCenter,ObjSpaceRadius.Length());
}

//-------------------------------------------------------------------------------------------------
/** WW3D method that returns object bounding box used in collision detection*/
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::Get_Obj_Space_Bounding_Box(AABoxClass & box) const
{
	//Since this object is more of a system (containing lots of water pieces),
	//let's disable culling by making bounds huge.  Let each piece do it's own cull.

	Vector3	ObjSpaceCenter(0,0,0);
	Vector3	ObjSpaceExtents(50000,50000,0.001f*m_dy);	//since mirror is a plane, it has no thickness. Set to m_dy/1000.

	box.Init(ObjSpaceCenter,ObjSpaceExtents);
}

//-------------------------------------------------------------------------------------------------
/** returns the class id, so the scene can tell what kind of render object it has. */
//-------------------------------------------------------------------------------------------------
Int WaterRenderObjClass::Class_ID() const
{
	return RenderObjClass::CLASSID_UNKNOWN;
}

//-------------------------------------------------------------------------------------------------
/** Not used, but required virtual method. */
//-------------------------------------------------------------------------------------------------
RenderObjClass *	 WaterRenderObjClass::Clone() const
{
	assert(false);
	return nullptr;
}

//-------------------------------------------------------------------------------------------------
/** Copies raw bits from pBumpSrc (a regular grayscale texture) into a D3D
	*   bump-map format. */
//-------------------------------------------------------------------------------------------------
HRESULT WaterRenderObjClass::initBumpMap(LPDIRECT3DTEXTURE8 *pTex, TextureClass *pBumpSource)
{
    SurfaceClass::SurfaceDescription    d3dsd;
	SurfaceClass * surf;
    D3DLOCKED_RECT     d3dlr;
	DWORD dwSrcPitch;
	BYTE* pSrc;
	Int numLevels;

#ifdef MIPMAP_BUMP_TEXTURE

	pBumpSource->Get_Level_Description(d3dsd);

	if (Get_Bytes_Per_Pixel(d3dsd.Format) != 4)
	{
		// LORENZEN WAS BUGGED BY THIS,
		//		DEBUG_CRASH(("WaterRenderObjClass::Invalid BumpMap format - Was it compressed?") );
		return S_OK;
	}

	if (pBumpSource->Peek_D3D_Texture())
	{
		numLevels=pBumpSource->Peek_D3D_Texture()->GetLevelCount();
	}
	else
		return S_OK;

	pTex[0]=DX8Wrapper::_Create_DX8_Texture(d3dsd.Width,d3dsd.Height,WW3D_FORMAT_U8V8,MIP_LEVELS_ALL,D3DPOOL_MANAGED,false);

	for (Int level=0; level < numLevels; level++)
	{
		surf=pBumpSource->Get_Surface_Level(level);
		surf->Get_Description(d3dsd);
		pSrc=(unsigned char *)surf->Lock((int *)&dwSrcPitch);

		pTex[0]->LockRect( level, &d3dlr, nullptr, 0 );
		DWORD dwDstPitch = (DWORD)d3dlr.Pitch;
		BYTE* pDst       = (BYTE*)d3dlr.pBits;

		for( DWORD y=0; y<d3dsd.Height; y++ )
		{
			BYTE* pDstT  = pDst;
			BYTE* pSrcB0 = (BYTE*)pSrc;
			BYTE* pSrcB1 = ( pSrcB0 + dwSrcPitch );
			BYTE* pSrcB2 = ( pSrcB0 - dwSrcPitch );

			if( y == d3dsd.Height-1 )  // Don't go past the last line
				pSrcB1 = pSrcB0;
			if( y == 0 )               // Don't go before first line
				pSrcB2 = pSrcB0;

			for( DWORD x=0; x<d3dsd.Width; x++ )
			{
				LONG v00 = 256-*(pSrcB0+0); // Get the current pixel
				LONG v01 = 256-*(pSrcB0+4); // and the pixel to the right
				LONG vM1 = 256-*(pSrcB0-4); // and the pixel to the left
				LONG v10 = 256-*(pSrcB1+0); // and the pixel one line below.
				LONG v1M = 256-*(pSrcB2+0); // and the pixel one line above.

				LONG iDu = (vM1-v01); // The delta-u bump value
				LONG iDv = (v1M-v10); // The delta-v bump value

				if( (v00 < vM1) && (v00 < v01) )  // If we are at valley
				{
					iDu = vM1-v00;                 // Choose greater of 1st order diffs
					if( iDu < v00-v01 )
						iDu = v00-v01;
				}

				// The luminance bump value (land masses are less shiny)
				WORD uL = ( v00>1 ) ? 63 : 127;

				switch( D3DFMT_V8U8)//m_BumpMapFormat )
				{
					case D3DFMT_V8U8:
						*pDstT++ = (BYTE)iDu;
						*pDstT++ = (BYTE)iDv;
						break;

					case D3DFMT_L6V5U5:
						*(WORD*)pDstT  = (WORD)( ( (iDu>>3) & 0x1f ) <<  0 );
						*(WORD*)pDstT |= (WORD)( ( (iDv>>3) & 0x1f ) <<  5 );
						*(WORD*)pDstT |= (WORD)( ( ( uL>>2) & 0x3f ) << 10 );
						pDstT += 2;
						break;

					case D3DFMT_X8L8V8U8:
						*pDstT++ = (BYTE)iDu;
						*pDstT++ = (BYTE)iDv;
						*pDstT++ = (BYTE)uL;
						*pDstT++ = (BYTE)0L;
						break;
				}

				// Move one pixel to the left (src is 32-bpp)
				pSrcB0+=4;   pSrcB1+=4;   pSrcB2+=4;
			}

			// Move to the next line
			pSrc += dwSrcPitch;    pDst += dwDstPitch;
		}

		pTex[0]->UnlockRect(level);
		surf->Unlock();
		REF_PTR_RELEASE (surf);
	}

#else
	surf=pBumpSource->Get_Surface_Level();
	surf->Get_Description(d3dsd);
	pSrc=(unsigned char *)surf->Lock((int *)&dwSrcPitch);

    // Create the bumpmap's surface and texture objects
	m_pBumpTexture[i]=DX8Wrapper::_Create_DX8_Texture(d3dsd.Width,d3dsd.Height,WW3D_FORMAT_U8V8,TextureClass::MIP_LEVELS_1,D3DPOOL_MANAGED,false);

    // Fill the bits of the new texture surface with bits from
    // a private format.

    m_pBumpTexture[i]->LockRect( 0, &d3dlr, 0, 0 );
    DWORD dwDstPitch = (DWORD)d3dlr.Pitch;
    BYTE* pDst       = (BYTE*)d3dlr.pBits;

    for( DWORD y=0; y<d3dsd.Height; y++ )
    {
        BYTE* pDstT  = pDst;
        BYTE* pSrcB0 = (BYTE*)pSrc;
        BYTE* pSrcB1 = ( pSrcB0 + dwSrcPitch );
        BYTE* pSrcB2 = ( pSrcB0 - dwSrcPitch );

        if( y == d3dsd.Height-1 )  // Don't go past the last line
            pSrcB1 = pSrcB0;
        if( y == 0 )               // Don't go before first line
            pSrcB2 = pSrcB0;

        for( DWORD x=0; x<d3dsd.Width; x++ )
        {
            LONG v00 = 256-*(pSrcB0+0); // Get the current pixel
            LONG v01 = 256-*(pSrcB0+4); // and the pixel to the right
            LONG vM1 = 256-*(pSrcB0-4); // and the pixel to the left
            LONG v10 = 256-*(pSrcB1+0); // and the pixel one line below.
            LONG v1M = 256-*(pSrcB2+0); // and the pixel one line above.

            LONG iDu = (vM1-v01); // The delta-u bump value
            LONG iDv = (v1M-v10); // The delta-v bump value

            if( (v00 < vM1) && (v00 < v01) )  // If we are at valley
            {
                iDu = vM1-v00;                 // Choose greater of 1st order diffs
                if( iDu < v00-v01 )
                    iDu = v00-v01;
            }

            // The luminance bump value (land masses are less shiny)
            WORD uL = ( v00>1 ) ? 63 : 127;

            switch( D3DFMT_V8U8)//m_BumpMapFormat )
            {
                case D3DFMT_V8U8:
                    *pDstT++ = (BYTE)iDu;
                    *pDstT++ = (BYTE)iDv;
                    break;

                case D3DFMT_L6V5U5:
                    *(WORD*)pDstT  = (WORD)( ( (iDu>>3) & 0x1f ) <<  0 );
                    *(WORD*)pDstT |= (WORD)( ( (iDv>>3) & 0x1f ) <<  5 );
                    *(WORD*)pDstT |= (WORD)( ( ( uL>>2) & 0x3f ) << 10 );
                    pDstT += 2;
                    break;

                case D3DFMT_X8L8V8U8:
                    *pDstT++ = (BYTE)iDu;
                    *pDstT++ = (BYTE)iDv;
                    *pDstT++ = (BYTE)uL;
                    *pDstT++ = (BYTE)0L;
                    break;
            }

            // Move one pixel to the left (src is 32-bpp)
            pSrcB0+=4;   pSrcB1+=4;   pSrcB2+=4;
        }

        // Move to the next line
        pSrc += dwSrcPitch;    pDst += dwDstPitch;
    }

    m_pBumpTexture[i]->UnlockRect(0);
    surf->Unlock();
#endif

    return S_OK;
}

//-------------------------------------------------------------------------------------------------
/** Create and fill a D3D vertex buffer with water surface vertices */
//-------------------------------------------------------------------------------------------------
HRESULT WaterRenderObjClass::generateVertexBuffer( Int sizeX, Int sizeY, Int vertexSize, Bool doStatic)
{
	m_numVertices=sizeX*sizeY;
	//Assuming dynamic vertex buffer, allocate maximum multiple of required size to allow rendering from
	//different parts of the buffer. 5-15-03: Disabled this since we use DISCARD mode instead to avoid Nvidia Runtime bug. -MW
	//m_numVertices=(65536 / (sizeX*sizeY))*sizeX*sizeY;

	SEA_PATCH_VERTEX* pVertices;

	Setting *setting=&m_settings[m_tod];

	HRESULT hr;

	//default setting for a dynamic vertex buffer
	D3DPOOL pool = D3DPOOL_DEFAULT;
	DWORD usage = D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC;
	DWORD fvf = WATER_MESH_FVF;

	if (doStatic)
	{
		//change settings for a static vertex buffer
		pool = D3DPOOL_MANAGED;
		usage = D3DUSAGE_WRITEONLY;
		fvf=0;// DX8 Docs confusing on this. Say no FVF for vertex shaders. Else DX8_FVF_XYZDUV1;
		m_numVertices=sizeX*sizeY;
	}

	if (m_vertexBufferD3D == nullptr)
	{
		// Create vertex buffer

		if (FAILED(hr=m_pDev->CreateVertexBuffer
		(
			m_numVertices*vertexSize,
			usage,
			fvf,
			pool,
			&m_vertexBufferD3D
		)))
			return hr;
	}

	m_vertexBufferD3DOffset=0;

	if (!doStatic)
		return S_OK;	//only create the buffer, other code will fill it.

	// load results into buffer
	if (FAILED(hr=m_vertexBufferD3D->Lock
	(
		0,
		m_numVertices*sizeof(SEA_PATCH_VERTEX),
		(BYTE**)&pVertices,
		0//D3DLOCK_DISCARD
	)))
		return hr;

	Int x,z;
	for (z=0; z<sizeY; z++)
	{
		for (x=0; x<sizeX; x++)
		{
			pVertices->x=(float)x;
			pVertices->y=m_level;
			pVertices->z=(float)z;

			pVertices->tu=(float)x*PATCH_UV_SCALE;
			pVertices->tv=(float)z*PATCH_UV_SCALE;
			pVertices->c=setting->transparentWaterDiffuse;	//vertex alpha/color
			pVertices++;
		}
	}

	if (FAILED(hr=m_vertexBufferD3D->Unlock())) return hr;

	return S_OK;
}

//-------------------------------------------------------------------------------------------------
/** Create and fill a D3D index buffer with water surface strip indices */
//-------------------------------------------------------------------------------------------------
HRESULT WaterRenderObjClass::generateIndexBuffer(Int sizeX, Int sizeY)
{
	HRESULT hr;

	//Will need SizeY-1 strips, each of length SizeX*2 (2 indices per strip segment).
	//Will also need 2 extra indices to connect each strip to next one (except last strip)
	//Total index buffer size = (SizeY-1)*(SizeX*2+2) - 2 (drop the extra 2 indices from last strip)

	m_numIndices=(sizeY-1)*(sizeX*2+2) - 2;

	//old way

	// Create index buffer
	WORD* pIndices;

	if (FAILED(hr=m_pDev->CreateIndexBuffer
	(
		(m_numIndices+2)*sizeof(WORD),
		D3DUSAGE_WRITEONLY,
		D3DFMT_INDEX16,
		D3DPOOL_MANAGED,
		&m_indexBufferD3D
	)))
		return hr;

	if (FAILED(hr=m_indexBufferD3D->Lock
	(
		0,
		m_numIndices*sizeof(WORD),
		(BYTE**)&pIndices,
		0
	)))
		return hr;

	Int i,j,k;

	for (i=0,j=0,k=0; i<m_numIndices; j++)
	{
		for (;k<(sizeX*(j+1)); k++,i+=2)
		{
			pIndices[i]=(UnsignedShort) k+sizeX;
			pIndices[i+1]=(UnsignedShort) k;
		}
		//Generate 4 degenerate triangle to connect current strip to next strip/row of map
		//To do this, we just repeat the last index of first strip and first index of new strip.
		//Any triangles with repeated vertices will be skipped during rendering.
		if (i<m_numIndices) //check if there is at least 1 more strip to go
		{
			pIndices[i]=k-1;
			pIndices[i+1]=k+sizeX;
			i+=2;
		}
	}

	/*Old way
	Int step=1;
	Int psize=(size-1)/step;

	m_numIndices=psize*((psize+1)*2)+(psize*2)-2;


	Int x,z,s_toggle=1;
	for (z=step; z<size; z+=step)
	{
		if (s_toggle)
		{
			for (x=0; x<(size-step); x+=step)
			{
				*pIndices++=(WORD)((z-0)*size+(x));
				*pIndices++=(WORD)((z-step)*size+(x));
			}
				*pIndices++=(WORD)((z-0)*size+(size-1));
			*pIndices++=(WORD)((z-step)*size+(size-1));
			// insert additional degenerate to start next row
			*pIndices++=pIndices[-2];
			*pIndices++=pIndices[-1];
		}
		else
		{
			*pIndices++=(WORD)((z-step)*size+(size-1));
			*pIndices++=(WORD)((z-0)*size+(size-1));
			for (x=size-1; x>0; x-=step)
			{
				*pIndices++=(WORD)((z-step)*size+(x-step));
				*pIndices++=(WORD)((z-0)*size+(x-step));
			}
			// insert additional degenerate to start next row
			*pIndices++=pIndices[-1];
			*pIndices++=pIndices[-1];
		}

		s_toggle=!s_toggle;
	}
*/
	if (FAILED(hr=m_indexBufferD3D->Unlock())) return hr;

	return S_OK;
}

//-------------------------------------------------------------------------------------------------
/** Releases all w3d assets, to prepare for Reset device call. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::ReleaseResources()
{

	REF_PTR_RELEASE(m_indexBuffer);

	REF_PTR_RELEASE(m_pReflectionTexture);
	REF_PTR_RELEASE(m_pReflectionZTexture);
	SAFE_RELEASE(m_vertexBufferD3D);
	SAFE_RELEASE(m_indexBufferD3D);

	if (m_waterTrackSystem)
		m_waterTrackSystem->ReleaseResources();

	if (m_dwWavePixelShader)
		m_pDev->DeletePixelShader(m_dwWavePixelShader);

	if (m_dwWaveVertexShader)
		m_pDev->DeleteVertexShader(m_dwWaveVertexShader);

	if (m_waterPixelShader)
		m_pDev->DeletePixelShader(m_waterPixelShader);

	if (m_trapezoidWaterPixelShader)
		m_pDev->DeletePixelShader(m_trapezoidWaterPixelShader);

	if (m_riverWaterPixelShader)
		m_pDev->DeletePixelShader(m_riverWaterPixelShader);

	if (m_reflectionPixelShader)
		m_pDev->DeletePixelShader(m_reflectionPixelShader);

	m_dwWavePixelShader=0;
	m_dwWaveVertexShader=0;
	m_waterPixelShader = 0;
	m_trapezoidWaterPixelShader=0;
	m_riverWaterPixelShader=0;
	m_reflectionPixelShader=0;
	m_reflectionTextureValid=FALSE;
}

//-------------------------------------------------------------------------------------------------
/** (Re)allocates all W3D assets after a reset.. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::ReAcquireResources()
{
	HRESULT hr;

	m_indexBuffer=NEW_REF(DX8IndexBufferClass,(6));
	// Fill up the IB
	{
		DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_indexBuffer);
		UnsignedShort *ib=lockIdxBuffer.Get_Index_Array();
		//quad of 2 triangles:
		//	3-----2
		//  |    /|
		//  |  /  |
		//	|/    |
		//  0-----1
		ib[0]=3;
		ib[1]=0;
		ib[2]=2;
		ib[3]=2;
		ib[4]=0;
		ib[5]=1;
	}

	m_pDev=DX8Wrapper::_Get_D3D_Device8();

	//We're using the same grid for either 3D Water Mesh or Pixel/Vertex shader.  Just
	//allocate the right size depending on usage
	if (m_meshData)
	{
		//Create new grid data
		if (FAILED(generateIndexBuffer(m_gridCellsX+1,m_gridCellsY+1)))
			return;
		if (FAILED(generateVertexBuffer(m_gridCellsX+1,m_gridCellsY+1,sizeof(MaterMeshVertexFormat),false)))
			return;
	}
	else
	if (m_waterType == WATER_TYPE_2_PVSHADER)
	{
		//pixel/vertex shader based water assets.
		if (FAILED(hr=generateIndexBuffer(PATCH_SIZE,PATCH_SIZE)))
			return;

		if (FAILED(hr=generateVertexBuffer(PATCH_SIZE,PATCH_SIZE,sizeof(SEA_PATCH_VERTEX),true)))
			return;

		//shader decleration
		DWORD Declaration[]=
		{
			(D3DVSD_STREAM(0)),
			(D3DVSD_REG(0, D3DVSDT_FLOAT3)), // Position
			(D3DVSD_REG(1, D3DVSDT_D3DCOLOR)), // Diffuse
			(D3DVSD_REG(2, D3DVSDT_FLOAT2)), // Bump map texture
			(D3DVSD_END())
		};

		hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\wave.pso", &Declaration[0], 0, false, &m_dwWavePixelShader);
		if (FAILED(hr))
			return;

		hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\wave.vso", &Declaration[0], 0, true, &m_dwWaveVertexShader);
		if (FAILED(hr))
			return;

		// Create reflection texture with matching depth buffer
		DX8Wrapper::Create_Render_Target (SEA_REFLECTION_SIZE, SEA_REFLECTION_SIZE, WW3D_FORMAT_UNKNOWN, WW3D_ZFORMAT_UNKNOWN, &m_pReflectionTexture, &m_pReflectionZTexture);
	}
	else if (m_waterType == WATER_TYPE_0_TRANSLUCENT)
	{
		// GeneralsX @feature BenderAI 08/10/2026 Create 512x512 reflection render target for map rivers and lakes with matching depth buffer
		DX8Wrapper::Create_Render_Target (WATER_REFLECTION_SIZE, WATER_REFLECTION_SIZE, WW3D_FORMAT_UNKNOWN, WW3D_ZFORMAT_UNKNOWN, &m_pReflectionTexture, &m_pReflectionZTexture);
	}

	// GeneralsX @bugfix fbraz3 09/10/2026 Invalidate reflection reuse cache on device reset / resource reacquire
	m_reflectionReused = FALSE;
	m_reflectionTextureValid = FALSE;
	memset(&m_reflectionCameraTransform, 0, sizeof(Matrix3D));

	if (m_waterTrackSystem)
		m_waterTrackSystem->ReAcquireResources();

	if (W3DShaderManager::getChipset() >= DC_GENERIC_PIXEL_SHADER_1_1)
	{
		// GeneralsX @bugfix fbraz3 10/10/2026 macOS Parity: Do not compile legacy 2002 runtime pixel shaders
		// (m_riverWaterPixelShader, m_waterPixelShader, m_trapezoidWaterPixelShader).
		// The macOS fixed-function pipeline with _PresetAlphaShader and precompiled m_reflectionPixelShader
		// is the reference standard and prevents destination-alpha soft edge and depth corruption on Windows.
		m_riverWaterPixelShader = 0;
		m_waterPixelShader = 0;
		m_trapezoidWaterPixelShader = 0;
		// GeneralsX @feature fbraz3 08/10/2026 Precompiled ps.1.1 bytecode for water reflection shader (Reforged pattern)
		if (!m_reflectionPixelShader)
		{
			static const DWORD reflectionShaderBytecode[] = {
				0xFFFF0101, // ps_1_1
				0x00000051, 0xA00F0001, 0x3EAAAAAB, 0x3EAAAAAB, 0x3EAAAAAB, 0x00000000,
				0x00000042, 0xB00F0000,
				0x00000008, 0x80070001, 0xB0E40000, 0xA0E40001,
				0x00000001, 0x80070001, 0x86E40001,
				0x00000002, 0x80070001, 0x80E40001, 0x80E40001,
				0x00000002, 0x80070001, 0x80E40001, 0x80E40001,
				0x00000005, 0x80070000, 0x80E40001, 0xA0E40000,
				0x00000001, 0x80070000, 0x86E40000,
				0x40000001, 0x80080000, 0xA0E40000,
				0x0000FFFF
			};
			DX8Wrapper::_Get_D3D_Device8()->CreatePixelShader(reflectionShaderBytecode, &m_reflectionPixelShader);
		}
	}

	//W3D Invalidate textures after losing the device and since we peek at the textures directly, it won't
	//know to reinit them for us.  Do it here manually:
	if (m_riverTexture && !m_riverTexture->Is_Initialized())
		m_riverTexture->Init();
	if (m_waterNoiseTexture && !m_waterNoiseTexture->Is_Initialized())
		m_waterNoiseTexture->Init();
	if (m_riverAlphaEdge && !m_riverAlphaEdge->Is_Initialized())
		m_riverAlphaEdge->Init();
	if (m_waterSparklesTexture && !m_waterSparklesTexture->Is_Initialized())
		m_waterSparklesTexture->Init();
	if (m_whiteTexture && !m_whiteTexture->Is_Initialized())
	{	m_whiteTexture->Init();
		SurfaceClass *surface=m_whiteTexture->Get_Surface_Level();
		int pitch;
		void *pBits = surface->Lock(&pitch);
		const unsigned int bytesPerPixel = surface->Get_Bytes_Per_Pixel();
		surface->Draw_Pixel(0, 0, 0xffffffff, bytesPerPixel, pBits, pitch);
		surface->Unlock();
		REF_PTR_RELEASE(surface);
	}
}

void WaterRenderObjClass::load()
{
	if (m_waterTrackSystem)
		m_waterTrackSystem->loadTracks();
}

//-------------------------------------------------------------------------------------------------
/** Initializes water with dimensions and parent scene.
	* During rendering, we will render a water surface of given dimensions
	* and reflect the parent scene in its surface.  For now, waters are
	* forced to be rectangles. */
//-------------------------------------------------------------------------------------------------
Int WaterRenderObjClass::init(Real waterLevel, Real dx, Real dy, SceneClass *parentScene, WaterType type)
{

	m_fBumpFrame=0;
	m_fBumpScale=SEA_BUMP_SCALE;

	m_dx=dx;
	m_dy=dy;
	m_level=waterLevel;

	m_LastUpdateTime=timeGetTime();
	m_uScrollPerMs=0.001f;
	m_vScrollPerMs=0.001f;
	m_uOffset=0;
	m_vOffset=0;

	m_parentScene=parentScene;
	m_waterType = type;

	/// Hack for now
	//m_waterType = WATER_TYPE_0_TRANSLUCENT;

	///@todo: calculate a real normal/distance for arbitrary planes.
	m_planeNormal=Vector3(0,0,1);		//water plane normal
	m_planeDistance=m_level;	//water plane distance(always at zero for now)

	m_meshLight=NEW_REF(LightClass,(LightClass::DIRECTIONAL));
	m_meshLight->Set_Ambient(Vector3(0.1f,0.1f,0.1f));
	m_meshLight->Set_Diffuse(Vector3(1.0f,1.0f,1.0f));
	m_meshLight->Set_Specular(Vector3(1.0f,1.0f,1.0f));
	m_meshLight->Set_Position(Vector3(1000,1000,1000));
	//testLight->Set_Spot_Direction(Vector3(TheGlobalData->m_terrainLightX,TheGlobalData->m_terrainLightY,TheGlobalData->m_terrainLightZ));
	m_meshLight->Set_Spot_Direction(Vector3(-0.57f,-0.57f,-0.57f));

	//Setup material for 3D Mesh water.
	m_meshVertexMaterialClass=NEW_REF(VertexMaterialClass,());
	m_meshVertexMaterialClass->Set_Shininess(20.0);
	m_meshVertexMaterialClass->Set_Ambient(1.0f,1.0f,1.0f);
	m_meshVertexMaterialClass->Set_Diffuse(1.0f,1.0f,1.0f);
	m_meshVertexMaterialClass->Set_Specular(0.5,0.5,0.5);
	m_meshVertexMaterialClass->Set_Opacity(WATER_MESH_OPACITY);
	m_meshVertexMaterialClass->Set_Lighting(true);

	//
	// assign the data from the WaterSettings[] global to the data for this
	// render object (we at present only have one water plane)
	//
	loadSetting( &m_settings[ TIME_OF_DAY_MORNING ], TIME_OF_DAY_MORNING );
	loadSetting( &m_settings[ TIME_OF_DAY_AFTERNOON ], TIME_OF_DAY_AFTERNOON );
	loadSetting( &m_settings[ TIME_OF_DAY_EVENING ], TIME_OF_DAY_EVENING );
	loadSetting( &m_settings[ TIME_OF_DAY_NIGHT ], TIME_OF_DAY_NIGHT );

	Set_Sort_Level(2);	//force water to be drawn after all other non translucent objects in scene.
	Set_Force_Visible(TRUE);	//water is always visible since it's a composite object made of multiple planes all over the map.

	ReAcquireResources();
#if 0	//MD does not support the old bump-mapped water at all so no point loading textures. -MW 8-11-03
	if (type == WATER_TYPE_2_PVSHADER || (W3DShaderManager::getChipset() >= DC_GENERIC_PIXEL_SHADER_1_1))
	{
		//geforce3 specific water requires some extra D3D assets
		m_pDev=DX8Wrapper::_Get_D3D_Device8();
		//save previous thumbnail mode
		bool thumbnails_enabled = WW3D::Get_Thumbnail_Enabled();
		WW3D::Set_Thumbnail_Enabled(false);

		//load bump map textures off disk
		TextureClass *pBumpSource;	//temporary textures in a format W3D understands
		TextureClass *pBumpSource2;	//temporary textures in a format W3D understands
		Int i;
		i=NUM_BUMP_FRAMES;
		while (i--)
		{
			char bump_name[128];

			sprintf(bump_name,"caust%.2d.tga",i);
			pBumpSource=WW3DAssetManager::Get_Instance()->Get_Texture(bump_name);
			sprintf(bump_name,"caustS%.2d.tga",i);
			pBumpSource2=WW3DAssetManager::Get_Instance()->Get_Texture(bump_name);
			initBumpMap(m_pBumpTexture+i, pBumpSource);
			initBumpMap(m_pBumpTexture2+i, pBumpSource2);
			WW3DAssetManager::Get_Instance()->Release_Texture(pBumpSource);
			WW3DAssetManager::Get_Instance()->Release_Texture(pBumpSource2);
			REF_PTR_RELEASE(pBumpSource);
			REF_PTR_RELEASE(pBumpSource2);
		}
		//restore previous thumpnail mode
		WW3D::Set_Thumbnail_Enabled(thumbnails_enabled);
	}
#endif

	//Setup material for regular water
	m_vertexMaterialClass=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);



	m_shaderClass = zFillAlphaShader;//ShaderClass::_PresetAlphaShader;ShaderClass::_PresetOpaqueShader;//detailOpaqueShader;
	m_shaderClass.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);	//water should be visible from both sides

	//Assets used for all types of water
	m_alphaClippingTexture=WW3DAssetManager::Get_Instance()->Get_Texture(SKYBODY_TEXTURE);

#ifdef CLIP_GEOMETRY_TO_PLANE
	m_alphaClippingTexture=WW3DAssetManager::Get_Instance()->Get_Texture("alphaclip.tga");
#endif

	m_skyBox = ((W3DAssetManager*)W3DAssetManager::Get_Instance())->Create_Render_Obj( "new_skybox", TheGlobalData->m_skyBoxScale, 0);

	//Enable clamping on all textures used by the skybox (to reduce corner seams).
	if (m_skyBox && m_skyBox->Class_ID() == RenderObjClass::CLASSID_MESH)
	{
		MeshClass *mesh=(MeshClass*) m_skyBox;
		MaterialInfoClass	*material = mesh->Get_Material_Info();

		for (Int i=0; i<material->Texture_Count(); i++)
		{
			if (material->Peek_Texture(i))
			{
				material->Peek_Texture(i)->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
				material->Peek_Texture(i)->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
			}
		}

		REF_PTR_RELEASE(material);
	}

	m_riverTexture=WW3DAssetManager::Get_Instance()->Get_Texture(TheWaterTransparency->m_standingWaterTexture.str());

	//For some reason setting a null texture does not result in 0xffffffff for pixel shaders so using explicit "white" texture.
	m_whiteTexture=MSGNEW("TextureClass") TextureClass(1,1,WW3D_FORMAT_A4R4G4B4,MIP_LEVELS_1);
	SurfaceClass *surface=m_whiteTexture->Get_Surface_Level();
	int pitch;
	void *pBits = surface->Lock(&pitch);
	const unsigned int bytesPerPixel = surface->Get_Bytes_Per_Pixel();
	surface->Draw_Pixel(0, 0, 0xffffffff, bytesPerPixel, pBits, pitch);
	surface->Unlock();
	REF_PTR_RELEASE(surface);

	m_waterNoiseTexture=WW3DAssetManager::Get_Instance()->Get_Texture("Noise0000.tga");
	m_riverAlphaEdge=WW3DAssetManager::Get_Instance()->Get_Texture("TWAlphaEdge.tga");
	m_waterSparklesTexture=WW3DAssetManager::Get_Instance()->Get_Texture("WaterSurfaceBubbles.tga");
#ifdef DRAW_WATER_WAKES
	m_waterTrackSystem = NEW WaterTracksRenderSystem;
	m_waterTrackSystem->init();
#endif

	// GeneralsX @feature dhaap 27/11/2026 ModernWater SM3 programs. Device independent: the D3D handles are
	// only created on first use on the SM3 path (patched DXVK), so this costs nothing when the option is off.
	if (m_modernWaterProgram == nullptr)
		m_modernWaterProgram = ShaderProgramClass::Create("WaterSM3", W3DShaderBytecode::WaterSM3VS, W3DShaderBytecode::WaterSM3PS);
	// GeneralsX @feature dhaap 29/11/2026 shadow receiving variant (only used while the sun shadow map is active)
	if (m_modernWaterShadowProgram == nullptr)
		m_modernWaterShadowProgram = ShaderProgramClass::Create("WaterSM3Shadow", W3DShaderBytecode::WaterSM3VS, W3DShaderBytecode::WaterSM3ShadowPS);
	if (m_modernSeaProgram == nullptr)
	{
		// SEA_PATCH_VERTEX: position, diffuse, one uv set (the sea vertex buffer has no FVF)
		const DWORD seaDeclaration[] =
		{
			D3DVSD_STREAM(0),
			D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3),
			D3DVSD_REG(D3DVSDE_DIFFUSE, D3DVSDT_D3DCOLOR),
			D3DVSD_REG(D3DVSDE_TEXCOORD0, D3DVSDT_FLOAT2),
			D3DVSD_END()
		};
		m_modernSeaProgram = ShaderProgramClass::Create("WaterSeaSM3", W3DShaderBytecode::WaterSeaSM3VS, W3DShaderBytecode::WaterSM3PS, seaDeclaration);
	}

	return 0;
}

void WaterRenderObjClass::updateMapOverrides()
{
	if (m_riverTexture && TheWaterTransparency->m_standingWaterTexture.compareNoCase(m_riverTexture->Get_Texture_Name()) != 0)
	{
		REF_PTR_RELEASE(m_riverTexture);
		m_riverTexture = WW3DAssetManager::Get_Instance()->Get_Texture(TheWaterTransparency->m_standingWaterTexture.str());
	}
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::reset()
{

	// for vertex animated water mesh reset the values
	if( m_meshData)
	{
		Int i, j;
		WaterMeshData *pData;
		Int	mx = m_gridCellsX + 1;
		Int my = m_gridCellsY + 1;

		// go through each mesh point and adjust the height according to the velocity
		for( j = 0, pData = m_meshData; j < (my + 2); j++ )
		{

			for( i = 0; i < (mx + 2); i++ )
			{

				// areset grid values for this cell
				pData->velocity = 0.0f;
				pData->height = 0.0f;
				pData->preferredHeight = 0.0f;
				pData->status = WaterRenderObjClass::AT_REST;

				// on to the next one
				pData++;

			}

		}

		// mesh data is no longer in motion
		m_meshInMotion = FALSE;

	}

	if (m_waterTrackSystem)
		m_waterTrackSystem->reset();
}

void WaterRenderObjClass::enableWaterGrid(Bool state)
{
	m_doWaterGrid = state;

	m_drawingRiver = false;
	m_disableRiver = false;

	if (state && m_meshData == nullptr)
	{
		//water type has changed, must allocate necessary assets for new water.
		//contains the current deformed water surface z(height) values.  With 1 vertex invisible border
		//around surface to speed up normal calculations.
		m_meshDataSize = (m_gridCellsX+1+2)*(m_gridCellsY+1+2);
		m_meshData=NEW WaterMeshData[ m_meshDataSize ];
		memset(m_meshData,0,sizeof(WaterMeshData)*(m_gridCellsX+1+2)*(m_gridCellsY+1+2));
		reset();

		//Release existing grid data
		SAFE_RELEASE(m_vertexBufferD3D);
		SAFE_RELEASE(m_indexBufferD3D);

		//Create new grid data
		if (FAILED(generateIndexBuffer(m_gridCellsX+1,m_gridCellsY+1)))
			return;
		if (FAILED(generateVertexBuffer(m_gridCellsX+1,m_gridCellsY+1,sizeof(MaterMeshVertexFormat),false)))
			return;
	}
}

// ------------------------------------------------------------------------------------------------
/** Update phase for water if we need it. */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::update()
{
	// TheSuperHackers @tweak The water movement time step is now decoupled from the render update.
	const Real timeScale = TheFramePacer->getActualLogicTimeScaleOverFpsRatio();

	{
		constexpr const Real MagicOffset = 0.0125f * 33 / 5000; ///< the work of top Munkees; do not question it

		m_riverVOrigin += 0.002f * timeScale;
		m_riverXOffset += (Real)(MagicOffset * timeScale);
		m_riverYOffset += (Real)(2 * MagicOffset * timeScale);

		// This moves offsets towards zero when smaller -1.0 or larger 1.0
		m_riverXOffset -= (Int)m_riverXOffset;
		m_riverYOffset -= (Int)m_riverYOffset;

		m_fBumpFrame += timeScale;
		if (m_fBumpFrame >= NUM_BUMP_FRAMES)
			m_fBumpFrame = 0.0f;

		// for vertex animated water we need to update the vector field
		if( m_doWaterGrid && m_meshInMotion == TRUE )
		{
			const Real PREFERRED_HEIGHT_FUDGE = 1.0f;		///< this is close enough to at rest
			const Real AT_REST_VELOCITY_FUDGE = 1.0f;		///< when we're close enough to at rest height and velocity we will stop
			const Real WATER_DAMPENING = 0.93f;					///< use with up force of 15.0
			Int i, j;
			Int	mx = m_gridCellsX+1;
			Int my = m_gridCellsY+1;
			WaterMeshData *pData;

			//
			// we will mark the mesh as clean now ... if any of the fields are still in motion
			// they will continue to mark the mesh as dirty so processing continues next frame
			//
			m_meshInMotion = FALSE;

			// go through each mesh point and adjust the height according to the velocity
			for( j = 0, pData = m_meshData; j < (my + 2); j++ )
			{

				for( i = 0; i < (mx + 2); i++ )
				{

					// only pay attention to mesh points that are in motion
					if( BitIsSet( pData->status, WaterRenderObjClass::IN_MOTION ) )
					{

						// DAMPENING to slow the changes down
						pData->velocity *= WATER_DAMPENING;

						// if the height here is below our preferred height, we want to add upward force to counteract it
						if( pData->height < pData->preferredHeight )
							pData->velocity -= TheGlobalData->m_gravity * 3.0f;
						else
							pData->velocity += TheGlobalData->m_gravity * 3.0f;

						// adjust the height at this grid location according to the current velocity
						pData->height = pData->height + pData->velocity;

						//
						// if we are close enough to our preferred height and our velocity is small enough
						// this will be our resting location
						//
						if( fabs( pData->height - pData->preferredHeight ) < PREFERRED_HEIGHT_FUDGE &&
								fabs( pData->velocity ) < AT_REST_VELOCITY_FUDGE )
						{

							BitClear( pData->status, WaterRenderObjClass::IN_MOTION );
							pData->height = pData->preferredHeight;
							pData->velocity = 0.0f;

						}
						else
						{

							// there is still motion in the mesh, we need to process next frame
							m_meshInMotion = TRUE;

						}

					}

					// on to the next one
					pData++;

				}

			}

		}

	}

}


//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::replaceSkyboxTexture(const AsciiString& oldTexName, const AsciiString& newTextName)
{
	// GeneralsX @bugfix Claude 05/07/2026 Guard against null m_skyBox: replaceAssetTexture dereferences the
	// render object unconditionally, so skip texture replacement when the skybox asset never loaded.
	if (m_skyBox == nullptr)
	{
		return;
	}

	W3DAssetManager* assetManager = ((W3DAssetManager*)W3DAssetManager::Get_Instance());

	assetManager->replacePrototypeTexture(m_skyBox, oldTexName.str(), newTextName.str());

	//Enable clamping on all textures used by the skybox (to reduce corner seams).
	if (m_skyBox && m_skyBox->Class_ID() == RenderObjClass::CLASSID_MESH)
	{
		MeshClass *mesh=(MeshClass*) m_skyBox;
		MaterialInfoClass	*material = mesh->Get_Material_Info();

		for (Int i=0; i<material->Texture_Count(); i++)
		{
			if (material->Peek_Texture(i))
			{
				material->Peek_Texture(i)->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
				material->Peek_Texture(i)->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
			}
		}
	}

}

//-------------------------------------------------------------------------------------------------
/** Adjusts various water/sky rendering settings that depend on time of day. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::setTimeOfDay(TimeOfDay tod)
{
	m_tod=tod;
	if (m_waterType == WATER_TYPE_2_PVSHADER)
		generateVertexBuffer(PATCH_SIZE,PATCH_SIZE,sizeof(SEA_PATCH_VERTEX),true);	//update the water mesh with new lighting/alpha
}

//-------------------------------------------------------------------------------------------------
/**Copies GDF settings dealing with a particular time of day into our own
	* structures.  Also allocates any required W3D assets (textures). */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::loadSetting( Setting *setting, TimeOfDay timeOfDay )
{
	SurfaceClass::SurfaceDescription surfaceDesc;

	// sanity
	DEBUG_ASSERTCRASH( setting, ("WaterRenderObjClass::loadSetting, null setting") );

	// textures
	setting->skyTexture = WW3DAssetManager::Get_Instance()->Get_Texture( WaterSettings[ timeOfDay ].m_skyTextureFile.str() );
	setting->waterTexture = WW3DAssetManager::Get_Instance()->Get_Texture( WaterSettings[ timeOfDay ].m_waterTextureFile.str() );

	// texelss per unit
	setting->skyTexelsPerUnit = WaterSettings[ timeOfDay ].m_skyTexelsPerUnit;
	setting->waterTexture->Get_Level_Description( surfaceDesc, 0 );
	setting->skyTexelsPerUnit /= (Real)surfaceDesc.Width;

	// water repeat
	setting->waterRepeatCount = WaterSettings[ timeOfDay ].m_waterRepeatCount;

	// U and V scroll per ms
	setting->uScrollPerMs = WaterSettings[ timeOfDay ].m_uScrollPerMs;
	setting->vScrollPerMs = WaterSettings[ timeOfDay ].m_vScrollPerMs;

	//
	// vertex colors
	//
	// bottom left
	setting->vertex00Diffuse = (WaterSettings[ timeOfDay ].m_vertex00Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex00Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex00Diffuse.blue;
	// top left
	setting->vertex01Diffuse = (WaterSettings[ timeOfDay ].m_vertex01Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex01Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex01Diffuse.blue;
	// bottom right
	setting->vertex10Diffuse = (WaterSettings[ timeOfDay ].m_vertex10Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex10Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex10Diffuse.blue;
	// top right
	setting->vertex11Diffuse = (WaterSettings[ timeOfDay ].m_vertex11Diffuse.red << 16) |
														 (WaterSettings[ timeOfDay ].m_vertex11Diffuse.green << 8) |
														  WaterSettings[ timeOfDay ].m_vertex11Diffuse.blue;

	// diffuse water color
	setting->waterDiffuse = (WaterSettings[ timeOfDay ].m_waterDiffuseColor.alpha << 24) |
												  (WaterSettings[ timeOfDay ].m_waterDiffuseColor.red		<< 16) |
													(WaterSettings[ timeOfDay ].m_waterDiffuseColor.green << 8) |
												   WaterSettings[ timeOfDay ].m_waterDiffuseColor.blue;

	// transparent water color
	setting->transparentWaterDiffuse = (WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.alpha << 24) |
																		 (WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.red	 << 16) |
																		 (WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.green << 8) |
																		  WaterSettings[ timeOfDay ].m_transparentWaterDiffuse.blue;

}

//-------------------------------------------------------------------------------------------------
/** Our water may use effects that require run-time rendered textures.  These
	*	textures need to be updated before we start rendering to the main screen
	* render target because D3D doesn't multiple render targets. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::updateRenderTargetTextures(CameraClass *cam)
{
	if (!TheTerrainRenderObject || !TheTerrainRenderObject->getMap())
		return;

	if (m_waterType == WATER_TYPE_2_PVSHADER && getClippedWaterPlane(cam, nullptr))
	{
		m_reflectionAreaMin.Set(-1.0f, -1.0f);
		m_reflectionAreaMax.Set(1.0f, 1.0f);
		renderMirror(cam, m_level);	//generate texture containing reflected scene
	}

	// GeneralsX @tweak fbraz3 13/11/2026 Disable translucent water reflection pass due to camera-movement projection and culling artifacts
	return;
}

//-------------------------------------------------------------------------------------------------
/** Reflects a point or direction across the horizontal plane at the given height. */
//-------------------------------------------------------------------------------------------------
static Vector3 reflectAcrossWaterPlane(const Vector3& point, Real planeHeight)
{
	const Vector3 waterNormal(0.0f, 0.0f, 1.0f);
	const Real distance = Vector3::Dot_Product(point, waterNormal) - planeHeight;
	return point - (2.0f * distance * waterNormal);
}

//-------------------------------------------------------------------------------------------------
/** Reflects a camera transform across the water plane at the given height. */
//-------------------------------------------------------------------------------------------------
static Matrix3D reflectCameraTransform(const Matrix3D& transform, Real waterLevel)
{
	// The axes are directions, so they reflect across the plane through the origin.
	return Matrix3D(
		reflectAcrossWaterPlane(transform.Get_X_Vector(), 0.0f),
		reflectAcrossWaterPlane(transform.Get_Y_Vector(), 0.0f),
		reflectAcrossWaterPlane(transform.Get_Z_Vector(), 0.0f),
		reflectAcrossWaterPlane(transform.Get_Translation(), waterLevel));
}

//-------------------------------------------------------------------------------------------------
/** Renders the reflected scene into an offscreen texture. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderMirror(CameraClass *cam, Real level)
{
#ifdef EXTENDED_STATS
	if (DX8Wrapper::stats.m_disableWater) {
		return;
	}
#endif
	// GeneralsX @bugfix fbraz3 14/10/2026 Guard reflection pass when depth target is unavailable
	if (!m_pReflectionTexture || !m_pReflectionZTexture) {
		return;
	}
	Matrix3D	OldCameraMatrix=cam->Get_Transform();
	Vector3		WaterNormal(0,0,1);	//normal of plane used for reflection


	DX8Wrapper::Set_Render_Target_With_Z((TextureClass*)m_pReflectionTexture, m_pReflectionZTexture);

	// Clear the backbuffer
	// The sea's cloud plane fills its background; map water has no such plane, so its target is
	// cleared to white, which the overlay multiplies in as no change at all.
	if (WW3D::Begin_Render(m_waterType == WATER_TYPE_0_TRANSLUCENT, true, WATER_REFLECTION_SKY_COLOR) == WW3D_ERROR_OK)
	{
		Matrix3D	reflectedTransform(reflectCameraTransform(OldCameraMatrix, level));
		cam->Set_Transform( reflectedTransform );

		//Force reflected image to be drawn into full texture size - not a viewport inside texture.
		Vector2 vMin,vMax,vOldMax,vOldMin;
		cam->Get_Viewport(vOldMin,vOldMax);
		vMax.X=vMax.Y=1.0f;
		vMin.X=vMin.Y=0.0f;
		cam->Set_Viewport(vMin,vMax);

		// A point on the water plane lands on the same view plane position for both cameras, so the
		// water's screen area is the same slice of the mirror's view plane, stretched over the texture.
		Vector2 planeOldMin, planeOldMax;
		cam->Get_View_Plane(planeOldMin, planeOldMax);
		const Vector2 planeSize = planeOldMax - planeOldMin;
		cam->Set_View_Plane(
			Vector2(planeOldMin.X + planeSize.X * (m_reflectionAreaMin.X + 1.0f) * 0.5f, planeOldMin.Y + planeSize.Y * (m_reflectionAreaMin.Y + 1.0f) * 0.5f),
			Vector2(planeOldMin.X + planeSize.X * (m_reflectionAreaMax.X + 1.0f) * 0.5f, planeOldMin.Y + planeSize.Y * (m_reflectionAreaMax.Y + 1.0f) * 0.5f));

		cam->Apply();	//force an update of all the camera dependent parameters like frustum clip planes

		//flip the winding order of polygons to draw the reflected back sides.
		ShaderClass::Invert_Backface_Culling(true);

		// Render the scene
		if (m_waterType == WATER_TYPE_2_PVSHADER)
		{
			renderSky();
			if (m_tod == TIME_OF_DAY_NIGHT)
				renderSkyBody(&reflectedTransform);
		}

		// The mirrored camera sits under the water, so everything under the water is in front of it.
		PlaneClass waterSurface(WaterNormal, level);
		cam->Set_Oblique_Near_Plane(&waterSurface);
		cam->Apply();

		WW3D::Render(m_parentScene,cam);

		cam->Set_Oblique_Near_Plane(nullptr);
		cam->Set_Transform(OldCameraMatrix);	//restore original non-reflected matrix
		cam->Set_Viewport(vOldMin,vOldMax);
		cam->Set_View_Plane(planeOldMin, planeOldMax);

		cam->Apply();	//force an update of all the camera dependent parameters like frustum clip planes

		ShaderClass::Invert_Backface_Culling(false);

		WW3D::End_Render(false);
	}

	// Change the rendertarget back to the main backbuffer
	DX8Wrapper::Set_Render_Target((IDirect3DSurface8 *)nullptr);
	m_reflectionTextureValid = TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the water.
	*	Algorithm:
	*	Draw reflected scene.
	*	Draw reflected sky layer(s) and bodies.
	*	Clear Zbuffer
	*	Fill Zbuffer by drawing water surface (allows proper sorting into regular scene).
	*	Draw non-reflected scene (done in regular app render loop).
	*
	*	This algorithm doesn't apply to translucent water, which is rendered into a
	*   texture and rendered at end of scene. */
//-------------------------------------------------------------------------------------------------
//DECLARE_PERF_TIMER(Water)
void WaterRenderObjClass::Render(RenderInfoClass & rinfo)
{
	//USE_PERF_TIMER(Water)
	if (TheTerrainRenderObject && !TheTerrainRenderObject->getMap())
		return;	//no map has been loaded yet.

	if (((RTS3DScene *)rinfo.Camera.Get_User_Data())->getCustomPassMode() == SCENE_PASS_ALPHA_MASK ||
		((SceneClass *)rinfo.Camera.Get_User_Data())->Get_Extra_Pass_Polygon_Mode() == SceneClass::EXTRA_PASS_CLEAR_LINE)
		return;	//water is not drawn in wireframe or custom scene passes

#ifdef EXTENDED_STATS
	if (DX8Wrapper::stats.m_disableWater) {
		return;
	}
#endif
	if (ShaderClass::Is_Backface_Culling_Inverted())
		return;	//the water object will not reflect in itself, so don't do anything if rendering a mirror.
	// GeneralsX @feature dhaap 07/12/2026 ModernReflections: no water in the environment capture (its depth-based shading
	// reads the view camera's depth prepass, which does not belong to the capture camera)
	if (W3DPostProcess::isEnvCapturing())
		return;

	//this water type needs to rendered after the rest of scene, so buffer it up for later

	// If static sort lists are enabled and this mesh has a sort level, put it on the list instead
	// of rendering it.
	unsigned int sort_level = (unsigned int)Get_Sort_Level();

	if (WW3D::Are_Static_Sort_Lists_Enabled() && sort_level != SORT_LEVEL_NONE)
	{
		WW3D::Add_To_Static_Sort_List(this, sort_level);
		return;
	}

	switch(m_waterType)
	{
		case WATER_TYPE_0_TRANSLUCENT:
		case WATER_TYPE_3_GRIDMESH:
			//Draw the water surface as a bunch of alpha blended tiles covering areas where water is visible
			renderWater();
			if (!m_drawingRiver || m_disableRiver) {
				renderWaterMesh();	//Draw water surface as 3D deforming mesh if it's enabled on this map.
			}
			break;

		case WATER_TYPE_2_PVSHADER:
			//Pixel/Vertex Shader based water which uses an off-screen rendered reflection texture
			drawSea(rinfo);	//draw water surface
			break;

		case WATER_TYPE_1_FB_REFLECTION:
			{
				//Normal frame buffer reflection water type. Non translucent.  Legacy code we're not using anymore.
				Matrix3D	OldCameraMatrix=rinfo.Camera.Get_Transform();
				Vector3		WaterNormal(0,0,1);	//normal of plane used for reflection
				Vector4		WaterPlane(WaterNormal.X,WaterNormal.Y,WaterNormal.Z,m_level);	//assume distance to origin 0

				//flip the winding order of polygons to draw the reflected back sides.
				ShaderClass::Invert_Backface_Culling(true);

			#ifdef CLIP_GEOMETRY_TO_PLANE
			  // Set a clip plane, so that only objects above the water are reflected
				WaterPlane.W *= -1.0f;	//flip sign of plane distance for D3D use.

			//	DX8Wrapper::Set_DX8_Clip_Plane( 0, &WaterPlane.X );
			//	DX8Wrapper::Set_DX8_Render_State(D3DRS_CLIPPLANEENABLE, D3DCLIPPLANE0 );	//turn on first clip plane

				// Alternate Clipping Method using alpha testing hack!
				/**************************************************************************************/

				//get current view matrix
			// GeneralsX @bugfix BenderAI 13/02/2026 Matrix4x4 for GLM compatibility (fighter19 pattern)
			Matrix4x4 curView;
			DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

			//get inverse of view matrix(= view to world matrix)
			D3DXMATRIX inv;
			Real det;
			D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);
				//create clipping matrix by inserting our plane equation into the 1st column
				D3DXMATRIX clipMatrix;
				D3DXMatrixIdentity(&clipMatrix);
				clipMatrix(0,0)=WaterNormal.X;
				clipMatrix(1,0)=WaterNormal.Y;
				clipMatrix(2,0)=WaterNormal.Z;
				clipMatrix(3,0)=WaterPlane.W+0.5f;
				inv *=clipMatrix;

				// Change texture wrapping mode to 'clamp' for texture stage 1
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

				// Use CameraSpace vertices as input to matrix and use texture wrap mode from stage 1
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION|1);
				// Two output coordinates are used.
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

				// Set texture generation matrix for stage 1
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, inv);

				// Disable bilinear filtering
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);

				// Pass stage 0 texture data untouched(by modulating with white)
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );	//stage 1 texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );	//previous stage texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );	//module with white => does nothing

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );	//stage 1 texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG2, D3DTA_CURRENT );	//previous stage texture
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );	//modulate with clipping texture

				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAREF,0x00);
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHAFUNC,D3DCMP_NOTEQUAL);	//pass pixels who's alpha is not zero
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, true);	//test pixels if transparent(clipped) before rendering.

				// Set clipping texture
				m_alphaClippingTexture->Set_U_Addr_Mode(TextureClass::TEXTURE_ADDRESS_CLAMP);
				m_alphaClippingTexture->Set_V_Addr_Mode(TextureClass::TEXTURE_ADDRESS_CLAMP);
				m_alphaClippingTexture->Set_Min_Filter(TextureClass::FILTER_TYPE_NONE);
				m_alphaClippingTexture->Set_Mag_Filter(TextureClass::FILTER_TYPE_NONE);
				m_alphaClippingTexture->Set_Mip_Mapping(TextureClass::FILTER_TYPE_NONE);

				DX8Wrapper::Set_Texture(0,m_alphaClippingTexture);

				//TODO: Will have to make sure that the shader system is not resetting my stage 1 setup
				//while rendering the scene

				/*************************************************************************************/
			#endif

			#if 0	// No longer do simple rendering.
				if (TheGlobalData->m_useWaterPlane)
				{
					Matrix3D	reflectedTransform(reflectCameraTransform(OldCameraMatrix,m_level));
					//@todo : Would it be better to create a new camera or change the transform of the
					//existing one?
					rinfo.Camera.Set_Transform( reflectedTransform );
					rinfo.Camera.Apply();	//force an update of all the camera dependent parameters like frustum clip planes

					if(m_useCloudLayer)
					{
						if (TheGlobalData && TheGlobalData->m_drawEntireTerrain)
							m_skyBox->Render(rinfo);
						else
						{
							renderSky();
							if (m_tod == TIME_OF_DAY_NIGHT)
								renderSkyBody(&reflectedTransform);
						}
					}

					WW3D::Render(m_parentScene,&rinfo.Camera);

					rinfo.Camera.Set_Transform(OldCameraMatrix);	//restore original non-reflected matrix
					rinfo.Camera.Apply();	//force an update of all the camera dependent parameters like frustum clip planes

					//clear the z-buffer to remove changes made by objects inside mirror
					Renderer::Clear(false,true,Vector3(0.1f,0.1f,0.1f));
				}
			#endif

			#ifdef CLIP_GEOMETRY_TO_PLANE
				//restore default culling mode
			//	DX8Wrapper::Set_DX8_Render_State(D3DRS_CLIPPLANEENABLE, 0 );	//turn off first clip plane

				//disable texture coordinate generation
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
				DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, false);	//disable alpha testing
			#endif

				ShaderClass::Invert_Backface_Culling(false);	//return culling back to normal

				ShaderClass::Invalidate();	//reset shading system so it forces full state set.

				renderWater();
			}
			break;

		default:
			break;
	}

	// GeneralsX @bugfix Claude 05/07/2026 Guard against null m_skyBox: Create_Render_Obj("new_skybox") can fail
	// when the skybox asset is unavailable (e.g. base Generals archives not found), causing a segfault here.
	// GeneralsX @feature dhaap 08/12/2026 ModernSky replaces the old skybox behind the world
	if (TheGlobalData && TheGlobalData->m_drawSkyBox && m_skyBox && !W3DModernSky::isActive())
	{	//center skybox around camera
		Vector3 pos=rinfo.Camera.Get_Position();
		pos.Z = TheGlobalData->m_skyBoxPositionZ;
		m_skyBox->Set_Position(pos);
		m_skyBox->Render(rinfo);
	}

	//Clean up after any pixel shaders.
	//Force render state apply so that the null texture gets applied to D3D, thus releasing shroud reference count.
	DX8Wrapper::Apply_Render_State_Changes();
	DX8Wrapper::Invalidate_Cached_Render_States();

	if (m_waterTrackSystem)
		m_waterTrackSystem->flush(rinfo);

//	renderWaterMesh();
//	renderWaterWave();
}

//-------------------------------------------------------------------------------------------------
/** Clips the water plane to the current camera frustum and returns a bounding
	* box enclosing the clipped plane.  Returns false if water plane is not visible. */
//-------------------------------------------------------------------------------------------------
Bool WaterRenderObjClass::getClippedWaterPlane(CameraClass *cam, AABoxClass *box)
{
	const FrustumClass & frustum = cam->Get_Frustum();

	ClipPolyClass	ClippedPoly0;
	ClipPolyClass	ClippedPoly1;

	///@todo: generate proper sized polygon
	ClippedPoly0.Reset();
	ClippedPoly0.Add_Vertex(Vector3(0,0,m_level));
	ClippedPoly0.Add_Vertex(Vector3(0,m_dy,m_level));
	ClippedPoly0.Add_Vertex(Vector3(m_dx,m_dy,m_level));
	ClippedPoly0.Add_Vertex(Vector3(m_dx,0,m_level));

	//clip against all 6 frustum planes
	ClippedPoly0.Clip(frustum.Planes[0],ClippedPoly1);
	ClippedPoly1.Clip(frustum.Planes[1],ClippedPoly0);
	ClippedPoly0.Clip(frustum.Planes[2],ClippedPoly1);
	ClippedPoly1.Clip(frustum.Planes[3],ClippedPoly0);
	ClippedPoly0.Clip(frustum.Planes[4],ClippedPoly1);
	ClippedPoly1.Clip(frustum.Planes[5],ClippedPoly0);

	Int final_vcount = ClippedPoly0.Verts.Count();

	//make sure the polygon is visible
	if (final_vcount >= 3)
	{
		//find axis aligned bounding box around visible polygon
		if (box)
  			box->Init(&(ClippedPoly0.Verts[0]),final_vcount);
		return TRUE;
	}

	return FALSE;	//water plane is not visible
}

//-------------------------------------------------------------------------------------------------
// GeneralsX @feature dhaap 27/11/2026 Modern water (ModernWater option, Shader Model 3).
// WaterSM3PS replaces the fixed-function colour of the sea and map water surfaces: two scrolling layers
// of the water noise texture plus two slow swells give a per-pixel normal, the water colour is tinted by
// depth, the sky of the current time of day (or the rendered reflection texture when there is one) is
// blended in by Fresnel and the sun (terrain light 0) adds specular glints. Blend states, the vertex/texture
// alpha, the destination-alpha soft shore edge and the shroud passes stay exactly as in the legacy path.
// Register layout: see WaterSM3Common.hlsli and WaterSM3PS.ps_3_0.hlsl.
//-------------------------------------------------------------------------------------------------
namespace
{
	enum
	{
		WATER_VS_WORLD_VIEW		= SM3_VS_FEATURE_BASE,		// c36-39
		WATER_VS_PROJECTION		= SM3_VS_FEATURE_BASE + 4,	// c40-43
		WATER_VS_MISC				= SM3_VS_FEATURE_BASE + 8,	// c44
		WATER_PS_CONSTANTS		= SM3_PS_FEATURE_BASE,		// c16-c29
		WATER_PS_CONSTANT_COUNT	= 14,
	};

	enum
	{
		WATER_SAMPLER_ALBEDO		= 0,
		WATER_SAMPLER_NOISE		= 1,
		WATER_SAMPLER_SKY			= 2,
		WATER_SAMPLER_REFLECTION	= 3,
		WATER_SAMPLER_SCENE_DEPTH	= 6,	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth (s7 = sun shadow map)
	};

	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth constants (WaterDepth.hlsli), right after c16-c29
	enum
	{
		WATER_PS_DEPTH_CONSTANTS		= SM3_PS_FEATURE_BASE + 14,	// c30-c38
		WATER_PS_DEPTH_CONSTANT_COUNT	= 9,
		WATER_PS_SSR_CONSTANTS			= SM3_PS_FEATURE_BASE + 23,	// GeneralsX @feature dhaap 30/11/2026 ModernSSR c39-c43 (WaterSSR.hlsli)
		WATER_PS_SSR_CONSTANT_COUNT		= 5,
		WATER_SAMPLER_OPAQUE_SCENE		= 4,	// GeneralsX @feature dhaap 30/11/2026 ModernSSR opaque scene copy
		WATER_SAMPLER_GBUFFER			= 5,	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer (SSR hit facing)
		WATER_PS_GBUFFER_PARAMS			= 48,
		WATER_PS_SPEC_AA				= 49,	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA c49 (WaterSM3PS)	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer c48 (WaterSSR.hlsli)
	};
	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface constants c44-c47 (WaterSurface.hlsli)
	enum
	{
		WATER_PS_SURFACE_CONSTANTS		= SM3_PS_FEATURE_BASE + 28,
		WATER_PS_SURFACE_CONSTANT_COUNT	= 4,
	};
	// ModernWaterSurface tuning. GX_WATERSURF=ripple,lengthA,lengthB,speed,f0,fresnel,sheen,ssrDistort,glintExp,glint,foam,
	// foamWidth overrides (dev aid). Lengths in world units; speed in wave cycles per time unit (the water time base
	// advances 0.06 per second).
	struct ModernWaterSurfaceTuning
	{
		Real ripple = 0.15f;		// ripple slope amplitude per wave
		Real lengthA = 16.0f;			// wave length of ripple group A (world units)
		Real lengthB = 10.0f;			// group B
		Real speed = 8.0f;			// wave cycles per time unit
		Real f0 = 0.18f;			// Schlick F0 (steep RTS camera: well above physical water)
		Real fresnel = 1.0f;		// Fresnel strength
		Real sheen = 4.0f;			// reflection brightness change per unit of ripple-reflected ray height
		Real ssrDistort = 0.08f;	// SSR uv per unit of ripple slope
		Real glintExp = 300.0f;		// sun glint exponent
		Real glint = 1.2f;			// glint strength (clamped in the shader)
		Real foam = 0.7f;			// contact foam strength
		Real foamWidth = 1.0f;		// contact foam reaches this thickness (world units)

		ModernWaterSurfaceTuning()
		{
			const char *env = getenv("GX_WATERSURF");
			if (env == nullptr || *env == 0)
				return;
			float v[12] = { ripple, lengthA, lengthB, speed, f0, fresnel, sheen, ssrDistort, glintExp, glint, foam, foamWidth };
			sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11]);
			ripple = v[0]; lengthA = WWMath::Max(v[1], 1.0f); lengthB = WWMath::Max(v[2], 1.0f); speed = v[3]; f0 = v[4]; fresnel = v[5];
			sheen = v[6]; ssrDistort = v[7]; glintExp = v[8]; glint = v[9]; foam = v[10]; foamWidth = WWMath::Max(v[11], 0.01f);
		}
	};

	const ModernWaterSurfaceTuning &getModernWaterSurfaceTuning()
	{
		static const ModernWaterSurfaceTuning tuning;
		return tuning;
	}

	// GeneralsX @feature dhaap 30/11/2026 ModernSSR tuning (world units)
	const Real WATER_SSR_MAX_DISTANCE = 420.0f;
	const Real WATER_SSR_THICKNESS = 10.0f;
	const Real WATER_SSR_STRENGTH = 0.9f;

	// ModernWaterDepth tuning: thickness in world units (vertical water column under the pixel).
	// GX_WATERDEPTH=ramp,k,deepOpacity,waveFar,foam,foamOuter,wet,absorbR,absorbG,absorbB,debug overrides (dev aid).
	struct ModernWaterDepthTuning
	{
		Real ramp = 0.8f;			// contact ramp at the waterline
		Real opacityK = 0.5f;		// opacity = deepOpacity * (1 - exp(-k t)) (destination-alpha water)
		Real deepOpacity = 0.85f;
		Real waveFadeStart = 250.0f;	// view depth where the wave slopes start to fade
		Real waveFadeRange = 600.0f;
		Real waveFar = 0.6f;		// slope scale at full fade
		Real foam = 0.6f;			// foam strength
		Real foamOuter = 1.6f;		// foam band reaches this thickness
		Real wet = 0.3f;			// wet band strength
		Real foamSpeed = 0.6f;		// phase cycles per time unit
		Vector3 absorb = Vector3(0.5f, 0.28f, 0.22f);	// per unit: red goes first -> teal with depth
		Vector3 shallow = Vector3(1.10f, 1.12f, 1.00f);	// sandy-turquoise shallows (multiplier)
		Vector3 deep = Vector3(0.36f, 0.58f, 0.64f);		// deep teal (multiplier)
		Vector3 wetColor = Vector3(0.42f, 0.36f, 0.27f);	// soaked sand (times the shore light)
		Real debug = 0.0f;

		ModernWaterDepthTuning()
		{
			const char *env = getenv("GX_WATERDEPTH");
			if (env == nullptr || *env == 0)
				return;
			float v[11] = { ramp, opacityK, deepOpacity, waveFar, foam, foamOuter, wet, absorb.X, absorb.Y, absorb.Z, debug };
			sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]);
			ramp = v[0]; opacityK = v[1]; deepOpacity = v[2]; waveFar = v[3]; foam = v[4]; foamOuter = v[5]; wet = v[6];
			absorb.Set(v[7], v[8], v[9]); debug = v[10];
		}
	};

	const ModernWaterDepthTuning &getModernWaterDepthTuning()
	{
		static const ModernWaterDepthTuning tuning;
		return tuning;
	}

	// Tuning (world units unless noted). The time base is m_riverVOrigin (+0.002 per logic frame).
	constexpr Real MODERN_WATER_NOISE_A_SCALE		= 1.0f / 320.0f;	// noise layer A uv per world unit
	constexpr Real MODERN_WATER_NOISE_B_SCALE		= 1.0f / 190.0f;		// noise layer B uv per world unit
	constexpr Real MODERN_WATER_NOISE_SLOPE			= 1.2f;				// height difference per texel -> slope
	constexpr Real MODERN_WATER_NOISE_STEP			= 1.0f / 128.0f;	// finite difference step (uv)
	constexpr Real MODERN_WATER_NOISE_A_SPEED_U		= 0.9f;				// uv per time unit
	constexpr Real MODERN_WATER_NOISE_A_SPEED_V		= 0.5f;
	constexpr Real MODERN_WATER_NOISE_B_SPEED_U		= -0.6f;
	constexpr Real MODERN_WATER_NOISE_B_SPEED_V		= 0.8f;
	constexpr Real MODERN_WATER_SWELL0_LENGTH			= 230.0f;			// wave length
	constexpr Real MODERN_WATER_SWELL0_SLOPE			= 0.06f;
	constexpr Real MODERN_WATER_SWELL0_SPEED			= 3.0f;				// cycles per time unit
	constexpr Real MODERN_WATER_SWELL1_LENGTH			= 140.0f;
	constexpr Real MODERN_WATER_SWELL1_SLOPE			= 0.04f;
	constexpr Real MODERN_WATER_SWELL1_SPEED			= 4.5f;
	constexpr Real MODERN_WATER_REFLECTION_DISTORT	= 0.03f;			// reflection texture uv offset per unit of normal xy
	constexpr Real MODERN_WATER_ALBEDO_DISTORT		= 0.015f;			// water texture uv offset per unit of normal xy
	constexpr Real MODERN_WATER_FRESNEL_F0			= 0.12f;			// steep RTS camera: a little above physical water (0.02)
	constexpr Real MODERN_WATER_REFLECTION_STRENGTH	= 0.6f;
	constexpr Real MODERN_WATER_SKY_HEIGHT			= 400.0f;			// virtual cloud plane above the water
	constexpr Real MODERN_WATER_SKY_UV_SCALE			= 0.5f;				// times the sky plane texels per unit
	constexpr Real MODERN_WATER_SKY_SPEED_U			= 0.15f;
	constexpr Real MODERN_WATER_SKY_SPEED_V			= 0.1f;
	constexpr Real MODERN_WATER_SKY_TEXTURE_WEIGHT	= 0.8f;
	constexpr Real MODERN_WATER_SPECULAR_STRENGTH	= 0.8f;
	constexpr Real MODERN_WATER_SPECULAR_EXPONENT	= 180.0f;
	constexpr Real MODERN_WATER_TINT_DEPTH			= 30.0f;			// depth of the full deep tint
	constexpr Real MODERN_WATER_RIVER_DEPTH			= 18.0f;			// depth in the middle of a river
	constexpr Real MODERN_WATER_SEA_DEPTH				= 60.0f;			// open sea (no terrain under it)
	const Vector3 MODERN_WATER_DEEP_TINT(0.38f, 0.62f, 0.70f);	// GeneralsX @feature dhaap 27/11/2026 retuned after screenshot review: less grey/busy
	const Vector3 MODERN_WATER_SHALLOW_TINT(0.95f, 1.04f, 1.02f);

	// The render state cache holds 0x12345678 after Invalidate_Cached_Render_States (fog start/end and range fog
	// are only re-sent by Set_Fog / device init): read the device value then (as the SM3 terrain shader does).
	DWORD getModernWaterRenderState(D3DRENDERSTATETYPE state)
	{
		DWORD value = DX8Wrapper::Get_DX8_Render_State(state);
		if (value == 0x12345678)
		{
			DWORD deviceValue = 0;
			if (SUCCEEDED(DX8Wrapper::_Get_D3D_Device8()->GetRenderState(state, &deviceValue)))
				value = deviceValue;
		}
		return value;
	}

	Real modernWaterDwordToReal(DWORD value)
	{
		Real f;
		memcpy(&f, &value, sizeof(f));
		return f;
	}

	// Fractional part in [0,1): keeps scroll offsets and phases precise however long the map runs.
	Real modernWaterFrac(Real value)
	{
		return value - floorf(value);
	}

	Vector3 modernWaterColor(DWORD color)
	{
		return Vector3(((color >> 16) & 0xff) / 255.0f, ((color >> 8) & 0xff) / 255.0f, (color & 0xff) / 255.0f);
	}

	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 tuning (Water2.hlsli c71-c107). GX_WATER2=refract,refractRamp,
	// caustic,causticScale,causticFalloff,causticSpeed,foam,foamOuter,foamBands,foamSpeed,ringSpeed,ringLength,ringSlope,
	// wakeFoam overrides (dev aid). World units / seconds.
	struct ModernWater2Tuning
	{
		Real refract = 4.0f;			// uv x view depth per unit of slope x thickness
		Real refractRamp = 0.6f;		// thickness where the refracted layer reaches full coverage
		Real caustic = 1.6f;			// caustic brightness (x sun colour)
		Real causticScale = 0.1f;		// pattern tiles per world unit
		Real causticFalloff = 0.07f;	// per unit of thickness
		Real causticSpeed = 0.5f;
		Real foam = 0.75f;				// shore foam band strength
		Real foamOuter = 3.2f;			// band zone reaches this thickness
		Real foamBands = 2.2f;			// bands across the zone
		Real foamSpeed = 0.11f;			// bands per second (shoreward)
		Real ringSpeed = 22.0f;			// wake ring expansion (units/s)
		Real ringLength = 11.0f;			// wake ring wave length
		Real ringSlope = 0.7f;			// wake ring slope amplitude
		Real wakeFoam = 1.4f;
		Real wakeFoamRadius = 9.0f;		// wake foam patch radius at birth
		Real wakeFoamGrow = 7.0f;		// units per second
		Real wakeFoamFade = 0.9f;		// per second

		ModernWater2Tuning()
		{
			const char *env = getenv("GX_WATER2");
			if (env == nullptr || *env == 0)
				return;
			float v[14] = { refract, refractRamp, caustic, causticScale, causticFalloff, causticSpeed, foam, foamOuter, foamBands,
				foamSpeed, ringSpeed, ringLength, ringSlope, wakeFoam };
			sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8],
				&v[9], &v[10], &v[11], &v[12], &v[13]);
			refract = v[0]; refractRamp = WWMath::Max(v[1], 0.01f); caustic = v[2]; causticScale = v[3]; causticFalloff = v[4];
			causticSpeed = v[5]; foam = v[6]; foamOuter = WWMath::Max(v[7], 0.1f); foamBands = v[8]; foamSpeed = v[9];
			ringSpeed = v[10]; ringLength = WWMath::Max(v[11], 0.5f); ringSlope = v[12]; wakeFoam = v[13];
		}
	};

	const ModernWater2Tuning &getModernWater2Tuning()
	{
		static const ModernWater2Tuning tuning;
		return tuning;
	}

	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 wakes: client-only, from the positions of visible objects on the
	// water (read once per logic frame, nothing in the logic is changed). A moving object drops a point behind it every
	// few frames; each point is an expanding ring in the shader, so the rings of a moving source form the wake's V. An
	// object that comes onto the water from land drops one strong splash point.
	enum
	{
		WAKE_MAX_POINTS		= 32,		// Water2.hlsli W2Pts[32]
		WAKE_MAX_TRACKS		= 48,
		WAKE_LIFE_FRAMES	= 105,		// 3.5 s
		WAKE_EMIT_FRAMES	= 6,		// 0.2 s between points of one object
		WAKE_SCAN_FRAMES	= 2,		// objects are scanned every 2nd logic frame
	};

	struct ModernWakePoint { Real x, y; UnsignedInt birth; Real strength; };
	struct ModernWakeTrack { ObjectID id; UnsignedInt seen; UnsignedInt emitted; Real x, y; Bool inWater; };

	ModernWakePoint s_wakePoints[WAKE_MAX_POINTS];
	Int s_wakePointCount = 0;
	ModernWakeTrack s_wakeTracks[WAKE_MAX_TRACKS];
	Int s_wakeTrackCount = 0;
	UnsignedInt s_wakeFrame = 0xffffffffu;

	void addModernWakePoint(Real x, Real y, UnsignedInt frame, Real strength)
	{
		Int slot = s_wakePointCount;
		if (slot >= WAKE_MAX_POINTS)
		{	// full: replace the oldest
			slot = 0;
			for (Int i = 1; i < s_wakePointCount; ++i)
				if (s_wakePoints[i].birth < s_wakePoints[slot].birth)
					slot = i;
		}
		else
			++s_wakePointCount;
		s_wakePoints[slot].x = x;
		s_wakePoints[slot].y = y;
		s_wakePoints[slot].birth = frame;
		s_wakePoints[slot].strength = strength;
	}

	void updateModernWakes()
	{
		if (TheGameLogic == nullptr || TheTerrainLogic == nullptr)
			return;
		const UnsignedInt frame = TheGameLogic->getFrame();
		if (frame == s_wakeFrame)
			return;
		if (frame < s_wakeFrame && s_wakeFrame != 0xffffffffu)
		{	// new match / replay restart
			s_wakePointCount = 0;
			s_wakeTrackCount = 0;
		}
		else if (s_wakeFrame == 0xffffffffu)
		{
			s_wakePointCount = 0;
			s_wakeTrackCount = 0;
		}
		s_wakeFrame = frame;

		// expire old points
		for (Int i = 0; i < s_wakePointCount; )
		{
			if (frame - s_wakePoints[i].birth > (UnsignedInt)WAKE_LIFE_FRAMES)
				s_wakePoints[i] = s_wakePoints[--s_wakePointCount];
			else
				++i;
		}
		if ((frame % WAKE_SCAN_FRAMES) != 0)
			return;

		for (Object *obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
		{
			if (obj->isKindOf(KINDOF_STRUCTURE) || obj->isKindOf(KINDOF_IMMOBILE) || obj->isKindOf(KINDOF_PROJECTILE) ||
				obj->isKindOf(KINDOF_INFANTRY) || obj->isEffectivelyDead())
				continue;
			// only moving objects are tested against the water (cheap filter)
			const PhysicsBehavior *phys = obj->getPhysics();
			if (phys == nullptr || phys->getVelocityMagnitude() < 0.1f)
				continue;
			const Drawable *draw = obj->getDrawable();
			if (draw == nullptr || draw->isDrawableEffectivelyHidden() || const_cast<Drawable *>(draw)->getFullyObscuredByShroud())
				continue;
			const Coord3D *pos = obj->getPosition();

			ModernWakeTrack *track = nullptr;
			for (Int t = 0; t < s_wakeTrackCount; ++t)
				if (s_wakeTracks[t].id == obj->getID())
				{
					track = &s_wakeTracks[t];
					break;
				}

			Real waterZ = 0.0f;
			const Bool inWater = TheTerrainLogic->isUnderwater(pos->x, pos->y, &waterZ) && fabsf(pos->z - waterZ) < 8.0f;
			if (track == nullptr)
			{
				Int slot = s_wakeTrackCount;
				if (slot >= WAKE_MAX_TRACKS)
				{
					slot = 0;
					for (Int t = 1; t < s_wakeTrackCount; ++t)
						if (s_wakeTracks[t].seen < s_wakeTracks[slot].seen)
							slot = t;
				}
				else
					++s_wakeTrackCount;
				track = &s_wakeTracks[slot];
				track->id = obj->getID();
				track->emitted = 0;
				track->x = pos->x;
				track->y = pos->y;
				track->inWater = inWater;
				track->seen = frame;
				continue;
			}

			const Real dx = pos->x - track->x;
			const Real dy = pos->y - track->y;
			const UnsignedInt dt = WWMath::Max(frame - track->seen, 1u);
			const Real speed = sqrtf(dx * dx + dy * dy) / (Real)dt;	// units per logic frame
			if (inWater && !track->inWater && dt <= 6 && speed > 0.1f)
				addModernWakePoint(pos->x, pos->y, frame, 1.6f);	// splash: came onto the water
			else if (inWater && speed > 0.12f && frame - track->emitted >= (UnsignedInt)WAKE_EMIT_FRAMES)
			{
				const Real radius = obj->getGeometryInfo().getMajorRadius();
				const Real inv = 1.0f / WWMath::Max(speed * (Real)dt, 1e-3f);
				const Real back = WWMath::Min(radius * 0.6f, 20.0f);
				addModernWakePoint(pos->x - dx * inv * back, pos->y - dy * inv * back, frame, WWMath::Clamp(speed / 1.2f, 0.3f, 1.2f));
				track->emitted = frame;
			}
			track->x = pos->x;
			track->y = pos->y;
			track->inWater = inWater;
			track->seen = frame;
		}
	}

	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 constants c71-c107 (c71.x = 0 = off). timeBase = m_riverVOrigin.
	enum { WATER_PS_WATER2_CONSTANTS = 71, WATER_PS_WATER2_CONSTANT_COUNT = 5 };
	void setModernWater2Constants(Bool on, Real timeBase)
	{
		Vector4 c[WATER_PS_WATER2_CONSTANT_COUNT + WAKE_MAX_POINTS];
		if (!on)
		{
			c[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
			DX8Wrapper::Set_PS_Constants(WATER_PS_WATER2_CONSTANTS, c, 1);
			return;
		}
		const ModernWater2Tuning &tune = getModernWater2Tuning();
		updateModernWakes();
		// seconds of water time (+0.002 per logic frame), wrapped hourly (sin arguments stay precise)
		const Real seconds = fmodf(timeBase / 0.06f, 3600.0f);
		c[0].Set(1.0f, tune.refract, tune.refractRamp, seconds);
		c[1].Set(tune.caustic, tune.causticScale, tune.causticFalloff, tune.causticSpeed);
		c[2].Set(tune.foam, tune.foamOuter, tune.foamBands, tune.foamSpeed);
		const UnsignedInt frame = TheGameLogic ? TheGameLogic->getFrame() : 0;
		Int count = 0;
		for (Int i = 0; i < s_wakePointCount; ++i)
		{
			const ModernWakePoint &p = s_wakePoints[i];
			c[WATER_PS_WATER2_CONSTANT_COUNT + count].Set(p.x, p.y, (Real)(frame - p.birth) / (Real)LOGICFRAMES_PER_SECOND, p.strength);
			++count;
		}
		c[3].Set((Real)count, tune.ringSpeed, 2.0f * PI / tune.ringLength, tune.ringSlope);
		c[4].Set(tune.wakeFoam, tune.wakeFoamRadius, tune.wakeFoamGrow, tune.wakeFoamFade);
		DX8Wrapper::Set_PS_Constants(WATER_PS_WATER2_CONSTANTS, c, WATER_PS_WATER2_CONSTANT_COUNT + count);

		static Bool logged = FALSE;
		if (!logged)
		{
			logged = TRUE;
			fprintf(stderr, "[W3DWater] ModernWater2 active (refraction %.2f, caustics %.2f, foam %.2f, wakes max %d)\n",
				tune.refract, tune.caustic, tune.foam, (int)WAKE_MAX_POINTS);
		}
	}

	// Raw SetTexture/SetTextureStageState calls in this file bypass the DX8Wrapper caches: always write the
	// device, then the cache, so both agree afterwards whatever the cache held before.
	void setModernWaterStageState(unsigned stage, D3DTEXTURESTAGESTATETYPE state, unsigned value)
	{
		DX8Wrapper::_Get_D3D_Device8()->SetTextureStageState(stage, state, value);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage, state, value);
	}

	void setModernWaterTexture(unsigned stage, IDirect3DBaseTexture8 *texture)
	{
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(stage, texture);
		DX8Wrapper::Set_DX8_Texture(stage, texture);
	}

	IDirect3DBaseTexture8 *peekModernWaterTexture(TextureClass *texture)
	{
		if (texture == nullptr)
			return nullptr;
		if (!texture->Is_Initialized())
			texture->Init();
		return texture->Peek_D3D_Texture();
	}

	void bindModernWaterStage(unsigned stage, IDirect3DBaseTexture8 *texture, unsigned address, Bool mipmapped)
	{
		setModernWaterTexture(stage, texture);
		setModernWaterStageState(stage, D3DTSS_ADDRESSU, address);
		setModernWaterStageState(stage, D3DTSS_ADDRESSV, address);
		setModernWaterStageState(stage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		setModernWaterStageState(stage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		setModernWaterStageState(stage, D3DTSS_MIPFILTER, mipmapped ? D3DTEXF_LINEAR : D3DTEXF_NONE);
	}

	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth: the camera depth prepass can be read by this draw (same
	// size as the current render target). Returns the clip ndc -> depth target uv mapping.
	Bool getModernWaterDepthMap(Vector4 &map)
	{
		if (TheGlobalData == nullptr || !TheGlobalData->isModernWaterDepth() || !DX8Wrapper::Supports_SM3() ||
			!SceneDepthClass::Is_Valid() || SceneDepthClass::Is_Depth_Pass())
			return FALSE;
		IDirect3DDevice8 *dev = DX8Wrapper::_Get_D3D_Device8();
		if (dev == nullptr)
			return FALSE;
		IDirect3DSurface8 *target = nullptr;
		if (FAILED(dev->GetRenderTarget(&target)) || target == nullptr)
			return FALSE;
		D3DSURFACE_DESC desc;
		const Bool sizeOk = SUCCEEDED(target->GetDesc(&desc)) &&
			(int)desc.Width == SceneDepthClass::Get_Width() && (int)desc.Height == SceneDepthClass::Get_Height();
		target->Release();
		D3DVIEWPORT8 vp;
		if (!sizeOk || FAILED(dev->GetViewport(&vp)))
			return FALSE;
		const Real w = (Real)SceneDepthClass::Get_Width(), h = (Real)SceneDepthClass::Get_Height();
		// + half a texel: the depth is point sampled at the texel centre of this pixel (as SoftParticlesClass)
		map.Set(0.5f * (Real)vp.Width / w, -0.5f * (Real)vp.Height / h,
			((Real)vp.X + 0.5f * (Real)vp.Width + 0.5f) / w, ((Real)vp.Y + 0.5f * (Real)vp.Height + 0.5f) / h);
		return TRUE;
	}

	// Map water: depth of the water column under a surface vertex (0 on dry land).
	Real getModernWaterDepth(Real x, Real y, Real surfaceZ)
	{
		if (TheTerrainRenderObject == nullptr)
			return MODERN_WATER_TINT_DEPTH;
		const Real depth = surfaceZ - TheTerrainRenderObject->getHeightMapHeight(x, y, nullptr);
		return depth > 0.0f ? depth : 0.0f;
	}

	// Rivers: shroud visibility of a vertex (the river vertex colour is shrouded the same way).
	Real getModernRiverShroud(W3DShroud *shroud, Real x, Real y)
	{
		if (!shroud)
			return 1.0f;
		Int cellX = (Int)(x / shroud->getCellWidth());
		Int cellY = (Int)(y / shroud->getCellHeight());
		return (Real)shroud->getShroudLevel(cellX, cellY) / 255.0f;
	}
}

//-------------------------------------------------------------------------------------------------
/** ModernWater is on, the device runs SM3 programs and the given program can be created for the
	* given vertex format (0 for a program with a fixed declaration). */
//-------------------------------------------------------------------------------------------------
Bool WaterRenderObjClass::isModernWaterReady(ShaderProgramClass *program, unsigned fvf)
{
	if (TheGlobalData == nullptr || !TheGlobalData->m_modernWater || !DX8Wrapper::Supports_SM3())
		return FALSE;
	if (program == nullptr || program->Has_Failed())
		return FALSE;
	return program->Get_VS_Handle(fvf) != 0 && program->Get_PS_Handle() != 0;
}

//-------------------------------------------------------------------------------------------------
/** GeneralsX @feature dhaap 29/11/2026 Binds the map water program: WaterSM3ShadowPS (sun shadow map on s7, c2-c9)
	* while the sun shadow map is active this frame, WaterSM3PS otherwise. Returns the program set. */
//-------------------------------------------------------------------------------------------------
ShaderProgramClass *WaterRenderObjClass::setModernWaterProgram(unsigned fvf)
{
	ShaderProgramClass *program = m_modernWaterProgram;
	m_modernWaterShadowBound = FALSE;
	if (SunShadowMapClass::Is_Active() && isModernWaterReady(m_modernWaterShadowProgram, fvf))
		program = m_modernWaterShadowProgram;
	DX8Wrapper::Set_Program(program);
	if (program == m_modernWaterShadowProgram && DX8Wrapper::Get_Program() == program)
	{
		SunShadowMapClass::Apply_Receiver();
		m_modernWaterShadowBound = TRUE;
	}
	return program;
}

//-------------------------------------------------------------------------------------------------
/** Vertex constants of the water programs. Matrices in Westwood convention (column vectors). */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::setModernWaterVSConstants(const Matrix4x4 &world, const Matrix4x4 &view, const Matrix4x4 &proj, Real seaDepth)
{
	DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, world);
	DX8Wrapper::Set_VS_Matrix(WATER_VS_WORLD_VIEW, view * world);
	DX8Wrapper::Set_VS_Matrix(WATER_VS_PROJECTION, proj);

	// Linear fog as DXVK's fixed function: factor = saturate((end - depth) / (end - start))
	const Bool fogOn = getModernWaterRenderState(D3DRS_FOGENABLE) == TRUE;
	const Real fogStart = modernWaterDwordToReal(getModernWaterRenderState(D3DRS_FOGSTART));
	const Real fogEnd = modernWaterDwordToReal(getModernWaterRenderState(D3DRS_FOGEND));
	const Real fogRange = fogEnd - fogStart;
	const Vector4 fogParams(fogStart, fogEnd, (fabsf(fogRange) > 1e-6f) ? 1.0f / fogRange : 0.0f, fogOn ? 1.0f : 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fogParams, 1);

	const Vector4 misc(getModernWaterRenderState(D3DRS_RANGEFOGENABLE) == TRUE ? 1.0f : 0.0f, seaDepth, 0.0f, 0.0f);
	DX8Wrapper::Set_VS_Constants(WATER_VS_MISC, &misc, 1);
}

//-------------------------------------------------------------------------------------------------
/** Pixel constants of the water programs.
	* @param view          Westwood view matrix (the eye position is derived from it)
	* @param riverProfile  depth follows the cross-river profile (uv set 2 runs 0..1 across the river)
	* @param albedoAlpha   alpha = vertex alpha + water texture alpha (fixed-function ALPHAOP ADD of map water)
	* @param alphaBlended  the source blend factor is the shader alpha (glints are compensated for it)
	* @param seaReflection the sea reflection texture (full screen, sky included) replaces the sky */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::setModernWaterPSConstants(const Matrix4x4 &view, Bool riverProfile, Bool albedoAlpha, Bool alphaBlended, Bool seaReflection)
{
	const DWORD fogColor = getModernWaterRenderState(D3DRS_FOGCOLOR);
	const Vector3 fog = modernWaterColor(fogColor);
	const Vector4 fogConstant(fog.X, fog.Y, fog.Z, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FOG_COLOR, &fogConstant, 1);

	Vector4 c[WATER_PS_CONSTANT_COUNT];
	const Real t = m_riverVOrigin;

	// c16 eye position from the rigid view matrix: eye = -R^T * t
	c[0].Set(
		-(view[0][0] * view[0][3] + view[1][0] * view[1][3] + view[2][0] * view[2][3]),
		-(view[0][1] * view[0][3] + view[1][1] * view[1][3] + view[2][1] * view[2][3]),
		-(view[0][2] * view[0][3] + view[1][2] * view[1][3] + view[2][2] * view[2][3]),
		0.0f);

	// c17/c18 sun: terrain light 0 (m_terrainLightPos is the direction the light travels)
	Vector3 sunDir(0.0f, 0.0f, 0.0f);
	Vector3 sunColor(0.0f, 0.0f, 0.0f);
	Real specular = 0.0f;
	if (TheGlobalData->m_numGlobalLights > 0)
	{
		const Coord3D &lightPos = TheGlobalData->m_terrainLightPos[0];
		Vector3 toSun(-lightPos.x, -lightPos.y, -lightPos.z);
		const Real length = toSun.Length();
		if (length > 1e-4f && toSun.Z > 0.0f)
		{
			sunDir = toSun / length;
			sunColor.Set(TheGlobalData->m_terrainDiffuse[0].red, TheGlobalData->m_terrainDiffuse[0].green, TheGlobalData->m_terrainDiffuse[0].blue);
			specular = MODERN_WATER_SPECULAR_STRENGTH;
		}
	}
	c[1].Set(sunDir.X, sunDir.Y, sunDir.Z, specular);
	c[2].Set(sunColor.X, sunColor.Y, sunColor.Z, MODERN_WATER_SPECULAR_EXPONENT);

	// c19/c20 sky of the current time of day: average sky plane vertex colour and its cloud texture
	const Setting *setting = &m_settings[m_tod];
	const Vector3 sky = (modernWaterColor(setting->vertex00Diffuse) + modernWaterColor(setting->vertex01Diffuse) +
		modernWaterColor(setting->vertex10Diffuse) + modernWaterColor(setting->vertex11Diffuse)) * 0.25f;
	c[3].Set(sky.X, sky.Y, sky.Z, setting->skyTexelsPerUnit * MODERN_WATER_SKY_UV_SCALE);
	c[4].Set(MODERN_WATER_SKY_HEIGHT, modernWaterFrac(t * MODERN_WATER_SKY_SPEED_U), modernWaterFrac(t * MODERN_WATER_SKY_SPEED_V),
		setting->skyTexture != nullptr ? MODERN_WATER_SKY_TEXTURE_WEIGHT : 0.0f);

	// c21/c22 noise normal layers
	c[5].Set(MODERN_WATER_NOISE_A_SCALE, MODERN_WATER_NOISE_B_SCALE, MODERN_WATER_NOISE_SLOPE, MODERN_WATER_REFLECTION_DISTORT);
	c[6].Set(modernWaterFrac(t * MODERN_WATER_NOISE_A_SPEED_U), modernWaterFrac(t * MODERN_WATER_NOISE_A_SPEED_V),
		modernWaterFrac(t * MODERN_WATER_NOISE_B_SPEED_U), modernWaterFrac(t * MODERN_WATER_NOISE_B_SPEED_V));

	// c23 deep tint
	c[7].Set(MODERN_WATER_DEEP_TINT.X, MODERN_WATER_DEEP_TINT.Y, MODERN_WATER_DEEP_TINT.Z, 1.0f / MODERN_WATER_TINT_DEPTH);

	// c24/c25 reflection. The sea target holds the whole mirrored view (sky plane included); the map water
	// target is cleared to white where nothing is reflected, so it modulates the sky there.
	const Bool reflectionValid = m_pReflectionTexture != nullptr && m_reflectionTextureValid;
	const Bool replaceSky = reflectionValid && seaReflection;
	const Bool modulateSky = reflectionValid && !seaReflection && m_waterType == WATER_TYPE_0_TRANSLUCENT;
	c[8].Set(MODERN_WATER_FRESNEL_F0, MODERN_WATER_REFLECTION_STRENGTH, replaceSky ? 1.0f : 0.0f, modulateSky ? 1.0f : 0.0f);
	Vector2 areaMin(-1.0f, -1.0f);
	Vector2 areaMax(1.0f, 1.0f);
	if (modulateSky)
	{
		areaMin = m_reflectionAreaMin;
		areaMax = m_reflectionAreaMax;
	}
	const Real areaWidth = areaMax.X - areaMin.X;
	const Real areaHeight = areaMax.Y - areaMin.Y;
	c[9].Set(areaMin.X, areaMin.Y, areaWidth > 1e-4f ? 1.0f / areaWidth : 0.5f, areaHeight > 1e-4f ? 1.0f / areaHeight : 0.5f);

	// c26/c27 swells (wave vectors are never zero, see WaterSM3PS)
	const Real k0 = 2.0f * PI / MODERN_WATER_SWELL0_LENGTH;
	const Real k1 = 2.0f * PI / MODERN_WATER_SWELL1_LENGTH;
	c[10].Set(0.8f * k0, 0.6f * k0, 2.0f * PI * modernWaterFrac(t * MODERN_WATER_SWELL0_SPEED), MODERN_WATER_SWELL0_SLOPE);
	c[11].Set(-0.5f * k1, 0.866f * k1, 2.0f * PI * modernWaterFrac(t * MODERN_WATER_SWELL1_SPEED), MODERN_WATER_SWELL1_SLOPE);

	// c28 misc, c29 shallow tint + texture alpha weight
	c[12].Set(riverProfile ? 1.0f : 0.0f, MODERN_WATER_NOISE_STEP, alphaBlended ? 1.0f : 0.0f, MODERN_WATER_ALBEDO_DISTORT);
	c[13].Set(MODERN_WATER_SHALLOW_TINT.X, MODERN_WATER_SHALLOW_TINT.Y, MODERN_WATER_SHALLOW_TINT.Z, albedoAlpha ? 1.0f : 0.0f);

	DX8Wrapper::Set_PS_Constants(WATER_PS_CONSTANTS, c, WATER_PS_CONSTANT_COUNT);

	// GeneralsX @feature dhaap 30/11/2026 ModernWaterSurface (c44.x = 0 keeps the old water; always written because the
	// mesh programs use these registers too)
	Vector4 surf[WATER_PS_SURFACE_CONSTANT_COUNT];
	if (TheGlobalData->isModernWaterSurface())
	{
		const ModernWaterSurfaceTuning &tune = getModernWaterSurfaceTuning();
		surf[0].Set(1.0f, tune.ripple, 1.0f / tune.lengthA, 1.0f / tune.lengthB);
		surf[1].Set(modernWaterFrac(-t * tune.speed), modernWaterFrac(-t * tune.speed * 1.17f),
			modernWaterFrac(-t * tune.speed * 0.83f), modernWaterFrac(-t * tune.speed * 0.94f));
		surf[2].Set(tune.f0, tune.fresnel, tune.sheen, tune.ssrDistort);
		surf[3].Set(tune.glintExp, tune.glint, tune.foam, tune.foamWidth);
		DX8Wrapper::Set_PS_Constants(WATER_PS_SURFACE_CONSTANTS, surf, WATER_PS_SURFACE_CONSTANT_COUNT);
		static Bool logged = FALSE;
		if (!logged)
		{
			logged = TRUE;
			fprintf(stderr, "[W3DWater] ModernWaterSurface active (ripple %.2f, lengths %.0f/%.0f, F0 %.2f, glint exp %.0f)\n",
				tune.ripple, tune.lengthA, tune.lengthB, tune.f0, tune.glintExp);
		}
	}
	else
	{
		surf[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(WATER_PS_SURFACE_CONSTANTS, surf, 1);
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA (c49.x = 0 keeps the old glint; always written because the mesh programs use c49 too)
	// c49.z: saturation of the water body - 1 (ColourTune)
	const Real waterSat = ColourTune::get().waterSat - 1.0f;
	const Vector4 specAA = TheGlobalData->isModernSpecularAA() ? Vector4(0.5f, 0.18f, waterSat, 0.0f) : Vector4(0.0f, 0.0f, waterSat, 0.0f);
	DX8Wrapper::Set_PS_Constants(WATER_PS_SPEC_AA, &specAA, 1);
	// GeneralsX @feature dhaap 08/12/2026 ModernSky: the reflected sky is the ModernSky gradient + cloud layer (c63-c70,
	// cloud field on s8); c63.w = 0 keeps the sky plane colour / texture above. Always written (other programs may leave c63 set).
	if (W3DModernSky::isActive())
	{
		DX8Wrapper::Set_PS_Constants(W3DModernSky::CONSTANT_REG, W3DModernSky::getConstants(), W3DModernSky::CONSTANT_COUNT);
		W3DModernSky::bindCloudTexture();
	}
	else
	{
		const Vector4 off(0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(W3DModernSky::CONSTANT_REG, &off, 1);
	}
}

//-------------------------------------------------------------------------------------------------
/** GeneralsX @feature dhaap 08/12/2026 ModernSky: average sky plane vertex colour of the current time of day */
//-------------------------------------------------------------------------------------------------
Bool WaterRenderObjClass::getModernSkyPlaneColor(Vector3 &out) const
{
	const Setting *setting = &m_settings[m_tod];
	out = (modernWaterColor(setting->vertex00Diffuse) + modernWaterColor(setting->vertex01Diffuse) +
		modernWaterColor(setting->vertex10Diffuse) + modernWaterColor(setting->vertex11Diffuse)) * 0.25f;
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth constants (c30-c37) and the camera depth on s6. Always writes
	* c30 (x = 0 = off, the old water) so another draw's constants cannot switch it on. Returns TRUE when the depth
	* features are active for this draw.
	* @param wanted     this draw supports the depth path (map water)
	* @param thickAlpha the blend uses the thickness opacity (destination-alpha soft edge replaced by SRCALPHA) */
//-------------------------------------------------------------------------------------------------
Bool WaterRenderObjClass::setModernWaterDepth(Bool wanted, Bool thickAlpha)
{
	Vector4 c[WATER_PS_DEPTH_CONSTANT_COUNT];
	Vector4 map;
	const Bool on = wanted && getModernWaterDepthMap(map);
	if (!on)
	{
		c[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
		DX8Wrapper::Set_PS_Constants(WATER_PS_DEPTH_CONSTANTS, c, 1);
		setModernWater2Constants(FALSE, 0.0f);	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 off
		return FALSE;
	}

	const ModernWaterDepthTuning &tune = getModernWaterDepthTuning();
	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 needs the opaque scene copy (ModernSSR) for the refraction
	const Bool water2 = TheGlobalData->isModernWater2() && TheW3DPostProcess != nullptr && TheW3DPostProcess->getOpaqueSceneCopy() != nullptr;
	const Real maxOpacity = TheWaterTransparency ? TheWaterTransparency->m_minWaterOpacity : 1.0f;
	c[0].Set(1.0f, SceneDepthClass::Get_Far(), thickAlpha ? 1.0f : 0.0f, maxOpacity);
	c[1] = map;
	c[2].Set(tune.opacityK, tune.ramp, tune.waveFadeStart, 1.0f / tune.waveFadeRange);
	c[3].Set(tune.absorb.X, tune.absorb.Y, tune.absorb.Z, tune.waveFar);
	const Real teal = ColourTune::get().waterTeal;	// GeneralsX @feature dhaap 25/12/2026
	c[4].Set(tune.deep.X, tune.deep.Y * (1.0f + 0.14f * teal), tune.deep.Z * (1.0f - 0.10f * teal), water2 ? 0.0f : tune.foam);	// ModernWater2 draws its own foam bands

	// shore light: terrain ambient + sun diffuse on flat ground (as the river vertex shade, without the water colour)
	Vector3 light(0.0f, 0.0f, 0.0f);
	if (TheGlobalData->m_numGlobalLights > 0)
	{
		light.Set(TheGlobalData->m_terrainAmbient[0].red, TheGlobalData->m_terrainAmbient[0].green, TheGlobalData->m_terrainAmbient[0].blue);
		for (Int l = 0; l < TheGlobalData->m_numGlobalLights; ++l)
		{
			const Real lz = -TheGlobalData->m_terrainLightPos[l].z;
			if (lz > 0.0f)
				light += Vector3(TheGlobalData->m_terrainDiffuse[l].red, TheGlobalData->m_terrainDiffuse[l].green, TheGlobalData->m_terrainDiffuse[l].blue) * lz;
		}
	}
	else
		light.Set(1.0f, 1.0f, 1.0f);
	light.X = WWMath::Min(light.X, 1.0f);
	light.Y = WWMath::Min(light.Y, 1.0f);
	light.Z = WWMath::Min(light.Z, 1.0f);
	c[5].Set(light.X, light.Y, light.Z, modernWaterFrac(m_riverVOrigin * tune.foamSpeed));
	c[6].Set(tune.shallow.X, tune.shallow.Y, tune.shallow.Z, tune.foamOuter);
	c[7].Set(tune.wetColor.X, tune.wetColor.Y, tune.wetColor.Z, tune.wet);
	c[8].Set(WWMath::Max(tune.deepOpacity, maxOpacity), tune.debug, 0.0f, 0.0f);
	DX8Wrapper::Set_PS_Constants(WATER_PS_DEPTH_CONSTANTS, c, WATER_PS_DEPTH_CONSTANT_COUNT);

	setModernWaterTexture(WATER_SAMPLER_SCENE_DEPTH, SceneDepthClass::Peek_Texture());
	setModernWaterStageState(WATER_SAMPLER_SCENE_DEPTH, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	setModernWaterStageState(WATER_SAMPLER_SCENE_DEPTH, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	setModernWaterStageState(WATER_SAMPLER_SCENE_DEPTH, D3DTSS_MINFILTER, D3DTEXF_POINT);
	setModernWaterStageState(WATER_SAMPLER_SCENE_DEPTH, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	setModernWaterStageState(WATER_SAMPLER_SCENE_DEPTH, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	m_modernWaterDepthBound = TRUE;

	// GeneralsX @feature dhaap 30/11/2026 ModernSSR: c39.x = 0 keeps the depth water unchanged
	{
		Vector4 ssr[WATER_PS_SSR_CONSTANT_COUNT];
		IDirect3DTexture8 *opaque = (TheGlobalData->isModernSSR() && TheW3DPostProcess) ? TheW3DPostProcess->getOpaqueSceneCopy() : nullptr;
		if (opaque != nullptr)
		{
			const Matrix4x4 &vp = SceneDepthClass::Get_View_Proj();
			static int s_ssrDebug = -1;
			if (s_ssrDebug < 0)
			{
				const char *env = getenv("GX_SSR_DEBUG");
				s_ssrDebug = (env && atoi(env) != 0) ? 1 : 0;
			}
			ssr[0].Set(1.0f, WATER_SSR_MAX_DISTANCE, WATER_SSR_THICKNESS, s_ssrDebug ? 2.0f : WATER_SSR_STRENGTH);
			ssr[1] = vp[0];
			ssr[2] = vp[1];
			ssr[3] = vp[3];
			ssr[4] = SceneDepthClass::Get_Depth_Row();
			DX8Wrapper::Set_PS_Constants(WATER_PS_SSR_CONSTANTS, ssr, WATER_PS_SSR_CONSTANT_COUNT);
			setModernWaterTexture(WATER_SAMPLER_OPAQUE_SCENE, opaque);
			setModernWaterStageState(WATER_SAMPLER_OPAQUE_SCENE, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			setModernWaterStageState(WATER_SAMPLER_OPAQUE_SCENE, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
			setModernWaterStageState(WATER_SAMPLER_OPAQUE_SCENE, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			setModernWaterStageState(WATER_SAMPLER_OPAQUE_SCENE, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			setModernWaterStageState(WATER_SAMPLER_OPAQUE_SCENE, D3DTSS_MIPFILTER, D3DTEXF_NONE);
			// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: hit-surface normals (c48.x = 0 without a G-buffer this frame)
			{
				float gp[4];
				TheW3DPostProcess->getGBufferParams(gp);
				const Vector4 gpv(gp[0], gp[1], gp[2], gp[3]);
				DX8Wrapper::Set_PS_Constants(WATER_PS_GBUFFER_PARAMS, &gpv, 1);
				setModernWaterTexture(WATER_SAMPLER_GBUFFER, TheW3DPostProcess->getGBufferTexture());
				setModernWaterStageState(WATER_SAMPLER_GBUFFER, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
				setModernWaterStageState(WATER_SAMPLER_GBUFFER, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
				setModernWaterStageState(WATER_SAMPLER_GBUFFER, D3DTSS_MINFILTER, D3DTEXF_POINT);
				setModernWaterStageState(WATER_SAMPLER_GBUFFER, D3DTSS_MAGFILTER, D3DTEXF_POINT);
				setModernWaterStageState(WATER_SAMPLER_GBUFFER, D3DTSS_MIPFILTER, D3DTEXF_NONE);
			}
			static Bool ssrLogged = FALSE;
			if (!ssrLogged)
			{
				ssrLogged = TRUE;
				fprintf(stderr, "[W3DWater] ModernSSR active (max distance %.0f, thickness %.0f)\n", WATER_SSR_MAX_DISTANCE, WATER_SSR_THICKNESS);
			}
		}
		else
		{
			ssr[0].Set(0.0f, 0.0f, 0.0f, 0.0f);
			DX8Wrapper::Set_PS_Constants(WATER_PS_SSR_CONSTANTS, ssr, 1);
			DX8Wrapper::Set_PS_Constants(WATER_PS_GBUFFER_PARAMS, &ssr[0], 1);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer off
		}
	}
	setModernWater2Constants(water2, m_riverVOrigin);	// GeneralsX @feature dhaap 09/12/2026 ModernWater2 (c71-c107)

	static Bool logged = FALSE;
	if (!logged)
	{
		logged = TRUE;
		fprintf(stderr, "[W3DWater] ModernWaterDepth active (thickness alpha %d, max opacity %.2f, transparent depth %.1f, depth %dx%d)\n",
			thickAlpha ? 1 : 0, maxOpacity, TheWaterTransparency ? TheWaterTransparency->m_transparentWaterDepth : 0.0f,
			SceneDepthClass::Get_Width(), SceneDepthClass::Get_Height());
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Binds s1 noise, s2 sky, s3 reflection (white when unavailable) and, for the sea, s0 albedo.
	* Map water keeps s0 = the W3D render state texture (the river/standing water texture). */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::bindModernWaterTextures(TextureClass *albedo, Bool seaReflection)
{
	IDirect3DBaseTexture8 *white = peekModernWaterTexture(m_whiteTexture);
	if (albedo != nullptr)
	{
		IDirect3DBaseTexture8 *albedoTexture = peekModernWaterTexture(albedo);
		bindModernWaterStage(WATER_SAMPLER_ALBEDO, albedoTexture ? albedoTexture : white, D3DTADDRESS_WRAP, TRUE);
	}

	IDirect3DBaseTexture8 *noise = peekModernWaterTexture(m_waterNoiseTexture);
	bindModernWaterStage(WATER_SAMPLER_NOISE, noise ? noise : white, D3DTADDRESS_WRAP, TRUE);

	IDirect3DBaseTexture8 *sky = peekModernWaterTexture(m_settings[m_tod].skyTexture);
	bindModernWaterStage(WATER_SAMPLER_SKY, sky ? sky : white, D3DTADDRESS_WRAP, TRUE);

	const Bool reflectionValid = m_pReflectionTexture != nullptr && m_reflectionTextureValid &&
		(seaReflection || m_waterType == WATER_TYPE_0_TRANSLUCENT);
	IDirect3DBaseTexture8 *reflection = reflectionValid ? m_pReflectionTexture->Peek_D3D_Texture() : nullptr;
	bindModernWaterStage(WATER_SAMPLER_REFLECTION, reflection ? reflection : white, D3DTADDRESS_CLAMP, FALSE);
}

//-------------------------------------------------------------------------------------------------
/** Releases the textures bound by bindModernWaterTextures and puts the address modes back to wrap. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::unbindModernWaterTextures(Bool albedo)
{
	for (unsigned stage = albedo ? WATER_SAMPLER_ALBEDO : WATER_SAMPLER_NOISE; stage <= WATER_SAMPLER_REFLECTION; ++stage)
	{
		setModernWaterTexture(stage, nullptr);
		// GeneralsX @bugfix dhaap 27/11/2026 the W3D render state may still hold a texture for this stage
		// (drawTrapezoidWater does not reset it): drop it too, or a later Set_Texture of that same texture
		// would be skipped as redundant and the stage would stay empty on the device.
		if ((int)stage < DX8Wrapper::Get_Current_Caps()->Get_Max_Textures_Per_Pass())
			DX8Wrapper::Set_Texture(stage, nullptr);
		setModernWaterStageState(stage, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		setModernWaterStageState(stage, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
	}
	// GeneralsX @feature dhaap 30/11/2026 drop the camera depth bound by setModernWaterDepth
	if (m_modernWaterDepthBound)
	{
		setModernWaterTexture(WATER_SAMPLER_SCENE_DEPTH, nullptr);
		setModernWaterTexture(WATER_SAMPLER_OPAQUE_SCENE, nullptr);	// GeneralsX @feature dhaap 30/11/2026 ModernSSR
		setModernWaterTexture(WATER_SAMPLER_GBUFFER, nullptr);	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
		m_modernWaterDepthBound = FALSE;
	}
	// GeneralsX @feature dhaap 29/11/2026 drop the sun shadow map bound by setModernWaterProgram
	if (m_modernWaterShadowBound)
	{
		SunShadowMapClass::Unbind();
		m_modernWaterShadowBound = FALSE;
	}
}

//-------------------------------------------------------------------------------------------------
/** SM3 version of the sea patch loop of drawSea (same patches, depth and blend state). Returns FALSE,
	* without touching any state, when the modern path is not available; drawSea then draws the legacy
	* bump-mapped sea. The caller restores the fixed-function state and draws the shroud pass. */
//-------------------------------------------------------------------------------------------------
Bool WaterRenderObjClass::drawSeaModern(const AABoxClass &seaBox, const Matrix4x4 &matWW3D, const Matrix4x4 &matView, const Matrix4x4 &matProj)
{
	if (m_vertexBufferD3D == nullptr || m_indexBufferD3D == nullptr || !isModernWaterReady(m_modernSeaProgram, 0))
		return FALSE;

	const DWORD vertexShader = m_modernSeaProgram->Get_VS_Handle(0);
	const DWORD pixelShader = m_modernSeaProgram->Get_PS_Handle();

	// Same depth test / blending as the fixed-function sea
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	m_pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
	m_pDev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	m_pDev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
	m_pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	m_pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
	m_pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);

	m_pDev->SetVertexShader(vertexShader);
	m_pDev->SetPixelShader(pixelShader);
	DX8Wrapper::Invalidate_Shader_Cache();	// raw device shader calls bypass the DX8Wrapper shader cache

	bindModernWaterTextures(m_whiteTexture, TRUE);

	// D3D (row vector) matrices from drawSea -> Westwood convention
	const Matrix4x4 viewWW = matView.Transpose();
	const Matrix4x4 projWW = matProj.Transpose();
	setModernWaterPSConstants(viewWW, FALSE, FALSE, TRUE, TRUE);
	setModernWaterDepth(FALSE, FALSE);	// GeneralsX @feature dhaap 30/11/2026 c30.x = 0: the sea keeps the old look

	m_pDev->SetStreamSource(0, m_vertexBufferD3D, sizeof(WaterRenderObjClass::SEA_PATCH_VERTEX));
	m_pDev->SetIndices(m_indexBufferD3D, 0);

	D3DXMATRIX patchMatrix;
	memset(&patchMatrix, 0, sizeof(D3DXMATRIX));
	patchMatrix._11 = PATCH_SCALE;
	patchMatrix._22 = 1.0f;
	patchMatrix._33 = PATCH_SCALE;
	patchMatrix._44 = 1.0f;

	Int patchX, patchY;
	for (patchY = (seaBox.Center.Y - seaBox.Extent.Y) / (PATCH_WIDTH * PATCH_SCALE); (patchY * PATCH_WIDTH * PATCH_SCALE) < (seaBox.Center.Y + seaBox.Extent.Y); patchY++)
	{
		for (patchX = (seaBox.Center.X - seaBox.Extent.X) / (PATCH_WIDTH * PATCH_SCALE); (patchX * PATCH_WIDTH * PATCH_SCALE) < (seaBox.Center.X + seaBox.Extent.X); patchX++)
		{
			patchMatrix._41 = (float)(patchX * PATCH_WIDTH * PATCH_SCALE);
			patchMatrix._43 = (float)(patchY * PATCH_WIDTH * PATCH_SCALE);

			Matrix4x4 worldD3D;
			D3DXMatrixMultiply((D3DXMATRIX*)&worldD3D, &patchMatrix, (const D3DXMATRIX*)&matWW3D);
			setModernWaterVSConstants(worldD3D.Transpose(), viewWW, projWW, MODERN_WATER_SEA_DEPTH);

			m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP, 0, m_numVertices, 0, m_numIndices);
		}
	}

	unbindModernWaterTextures(TRUE);
	m_pDev->SetPixelShader(0);
	m_pDev->SetVertexShader(DX8_FVF_XYZDUV1);
	DX8Wrapper::Invalidate_Shader_Cache();
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/** Draws the water surface using a custom D3D vertex/pixel shader and a
	* reflection texture.  Only tested to work on GeForce3. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::drawSea(RenderInfoClass & rinfo)
{
	AABoxClass	seaBox;

	if (!getClippedWaterPlane(&rinfo.Camera,&seaBox))
		return;	//the sea is not visible

	// GeneralsX @bugfix BenderAI 13/02/2026 Matrix4x4 for GLM compatibility (fighter19 pattern)
Matrix4x4 matProj, matView, matWW3D;

	//create a transform which will flip the y and z coordinates to fit our system
	memset(&matWW3D,0,sizeof(D3DMATRIX));
	// GeneralsX @bugfix BenderAI 13/02/2026 GLM Matrix4x4 uses [row][col] not ._##
	matWW3D[0][0]=1.0f;
	matWW3D[2][1]=1.0f;
	matWW3D[1][2]=1.0f;
	matWW3D[3][3]=1.0f;

	Renderer::Set_Transform(RenderTransform_World,Transform);	//position the water surface
	DX8Wrapper::Set_Texture(0,nullptr);	//we'll be setting our own textures, so reset W3D
	DX8Wrapper::Set_Texture(1,nullptr);	//we'll be setting our own textures, so reset W3D


	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

	Vector3 camTran;

	rinfo.Camera.Get_Transform().Get_Translation(&camTran);

	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, matView);
	DX8Wrapper::_Get_DX8_Transform(D3DTS_PROJECTION, matProj);

	Int patchX,patchY,startX,startY;

	D3DXMATRIX patchMatrix;
	memset(&patchMatrix,0,sizeof(D3DXMATRIX));
	patchMatrix._11=PATCH_SCALE;
	patchMatrix._22=1.0f;
	patchMatrix._33=PATCH_SCALE;
	patchMatrix._44=1.0f;

	// GeneralsX @feature dhaap 27/11/2026 ModernWater: SM3 sea surface over the same patches. The state
	// restore and the shroud pass below are shared with the fixed-function bump-mapped sea.
	if (!drawSeaModern(seaBox, matWW3D, matView, matProj))
	{
		//default setup from Kenny's demo
		m_pDev->SetTextureStageState( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
		m_pDev->SetTextureStageState( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
		m_pDev->SetTextureStageState( 0, D3DTSS_COLOROP,   D3DTOP_MODULATE);
		m_pDev->SetTextureStageState( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
		m_pDev->SetTextureStageState( 0, D3DTSS_TEXCOORDINDEX, 0 );

		m_pDev->SetTextureStageState( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
		m_pDev->SetTextureStageState( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
		m_pDev->SetTextureStageState( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE);
		m_pDev->SetTextureStageState( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
		m_pDev->SetTextureStageState( 1, D3DTSS_TEXCOORDINDEX, 1 );

		m_pDev->SetTextureStageState( 2, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
		m_pDev->SetTextureStageState( 2, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|2);

		m_pDev->SetTextureStageState( 3, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
		m_pDev->SetTextureStageState( 3, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|3);

	//	m_pDev->SetTextureStageState( 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	//	m_pDev->SetTextureStageState( 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	//	m_pDev->SetTextureStageState( 0, D3DTSS_MIPFILTER, D3DTEXF_POINT );

	//	m_pDev->SetTextureStageState( 1, D3DTSS_MINFILTER, D3DTEXF_POINT );
	//	m_pDev->SetTextureStageState( 1, D3DTSS_MAGFILTER, D3DTEXF_POINT );
	//	m_pDev->SetTextureStageState( 1, D3DTSS_MIPFILTER, D3DTEXF_NONE );
		//end of default setup

		m_pDev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		m_pDev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
		m_pDev->SetRenderState( D3DRS_WRAP0, D3DWRAP_U | D3DWRAP_V);

		m_pDev->SetTextureStageState(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		m_pDev->SetTextureStageState(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

		m_pDev->SetTexture( 0, m_pBumpTexture[(Int)m_fBumpFrame]);
	#ifdef MIPMAP_BUMP_TEXTURE
		m_pDev->SetTextureStageState( 0, D3DTSS_MIPFILTER, D3DTEXF_POINT );
		m_pDev->SetTextureStageState( 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
		m_pDev->SetTextureStageState( 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	#endif
		m_pDev->SetTextureStageState( 1, D3DTSS_BUMPENVMAT00, F2DW(m_fBumpScale) );
		m_pDev->SetTextureStageState( 1, D3DTSS_BUMPENVMAT01, F2DW(0.0f) );
		m_pDev->SetTextureStageState( 1, D3DTSS_BUMPENVMAT10, F2DW(0.0f) );
		m_pDev->SetTextureStageState( 1, D3DTSS_BUMPENVMAT11, F2DW(m_fBumpScale) );
		m_pDev->SetTextureStageState( 1, D3DTSS_BUMPENVLSCALE, F2DW(1.0f) );
		m_pDev->SetTextureStageState( 1, D3DTSS_BUMPENVLOFFSET, F2DW(0.0f) );

		m_pDev->SetTextureStageState( 2, D3DTSS_COLOROP,   D3DTOP_DISABLE );
		m_pDev->SetTextureStageState( 2, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

		// GeneralsX @bugfix Mr. Meeseeks 13/10/2026 Explicitly enforce LESSEQUAL depth test and disable depth write for sea plane
		m_pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
		m_pDev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		m_pDev->SetRenderState(D3DRS_ZWRITEENABLE , FALSE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);

		D3DXMATRIX mat;
		memset(&mat,0,sizeof(D3DXMATRIX));

		mat._11 = 0.5f; mat._12 = -0.5f; mat._13 = 0.5f;   mat._14=0.5f;
		mat._21 = 0.5f; mat._22 = 0.5f; mat._23 = 0.0f;   mat._24=0.0f;
		mat._31 = 0.0f; mat._32 = 0.0f; mat._33 = 0.0f;   mat._34=1.0f;
		mat._41 = 0.0f; mat._42 = 0.0f; mat._43 = 0.0f;   mat._44=1.0f;

		m_pDev->SetVertexShaderConstant(CV_TEXPROJ_0, &mat, 4);

		// Setup constants
		m_pDev->SetVertexShaderConstant(CV_ZERO,   D3DXVECTOR4(0.0f, 0.0f, 0.0f, 0.0f), 1);
		m_pDev->SetVertexShaderConstant(CV_ONE,    D3DXVECTOR4(1.0f, 1.0f, 1.0f, 1.0f), 1);

		m_pDev->SetVertexShader(m_dwWaveVertexShader);
		m_pDev->SetPixelShader(m_dwWavePixelShader);

	//	Make reflection brighter to compensate for darker coloring on sea floor
	//	m_pDev->SetRenderState( D3DRS_SRCBLEND, D3DBLEND_ONE );
	//	m_pDev->SetRenderState( D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR );

		m_pDev->SetRenderState( D3DRS_SRCBLEND, D3DBLEND_SRCALPHA );
		m_pDev->SetRenderState( D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA );

		m_pDev->SetRenderState(D3DRS_ALPHABLENDENABLE , TRUE);
		m_pDev->SetTexture( 1, m_pReflectionTexture->Peek_D3D_Texture());

	//	m_pDev->SetRenderState(D3DRS_FILLMODE,D3DFILL_WIREFRAME);//LORENZEN

		m_pDev->SetStreamSource(0,m_vertexBufferD3D,sizeof(WaterRenderObjClass::SEA_PATCH_VERTEX));
		m_pDev->SetIndices(m_indexBufferD3D,0);

		for (startY=patchY=(seaBox.Center.Y-seaBox.Extent.Y)/(PATCH_WIDTH*PATCH_SCALE); (patchY*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.Y+seaBox.Extent.Y); patchY++)
		{
			for (startX=patchX=(seaBox.Center.X-seaBox.Extent.X)/(PATCH_WIDTH*PATCH_SCALE); (patchX*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.X+seaBox.Extent.X); patchX++)
			{
				// GeneralsX @bugfix BenderAI 13/02/2026 Matrix4x4 for GLM compatibility (fighter19 pattern)
				Matrix4x4 matWorldViewProj, matTemp, matTempWorld;
				patchMatrix._41=(float)(patchX*PATCH_WIDTH*PATCH_SCALE );
				patchMatrix._43=(float)(patchY*PATCH_WIDTH*PATCH_SCALE );
				//convert the default D3D coordinate system into ours
				D3DXMatrixMultiply((D3DXMATRIX*)&matTempWorld, &patchMatrix, (D3DXMATRIX*)&matWW3D);

				D3DXMatrixMultiply((D3DXMATRIX*)&matTemp, (D3DXMATRIX*)&matTempWorld, (D3DXMATRIX*)&matView);
				D3DXMatrixMultiply((D3DXMATRIX*)&matWorldViewProj, (D3DXMATRIX*)&matTemp, (D3DXMATRIX*)&matProj);
				//matrices must be transposed before loading into vertex shader registers
				D3DXMatrixTranspose((D3DXMATRIX*)&matWorldViewProj, (D3DXMATRIX*)&matWorldViewProj);
				m_pDev->SetVertexShaderConstant(CV_WORLDVIEWPROJ_0, &matWorldViewProj, 4);	//pass transform matrix into shader

				m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,0,m_numVertices,0,m_numIndices);
			}
		}
	}
//	m_pDev->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
	m_pDev->SetRenderState(D3DRS_ALPHABLENDENABLE , FALSE);
	m_pDev->SetTexture( 0, nullptr);	//release reference to bump texture
	m_pDev->SetTexture( 1, nullptr);	//release reference to reflection texture
	m_pDev->SetTexture( 2, nullptr);	//release reference to reflection texture

	m_pDev->SetTextureStageState( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	m_pDev->SetTextureStageState( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);
	m_pDev->SetTextureStageState( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	m_pDev->SetTextureStageState( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);
	m_pDev->SetRenderState(D3DRS_ZWRITEENABLE , TRUE);

	m_pDev->SetTextureStageState(1, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	m_pDev->SetTextureStageState(1, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

	m_pDev->SetRenderState( D3DRS_WRAP0, 0);	//turn off texture wrapping

	m_pDev->SetTextureStageState( 0, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	m_pDev->SetTextureStageState( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	m_pDev->SetTextureStageState( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	m_pDev->SetTextureStageState( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	m_pDev->SetTextureStageState( 2, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	m_pDev->SetTextureStageState( 2, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

	//Restore old transforms
	DX8Wrapper::_Set_DX8_Transform(D3DTS_VIEW, matView);
	DX8Wrapper::_Set_DX8_Transform(D3DTS_PROJECTION, matProj);

	m_pDev->SetPixelShader(0);	//turn off pixel shader
	m_pDev->SetVertexShader(DX8_FVF_XYZDUV1);	//turn off custom vertex shader

	DX8Wrapper::Invalidate_Cached_Render_States();

	if (TheTerrainRenderObject->getShroud())
	{
		//do second pass to apply the shroud on water plane
		W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
		W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 0);
		m_pDev->SetStreamSource(0,m_vertexBufferD3D,sizeof(WaterRenderObjClass::SEA_PATCH_VERTEX));
		m_pDev->SetIndices(m_indexBufferD3D,0);
		for (startY=patchY=(seaBox.Center.Y-seaBox.Extent.Y)/(PATCH_WIDTH*PATCH_SCALE); (patchY*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.Y+seaBox.Extent.Y); patchY++)
		{
			for (startX=patchX=(seaBox.Center.X-seaBox.Extent.X)/(PATCH_WIDTH*PATCH_SCALE); (patchX*PATCH_WIDTH*PATCH_SCALE)<(seaBox.Center.X+seaBox.Extent.X); patchX++)
			{
				// GeneralsX @bugfix BenderAI 13/02/2026 Matrix4x4 for GLM compatibility (fighter19 pattern)
				Matrix4x4 matTemp;
				patchMatrix._41=(float)(patchX*PATCH_WIDTH*PATCH_SCALE);
				patchMatrix._43=(float)(patchY*PATCH_WIDTH*PATCH_SCALE);

				D3DXMatrixMultiply((D3DXMATRIX*)&matTemp, &patchMatrix, (D3DXMATRIX*)&matWW3D);

				DX8Wrapper::_Set_DX8_Transform(D3DTS_WORLD, matTemp);

				m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,0,m_numVertices,0,m_numIndices);
			}
		}
		W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
	}

	// GeneralsX @bugfix Mr. Meeseeks 13/10/2026 Restore depth write and LESSEQUAL compare function after sea plane draw
	m_pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
	m_pDev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	m_pDev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);
	DX8Wrapper::Invalidate_Cached_Render_States();
	ShaderClass::Invalidate();

}


#define FEATHER_LAYER_COUNT (5.0f)
#define FEATHER_THICKNESS   (4.0f)

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the water surface.*/
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderWater()
{
	for (PolygonTrigger *pTrig=PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext()) {
		if (pTrig->isWaterArea()) {
			if (pTrig->getNumPoints()>2) {
				if (pTrig->isRiver()) {
					drawRiverWater(pTrig);
					continue;
				}
				Int k;
				for (k=1; k<pTrig->getNumPoints()-1; k=k+2) {
					ICoord3D pt3 = *pTrig->getPoint(0);
					ICoord3D pt2 = *pTrig->getPoint(k);
					ICoord3D pt1 = *pTrig->getPoint(k+1);
					ICoord3D pt0 = *pTrig->getPoint(k+1);
					if (k+2<pTrig->getNumPoints()) {
						pt0 = *pTrig->getPoint(k+2);
					}
					Vector3 points[4];
					points[0].Set(pt0.x, pt0.y, pt0.z);
					points[1].Set(pt1.x, pt1.y, pt1.z);
					points[2].Set(pt2.x, pt2.y, pt2.z);
					points[3].Set(pt3.x, pt3.y, pt3.z);

					if ( TheGlobalData->m_featherWater )
					{
						for (int r = 0; r < TheGlobalData->m_featherWater; ++r)
						{
							drawTrapezoidWater(points);
							points[0].Z += (FEATHER_THICKNESS/TheGlobalData->m_featherWater);
						}
					}

					else
						drawTrapezoidWater(points);


				}
			}
		}
	}

}

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the sky plane.  Will apply current time-of-day settings including
	* some simple UV scrolling animation. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderSky()
{
	Int timeNow,timeDiff;
	Real fu,fv;

	Setting *setting=&m_settings[m_tod];

	timeNow=timeGetTime();

	timeDiff=timeNow-m_LastUpdateTime;
	m_LastUpdateTime=timeNow;
	if (GXDevShaders::Is_Frozen()) timeDiff = 0;	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze: sky scroll holds

	m_uOffset += timeDiff * setting->uScrollPerMs * setting->skyTexelsPerUnit;
	m_vOffset += timeDiff * setting->vScrollPerMs * setting->skyTexelsPerUnit;

	//clamp uv coordinate into 0,1 range
	m_uOffset = m_uOffset - (Real)((Int) m_uOffset);
	m_vOffset = m_vOffset - (Real)((Int) m_vOffset);

	fu= m_uOffset + (SKYPLANE_SIZE * 2) * setting->skyTexelsPerUnit;
	fv= m_vOffset + (SKYPLANE_SIZE * 2) * setting->skyTexelsPerUnit;


	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);

	ShaderClass m_shader2=ShaderClass::_PresetOpaqueShader;
	m_shader2.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	m_shader2.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);	//no need to check against z-buffer, sky always rendered first.
	m_shader2.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);	//sky is always behind everything so no need to update z-buffer

	DX8Wrapper::Set_Shader(m_shader2);

	DX8Wrapper::Set_Texture(0,setting->skyTexture);

	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,4);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			verts[0].x=-SKYPLANE_SIZE;
			verts[0].y=SKYPLANE_SIZE;
			verts[0].z=SKYPLANE_HEIGHT;
			verts[0].u1=m_uOffset;
			verts[0].v1=fv;
			verts[0].diffuse=setting->vertex01Diffuse;

			verts[1].x=SKYPLANE_SIZE;
			verts[1].y=SKYPLANE_SIZE;
			verts[1].z=SKYPLANE_HEIGHT;
			verts[1].u1=fu;
			verts[1].v1=fv;
			verts[1].diffuse=setting->vertex11Diffuse;

			verts[2].x=SKYPLANE_SIZE;
			verts[2].y=-SKYPLANE_SIZE;
			verts[2].z=SKYPLANE_HEIGHT;
			verts[2].u1=fu;
			verts[2].v1=m_vOffset;
			verts[2].diffuse=setting->vertex10Diffuse;

			verts[3].x=-SKYPLANE_SIZE;
			verts[3].y=-SKYPLANE_SIZE;
			verts[3].z=SKYPLANE_HEIGHT;
			verts[3].u1=m_uOffset;
			verts[3].v1=m_vOffset;
			verts[3].diffuse=setting->vertex00Diffuse;
		}
	}

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	Matrix3D tm(1);
	tm.Set_Translation(Vector3(0,0,0));
	Renderer::Set_Transform(RenderTransform_World,tm);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
}

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the sky body.  Used for moon and sun.  We rotate the image
	* so that it always faces the camera.  This removes perspective and helps hide that
	* it's a flat image. */
//-------------------------------------------------------------------------------------------------
///	@todo: Add code to render properly sorted sun sky body.
void WaterRenderObjClass::renderSkyBody(Matrix3D *mat)
{
	Vector3 cPos;

	Vector3 pView,pRight,pUp,pPos(SKYBODY_X,SKYBODY_Y,SKYBODY_HEIGHT);

	mat->Get_Translation(&cPos);

	pView=cPos-pPos;	//billboard to camera
	pView.Normalize();	//particle view direction

	Vector3 WorldUp(0,0,-1);	///@todo: hacked so only works for reflections across xy plane

#ifdef ALLOW_TEMPORARIES
	Vector3 rotAxis=Vector3::Cross_Product(WorldUp,pView);	//get axis of rotation.
	rotAxis.Normalize();
#else
	Vector3 rotAxis;
	Vector3::Normalized_Cross_Product(WorldUp, pView, &rotAxis);
#endif

	Real angle=Vector3::Dot_Product(WorldUp,pView);

	angle = acos(angle);


	Matrix3D tm(1);
	tm.Set(rotAxis,angle);
	tm.Adjust_Translation(Vector3(SKYBODY_X,SKYBODY_Y,SKYBODY_HEIGHT));


	Renderer::Set_Transform(RenderTransform_World,tm);


	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);

	ShaderClass m_shader2=ShaderClass::_PresetAlphaShader;
	m_shader2.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	m_shader2.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);	//no need to check against z-buffer, sky always rendered first.
	m_shader2.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);	//sky is always behind everything so no need to update z-buffer

	DX8Wrapper::Set_Shader(m_shader2);


//	DX8Wrapper::Set_Shader(ShaderClass::/*_PresetAdditiveShader*//*_PresetOpaqueShader*/_PresetAlphaShader);
//	DX8Wrapper::Set_Texture(0,setting->skyBodyTexture);

	DX8Wrapper::Set_Texture(0,m_alphaClippingTexture);

	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,4);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			verts[0].x=-SKYBODY_SIZE;
			verts[0].y=SKYBODY_SIZE;
			verts[0].z=0;
			verts[0].u2=0;
			verts[0].v2=1;
			verts[0].diffuse=0xffffffff;

			verts[1].x=SKYBODY_SIZE;
			verts[1].y=SKYBODY_SIZE;
			verts[1].z=0;
			verts[1].u2=1;
			verts[1].v2=1;
			verts[1].diffuse=0xffffffff;

			verts[2].x=SKYBODY_SIZE;
			verts[2].y=-SKYBODY_SIZE;
			verts[2].z=0;
			verts[2].u2=1;
			verts[2].v2=0;
			verts[2].diffuse=0xffffffff;

			verts[3].x=-SKYBODY_SIZE;
			verts[3].y=-SKYBODY_SIZE;
			verts[3].z=0;
			verts[3].u2=0;
			verts[3].v2=0;
			verts[3].diffuse=0xffffffff;
		}
	}

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
}

//Defines for procedural water animation.
#define WATER_FREQ	(2.0*3.2831/4.0)	//2pi (full cycle) cover 4 units
#define WATER_AMP	(1.0f)
#define	WATER_OFFSET (0.1f)

//-------------------------------------------------------------------------------------------------
/** Renders (draws) the water surface mesh geometry.
	*	This is a work-in-progress!  Do not use this code! */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::renderWaterMesh()
{

	if (!m_doWaterGrid)
		return;	//the water grid is disabled.

	//According to Nvidia there's a D3D bug that happens if you don't start with a
	//new dynamic VB each frame - so we force a DISCARD by overflowing the counter.
	m_vertexBufferD3DOffset = 0xffff;

	Setting *setting=&m_settings[m_tod];

	WaterMeshData *pData;
	Int	mx=m_gridCellsX+1;
	Int my=m_gridCellsY+1;
	Int i,j;

	Real cellSizeX=m_gridCellSize;
	Real cellSizeY=m_gridCellSize;
//	Real	uScale2=5.0f*setting->waterRepeatCount/(128.0f)*cellSizeX/10.0f;
//	Real	vScale2=5.0f*setting->waterRepeatCount/(128.0f)*cellSizeY/10.0f;

	//Old waterRepeatCount settings in INI were based on 128x128 water grid of cellsize=10
	//Scale values to correct size.
	Real	uScale=setting->waterRepeatCount/(128.0f)*cellSizeX/10.0f*0.2f;
	Real	vScale=setting->waterRepeatCount/(128.0f)*cellSizeY/10.0f*0.2f;

	Vector3	nx(cellSizeX*2.0f,0,0);
	Vector3 ny(0,cellSizeY*2.0f,0);
	Vector3 C;

#ifdef DO_WATER_SIMULATION		//Debug code used to create a dummy water animation
	//
	// Mark: If you re-enable this water simulation, you might want to consider moving
	// this code to the update() method of the water render object (Colin)
	//

	static Real PhasePerFrameX=0.1f;
	static Real PhasePerFrameY=0.1f;

	//update the mesh heights for this frame (update buffer is 2 samples wider/taller due to border)
	for (j=0,pData=m_meshData; j<(my+2); j++)
	{
		for (i=0; i<(mx+2); i++)
		{
			//*pData = WATER_AMP * sin(WATER_FREQ*(0.7f*i + 0.7f*j) - PhasePerFrame);

			pData->height=WATER_OFFSET+WATER_AMP*(sin((float)i*WATER_FREQ*0.4+PhasePerFrameX*0.5)+sin((float)i*WATER_FREQ*0.6+PhasePerFrameX*0.2)+sin((float)j*WATER_FREQ+PhasePerFrameX)+sin((float)j*WATER_FREQ*0.7+PhasePerFrameX*0.3));
//			*pData=WATER_OFFSET+WATER_AMP*(sin((float)i*WATER_FREQ*0.4+PhasePerFrameX*0.5)+sin((float)i*WATER_FREQ*0.6+PhasePerFrameX*0.2)+sin((float)j*WATER_FREQ+PhasePerFrameX)+sin((float)j*WATER_FREQ*0.7+PhasePerFrameX*0.3));
			pData++;
		}
	}

	PhasePerFrameX -= 0.08f;
	PhasePerFrameY -= 0.1f;
#endif

	MaterMeshVertexFormat *vb;
	if (m_vertexBufferD3DOffset < m_numVertices)
	{
		//we have room in current VB, append new verts
		if(m_vertexBufferD3D->Lock(m_vertexBufferD3DOffset*sizeof(MaterMeshVertexFormat),mx*my*sizeof(MaterMeshVertexFormat),(unsigned char**)&vb,D3DLOCK_NOOVERWRITE) != D3D_OK)
			return;
	}
	else
	{
		//ran out of room in last VB, request a substitute VB.
		if(m_vertexBufferD3D->Lock(0,mx*my*sizeof(MaterMeshVertexFormat),(unsigned char**)&vb,D3DLOCK_DISCARD) != D3D_OK)
			return;
		m_vertexBufferD3DOffset=0;	//reset start of page to first vertex
	}
	Int diffuse;
	diffuse = setting->waterDiffuse&0x00ffffff;
	Int alpha = (setting->waterDiffuse & 0xff000000)>>24;
	// Reduce alpha for wave mesh
	alpha -= 0x20;
	diffuse |= alpha<<24;

	//I pulled some of these constants out of the loops for speed:
	Real uvCosScale=0.02*cos(3*m_riverVOrigin);
	Real sinOffset=25*m_riverVOrigin;
	Real originScale=m_riverVOrigin/vScale;
	Real bumpSizeDiv=cellSizeY/BUMP_SIZE;
	Real bumpSizeDiv2=0.3f*cellSizeY/BUMP_SIZE;

	//Data has a 1 vertex padding all around it so we don't need to special-case edges.  Improves performance
	for (j=0,pData=m_meshData+mx+2+1; j<my; j++,pData+=2)	//skip 2 horizontal border samples after each row
	{
		Real y=(float)j*cellSizeY;
		Real v1Offset=m_riverVOrigin+(float)j*vScale + uvCosScale*WWMath::Fast_Sin(sinOffset+y*PI/(8*MAP_XY_FACTOR));
		Real v2Offset=((float)j+originScale)*bumpSizeDiv + (float)j*bumpSizeDiv2;

		for (i=0; i<mx; i++)
		{
			//compute normal by looking at 4 vertex neightbors
#ifdef USE_MESH_NORMALS
			nx.Z=(pData+1)->height - (pData-1)->height;
			ny.Z=(pData+mx+2)->height - (pData-mx-2)->height;
//			nx.Z=*(pData+1)-*(pData-1);
//			ny.Z=*(pData+mx+2)-*(pData-mx-2);
			Vector3::Cross_Product(nx,ny,&C);
			C.Normalize();
			vb->nx = C.X;
			vb->ny = C.X;
			vb->nz = C.X;
#endif
			Real x = (float)i*cellSizeX;
			vb->x=	x;
			vb->y=	y;
			vb->z=  pData->height;//WATER_OFFSET+WATER_AMP*(sin((float)i*WATER_FREQ+PhasePerFrame)+cos((float)j*WATER_FREQ+PhasePerFrame));

			vb->diffuse = diffuse;
#ifdef SCROLL_UV
//			vb->diffuse=0x80ffffff;
			vb->u1=(float)i*uScale;
			vb->v1=v1Offset;

			//old slow version
			//vb->v1=m_riverVOrigin+(float)j*vScale + 0.02*cos(3*m_riverVOrigin)*sin(25*m_riverVOrigin+y*PI/(8*MAP_XY_FACTOR));

//			vb->u2=m_initialGridU2+(float)i*uScale2;
//			vb->v2=m_initialGridV2+(float)j*vScale2;
#else
			vb->u1=(float)i*uScale;
			vb->v1=(float)j*vScale;
#endif
			vb->u2=(float)(i)*cellSizeX/BUMP_SIZE;
			vb->v2=v2Offset;
			//old slow code
			//vb->v2=(float)(j+m_riverVOrigin/vScale )*cellSizeY/BUMP_SIZE+ 0.3f*(float)j*cellSizeY/BUMP_SIZE;
			vb++;
			pData++;
		}
	}

	m_vertexBufferD3D->Unlock();

	Renderer::Set_Transform(RenderTransform_World,Transform);	//position the water surface
	DX8Wrapper::Set_Material(m_meshVertexMaterialClass);

	ShaderClass::CullModeType oldCullMode=m_shaderClass.Get_Cull_Mode();

	ShaderClass::DepthMaskType oldDepthMask=m_shaderClass.Get_Depth_Mask();
	m_shaderClass.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);	//disable writing to z-buffer to prevent particle clipping.

	m_shaderClass.Set_Cull_Mode(ShaderClass::CULL_MODE_ENABLE);	//water should be visible from both sides

	DX8Wrapper::Set_Shader(m_shaderClass);
#if 1
	setupFlatWaterShader();
#else
	//DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueShader);
	DX8Wrapper::Set_Texture(0,setting->waterTexture);
	DX8Wrapper::Set_Texture(1,setting->waterTexture);

	Renderer::Set_Light(0,*m_meshLight);
	Renderer::Clear_Light(1);
	Renderer::Clear_Light(2);
	Renderer::Clear_Light(3);
/*
	DX8Wrapper::Set_DX8_Render_State(D3DRS_AMBIENT,0);	//turn off scene ambient
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SPECULARENABLE,TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LOCALVIEWER,TRUE);
*/

	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices
#endif


//	m_pDev->SetRenderState(D3DRS_ZFUNC,D3DCMP_ALWAYS);	//used to display grid under map.

	m_pDev->SetIndices(m_indexBufferD3D,m_vertexBufferD3DOffset);
	m_pDev->SetStreamSource(0,m_vertexBufferD3D,sizeof(MaterMeshVertexFormat));
	m_pDev->SetVertexShader(WATER_MESH_FVF);


	if (TheTerrainRenderObject->getShroud() && !m_trapezoidWaterPixelShader)
	{
		//we have a shroud to apply and can't do it inside the pixel shader.
		//so do it in stage1
		W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
		W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 1);

		//modulate with shroud texture
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );	//stage 1 texture
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );	//previous stage texture
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );

		//Shroud shader uses z-compare of EQUAL which wouldn't work on water because it doesn't
		//write to the zbuffer.  Change to LESSEQUAL.
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,0,mx*my,0,m_numIndices-2);
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ZFUNC, D3DCMP_EQUAL);
		W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
	}
	else
		m_pDev->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP,0,mx*my,0,m_numIndices-2);

	Debug_Statistics::Record_DX8_Polys_And_Vertices(m_numIndices-2,mx*my,ShaderClass::_PresetOpaqueShader);

//	m_pDev->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);

	if (m_trapezoidWaterPixelShader) DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);
	// GeneralsX @feature dhaap 27/11/2026 raw PS calls bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();

	m_vertexBufferD3DOffset += mx*my;	//advance past vertices already in buffer

	DX8Wrapper::Set_Texture(0,nullptr);
	DX8Wrapper::Set_Texture(1,nullptr);
	ShaderClass::Invalidate();
	m_shaderClass.Set_Cull_Mode(oldCullMode);	//water should be visible from both sides

	// restore shader to old mask
	m_shaderClass.Set_Depth_Mask(oldDepthMask);

	//W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);

}

inline void WaterRenderObjClass::setGridVertexHeight(Int x, Int y, Real value)
{
	DEBUG_ASSERTCRASH( x < (m_gridCellsX+1) && y < (m_gridCellsY+1), ("Invalid Water Mesh Coordinates") );

	if (m_meshData)
	{
		m_meshData[(y+1)*(m_gridCellsX+1+2)+x+1].height = value;
	}
}

void WaterRenderObjClass::setGridHeightClamps(Real minz, Real maxz)
{
	m_minGridHeight = minz;
	m_maxGridHeight = maxz;
}

void WaterRenderObjClass::addVelocity( Real worldX, Real worldY,
																			 Real zVelocity, Real preferredHeight )
{

	if( m_doWaterGrid)
	{
		Real gx,gy;
		Real minX,maxX,minY,maxY;
		Int x,y;
		WaterMeshData *meshPoint;
		m_disableRiver = true;

		//check if center falls within grid bounds
		if (worldToGridSpace(worldX, worldY, gx, gy))
		{

			//find extents of influence
			minX = floorf(gx - m_gridChangeMaxRange);
			if (minX < 0 )
				minX = 0;	//clamp extent to fall within box
			maxX = ceilf(gx + m_gridChangeMaxRange);
			if (maxX > m_gridCellsX)
				maxX = m_gridCellsX;	//clamp extent to fall within box

			minY = floorf(gy - m_gridChangeMaxRange);
			if (minY < 0 )
				minY = 0;	//clamp extent to fall within box
			maxY = ceilf(gy + m_gridChangeMaxRange);
			if (maxY > m_gridCellsY)
				maxY = m_gridCellsY;	//clamp extent to fall within box

			for (y=minY; y<=maxY; y++)
			{
				for (x=minX; x<=maxX; x++)
				{

					// get the mesh point that we're concerned with
					meshPoint = &m_meshData[ (y + 1) * (m_gridCellsX + 1 + 2) + x + 1 ];

					// we now have a new preferred height
					meshPoint->preferredHeight = preferredHeight;

					//
					// set the velocity of this point based on the distance from the center of the
					// "core" point for this call
					//
					meshPoint->velocity = meshPoint->velocity + zVelocity;

					// this point is now "in motion"
					BitSet( meshPoint->status, WaterRenderObjClass::IN_MOTION );

				}
			}

			//
			// the mesh data is now dirty, we need to pass through the velocity field
			// during an update phase to update the positions
			//
			m_meshInMotion = TRUE;

		}

	}

}

void WaterRenderObjClass::changeGridHeight(Real wx, Real wy, Real delta)
{
	Real gx,gy;
	Real *oldData;
	Real newData;
	Real distance;
	Real minX,maxX,minY,maxY;
	Int x,y;

	//check if center falls within grid bounds
	if (worldToGridSpace(wx, wy, gx, gy))
	{
		//find extents of influence
		minX = floorf(gx - m_gridChangeMaxRange);
		if (minX < 0 )
			minX = 0;	//clamp extent to fall within box
		maxX = ceilf(gx + m_gridChangeMaxRange);
		if (maxX > m_gridCellsX)
			maxX = m_gridCellsX;	//clamp extent to fall within box

		minY = floorf(gy - m_gridChangeMaxRange);
		if (minY < 0 )
			minY = 0;	//clamp extent to fall within box
		maxY = ceilf(gy + m_gridChangeMaxRange);
		if (maxY > m_gridCellsY)
			maxY = m_gridCellsY;	//clamp extent to fall within box

		for (y=minY; y<=maxY; y++)
		{
			for (x=minX; x<=maxX; x++)
			{	oldData = &m_meshData[(y+1)*(m_gridCellsX+1+2)+x+1].height;
				distance = (gx - (Real)x)*(gx - (Real)x) + (gy - (Real)y)*(gy - (Real)y);
				distance = sqrt(distance);
				newData = *oldData + 1.0f/(m_gridChangeAtt0+m_gridChangeAtt1*distance+distance*distance*m_gridChangeAtt2)*delta;
				//Clamp to min/max values
				if (newData < m_minGridHeight)
					newData = m_minGridHeight;
				if (newData > m_maxGridHeight)
					newData = m_maxGridHeight;
				*oldData = newData;
			}
		}
	}
}

void WaterRenderObjClass::setGridChangeAttenuationFactors(Real a, Real b, Real c, Real range)
{
	m_gridChangeAtt0 = a;
	m_gridChangeAtt1 = b;
	m_gridChangeAtt2 = c;
	m_gridChangeMaxRange = range/m_gridCellSize;	//convert range to grid space
}

void WaterRenderObjClass::setGridTransform(Real angle, Real x, Real y, Real z)
{
	m_gridDirectionX = Vector2(1.0f,0.0f);

	m_gridOrigin.X = x;
	m_gridOrigin.Y = y;

	Matrix3D xform(1);
	xform.Rotate_Z(angle);

	m_gridDirectionX.X = xform.Get_X_Vector().X;
	m_gridDirectionX.Y = xform.Get_X_Vector().Y;

	m_gridDirectionY.X = xform.Get_Y_Vector().X;
	m_gridDirectionY.Y = xform.Get_Y_Vector().Y;

	xform.Set_Translation(Vector3(x,y,z));
	Set_Transform(xform);
}

void WaterRenderObjClass::setGridTransform(const Matrix3D *transform )
{

	if( transform )
		Set_Transform( *transform );

}

void WaterRenderObjClass::getGridTransform(Matrix3D *transform )
{

	if( transform )
		*transform = Get_Transform();

}

void WaterRenderObjClass::setGridResolution(Real gridCellsX, Real gridCellsY, Real cellSize)
{
	m_gridCellSize=cellSize;

	if (m_gridCellsX != gridCellsX || m_gridCellsY != gridCellsY)
	{
		//resolution has changed
		m_gridCellsX=gridCellsX;
		m_gridCellsY=gridCellsY;

		if (m_meshData)
		{

			delete [] m_meshData;//free previously allocated grid and allocate new size
			m_meshData = nullptr;	 // must set to null so that we properly re-allocate
			m_meshDataSize = 0;

			Bool enable = m_doWaterGrid;
			enableWaterGrid(true);	// allocates buffers.
			m_doWaterGrid = enable;

		}
	}
}

void WaterRenderObjClass::getGridResolution( Real *gridCellsX, Real *gridCellsY, Real *cellSize )
{

	if( gridCellsX )
		*gridCellsX = m_gridCellsX;
	if( gridCellsY )
		*gridCellsY = m_gridCellsY;
	if( cellSize )
		*cellSize = m_gridCellSize;

}

static Real wobble(Real baseV, Real offset, Bool wobble)
{
	if (!wobble) return 0;
	offset = sin(2*PI*baseV - 3*offset);
	return offset/22;
}

/**Utility function used to query water heights in a manner that works in both RTS and WB.*/
Real WaterRenderObjClass::getWaterHeight(Real x, Real y)
{
	const WaterHandle *waterHandle = nullptr;
	Real waterZ = 0.0f;
	ICoord3D iLoc;

	iLoc.x = REAL_TO_INT_FLOOR( x + 0.5f );
	iLoc.y = REAL_TO_INT_FLOOR( y + 0.5f );
	iLoc.z = 0;

	for( PolygonTrigger *pTrig = PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext() )
	{

		if( !pTrig->isWaterArea() )
			continue;

		// See if point is in a water area
		if( pTrig->pointInTrigger( iLoc ) )
		{

			if( pTrig->getPoint( 0 )->z >= waterZ )
			{

				waterZ = pTrig->getPoint( 0 )->z;
				waterHandle = pTrig->getWaterHandle();

			}

		}

	}

	if (waterHandle)
		return waterHandle->m_polygon->getPoint( 0 )->z;
	return INVALID_WATER_HEIGHT;	//point not underwater
}

//-------------------------------------------------------------------------------------------------
//Draw a many sided river polygon.
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::drawRiverWater(PolygonTrigger *pTrig)
{
	DX8Wrapper::Invalidate_Cached_Render_States();	///@todo: Figure out why rivers don't draw without reset of all states.

	Int rectangleCount = pTrig->getNumPoints()/2;
	rectangleCount--;

	Real bumpFactor = 5;
	static Bool doWobble = true;

	if (m_disableRiver) return;

	//allocate 2 triangles per side with 3 indices per triangle
	const Int indexCount = (rectangleCount+1)*2*3;
	// TheSuperHackers @bugfix arcticdolphin 12/10/2026 Skip rivers that do not fit the 16 bit dynamic buffers.
	DEBUG_ASSERTCRASH(indexCount <= DynamicIBAccessClass::MAX_INDEX_COUNT, ("River has too many points to draw"));
	if (indexCount > DynamicIBAccessClass::MAX_INDEX_COUNT)
		return;

	m_drawingRiver = true;

	DynamicIBAccessClass ib_access(BUFFER_TYPE_DYNAMIC_DX8,indexCount);
	{
		DynamicIBAccessClass::WriteLockClass lockib(&ib_access);
 		UnsignedShort *curIb = lockib.Get_Index_Array();
		for (Int i=0; i<rectangleCount; i++)
		{
			//triangle 1
			curIb[0] = i*2;
			curIb[1] = i*2+1;
			curIb[2] = i*2+3;

			//triangle 2
			curIb[3] = i*2;
			curIb[4] = i*2+3;
			curIb[5] = i*2+2;

			curIb += 6;	//skip the 6 indices we just added.
		}
	}


	Real shadeR=TheWaterTransparency->m_standingWaterColor.red;
	Real shadeG=TheWaterTransparency->m_standingWaterColor.green;
	Real shadeB=TheWaterTransparency->m_standingWaterColor.blue;

	//If the water color is not overridden, use legacy lighting code.
	if ( shadeR==1.0f && shadeG==1.0f && shadeB==1.0f)
	{
		shadeR = TheGlobalData->m_terrainAmbient[0].red;
		shadeG = TheGlobalData->m_terrainAmbient[0].green;
		shadeB = TheGlobalData->m_terrainAmbient[0].blue;

		//Add in diffuse lighting from each terrain light
		for (Int lightIndex=0; lightIndex < TheGlobalData->m_numGlobalLights; lightIndex++)
		{
			if (-TheGlobalData->m_terrainLightPos[lightIndex].z > 0)
			{	shadeR += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].red;
				shadeG += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].green;
				shadeB += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].blue;
			}
		}

		//Get water material colors
		Real waterShadeR = (m_settings[m_tod].waterDiffuse & 0xff) / 255.0f;
		Real waterShadeG = ((m_settings[m_tod].waterDiffuse >> 8) & 0xff) / 255.0f;
		Real waterShadeB = ((m_settings[m_tod].waterDiffuse >> 16) & 0xff) / 255.0f;

		shadeR=shadeR*waterShadeR*255.0f;
		shadeG=shadeG*waterShadeG*255.0f;
		shadeB=shadeB*waterShadeB*255.0f;
	}
	else
	{
		shadeR=shadeR*255.0f;
		shadeG=shadeG*255.0f;
		shadeB=shadeB*255.0f;

		if (shadeR == 0 && shadeG == 0 && shadeB == 0)
		{
			//special case where we disable lighting
			shadeR=255;
			shadeG=255;
			shadeB=255;
		}
	}

	Int diffuse=REAL_TO_INT(shadeB) | (REAL_TO_INT(shadeG) << 8) | (REAL_TO_INT(shadeR) << 16);

	//Keep diffuse from lighting calculations but substitute custom alpha
	diffuse |= m_settings[m_tod].waterDiffuse & 0xff000000;	//copy alpha/opacity from ini setting

	Int innerNdx = pTrig->getRiverStart();
	Int outerNdx = innerNdx+1;

	Real endLen=0;
	Real totalLen=0;
	Int i;
	for (i=0; i<pTrig->getNumPoints()-1; i++) {
		ICoord3D innerPt = *pTrig->getPoint(i);
		ICoord3D outerPt = *pTrig->getPoint(i+1);
		Real dx = innerPt.x-outerPt.x;
		Real dy = innerPt.y-outerPt.y;
		Real curLen = sqrt(dx*dx+dy*dy);
		totalLen += curLen;
		if ( i==innerNdx) {
			endLen = curLen;
		}
	}
	bumpFactor = endLen/BUMP_SIZE;

	Real lengthOfRiver = (totalLen/2)-endLen;
	Real repeatCount = lengthOfRiver / (endLen);

	Real vScale=(Real)repeatCount/(Real)rectangleCount;

#define HEIGHT_TO_USE (0.5f)
	if (innerNdx >= pTrig->getNumPoints()-1) return;

	// GeneralsX @feature dhaap 27/11/2026 ModernWater: decided before the vertices are written, the SM3
	// path stores per-vertex water data in the (otherwise unused) normal: x = depth, y = shroud visibility.
	Bool modernWater = isModernWaterReady(m_modernWaterProgram, dynamic_fvf_type);
	//allocate 2 vertices per side
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,(rectangleCount+1)*2);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* vb=lock.Get_Formatted_Vertex_Array();

		Real constA=3*m_riverVOrigin;

		// TheSuperHackers @bugfix afc-afc0 14/04/2026 Apply shroud per-vertex to avoid double-darkening
		// at river borders.
		W3DShroud *shroud = TheTerrainRenderObject ? TheTerrainRenderObject->getShroud() : nullptr;

		for (i=0; i<(pTrig->getNumPoints()/2); i++)
		{
			Real x,y;
			ICoord3D innerPt = *pTrig->getPoint(outerNdx);
			ICoord3D outerPt = *pTrig->getPoint(innerNdx);
			outerNdx++;
			innerNdx--;
			if (innerNdx<0) {
				innerNdx = pTrig->getNumPoints()-1;
			}
			if (outerNdx >= pTrig->getNumPoints()) {
				outerNdx = 0;
			}
			x=innerPt.x;
			y=innerPt.y;

			vb->x=x;
			vb->y=y;

			vb->z=innerPt.z;

			vb->diffuse = getRiverVertexDiffuse(shroud, x, y, shadeR, shadeG, shadeB, diffuse);

			Real wobbleConst=-m_riverVOrigin+vScale*(Real)i + WWMath::Fast_Sin(2*PI*(vScale*(Real)i) - constA)/22.0f;
 			//old slower version
			//vb->v1=-m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v1=wobbleConst;
			vb->u1=HEIGHT_TO_USE ;
			//old slower version
			//vb->v2 = -m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v2=wobbleConst;
			vb->u2 = 1.0f;
			vb->nx = 0;
			vb->ny = 0;
			vb->nz = 1.0f;
			if (modernWater)
			{	// GeneralsX @feature dhaap 27/11/2026 ModernWater per-vertex data (see above)
				vb->nx = MODERN_WATER_RIVER_DEPTH;
				vb->ny = getModernRiverShroud(shroud, x, y);
			}
			vb++;

			x=outerPt.x;
			y=outerPt.y;

			vb->x=x;
			vb->y=y;
			vb->z=outerPt.z;

			vb->diffuse = getRiverVertexDiffuse(shroud, x, y, shadeR, shadeG, shadeB, diffuse);
 			//old slower version
			//vb->v1=-m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v1=wobbleConst;
			vb->u1=0;
			//old slower version
 			//vb->v2 = -m_riverVOrigin+vScale*(Real)i + wobble(vScale*i, m_riverVOrigin, doWobble);
			vb->v2 =wobbleConst;
			vb->u2 = 0;
			vb->nx = 0;
			vb->ny = 0;
			vb->nz = 1.0f;
			if (modernWater)
			{	// GeneralsX @feature dhaap 27/11/2026 ModernWater per-vertex data (see above)
				vb->nx = MODERN_WATER_RIVER_DEPTH;
				vb->ny = getModernRiverShroud(shroud, x, y);
			}
			vb++;

		}
	}

	Matrix3D tm(1);

	Renderer::Set_Transform(RenderTransform_World,tm);	//position the water surface
	DX8Wrapper::Set_Index_Buffer(ib_access,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);
	DX8Wrapper::Set_Texture(0,m_riverTexture);	//set to blue

	setupJbaWaterShader();

	//In additive blending we need to use the alpha at the edges of river to darken
	//rgb instead.
	if (TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA );

	if (m_riverWaterPixelShader) DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_riverWaterPixelShader);
 	DWORD cull;
	DX8Wrapper::_Get_D3D_Device8()->GetRenderState(D3DRS_CULLMODE, &cull);
	DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);



	// GeneralsX @feature dhaap 27/11/2026 ModernWater: SM3 colour over the same blend state. The river source
	// factor is the shader alpha in both blend modes, so glints are compensated for it.
	if (modernWater)
	{
		DX8Wrapper::Invalidate_Shader_Cache();	// raw SetPixelShader calls above bypass the cache
		ShaderProgramClass *waterProgram = setModernWaterProgram(dynamic_fvf_type);	// GeneralsX @feature dhaap 29/11/2026 shadow variant
		DX8Wrapper::Apply_Render_State_Changes();
		modernWater = DX8Wrapper::Get_Program() == waterProgram;
		if (modernWater)
		{
			Matrix4x4 world, view, proj;
			DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
			DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
			DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
			setModernWaterVSConstants(world, view, proj, 0.0f);
			setModernWaterPSConstants(view, TRUE, TRUE, TRUE, FALSE);
			bindModernWaterTextures(nullptr, FALSE);
			setModernWaterDepth(TRUE, FALSE);	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth (river: authored alpha x contact ramp)
		}
	}

	if (wireframeForDebug) {
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_FILLMODE,D3DFILL_WIREFRAME);
	}
	DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);
	if (wireframeForDebug) {
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
	}

	if (modernWater)
	{
		DX8Wrapper::Clear_Program();
		unbindModernWaterTextures(FALSE);
	}

	if (m_riverWaterPixelShader) DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);

	//restore blend mode to what W3D expects.
	if (TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE );

	// GeneralsX @feature BenderAI 08/10/2026 Lay reflection texture over river water
	drawReflection(rectangleCount*2, (rectangleCount+1)*2);

	DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_CULLMODE, cull);
	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);
	// GeneralsX @feature dhaap 27/11/2026 raw PS calls bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	ShaderClass::Invalidate();


}

//-------------------------------------------------------------------------------------------------
/** Lays the reflection over water geometry still bound from the draw before.  The texture was
	* rendered from a camera mirrored in the water plane, and a point on that plane lands on the
	* same screen position in both views, so the ordinary camera's projection is the whole lookup. */
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::drawReflection(Int triangleCount, Int vertexCount)
{
	// GeneralsX @tweak fbraz3 13/11/2026 Disable translucent water reflection overlay due to camera-movement projection and culling artifacts
	(void)triangleCount;
	(void)vertexCount;
	return;
}

void WaterRenderObjClass::setupFlatWaterShader()
{

	DX8Wrapper::Set_Texture(0,m_riverTexture);
	if (!TheWaterTransparency->m_additiveBlend)
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);
	else
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAdditiveShader);

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	m_riverTexture->Get_Filter().Set_Mag_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Min_Filter(TextureFilterClass::FILTER_TYPE_BEST);
	m_riverTexture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_BEST);

	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

	//Setup shroud to render in same pass as water
	if (m_trapezoidWaterPixelShader)
	{	if (TheTerrainRenderObject->getShroud())
		{
			W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
			//Use stage 3 to apply the shroud
			W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 3);
			//Shroud shader uses z-compare of EQUAL which wouldn't work on water because it doesn't
			//write to the zbuffer.  Change to LESSEQUAL.
			DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		}
		else
		{
			//Assume no shroud, so stage 3 will be null texture but using actual white because
			//pixel shader on GF4 generates random colors with SetTexture(3,nullptr).
			if (!m_whiteTexture->Is_Initialized())
			{	m_whiteTexture->Init();
				SurfaceClass *surface=m_whiteTexture->Get_Surface_Level();
				int pitch;
				void *pBits = surface->Lock(&pitch);
				const unsigned int bytesPerPixel = surface->Get_Bytes_Per_Pixel();
				surface->Draw_Pixel(0, 0, 0xffffffff, bytesPerPixel, pBits, pitch);
				surface->Unlock();
				REF_PTR_RELEASE(surface);
			}
			DX8Wrapper::_Get_D3D_Device8()->SetTexture(3,m_whiteTexture->Peek_D3D_Texture());
		}
	}

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_ADD );
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, 0);

	Bool doSparkles = true;

	if (m_trapezoidWaterPixelShader && doSparkles) {

		if (!m_waterSparklesTexture->Is_Initialized())
			m_waterSparklesTexture->Init();

		DX8Wrapper::_Get_D3D_Device8()->SetTexture(1,m_waterSparklesTexture->Peek_D3D_Texture());

		if (!m_waterNoiseTexture->Is_Initialized())
			m_waterNoiseTexture->Init();

		DX8Wrapper::_Get_D3D_Device8()->SetTexture(2,m_waterNoiseTexture->Peek_D3D_Texture());

		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

		// GeneralsX @bugfix BenderAI 13/02/2026 Matrix4x4 for GLM compatibility (fighter19 pattern)
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);
		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);
		D3DXMATRIX scale;
		D3DXMatrixScaling(&scale, NOISE_REPEAT_FACTOR, NOISE_REPEAT_FACTOR,1);
		Matrix4x4 destMatrix;
		*((D3DXMATRIX*)&destMatrix) = inv * scale;
		D3DXMatrixTranslation(&scale, m_riverVOrigin, m_riverVOrigin,0);
		*((D3DXMATRIX*)&destMatrix) = *((D3DXMATRIX*)&destMatrix)*scale;
		DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, destMatrix);

	}
	m_pDev->SetTextureStageState( 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 1, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 2, D3DTSS_MINFILTER, D3DTEXF_LINEAR );
	m_pDev->SetTextureStageState( 2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR );
	if (m_trapezoidWaterPixelShader){
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(0,   D3DXVECTOR4(REFLECTION_FACTOR, REFLECTION_FACTOR, REFLECTION_FACTOR, 1.0f), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_trapezoidWaterPixelShader);
	}
}

//-------------------------------------------------------------------------------------------------
//Draw a 4 sided flat water area.
//-------------------------------------------------------------------------------------------------
void WaterRenderObjClass::drawTrapezoidWater(Vector3 points[4])
{
	Vector3 origin(points[0]);
	Vector3 uVec1(points[1]);
	Vector3 vVec1(points[3]);
	Vector3 uVec2(points[2]);
	Vector3 vVec2(points[2]);
	uVec2 -= vVec1;
	vVec2	-= uVec1;
	uVec1 -= origin;
	vVec1 -= origin;
	Int uCount = (uVec1.Length()+uVec2.Length()) / (8*MAP_XY_FACTOR);
	if (uCount<1) uCount = 1;
	Int vCount = (vVec1.Length()+vVec2.Length()) / (8*MAP_XY_FACTOR);
	if (vCount<1) vCount = 1;

	if (uCount>50) uCount = 50;
	if (vCount>50) vCount = 50;

	static Bool doWobble = true;

	Int rectangleCount = uCount*vCount;

	uCount++;
	vCount++;

	Int i, j;
	//allocate 2 triangles per side with 3 indices per triangle
	DynamicIBAccessClass ib_access(BUFFER_TYPE_DYNAMIC_DX8,(rectangleCount+1)*2*3);
	{
		DynamicIBAccessClass::WriteLockClass lockib(&ib_access);
 		UnsignedShort *curIb = lockib.Get_Index_Array();
		for (j=0; j<vCount-1; j++)
		{	for (i=0; i<uCount-1; i++)
			{
				//triangle 1
				curIb[0] = (j)*uCount + i;
				curIb[1] = (j+1)*uCount + i+1;
				curIb[2] = (j+1)*uCount + i;

				//triangle 2
				curIb[3] = (j)*uCount + i;
				curIb[4] = (j)*uCount + i+1;
				curIb[5] = (j+1)*uCount + i+1;

				curIb += 6;	//skip the 6 indices we just added.
			}
		}
	}

	Real	waterFactor=150;
	Real shadeR=TheWaterTransparency->m_standingWaterColor.red;
	Real shadeG=TheWaterTransparency->m_standingWaterColor.green;
	Real shadeB=TheWaterTransparency->m_standingWaterColor.blue;

	//If the water color is not overridden, use legacy lighting code.
	if ( shadeR==1.0f && shadeG==1.0f && shadeB==1.0f)
	{
		shadeR = TheGlobalData->m_terrainAmbient[0].red;
		shadeG = TheGlobalData->m_terrainAmbient[0].green;
		shadeB = TheGlobalData->m_terrainAmbient[0].blue;

		//Add in diffuse lighting from each terrain light
		for (Int lightIndex=0; lightIndex < TheGlobalData->m_numGlobalLights; lightIndex++)
		{
			if (-TheGlobalData->m_terrainLightPos[lightIndex].z > 0)
			{	shadeR += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].red;
				shadeG += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].green;
				shadeB += -TheGlobalData->m_terrainLightPos[lightIndex].z * TheGlobalData->m_terrainDiffuse[lightIndex].blue;
			}
		}

		//Get water material colors
		Real waterShadeR = (m_settings[m_tod].waterDiffuse & 0xff) / 255.0f;
		Real waterShadeG = ((m_settings[m_tod].waterDiffuse >> 8) & 0xff) / 255.0f;
		Real waterShadeB = ((m_settings[m_tod].waterDiffuse >> 16) & 0xff) / 255.0f;

		shadeR=shadeR*waterShadeR*255.0f;
		shadeG=shadeG*waterShadeG*255.0f;
		shadeB=shadeB*waterShadeB*255.0f;
	}
	else
	{
		shadeR=shadeR*255.0f;
		shadeG=shadeG*255.0f;
		shadeB=shadeB*255.0f;

		if (shadeR == 0 && shadeG == 0 && shadeB == 0)
		{
			//special case where we disable lighting
			shadeR=255;
			shadeG=255;
			shadeB=255;
		}
	}

	Int diffuse=REAL_TO_INT(shadeB) | (REAL_TO_INT(shadeG) << 8) | (REAL_TO_INT(shadeR) << 16);

	//Keep diffuse from lighting calculations but substitute custom alpha
	diffuse |= m_settings[m_tod].waterDiffuse & 0xff000000;	//copy alpha/opacity from ini setting

	// GeneralsX @feature dhaap 27/11/2026 ModernWater: decided before the vertices are written, the SM3
	// path stores per-vertex water data in the (otherwise unused) normal: x = water depth, y = shroud
	// visibility (1: the shroud is applied by the separate pass below).
	Bool modernWater = isModernWaterReady(m_modernWaterProgram, dynamic_fvf_type);

	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,(rectangleCount+1)*2);

//#define WAVY_WATER
//#define FEATHER_LAYER_COUNT (3) //LORENZEN
//#define FEATHER_LAYER_THICKNESS (2.5f)
//#define FEATHER_WATER

//#ifdef WAVY_WATER // the NEW WATER a'la LORENZEN
	if ( TheGlobalData->m_featherWater )
	{

		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* vb=lock.Get_Formatted_Vertex_Array();

		Real phase = 0;
		Real mapCoeff = PI/(4*MAP_XY_FACTOR);
		Real wave = 0;
		Real amplitude = 0.5f;

		//The first (high order) byte is the Alpha value for this patch
		// It needs to be set proportional to the number of feather layers
		// this comes from TheGlobalData->m_featherWater, which is a count of layers


		Int Alpha = 0;
		if ( TheGlobalData->m_featherWater == 5) Alpha = 80;
		if ( TheGlobalData->m_featherWater == 4) Alpha = 110;
		if ( TheGlobalData->m_featherWater == 3) Alpha = 140;
		if ( TheGlobalData->m_featherWater == 2) Alpha = 200;
		if ( TheGlobalData->m_featherWater == 1) Alpha = 255;

		//Keep diffuse from lighting calculations but substitute custom alpha
		Int customDiffuse = (diffuse & 0x00ffffff) | (Alpha<< 24);//(0x80 << 16)|(0x90 << 8)|0xa0;

		for (j=0; j<vCount; j++)
		{
			Real dv = j;
			dv /= (vCount-1);
			for (i=0; i<uCount; i++)
			{
				Real du = i;
				du /= (uCount-1);
				Vector3 vertex = origin;
				vertex += uVec1*du;
				vertex += vVec1*dv;
				vertex += (dv)*(du)*(vVec2-vVec1);

				vb->x=vertex.X;
				vb->y=vertex.Y;

				// common to all the waving effects
				phase = 25 * m_riverVOrigin + vertex.X * mapCoeff;
				wave = (sin(phase) - 1.0f) * amplitude;

				vb->z = (vertex.Z + wave);
				vb->diffuse = customDiffuse;
				vb->u1 = (vertex.X/waterFactor) + 0.02*cos(11*m_riverVOrigin)*wave;
				vb->v1 = (vertex.Y/waterFactor) + 0.02*cos(5*m_riverVOrigin)*wave;
				vb->u2 = vertex.X/BUMP_SIZE;
				vb->v2 = vertex.Y/BUMP_SIZE + 0.3f*vertex.X/BUMP_SIZE;
				vb->nx = 0;
				vb->ny = 0;
				vb->nz = 1.0f;
				if (modernWater)
				{	// GeneralsX @feature dhaap 27/11/2026 ModernWater per-vertex data (see above)
					vb->nx = getModernWaterDepth(vertex.X, vertex.Y, vb->z);
					vb->ny = 1.0f;
				}
				vb++;
			}
		}
	}
//#else // STILL THE OLD FLAT WATER
	else

	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* vb=lock.Get_Formatted_Vertex_Array();

		//Pulling some constants out of the inner loops to improve performance -MW
		Real constA=0.02*cos(11*m_riverVOrigin);
		Real constB=0.02*cos(5*m_riverVOrigin);
		Real constC=25*m_riverVOrigin;
		Real ooWaterFactor = 1.0f/waterFactor;
		const Real constD=PI/(4*MAP_XY_FACTOR);
		Real constE=1.0f/(Real)(vCount-1);
		Real constF=1.0f/(Real)(uCount-1);

		for (j=0; j<vCount; j++)
		{
			Real dv = (Real)j * constE;

			for (i=0; i<uCount; i++)
			{
				Real du = (Real)i * constF;
				Vector3 vertex = origin;
				vertex += uVec1*du;
				vertex += vVec1*dv;
				vertex += (dv)*(du)*(vVec2-vVec1);

				vb->x=vertex.X;
				vb->y=vertex.Y;
				vb->z=vertex.Z;

				vb->diffuse= diffuse;
				//Old slower version
 				//vb->u1=(vertex.X/waterFactor) + 0.02*cos(11*m_riverVOrigin)*sin(25*m_riverVOrigin+vertex.X*PI/(4*MAP_XY_FACTOR));
 				//vb->v1=(vertex.Y/waterFactor) + 0.02*cos(5*m_riverVOrigin)*sin(25*m_riverVOrigin+vertex.Y*PI/(4*MAP_XY_FACTOR));
				vb->u1=vertex.X*ooWaterFactor + constA*WWMath::Fast_Sin(constC+vertex.X*constD);
				vb->v1=vertex.Y*ooWaterFactor + constB*WWMath::Fast_Sin(constC+vertex.Y*constD);
				vb->u2 = vertex.X/BUMP_SIZE;
				//Old slower version
 				//vb->v2 = vertex.Y/BUMP_SIZE + 0.3f*vertex.X/BUMP_SIZE;
				vb->v2 = (vertex.Y+0.3f*vertex.X)/BUMP_SIZE;
				vb->nx = 0;
				vb->ny = 0;
				vb->nz = 1.0f;
				if (modernWater)
				{	// GeneralsX @feature dhaap 27/11/2026 ModernWater per-vertex data (see above)
					vb->nx = getModernWaterDepth(vertex.X, vertex.Y, vertex.Z);
					vb->ny = 1.0f;
				}
				vb++;
			}
		}
	}

//#endif // OLD VS NEW WATER



	Matrix3D tm(1);

	Renderer::Set_Transform(RenderTransform_World,tm);	//position the water surface
	DX8Wrapper::Set_Index_Buffer(ib_access,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	setupFlatWaterShader();// lorenzen sez use the alpha shader

	//If video card supports it and it's enabled, feather the water edge using destination alpha
	// GeneralsX @feature dhaap 27/11/2026 remember the soft edge for ModernWater (source factor = destination alpha)
	const Bool softWaterEdge = Renderer::Get_Back_Buffer_Format() == WW3D_FORMAT_A8R8G8B8 && TheGlobalData->m_showSoftWaterEdge && TheWaterTransparency->m_transparentWaterDepth !=0;
	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth replaces the destination-alpha edge (per terrain vertex) by
	// the per-pixel thickness opacity of the shader: same blend with SRCALPHA in place of DESTALPHA.
	Vector4 depthMap;
	const Bool thicknessAlpha = modernWater && softWaterEdge && getModernWaterDepthMap(depthMap);
	if (softWaterEdge)
	{		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, thicknessAlpha ? D3DBLEND_SRCALPHA : D3DBLEND_DESTALPHA );
			if (!TheWaterTransparency->m_additiveBlend)
				DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, thicknessAlpha ? D3DBLEND_INVSRCALPHA : D3DBLEND_INVDESTALPHA );
	}

	// GeneralsX @feature dhaap 27/11/2026 ModernWater: SM3 colour over the same blend state; the vertex +
	// texture alpha and the destination-alpha soft edge are unchanged.
	if (modernWater)
	{
		DX8Wrapper::Invalidate_Shader_Cache();	// raw SetPixelShader calls in this file bypass the cache
		ShaderProgramClass *waterProgram = setModernWaterProgram(dynamic_fvf_type);	// GeneralsX @feature dhaap 29/11/2026 shadow variant
		DX8Wrapper::Apply_Render_State_Changes();
		modernWater = DX8Wrapper::Get_Program() == waterProgram;
		if (modernWater)
		{
			Matrix4x4 world, view, proj;
			DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
			DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
			DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
			setModernWaterVSConstants(world, view, proj, 0.0f);
			setModernWaterPSConstants(view, FALSE, TRUE, !TheWaterTransparency->m_additiveBlend && (!softWaterEdge || thicknessAlpha), FALSE);
			bindModernWaterTextures(nullptr, FALSE);
			setModernWaterDepth(TRUE, thicknessAlpha);	// GeneralsX @feature dhaap 30/11/2026 ModernWaterDepth
		}
		// GeneralsX @feature dhaap 30/11/2026 fixed function after all: put the destination-alpha blend back
		else if (thicknessAlpha)
		{
			DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTALPHA );
			if (!TheWaterTransparency->m_additiveBlend)
				DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_INVDESTALPHA );
		}
	}


 	DWORD cull;
	DX8Wrapper::_Get_D3D_Device8()->GetRenderState(D3DRS_CULLMODE, &cull);
	DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);



//#ifdef FEATHER_WATER // the NEW WATER a'la LORENZEN

//	int layer = 0;//LORENZEN
//	for (layer = 0; layer < FEATHER_LAYER_COUNT; ++layer)//LORENZEN
//#endif // FEATHER_WATER
	{
//#ifdef WAVY_WATER // the NEW WATER a'la LORENZEN

		//increment the depth of the water's surface for every vert in the buffer
//#ifdef  FEATHER_WATER
//		VertexFormatXYZNDUV2 *vertBuf = vertexBufferStart;
//		while (vertBuf < vertexBufferStart + vCount * uCount)
//		{
//			vertBuf->z *= FEATHER_LAYER_THICKNESS;
//			++vertBuf;
//		}
//#endif // FEATHER_WATER
//#endif //WAVY_WATER
		DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);//lorenzen thinks this is where to itereate the soft shoreline effect
	}

	// GeneralsX @feature dhaap 27/11/2026 ModernWater: back to fixed function before the shroud pass
	if (modernWater)
	{
		DX8Wrapper::Clear_Program();
		unbindModernWaterTextures(FALSE);
	}




	if (false) {
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_FILLMODE,D3DFILL_WIREFRAME);
		m_pDev->SetRenderState(D3DRS_ALPHABLENDENABLE , false);
		DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);
		m_pDev->SetRenderState(D3DRS_ALPHABLENDENABLE , true);
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
	}

	if (m_riverWaterPixelShader) DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);
	if (m_trapezoidWaterPixelShader) DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);
	// GeneralsX @feature dhaap 27/11/2026 raw PS calls bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();
	//Restore alpha blend to default values since we may have changed them to feather edges.
	if (!TheWaterTransparency->m_additiveBlend)
	{	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA );
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA );
	}
	else
	{
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE );
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ONE );
	}

	if (TheTerrainRenderObject->getShroud())
	{
		if (m_trapezoidWaterPixelShader)
		{
			//shroud was applied in stage3 of main pass so just need to restore state here.
			W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
			DX8Wrapper::_Get_D3D_Device8()->SetTexture(3,nullptr);	//free possible reference to shroud texture
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		}
		else
		{
			//do second pass to apply the shroud on water plane for cards that can't do it in main pass.
			W3DShaderManager::setTexture(0,TheTerrainRenderObject->getShroud()->getShroudTexture());
			W3DShaderManager::setShader(W3DShaderManager::ST_SHROUD_TEXTURE, 0);
			DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
			//Shroud shader uses z-compare of EQUAL which wouldn't work on water because it doesn't
			//write to the zbuffer.  Change to LESSEQUAL.
			DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
			DX8Wrapper::Draw_Triangles(	0,rectangleCount*2, 0,	(rectangleCount+1)*2);
			W3DShaderManager::resetShader(W3DShaderManager::ST_SHROUD_TEXTURE);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
		}
	}

	// GeneralsX @feature BenderAI 08/10/2026 Lay reflection texture over trapezoid water
	drawReflection(rectangleCount*2, (rectangleCount+1)*2);

	DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_CULLMODE, cull);
	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);
	// GeneralsX @feature dhaap 27/11/2026 raw PS calls bypass the DX8Wrapper shader cache
	DX8Wrapper::Invalidate_Shader_Cache();
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	ShaderClass::Invalidate();
}



//-------------------------------------------------------------------------------------------------
//debug version where moon rotates with the camera	(always upright on screen)
//-------------------------------------------------------------------------------------------------
#if 0
void WaterRenderObjClass::renderSkyBody(Matrix3D *mat)
{
	Vector3 vRight,vUp,V0,V1,V2,V3;

	mat->Get_X_Vector(&vRight);
	mat->Get_Y_Vector(&vUp);

	//calculate offsets from quad center to each of the 4 corners
	//	0-----1
	//  |    /|
	//  |  /  |
	//	|/    |
	//  3-----2
	V0=-vRight+vUp;
	V2=vRight+vUp;
	V2=vRight-vUp;
	V3=-vRight-vUp;

	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	DX8Wrapper::Set_Shader(ShaderClass::/*_PresetAdditiveShader*//*_PresetOpaqueShader*/_PresetAlphaShader);
//	DX8Wrapper::Set_Texture(0,setting->skyBodyTexture);

	DX8Wrapper::Set_Texture(0,m_alphaClippingTexture);

	//draw an infinite sky plane
	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,4);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();
		if(verts)
		{
			verts[0].x=SKYBODY_SIZE*V0.X;
			verts[0].y=SKYBODY_SIZE*V0.Y;
			verts[0].z=SKYBODY_SIZE*V0.Z;
			verts[0].u2=0;
			verts[0].v2=1;
			verts[0].diffuse=0xffffffff;

			verts[1].x=SKYBODY_SIZE*V1.X;
			verts[1].y=SKYBODY_SIZE*V1.Y;
			verts[1].z=SKYBODY_SIZE*V1.Z;
			verts[1].u2=1;
			verts[1].v2=1;
			verts[1].diffuse=0xffffffff;

			verts[2].x=SKYBODY_SIZE*V2.X;
			verts[2].y=SKYBODY_SIZE*V2.Y;
			verts[2].z=SKYBODY_SIZE*V2.Z;
			verts[2].u2=1;
			verts[2].v2=0;
			verts[2].diffuse=0xffffffff;

			verts[3].x=SKYBODY_SIZE*V3.X;
			verts[3].y=SKYBODY_SIZE*V3.Y;
			verts[3].z=SKYBODY_SIZE*V3.Z;
			verts[3].u2=0;
			verts[3].v2=0;
			verts[3].diffuse=0xffffffff;
		}
	}

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	DX8Wrapper::Set_Vertex_Buffer(vb_access);

	Matrix3D tm(1);
	//set position of skybody in world
//	tm.Set_Translation(Vector3(40,0,0));
	Renderer::Set_Transform(RenderTransform_World,tm);

	DX8Wrapper::Draw_Triangles(	0,2, 0,	4);	//draw a quad, 2 triangles, 4 verts
}
#endif

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// grid cells x
	Int cellsX = m_gridCellsX;
	xfer->xferInt( &cellsX );
	if( cellsX != m_gridCellsX )
	{

		DEBUG_CRASH(( "WaterRenderObjClass::xfer - cells X mismatch" ));
		throw SC_INVALID_DATA;

	}

	// grid cells Y
	Int cellsY = m_gridCellsY;
	xfer->xferInt( &cellsY );
	if( cellsY != m_gridCellsY )
	{

		DEBUG_CRASH(( "WaterRenderObjClass::xfer - cells Y mismatch" ));
		throw SC_INVALID_DATA;

	}

	// xfer each of the mesh data points
	for( UnsignedInt i = 0; i < m_meshDataSize; ++i )
	{

		// height
		xfer->xferReal( &m_meshData[ i ].height );

		// velocity
		xfer->xferReal( &m_meshData[ i ].velocity );

		// status
		xfer->xferUnsignedByte( &m_meshData[ i ].status );

		// preferred height
		xfer->xferUnsignedByte( &m_meshData[ i ].preferredHeight );

	}

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void WaterRenderObjClass::loadPostProcess()
{

}


