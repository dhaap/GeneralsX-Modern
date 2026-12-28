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

// FILE: W3DShaderManager.cpp ////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//
//                       Westwood Studios Pacific.
//
//                       Confidential Information
//                Copyright 2001 - All Rights Reserved
//
//-----------------------------------------------------------------------------
//
// Project:   RTS3
//
// File name: W3DShaderManager.cpp
//
// Created:   Mark Wilczynski, August 2001
//
// Desc:      Perform tests on currently selected WW3D/D3D device to determine
//			  which of our rendering features are supported.  The system allows
//			  setting up a few custom shaders that are selected based on video
//			  card features.
//
//			  To add a new shader to the system:
//			  0) Add your shader to the ShaderTypes enum
//			  1) Create shader using W3DShaderInterface
//			  2) Repeat step 1 for any alternate shaders
//			  3) Create list of alternate shaders sorted by order of preference.
//				 The first shader which passes hardware validation will be selected.
//			  4) Add list from step 3) to MasterShaderList[].
//
//-----------------------------------------------------------------------------

#include "WW3D2/dx8wrapper.h"
#include "WW3D2/Renderer.h"
#include "WW3D2/assetmgr.h"
#include "Lib/BaseType.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/W3DPostProcess.h"	// GeneralsX @bugfix dhaap 25/12/2026 GraphicsMaster
#include "Common/GraphicsMaster.h"	// GeneralsX @bugfix dhaap 25/12/2026 GraphicsMaster
#include "W3DDevice/GameClient/W3DShroud.h"
#include "W3DDevice/GameClient/HeightMap.h"
#include "W3DDevice/GameClient/W3DCustomScene.h"
#include "W3DDevice/GameClient/W3DSmudge.h"
#include "GameClient/View.h"
#include "GameClient/CommandXlat.h"
#include "GameClient/Display.h"
#include "GameClient/Water.h"
#include "GameLogic/GameLogic.h"
#include "Common/GlobalData.h"
#include "Common/GameLOD.h"
#include "d3dx8tex.h"
#include "WW3D2/dx8caps.h"
// GeneralsX @feature dhaap 27/11/2026 SM3 terrain shader (ST_TERRAIN_SM3)
#include "WW3D2/shaderprogram.h"
#include "WW3D2/dx8renderer.h"
#include "WW3D2/colourtune.h"
#include "WW3D2/sunshadowmap.h"	// GeneralsX @feature dhaap 27/11/2026 sun shadow map receiver
#include "W3DDevice/GameClient/W3DShaderBytecode.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "Common/MapObject.h"
#include "Common/ThingTemplate.h"	// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders (map structures)
#include "GameLogic/ScriptEngine.h"	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials (breeze direction)
#include "WW3D2/d3d9bridge.h"	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials (samplers 9-15)
#include "W3DDevice/GameClient/TerrainTex.h"	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials (TILE_OFFSET)
#include <map>
#include <string>
#include <vector>	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials
#include <cstring>
#include "WW3D2/gxdevshaders.h"	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze
#include "WW3D2/ww3d.h"	// GeneralsX @feature dhaap 08/12/2026 ModernShroud (sync time)


// Turn this on to turn off pixel shaders. jba[4/3/2003]
#define do_not_DISABLE_PIXEL_SHADERS 1

/** Interface definition for custom shaders we define in our app.  These shaders can perform more complex
	operations than those allowed in the WW3D2 shader system.
*/
class W3DShaderInterface
{
public:
	Int getNumPasses() {return m_numPasses;};	///<return number of passes needed for this shader
	virtual Int set(Int pass) {return TRUE;};		///<setup shader for the specified rendering pass.
	 ///do any custom resetting necessary to bring W3D in sync.
	virtual void reset() {
		ShaderClass::Invalidate();
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);};
	virtual Int init() = 0;			///<perform any one time initialization and validation
	virtual Int shutdown() { return TRUE;};			///<release resources used by shader
protected:
	Int m_numPasses;						///<number of passes to complete shader
};

//this table will contain custom versions of each shader tuned for specific video card and user options.
static W3DFilterInterface *W3DFilters[FT_MAX];
static W3DShaderInterface *W3DShaders[W3DShaderManager::ST_MAX];
static Int W3DShadersPassCount[W3DShaderManager::ST_MAX];	//number of passes for each of the above shaders
TextureClass *W3DShaderManager::m_Textures[8];
W3DShaderManager::ShaderTypes W3DShaderManager::m_currentShader;
FilterTypes W3DShaderManager::m_currentFilter=FT_NULL_FILTER; ///< Last filter that was set.
Int W3DShaderManager::m_currentShaderPass;
ChipsetType W3DShaderManager::m_currentChipset;
GraphicsVenderID W3DShaderManager::m_currentVendor;
// GeneralsX @bugfix BenderAI 13/02/2026 Int64 for cross-platform (fighter19 pattern)
Int64 W3DShaderManager::m_driverVersion;

Bool W3DShaderManager::m_renderingToTexture = false;
IDirect3DSurface8 *W3DShaderManager::m_oldRenderSurface=nullptr;	///<previous render target
IDirect3DTexture8 *W3DShaderManager::m_renderTexture=nullptr;		///<texture into which rendering will be redirected.
IDirect3DSurface8 *W3DShaderManager::m_newRenderSurface=nullptr;	///<new render target inside m_renderTexture
IDirect3DSurface8 *W3DShaderManager::m_oldDepthSurface=nullptr;	///<previous depth buffer surface
/*===========================================================================================*/
/*=========      Screen Shaders	=============================================================*/
/*===========================================================================================*/

class ScreenDefaultFilter : public W3DFilterInterface
{
public:
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual Bool preRender(Bool &skipRender, CustomScenePassModes &scenePassMode) override; ///< Set up at start of render.  Only applies to screen filter shaders.
	virtual Bool postRender(FilterModes mode, Coord2D &scrollDelta,Bool &doExtraRender) override; ///< Called after render.  Only applies to screen filter shaders.
	virtual Bool setup(FilterModes mode) override {return true;} ///< Called when the filter is started, one time before the first prerender.
protected:
	virtual Int set(FilterModes mode) override;		///<setup shader for the specified rendering pass.
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
};

ScreenDefaultFilter screenDefaultFilter;

///Default filter that just renders screen to off-screen texture and then copies it the the screen.
///Useful because we added some full-time unit effects (microwave tank smudge) to Generals MD that need access
///to the background as a texture.  This filter makes that texture always available for these effects.
W3DFilterInterface *ScreenDefaultFilterList[]=
{
	&screenDefaultFilter,
	nullptr
};

Int ScreenDefaultFilter::init()
{
	if (!W3DShaderManager::canRenderToTexture()) {
		// Have to be able to render to texture.
		return FALSE;
	}

	//Can render to texture, but we don't know if it can read and write to the same texture.
	//Since there is no D3D caps bit to tell you this, we will just hard-code some specific
	//cards that we know should work.

	Int res;

	if ((res=W3DShaderManager::getChipset()) != DC_UNKNOWN)
	{
		if ( res >=	DC_GEFORCE2)
		{
			//Check if their driver is newer than what we tested for this vendor
/*			if (TheGameLODManager)
			{
				if (TheGameLODManager->getTestedDriverVersion(W3DShaderManager::getCurrentVendor()) < W3DShaderManager::getCurrentDriverVersion())
					return FALSE;
			}*/
		}
	}

	W3DFilters[FT_VIEW_DEFAULT]=&screenDefaultFilter;

	return TRUE;
}

Bool ScreenDefaultFilter::preRender(Bool &skipRender, CustomScenePassModes &scenePassMode)
{
	// TheSuperHackers @bugfix Disable Render To Texture redirection for the default filter
	// When MSAA is forced by Nvidia driver profile depth buffer is multisampled internally.
	// Rendering to non-MSAA texture with this depth buffer corrupts depth testing producing black screen
	// The smudge system has its own Copy path that works without Render To Texture.
	return FALSE;
}

Bool ScreenDefaultFilter::postRender(FilterModes mode, Coord2D &scrollDelta,Bool &doExtraRender)
{
	IDirect3DTexture8 * tex =	W3DShaderManager::endRenderToTexture();
	DEBUG_ASSERTCRASH(tex, ("Require rendered texture."));
	if (!tex) return false;
	if (!set(mode)) return false;

	LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

	struct _TRANS_LIT_TEX_VERTEX {
		D3DXVECTOR4 p;
		DWORD color;   // diffuse color
		float	u;
		float	v;
	} v[4];

	Int xpos, ypos, width, height;

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,tex);	//previously rendered frame inside this texture
	TheTacticalView->getOrigin(&xpos,&ypos);
	width=TheTacticalView->getWidth();
	height=TheTacticalView->getHeight();

	//bottom right
	v[0].p = D3DXVECTOR4( xpos+width-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[0].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[0].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top right
	v[1].p = D3DXVECTOR4( xpos+width-0.5f, ypos-0.5f, 0.0f, 1.0f );
	v[1].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[1].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	//bottom left
	v[2].p = D3DXVECTOR4(  xpos-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[2].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[2].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top left
	v[3].p = D3DXVECTOR4(  xpos-0.5f,  ypos-0.5f, 0.0f, 1.0f );
	v[3].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[3].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	v[0].color = 0xffffffff;
	v[1].color = 0xffffffff;
	v[2].color = 0xffffffff;
	v[3].color = 0xffffffff;

	//draw polygons like this is very inefficient but for only 2 triangles, it's
	//not worth bothering with index/vertex buffers.
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

	reset();
	return true;
}

Int ScreenDefaultFilter::set(FilterModes mode)
{
	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.
	DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueShader);
	DX8Wrapper::Set_Texture(0,nullptr);
	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);
	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

	return true;
}

void ScreenDefaultFilter::reset()
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,nullptr);	//previously rendered frame inside this texture
	DX8Wrapper::Invalidate_Cached_Render_States();
}

/*=========  ScreenBWFilter	=============================================================*/
///converts viewport to black & white.

Int ScreenBWFilter::m_fadeFrames;
Int ScreenBWFilter::m_curFadeFrame;
Real ScreenBWFilter::m_curFadeValue;
Int ScreenBWFilter::m_fadeDirection;

ScreenBWFilter screenBWFilter;
ScreenBWFilterDOT3 screenBWFilterDOT3;	//slower version for older cards without pixel shaders.

///List of different BW shader implementations in order of preference
W3DFilterInterface *ScreenBWFilterList[]=
{
	&screenBWFilter,
	&screenBWFilterDOT3,	//slower version for older cards without pixel shaders.
	nullptr
};

Int ScreenBWFilter::init()
{
	Int res;
	HRESULT hr;

	m_dwBWPixelShader = 0;
	m_curFadeFrame = 0;

	if (!W3DShaderManager::canRenderToTexture()) {
		// Have to be able to render to texture.
		return false;
	}

	if ((res=W3DShaderManager::getChipset()) != 0)
	{
		if (res >= DC_GENERIC_PIXEL_SHADER_1_1)
		{
			//this shader needs some assets that need to be loaded
			//shader decleration
			DWORD Declaration[]=
			{
				(D3DVSD_STREAM(0)),
				(D3DVSD_REG(0, D3DVSDT_FLOAT3)), // Position
				(D3DVSD_REG(1, D3DVSDT_D3DCOLOR)), // Diffuse
				(D3DVSD_REG(2, D3DVSDT_FLOAT2)), //  Texture Coordinates
				(D3DVSD_END())
			};

			// GeneralsX @bugfix BenderAI 13/02/2026 - Don't crash if monochrome.pso missing (optional effect)
			//Monochrome pixel shader.
			hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\monochrome.pso", &Declaration[0], 0, false, &m_dwBWPixelShader);
			if (FAILED(hr))
			{
				DEBUG_LOG(("W3DShaderManager: monochrome.pso not found, BW screen filter unavailable"));
				// Monochrome filter is optional - game can run without it
				return FALSE;
			}

			W3DFilters[FT_VIEW_BW_FILTER]=&screenBWFilter;
			DEBUG_LOG(("W3DShaderManager: BW screen filter enabled"));

			return TRUE;
		}
	}
	return FALSE;
}

Bool ScreenBWFilter::preRender(Bool &skipRender, CustomScenePassModes &scenePassMode)
{
	skipRender = false;
	W3DShaderManager::startRenderToTexture();
	return true;
}

Bool ScreenBWFilter::postRender(FilterModes mode, Coord2D &scrollDelta,Bool &doExtraRender)
{
	IDirect3DTexture8 * tex =	W3DShaderManager::endRenderToTexture();
	DEBUG_ASSERTCRASH(tex, ("Require rendered texture."));
	if (!tex) return false;
	if (!set(mode)) return false;

	LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

	struct _TRANS_LIT_TEX_VERTEX {
		D3DXVECTOR4 p;
		DWORD color;   // diffuse color
		float	u;
		float	v;
	} v[4];

	Int xpos, ypos, width, height;

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,tex);	//previously rendered frame inside this texture
	TheTacticalView->getOrigin(&xpos,&ypos);
	width=TheTacticalView->getWidth();
	height=TheTacticalView->getHeight();

	//bottom right
	v[0].p = D3DXVECTOR4( xpos+width-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[0].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[0].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top right
	v[1].p = D3DXVECTOR4( xpos+width-0.5f, ypos-0.5f, 0.0f, 1.0f );
	v[1].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[1].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	//bottom left
	v[2].p = D3DXVECTOR4(  xpos-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[2].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[2].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top left
	v[3].p = D3DXVECTOR4(  xpos-0.5f,  ypos-0.5f, 0.0f, 1.0f );
	v[3].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[3].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	v[0].color = 0xffffffff;
	v[1].color = 0xffffffff;
	v[2].color = 0xffffffff;
	v[3].color = 0xffffffff;

	//draw polygons like this is very inefficient but for only 2 triangles, it's
	//not worth bothering with index/vertex buffers.
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

	reset();
	return true;
}

Int ScreenBWFilter::set(FilterModes mode)
{
	HRESULT hr;

	if (mode > FM_NULL_MODE)
	{
		//rendering a quad with redirected rendering surface tinted by pixel shader

		if (m_fadeDirection > 0)
		{
			//turning effect on
			m_curFadeFrame++;
			Int fade = m_curFadeFrame;

			if (fade<m_fadeFrames)
			{
				m_curFadeValue = (Real)fade/(Real)m_fadeFrames;
			}
			else
			{
				m_curFadeFrame = 0;
				m_curFadeValue = 1.0f;
				m_fadeDirection = 0;
			}
		}
		else
		if (m_fadeDirection < 0)
		{
			//turning effect off
			m_curFadeFrame++;
			Int fade = m_curFadeFrame;
			if (fade<m_fadeFrames)
			{
				m_curFadeValue = 1.0f - (Real)fade/(Real)m_fadeFrames;
			}
			else
			{	m_curFadeValue = 0.0f;
				TheTacticalView->setViewFilterMode(FM_NULL_MODE);
				TheTacticalView->setViewFilter(FT_NULL_FILTER);
				m_curFadeFrame = 0;
				m_fadeDirection = 0;
			}
		}

		VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		DX8Wrapper::Set_Material(vmat);
		REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.
		DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueShader);
		DX8Wrapper::Set_Texture(0,nullptr);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		hr=DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBWPixelShader);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(0,   D3DXVECTOR4(0.3f, 0.59f, 0.11f, 1.0f), 1);

		D3DXVECTOR4	color(1.0f,1.0f,1.0f,1.0f);	//multiply color

		if (mode == FM_VIEW_BW_BLACK_AND_WHITE)
		{
			//back & white mode
			color.x=1.0f;
			color.y=1.0f;
			color.z=1.0f;
		}
		if (mode == FM_VIEW_BW_RED_AND_WHITE)
		{
			//red is on
			color.x = 1.0f;
			color.y = 0.0f;
			color.z = 0.0f;
			//inverse red is on
			//red is on
//			color.x = 0.0f;
//			color.y = 1.0f;
//			color.z = 1.0f;
		}
		if (mode == FM_VIEW_BW_GREEN_AND_WHITE)
		{
			color.x = 0.0f;
			color.y = 1.0f;
			color.z = 0.0f;
		}

		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(1,   color, 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(2,	D3DXVECTOR4(m_curFadeValue, m_curFadeValue, m_curFadeValue, 1.0f), 1);
/*		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(2,   D3DXVECTOR4(150.0f/255.0f, 150.0f/255.0f, 150.0f/255.0f, 0.0f), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(3,   D3DXVECTOR4((765.0f/450.0f)/3, (765.0f/450.0f)/3, (765.0f/450.0f)/3, 1.0f), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(4,   D3DXVECTOR4(0.5f, 0.5f, 0.5f, 0), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(5,   D3DXVECTOR4((60.0f)/255.0f, (60.0f)/255.0f, (60.0f)/255.0f, 0), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(6,   D3DXVECTOR4((157.0f)/255.0f, (157.0f)/255.0f, (157.0f)/255.0f, 0), 1);
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShaderConstant(7,   D3DXVECTOR4((30.0f)/255.0f, (30.0f)/255.0f, (30.0f)/255.0f, 0), 1);
*/
		return true;
	}
	return false;
}

void ScreenBWFilter::reset()
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,nullptr);	//previously rendered frame inside this texture
	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);	//turn off pixel shader
	DX8Wrapper::Invalidate_Cached_Render_States();
}

Int ScreenBWFilter::shutdown()
{
	if (m_dwBWPixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBWPixelShader);

	m_dwBWPixelShader=0;

	return TRUE;
}

/**Alternate version of the above filter which does not require pixel shaders - good for older cards*/
Int ScreenBWFilterDOT3::init()
{
	Int res;

	m_curFadeFrame = 0;

	if (!W3DShaderManager::canRenderToTexture()) {
		// Have to be able to render to texture.
		return false;
	}

	if ((res=W3DShaderManager::getChipset()) != 0)
	{
			W3DFilters[FT_VIEW_BW_FILTER]=&screenBWFilterDOT3;
			return TRUE;
	}
	return FALSE;
}

Bool ScreenBWFilterDOT3::preRender(Bool &skipRender, CustomScenePassModes &scenePassMode)
{
	skipRender = false;
	W3DShaderManager::startRenderToTexture();
	return true;
}

Bool ScreenBWFilterDOT3::postRender(FilterModes mode, Coord2D &scrollDelta,Bool &doExtraRender)
{
	IDirect3DTexture8 * tex =	W3DShaderManager::endRenderToTexture();
	DEBUG_ASSERTCRASH(tex, ("Require rendered texture."));
	if (!tex) return false;
	if (!set(mode)) return false;

	LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

	struct _TRANS_LIT_TEX_VERTEX {
		D3DXVECTOR4 p;
		DWORD color;   // diffuse color
		float	u;
		float	v;
	} v[4];

	Int xpos, ypos, width, height;

	TheTacticalView->getOrigin(&xpos,&ypos);
	width=TheTacticalView->getWidth();
	height=TheTacticalView->getHeight();

	//bottom right
	v[0].p = D3DXVECTOR4( xpos+width-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[0].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[0].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top right
	v[1].p = D3DXVECTOR4( xpos+width-0.5f, ypos-0.5f, 0.0f, 1.0f );
	v[1].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[1].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	//bottom left
	v[2].p = D3DXVECTOR4(  xpos-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[2].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[2].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top left
	v[3].p = D3DXVECTOR4(  xpos-0.5f,  ypos-0.5f, 0.0f, 1.0f );
	v[3].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[3].v = (Real)(ypos)/(Real)TheDisplay->getHeight();

	DWORD currentFade=(((Int)((1.0f-m_curFadeValue) * 255.0f))<<24) | 0x00ffffff;	//store alpha value

	v[0].color = currentFade;
	v[1].color = currentFade;
	v[2].color = currentFade;
	v[3].color = currentFade;

	//draw polygons like this is very inefficient but for only 2 triangles, it's
	//not worth bothering with index/vertex buffers.
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

	//Draw B&W version first
	if (DX8Wrapper::Get_Current_Caps()->Support_Dot3())
	{
		//Override W3D states with customizations for grayscale
		DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, 0x80A5CA8E);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG0, D3DTA_TFACTOR | D3DTA_ALPHAREPLICATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_TFACTOR | D3DTA_ALPHAREPLICATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP, D3DTOP_MULTIPLYADD);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_CURRENT);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP, D3DTOP_DOTPRODUCT3);
	}
	else
	{
		//doesn't have DOT3 blend mode so fake it another way.
		DX8Wrapper::Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, 0x60606060);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
	}

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,tex);	//previously rendered frame inside this texture

	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

	//Draw normal view blended by current fade level
	ShaderClass::Invalidate();	//reset DOT3 blend from above.
	ShaderClass shader=ShaderClass::_PresetAlphaShader;
	shader.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);
	DX8Wrapper::Set_Shader(shader);
	DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices
	//replace texture alpha with vertex alpha
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);

	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

	reset();
	return true;
}

Int ScreenBWFilterDOT3::set(FilterModes mode)
{
	if (mode > FM_NULL_MODE)
	{
		//rendering a quad with redirected rendering surface tinted by pixel shader

		if (m_fadeDirection > 0)
		{
			//turning effect on
			m_curFadeFrame++;
			Int fade = m_curFadeFrame;

			if (fade<m_fadeFrames)
			{
				m_curFadeValue = (Real)fade/(Real)m_fadeFrames;
			}
			else
			{
				m_curFadeFrame = 0;
				m_curFadeValue = 1.0f;
				m_fadeDirection = 0;
			}
		}
		else
		if (m_fadeDirection < 0)
		{
			//turning effect off
			m_curFadeFrame++;
			Int fade = m_curFadeFrame;
			if (fade<m_fadeFrames)
			{
				m_curFadeValue = 1.0f - (Real)fade/(Real)m_fadeFrames;
			}
			else
			{	m_curFadeValue = 0.0f;
				TheTacticalView->setViewFilterMode(FM_NULL_MODE);
				TheTacticalView->setViewFilter(FT_NULL_FILTER);
				m_curFadeFrame = 0;
				m_fadeDirection = 0;
			}
		}

		VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		DX8Wrapper::Set_Material(vmat);
		REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.
		DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueShader);
		DX8Wrapper::Set_Texture(0,nullptr);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		return true;
	}
	return false;
}

void ScreenBWFilterDOT3::reset()
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,nullptr);	//previously rendered frame inside this texture
	DX8Wrapper::Invalidate_Cached_Render_States();
}

Int ScreenBWFilterDOT3::shutdown()
{
	return TRUE;
}

/*=========  ScreenCrossFadeFilter	=============================================================*/
///Fades screen between 2 different views of the scene with both being visible at once.

Int ScreenCrossFadeFilter::m_fadeFrames;
Int ScreenCrossFadeFilter::m_curFadeFrame;
Real ScreenCrossFadeFilter::m_curFadeValue;
Int ScreenCrossFadeFilter::m_fadeDirection;
TextureClass *ScreenCrossFadeFilter::m_fadePatternTexture=nullptr;
Bool ScreenCrossFadeFilter::m_skipRender = FALSE;

ScreenCrossFadeFilter screenCrossFadeFilter;

///List of different BW shader implementations in order of preference
///@todo: Add a version that doesn't require pixel shader
W3DFilterInterface *ScreenCrossFadeFilterList[]=
{
	&screenCrossFadeFilter,
	nullptr
};

Int ScreenCrossFadeFilter::init()
{
	if (!TheDisplay)
		return FALSE;	//effect is useless without a view so no point initializing for the WB, etc.

	m_curFadeFrame = 0;

	if (!W3DShaderManager::canRenderToTexture())
		// Have to be able to render to texture.
		return FALSE;

	//Load an alpha mask texture that will mix foreground/background views.
	m_fadePatternTexture=WW3DAssetManager::Get_Instance()->Get_Texture("exmask_g.tga");
	if (!m_fadePatternTexture)
		return FALSE;
	m_fadePatternTexture->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
	m_fadePatternTexture->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_CLAMP);
	m_fadePatternTexture->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_NONE);

	W3DFilters[FT_VIEW_CROSSFADE]=&screenCrossFadeFilter;

	return TRUE;
}

Bool ScreenCrossFadeFilter::updateFadeLevel()
{
	if (m_fadeDirection > 0)
	{
		//turning effect on
		m_curFadeFrame++;
		Int fade = m_curFadeFrame;

		if (fade<m_fadeFrames)
		{
			m_curFadeValue = (Real)fade/(Real)m_fadeFrames;
		}
		else
		{
			m_curFadeFrame = 0;
			m_curFadeValue = 1.0f;
			m_fadeDirection = 0;
			return false;
		}
	}
	else
	if (m_fadeDirection < 0)
	{
		//turning effect off
		Int fade = m_curFadeFrame;
		if (fade<m_fadeFrames)
		{
			m_curFadeValue = 1.0f - (Real)fade/(Real)m_fadeFrames;
			m_curFadeFrame++;
		}
		else
		{	m_curFadeValue = 0.0f;
			TheTacticalView->setViewFilterMode(FM_NULL_MODE);
			TheTacticalView->setViewFilter(FT_NULL_FILTER);
			m_curFadeFrame = 0;
			m_fadeDirection = 0;
			return false;
		}
	}
	return true;
}

Bool ScreenCrossFadeFilter::preRender(Bool &skipRender, CustomScenePassModes &scenePassMode)
{
	if (updateFadeLevel())
	{
		//if fade has not completed
		W3DShaderManager::startRenderToTexture();
		scenePassMode=SCENE_PASS_ALPHA_MASK;
		skipRender = false;
		m_skipRender=true;	//tell the postRender function not to draw into framebuffer yet.
		return true;
	}
	//fade must have completed
	return true;
}

Bool ScreenCrossFadeFilter::postRender(FilterModes mode, Coord2D &scrollDelta,Bool &doExtraRender)
{
	IDirect3DTexture8 * tex;

	if (m_skipRender)
	{
		//don't render anything to frame buffer because we still need to draw the new scene
		//that we're fading into.  Okay to render on the next call.
		m_skipRender = false;
		doExtraRender = TRUE;
		tex =	W3DShaderManager::endRenderToTexture();
		return true;
	}

	tex=W3DShaderManager::getRenderTexture();

	DEBUG_ASSERTCRASH(tex, ("Require last rendered texture."));
	if (!tex) return false;
	if (!set(mode)) return false;

	LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

	struct _TRANS_LIT_TEX_VERTEX {
		D3DXVECTOR4 p;
		DWORD color;   // diffuse color
		float	u;
		float	v;
		float	u1;
		float	v1;
	} v[4];

	Int xpos, ypos, width, height;
	Real radius = 0.0f;

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,tex);	//previously rendered frame inside this texture
	if (mode == FM_VIEW_CROSSFADE_CIRCLE)
	{	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1,m_fadePatternTexture->Peek_D3D_Texture());
		//Use the current fade level to scale the mask texture, for other modes the texture
		//comes pre-scaled so doesn't require uv scaling.
		radius = (1.0f-m_curFadeValue)*2.0f;
		if (radius <= 0)
			radius = 0.01f;
		radius = 0.5f/radius;
	}

	TheTacticalView->getOrigin(&xpos,&ypos);
	width=TheTacticalView->getWidth();
	height=TheTacticalView->getHeight();

/*	Real radius = (1.0f-m_curFadeValue);
	if (radius <= 0)
		radius = 0.01f;
	radius = 25.0f-radius*24.75f;
*/
	//bottom right
	v[0].p = D3DXVECTOR4( xpos+width-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[0].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[0].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	v[0].u1 = 0.5f+radius;	v[0].v1 = 0.5f+radius;
	//top right
	v[1].p = D3DXVECTOR4( xpos+width-0.5f, ypos-0.5f, 0.0f, 1.0f );
	v[1].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[1].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	v[1].u1 = 0.5f+radius;	v[1].v1 = 0.5f-radius;
	//bottom left
	v[2].p = D3DXVECTOR4(  xpos-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[2].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[2].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	v[2].u1 = 0.5f-radius;	v[2].v1 = 0.5f+radius;
	//top left
	v[3].p = D3DXVECTOR4(  xpos-0.5f,  ypos-0.5f, 0.0f, 1.0f );
	v[3].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[3].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	v[3].u1 = 0.5f-radius;	v[3].v1 = 0.5f-radius;

	DWORD diffuse = 0xffffffff;//((Int)((m_curFadeValue) * 255.0f) << 24) | 0x00ffffff;	//store alpha value in vertex diffuse

	v[0].color = diffuse;
	v[1].color = diffuse;
	v[2].color = diffuse;
	v[3].color = diffuse;

	//draw polygons like this is very inefficient but for only 2 triangles, it's
	//not worth bothering with index/vertex buffers.
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2);

//		m_pDev->SetTextureStageState(0,D3DTSS_MAGFILTER,D3DTEXF_POINT);
//		m_pDev->SetTextureStageState(0,D3DTSS_MINFILTER,D3DTEXF_POINT);

	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

	reset();
	return true;
}

Int ScreenCrossFadeFilter::set(FilterModes mode)
{
	if (mode > FM_NULL_MODE)
	{
		//rendering a quad with redirected rendering surface
		VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		DX8Wrapper::Set_Material(vmat);
		REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);
		DX8Wrapper::Set_Texture(0,nullptr);
		DX8Wrapper::Set_Texture(1,nullptr);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

		if (mode == FM_VIEW_CROSSFADE_CIRCLE)
		{
			//cross-fading using circle mask stored in stage 1
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG2, D3DTA_CURRENT );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, 1 );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_MIPFILTER, D3DTEXF_NONE);
		}

		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);

		return true;
	}
	return false;
}

void ScreenCrossFadeFilter::reset()
{
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,nullptr);	//previously rendered frame inside this texture
	DX8Wrapper::Invalidate_Cached_Render_States();
}

Int ScreenCrossFadeFilter::shutdown()
{
	REF_PTR_RELEASE(m_fadePatternTexture);

	return TRUE;
}

/*=========  ScreenMotionBlurFilter	=============================================================*/
///applies motion blur to viewport.

ScreenMotionBlurFilter screenMotionBlurFilter;

Coord3D ScreenMotionBlurFilter::m_zoomToPos;
Bool ScreenMotionBlurFilter::m_zoomToValid = false;

ScreenMotionBlurFilter::ScreenMotionBlurFilter():
m_decrement(false),
m_maxCount(0),
m_lastFrame(0),
m_skipRender(false)
{
}
///List of different motion blur implementations in order of preference
W3DFilterInterface *ScreenMotionBlurFilterList[]=
{
	&screenMotionBlurFilter,
	nullptr
};

Int ScreenMotionBlurFilter::init()
{
	if (!W3DShaderManager::canRenderToTexture()) {
		// Have to be able to render to texture.
		return false;
	}
	W3DFilters[FT_VIEW_MOTION_BLUR_FILTER]=this;
	return true;
}

Bool ScreenMotionBlurFilter::preRender(Bool &skipRender, CustomScenePassModes &scenePassMode)
{
	skipRender = m_skipRender;
	W3DShaderManager::startRenderToTexture();
	return true;
}

Bool ScreenMotionBlurFilter::postRender(FilterModes mode, Coord2D &scrollDelta,Bool &doExtraRender)
{
	IDirect3DTexture8 * tex =	W3DShaderManager::endRenderToTexture();
	DEBUG_ASSERTCRASH(tex, ("Require rendered texture."));
	if (!tex) return false;
	if (!set(mode)) return false;

	LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

	Bool continueEffect = true;
	struct _TRANS_LIT_TEX_VERTEX {
		D3DXVECTOR4 p;
		DWORD color;   // diffuse color
		float	u;
		float	v;
	} v[4];

	Int xpos, ypos, width, height;

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,tex);	//previously rendered frame inside this texture
	TheTacticalView->getOrigin(&xpos,&ypos);
	width=TheTacticalView->getWidth();
	height=TheTacticalView->getHeight();

	//bottom right
	v[0].p = D3DXVECTOR4( xpos+width-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[0].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[0].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top right
	v[1].p = D3DXVECTOR4( xpos+width-0.5f, ypos-0.5f, 0.0f, 1.0f );
	v[1].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[1].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	//bottom left
	v[2].p = D3DXVECTOR4(  xpos-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[2].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[2].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top left
	v[3].p = D3DXVECTOR4(  xpos-0.5f,  ypos-0.5f, 0.0f, 1.0f );
	v[3].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[3].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	v[0].color = 0xffffffff;
	v[1].color = 0xffffffff;
	v[2].color = 0xffffffff;
	v[3].color = 0xffffffff;


	if (m_additive) {
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_ONE);
	} else {
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
	}
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,false);
	//draw polygons like this is very inefficient but for only 2 triangles, it's
	//not worth bothering with index/vertex buffers.
	DX8Wrapper::Apply_Render_State_Changes();
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

	Coord2D center;
	center.x = 0.5f;
	center.y = 0.5f;
	Bool pan = false;
	if (mode>=FM_VIEW_MB_PAN_ALPHA) {
		Real len = sqrt(scrollDelta.x*scrollDelta.x + scrollDelta.y*scrollDelta.y);
		//center.x += 0.5f * (scrollDelta.x/len);
		center.y -= 0.5f; // * (scrollDelta.y/len);
		m_decrement = false;
		m_maxCount = (len*200*m_panFactor/(Real)DEFAULT_PAN_FACTOR);
		if (m_maxCount<m_panFactor/2)
			m_maxCount = m_panFactor/2;
		if (m_maxCount>m_panFactor)
			m_maxCount=m_panFactor;
		pan = true;
		m_priorDelta = scrollDelta;
	} else if (mode == FM_VIEW_MB_END_PAN_ALPHA) {
		Real len = sqrt(m_priorDelta.x*m_priorDelta.x + m_priorDelta.y*m_priorDelta.y);
		center.x += 0.5f * (m_priorDelta.x/len);
		center.y -= 0.5f * (m_priorDelta.y/len);
		m_decrement = false;
		m_maxCount--;
		if (m_maxCount<2) {
			continueEffect = false;
		}
		pan = true;
	}


	m_skipRender = false;
	if (!pan && m_lastFrame != TheGameLogic->getFrame()) {
		if (m_decrement) {
			m_maxCount-=COUNT_STEP;
			if (m_maxCount<1) {
				m_decrement = false;
				continueEffect = false;
			}	else {
				m_skipRender = true;
			}
		} else {
			m_maxCount+=COUNT_STEP;
			if (m_maxCount>=MAX_COUNT) {
				m_decrement = true;
				if (m_doZoomTo && m_zoomToValid) {
					TheTacticalView->lookAt(&m_zoomToPos);
				} else {
					continueEffect = false;
				}
			}	else {
				m_skipRender = true;
			}
		}
	}
	Int	 i, j;
	if (!pan) {
		for (i=0; i<4; i++) {
			Real factor = 1.0f - (m_maxCount/(Real)MAX_COUNT)*0.90f;
			factor = sqrt(factor);
			v[i].u = ((v[i].u-center.x)*factor) + center.x;
			v[i].v = ((v[i].v-center.y)*factor) + center.y;
		}
	}
	pDev->SetTextureStageState(0,D3DTSS_ALPHAARG1, D3DTA_CURRENT);
	pDev->SetTextureStageState(0,D3DTSS_ALPHAARG2, D3DTA_TEXTURE);
	pDev->SetTextureStageState(0,D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,true);

	DX8Wrapper::Apply_Render_State_Changes();
	{
		Int limit = m_maxCount;
		if (m_maxCount>30) limit = 30;
		for (j=0; j<limit; j++) {
			for (i=0; i<4; i++) {
				Real factor = 0.99f;
				if (m_additive) factor = 0.98f;
				Int alpha = 0x15;
				if (m_additive) {
					alpha = 0x09;
					if (m_maxCount>limit) {
						alpha += (m_maxCount-limit)/5;
					}
					if (m_maxCount==MAX_COUNT) alpha += 60;
				}
				v[i].color = (alpha<<24)|0x00ffffff; //
				if (pan) {
					v[i].u = ((v[i].u-center.x)*(factor+.006)) + center.x;
					v[i].v = ((v[i].v-center.y)*factor) + center.y;
				} else {
					v[i].u = ((v[i].u-center.x)*factor) + center.x;
					v[i].v = ((v[i].v-center.y)*factor) + center.y;
				}
			}
			pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

		}
	}
	m_lastFrame = TheGameLogic->getFrame();
	if (pan){
		m_skipRender = false;
	}
	reset();
	if (!continueEffect) {
		m_zoomToValid = false;
	}
	return continueEffect;
}

Bool ScreenMotionBlurFilter::setup(FilterModes mode)
{

	m_additive = false;

	if (mode == FM_VIEW_MB_IN_AND_OUT_SATURATE ||
			mode == FM_VIEW_MB_IN_SATURATE ||
			mode == FM_VIEW_MB_OUT_SATURATE) {
		m_additive = true;
	}

	m_doZoomTo = false;
	if (mode == FM_VIEW_MB_IN_AND_OUT_SATURATE ||
			mode == FM_VIEW_MB_IN_AND_OUT_ALPHA ) {
		m_doZoomTo = true;
	}
	if (mode >= FM_VIEW_MB_PAN_ALPHA)	{
		m_panFactor = (int)mode - FM_VIEW_MB_PAN_ALPHA;
		if (m_panFactor<1) m_panFactor = DEFAULT_PAN_FACTOR;
	}
	m_skipRender = false;
	if (mode != FM_VIEW_MB_END_PAN_ALPHA)
		m_maxCount = 0;
	m_decrement = false;
	m_skipRender = false;
	switch (mode) {
		case FM_VIEW_MB_OUT_SATURATE:
		case FM_VIEW_MB_OUT_ALPHA:
			m_maxCount = MAX_COUNT;
			m_decrement = TRUE;
			break;
	}
	return true;
}

Int ScreenMotionBlurFilter::set(FilterModes mode)
{
	if (mode > FM_NULL_MODE)
	{
		//rendering a quad with redirected rendering surface motion blurred

		VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		DX8Wrapper::Set_Material(vmat);
		REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.
		DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueShader);
		DX8Wrapper::Set_Texture(0,nullptr);
		DX8Wrapper::Set_Texture(1,nullptr);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_ALWAYS);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices
	}
	return TRUE;
}

void ScreenMotionBlurFilter::reset()
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0,nullptr);	//previously rendered frame inside this texture
	DX8Wrapper::Invalidate_Cached_Render_States();
}

Int ScreenMotionBlurFilter::shutdown()
{
	return TRUE;
}

/*===========================================================================================*/
/*=========      Shroud Shaders	=============================================================*/
/*===========================================================================================*/

///Shroud layer rendering shader
// GeneralsX @feature dhaap 08/12/2026 ModernShroud: pixel shader for the stage-0 shroud pass (ShroudModernPS). The
// vertex side stays fixed function (texgen uv -> TEXCOORD0); only the PS handle of this program is used, never
// DX8Wrapper::Set_Program, so the VS bytecode below is a placeholder. The program registry still releases / recreates the
// handle on device reset and GX_DEV shader hot reload.
static ShaderProgramClass* s_shroudModernProgram = nullptr;
static Bool s_shroudModernActive = FALSE;

// Binds ShroudModernPS + its constants and switches the blend to scene * mult + smoke. FALSE: keep fixed function.
Bool W3DShaderManager::s_shroudTerrainPass = FALSE;	// GeneralsX @bugfix dhaap 12/12/2026

static void shroudModernConstants(W3DShroud* shroud, float c16[4], float c17[4], float c18[4])
{
	// Levels the texels hold (W3DShroud::setShroudLevel: level * ShroudColor, clear = 255 forced to white)
	const RGBColor& col = TheGlobalData->m_shroudColor;
	const Real cmax = max(col.red, max(col.green, col.blue));
	const Real lvShroud = (Real)TheGlobalData->m_shroudAlpha / 255.0f * cmax;
	const Real lvFog = (Real)TheGlobalData->m_fogAlpha / 255.0f * cmax;
	const Real lvClear = TheGlobalData->m_clearAlpha >= 255 ? 1.0f : (Real)TheGlobalData->m_clearAlpha / 255.0f * cmax;

	// Tuning (dev override GX_SHROUD=erosion,edgeWidth,smokeBrightness,smokeContrast)
	static Bool s_tuned = FALSE;
	static float s_erosion = 1.0f, s_edge = 0.36f, s_smoke = 0.14f, s_contrast = 0.85f;
	if (!s_tuned)
	{
		s_tuned = TRUE;
		if (const char* env = getenv("GX_SHROUD"))
			sscanf(env, "%f,%f,%f,%f", &s_erosion, &s_edge, &s_smoke, &s_contrast);
		s_edge = max(0.05f, min(0.4f, s_edge));
	}

	// Smoke: dark blue-grey, defined in display (sRGB) space. The HDR scene target stores the same encoding, so no conversion
	// GeneralsX @bugfix dhaap 24/12/2026 it was converted to linear there (black mist), hidden by the haze drawn over it
	const float smoke[3] = { s_smoke * 0.86f, s_smoke * 0.92f, s_smoke * 1.05f };

	const float timeSec = (float)(WW3D::Get_Sync_Time() % 3600000u) / 1000.0f;	// paused-aware, wraps hourly
	const float a[4] = { (float)shroud->getTextureWidth(), (float)shroud->getTextureHeight(), timeSec, s_erosion };
	const float b[4] = { smoke[0], smoke[1], smoke[2], s_contrast };
	const float c[4] = { lvShroud, lvFog, lvClear, s_edge };
	memcpy(c16, a, sizeof(a));
	memcpy(c17, b, sizeof(b));
	memcpy(c18, c, sizeof(c));
}

static Bool installModernShroudPS(W3DShroud* shroud)
{
	if (!TheGlobalData || !TheGlobalData->isModernShroud() || !DX8Wrapper::Supports_SM3() || shroud == nullptr)
		return FALSE;
#if defined(RTS_DEBUG)
	if (TheGlobalData->m_fogOfWarOn)
		return FALSE;
#endif
	if (s_shroudModernProgram == nullptr)
		s_shroudModernProgram = ShaderProgramClass::Create("ShroudModern", W3DShaderBytecode::FullscreenQuad, W3DShaderBytecode::ShroudModernPS);
	const DWORD ps = s_shroudModernProgram ? s_shroudModernProgram->Get_PS_Handle() : 0;
	if (ps == 0)
		return FALSE;

	DX8Wrapper::Clear_Program();	// fixed-function VS (no-op when no SM3 program is bound)
	DX8Wrapper::Invalidate_Shader_Cache();	// water passes set the PS through the raw device
	DX8Wrapper::Set_Pixel_Shader(ps);

	float c16[4], c17[4], c18[4];
	shroudModernConstants(shroud, c16, c17, c18);
	DX8Wrapper::Set_Pixel_Shader_Constant(SM3_PS_FEATURE_BASE, c16, 1);
	DX8Wrapper::Set_Pixel_Shader_Constant(SM3_PS_FEATURE_BASE + 1, c17, 1);
	DX8Wrapper::Set_Pixel_Shader_Constant(SM3_PS_FEATURE_BASE + 2, c18, 1);

	// GeneralsX @feature dhaap 12/12/2026 cloud shadows / ModernCloudGaps suppressed under the fog of war (ShroudModernPS c19-c20):
	// shroud uv -> world xy as the texture matrix in ShroudTextureShader::set, and the sun's share of the flat-ground light
	// (TerrainSM3PS light model with the SunStrength balance), so the cloud factor can be divided out of fogged ground.
	{
		float c19[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		float c20[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		if (W3DShaderManager::s_shroudTerrainPass && SunShadowMapClass::Is_Cloud_Shadow() && TheTerrainRenderObject != nullptr && TheTerrainRenderObject->getMap() != nullptr)
		{
			c19[0] = shroud->getCellWidth() * shroud->getTextureWidth();
			c19[1] = shroud->getCellHeight() * shroud->getTextureHeight();
			c19[2] = (float)shroud->getDrawOriginX() - shroud->getCellWidth();
			c19[3] = (float)shroud->getDrawOriginY() - shroud->getCellHeight();
			const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
			const Real len = sqrtf(lp.x * lp.x + lp.y * lp.y + lp.z * lp.z);
			const Real ndl = len > 1e-4f ? max(0.0f, -lp.z / len) : 0.0f;
			const RGBColor &d = TheGlobalData->m_terrainDiffuse[0];
			const RGBColor &a = TheGlobalData->m_terrainAmbient[0];
			const Vector3 &ss = SunShadowMapClass::Get_Sun_Scale();
			const Vector3 &as = SunShadowMapClass::Get_Ambient_Scale();
			const Real sun = (0.3f * d.red + 0.59f * d.green + 0.11f * d.blue) * (0.3f * ss.X + 0.59f * ss.Y + 0.11f * ss.Z) * ndl;
			const Real amb = (0.3f * a.red + 0.59f * a.green + 0.11f * a.blue) * (0.3f * as.X + 0.59f * as.Y + 0.11f * as.Z);
			static Real s_share = -1.0f;
			if (s_share < 0.0f)
			{
				s_share = 0.8f;	// measured best (fogged ground on/off ratio std 0.126 -> 0.070, mean 0.995, at the noise floor)
				if (const char *e = getenv("GX_CLOUDFOG"))	// dev: scale of the suppression (0 = off)
					sscanf(e, "%f", &s_share);
			}
			static Int s_shareTick = 0;
			if (const char *f = getenv("GX_CLOUDFOG_FILE"))	// dev: same value from a file, re-read every 60 passes
				if ((s_shareTick++ % 60) == 0)
					if (FILE *fp = fopen(f, "r"))
					{
						if (fscanf(fp, "%f", &s_share) != 1)
							s_share = 0.8f;
						fclose(fp);
					}
			c20[0] = (sun + amb > 1e-3f) ? s_share * sun / (sun + amb) : 0.0f;
			// ground height of the cloud lookup (the pass has no per-pixel height): the terrain under the view centre
			if (TheTacticalView != nullptr)
			{
				const Coord3D &vp = TheTacticalView->getPosition();
				c20[1] = TheTerrainRenderObject->getHeightMapHeight(vp.x, vp.y, nullptr);
			}
			SunShadowMapClass::Apply_Cloud_Shadow();
		}
		static Int s_cfLog = 0;
		if (s_cfLog < 3 && getenv("GX_CLOUDFOG_LOG"))
		{
			++s_cfLog;
			fprintf(stderr, "[CLOUDFOG] cloud %d share %.2f map (%.0f %.0f %.0f %.0f)\n", (int)SunShadowMapClass::Is_Cloud_Shadow(), c20[0], c19[0], c19[1], c19[2], c19[3]);
		}
		DX8Wrapper::Set_Pixel_Shader_Constant(SM3_PS_FEATURE_BASE + 3, c19, 1);
		DX8Wrapper::Set_Pixel_Shader_Constant(SM3_PS_FEATURE_BASE + 4, c20, 1);
	}

	// scene * mult + smoke (PS: rgb = premultiplied smoke, a = 1 - mult); keep the target's alpha
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	return TRUE;
}

static void uninstallModernShroudPS()
{
	DX8Wrapper::Set_Pixel_Shader(0);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
	ShaderClass::Invalidate();	// blend states were changed behind ShaderClass
}

// GeneralsX @bugfix dhaap 24/12/2026 once per scene: the same fog of war for the MeshLit material program (ShroudObject.hlsli)
void W3DShaderManager::publishObjectShroud()
{
	W3DShroud *shroud = TheTerrainRenderObject ? TheTerrainRenderObject->getShroud() : nullptr;
	TextureClass *tex = shroud ? shroud->getShroudTexture() : nullptr;
	static const Bool s_old = getenv("GX_OLDGHOST") != nullptr;	// dev: the look before the fix
	Bool on = tex != nullptr && !s_old && TheGlobalData && TheGlobalData->isModernShroud() && DX8Wrapper::Supports_SM3();
#if defined(RTS_DEBUG)
	on = on && !TheGlobalData->m_fogOfWarOn;
#endif
	if (!on || TheTerrainRenderObject->getMap() == nullptr)
	{
		DX8MeshRendererClass::Set_Object_Shroud(nullptr, nullptr);
		return;
	}
	float c16[4], c17[4], c18[4];
	shroudModernConstants(shroud, c16, c17, c18);
	const float p[20] = {
		1.0f, 1.0f / (shroud->getCellWidth() * c16[0]), 1.0f / (shroud->getCellHeight() * c16[1]), 0.0f,
		shroud->getCellWidth() - (float)shroud->getDrawOriginX(), shroud->getCellHeight() - (float)shroud->getDrawOriginY(), c16[0], c16[1],
		c16[2], c16[3], c18[3], c17[3],
		c18[0], c18[1], c18[2], 0.0f,
		c17[0], c17[1], c17[2], 0.0f };
	DX8MeshRendererClass::Set_Object_Shroud(tex->Peek_D3D_Base_Texture(), p);
}

class ShroudTextureShader : public W3DShaderInterface
{
	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	Int m_stageOfSet;
} shroudTextureShader;

///List of different shroud shader implementations in order of preference
W3DShaderInterface *ShroudShaderList[]=
{
	&shroudTextureShader,
	nullptr
};

//#define SHROUD_STRETCH_FACTOR	(1.0f/MAP_XY_FACTOR)	//1 texel per heightmap cell width

Int ShroudTextureShader::init()
{
	W3DShaders[W3DShaderManager::ST_SHROUD_TEXTURE]=&shroudTextureShader;
	W3DShadersPassCount[W3DShaderManager::ST_SHROUD_TEXTURE]=1;

	// GeneralsX @bugfix dhaap 09/12/2026 ModernShroud pre-warm: create the pixel shader at device init instead of on the
	// first shroud draw in the match. The DXSO -> SPIR-V translation then happens during start-up, and once the shroud
	// pass registers its fixed-function vertex shaders on the first frame, DXVK's state cache compiles every cached
	// (vertex shader, ShroudModernPS) pipeline on its worker threads instead of one by one on the render thread.
	if (TheGlobalData && TheGlobalData->isModernShroud() && DX8Wrapper::Supports_SM3() && s_shroudModernProgram == nullptr)
	{
		s_shroudModernProgram = ShaderProgramClass::Create("ShroudModern", W3DShaderBytecode::FullscreenQuad, W3DShaderBytecode::ShroudModernPS);
		if (s_shroudModernProgram)
			s_shroudModernProgram->Get_PS_Handle();
	}

	return TRUE;
}

//Setup a texture projection in the given stage that applies our shroud.
Int ShroudTextureShader::set(Int stage)
{
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.
	DX8Wrapper::Set_Texture(stage, W3DShaderManager::getShaderTexture(0));	//shroud always stored in texture 0

	if (stage == 0)
	{
#if defined(RTS_DEBUG)
	if (TheGlobalData && TheGlobalData->m_fogOfWarOn)
		DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaSpriteShader);
	else
		DX8Wrapper::Set_Shader(ShaderClass::_PresetMultiplicativeSpriteShader);
#else
	DX8Wrapper::Set_Shader(ShaderClass::_PresetMultiplicativeSpriteShader);
#endif
	}
	DX8Wrapper::Apply_Render_State_Changes();

	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_EQUAL);

	//We need to scale so shroud texel stretches over one full terrain cell.  Each texel
	//is 1/128 the size of full texture. (assuming 128x128 vid-mem texture).
	W3DShroud *shroud;
	if ((shroud=TheTerrainRenderObject->getShroud()) != nullptr)
	{	///@todo: All this code really only need to be done once per camera/view.  Find a way to optimize it out.
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		D3DXMATRIX scale,offset;

		//We need to make all world coordinates be relative to the heightmap data origin since that
		//is where the shroud begins.

		float xoffset = 0;
		float yoffset = 0;
		Real width=shroud->getCellWidth();
		Real height=shroud->getCellHeight();

		if (TheTerrainRenderObject->getMap())
		{
			//subtract origin position from all coordinates.  Origin is shifted by 1 cell width/height to allow for unused border texels.
			xoffset = -(float)shroud->getDrawOriginX() + width;
			yoffset = -(float)shroud->getDrawOriginY() + height;
		}

		D3DXMatrixTranslation(&offset, xoffset, yoffset,0);

		width = 1.0f/(width*shroud->getTextureWidth());
		height = 1.0f/(height*shroud->getTextureHeight());
		D3DXMatrixScaling(&scale, width, height, 1);
		*((D3DXMATRIX*)&curView) = (inv * offset) * scale;
		DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+stage), curView);
	}
	// GeneralsX @feature dhaap 08/12/2026 ModernShroud: the stand-alone shroud pass (stage 0) gets ShroudModernPS
	s_shroudModernActive = (stage == 0) && installModernShroudPS(shroud);
	m_stageOfSet=stage;
	return TRUE;
}

void ShroudTextureShader::reset()
{
	// GeneralsX @feature dhaap 08/12/2026 ModernShroud
	if (s_shroudModernActive)
	{
		s_shroudModernActive = FALSE;
		uninstallModernShroudPS();
	}
	DX8Wrapper::Set_Texture(m_stageOfSet,nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Texture_Stage_State(m_stageOfSet,  D3DTSS_TEXCOORDINDEX, m_stageOfSet);
	DX8Wrapper::Set_DX8_Texture_Stage_State(m_stageOfSet,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
}

///Shroud layer rendering shader
class FlatShroudTextureShader : public W3DShaderInterface
{
	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	Int m_stageOfSet;
} flatShroudTextureShader;

///List of different shroud shader implementations in order of preference
W3DShaderInterface *FlatShroudShaderList[]=
{
	&flatShroudTextureShader,
	nullptr
};

//#define SHROUD_STRETCH_FACTOR	(1.0f/MAP_XY_FACTOR)	//1 texel per heightmap cell width

Int FlatShroudTextureShader::init()
{
	W3DShaders[W3DShaderManager::ST_FLAT_SHROUD_TEXTURE]=&flatShroudTextureShader;
	W3DShadersPassCount[W3DShaderManager::ST_FLAT_SHROUD_TEXTURE]=1;

	return TRUE;
}

//Setup a texture projection in the given stage that applies our shroud.
Int FlatShroudTextureShader::set(Int stage)
{
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	if (stage < 2)
		DX8Wrapper::Set_Texture(stage, W3DShaderManager::getShaderTexture(stage));
	else	//stages larger than 1 are not supported by W3D so set them directly
		DX8Wrapper::Set_DX8_Texture(stage, W3DShaderManager::getShaderTexture(stage)->Peek_D3D_Texture());

	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLORARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLORARG2, D3DTA_CURRENT );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLOROP,   D3DTOP_MODULATE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
	//DX8Wrapper::Apply_Render_State_Changes();

	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

	//We need to scale so shroud texel stretches over one full terrain cell.  Each texel
	//is 1/128 the size of full texture. (assuming 128x128 vid-mem texture).
	W3DShroud *shroud;
	if ((shroud=TheTerrainRenderObject->getShroud()) != nullptr)
	{	///@todo: All this code really only need to be done once per camera/view.  Find a way to optimize it out.
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		D3DXMATRIX scale,offset;

		//We need to make all world coordinates be relative to the heightmap data origin since that
		//is where the shroud begins.

		float xoffset = 0;
		float yoffset = 0;
		Real width=shroud->getCellWidth();
		Real height=shroud->getCellHeight();

		if (TheTerrainRenderObject->getMap())
		{
			//subtract origin position from all coordinates.  Origin is shifted by 1 cell width/height to allow for unused border texels.
			xoffset = -(float)shroud->getDrawOriginX() + width;
			yoffset = -(float)shroud->getDrawOriginY() + height;
		}

		D3DXMatrixTranslation(&offset, xoffset, yoffset,0);

		width = 1.0f/(width*shroud->getTextureWidth());
		height = 1.0f/(height*shroud->getTextureHeight());
		D3DXMatrixScaling(&scale, width, height, 1);
		*((D3DXMATRIX*)&curView) = (inv * offset) * scale;
		DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+stage), curView);
	}
	m_stageOfSet=stage;
	return TRUE;
}

void FlatShroudTextureShader::reset()
{
	if (m_stageOfSet < MAX_TEXTURE_STAGES)
		DX8Wrapper::Set_Texture(m_stageOfSet,nullptr);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Texture_Stage_State(m_stageOfSet,  D3DTSS_TEXCOORDINDEX, m_stageOfSet);
	DX8Wrapper::Set_DX8_Texture_Stage_State(m_stageOfSet,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
}

///Mask layer rendering shader
class MaskTextureShader : public W3DShaderInterface
{
	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
} maskTextureShader;

///List of different shroud shader implementations in order of preference
W3DShaderInterface *MaskShaderList[]=
{
	&maskTextureShader,
	nullptr
};

Int MaskTextureShader::init()
{
	W3DShaders[W3DShaderManager::ST_MASK_TEXTURE]=&maskTextureShader;
	W3DShadersPassCount[W3DShaderManager::ST_MASK_TEXTURE]=1;

	return TRUE;
}

Int MaskTextureShader::set(Int pass)
{
	Real fadeLevel=ScreenCrossFadeFilter::getCurrentFadeValue();

	//Use the current fade level to scale the mask texture
	Real radius = (1.0f-fadeLevel)*2.0f;
	if (radius <= 0)
		radius = 0.01f;
	radius = 0.5f/radius;

	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.

	//For now we're always going to project the texture coming from the crossfade effect
	DX8Wrapper::Set_Texture(0, ScreenCrossFadeFilter::getCurrentMaskTexture());
	ShaderClass shader=ShaderClass::_PresetOpaqueShader;
	shader.Set_Primary_Gradient(ShaderClass::GRADIENT_DISABLE);
	DX8Wrapper::Set_Shader(shader);
	DX8Wrapper::Apply_Render_State_Changes();

	Matrix4x4 curView;
	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

	D3DXMATRIX inv;
	float det;

	//Get inverse view matrix so we can transform camera space points back to world space
	D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

	D3DXMATRIX scale,offset,offsetTextureCenter;
	Coord3D centerPos;
	centerPos.zero();

	//Find center of projection (this should be returned from some other filter, etc. but
	//for now assume terrain location at center of screen.
	if (TheTacticalView)
	{	Int xpos,ypos;

		TheTacticalView->getOrigin(&xpos,&ypos);

		ICoord2D screenPos;
		screenPos.x=(Real)TheTacticalView->getWidth()*0.5f;
		screenPos.y=(Real)TheTacticalView->getHeight()*0.5f;
		TheTacticalView->screenToTerrain(&screenPos,&centerPos);
	}

	D3DXMatrixTranslation(&offset, -centerPos.x, -centerPos.y,0);

	D3DXMatrixTranslation(&offsetTextureCenter, 0.5f, 0.5f, 0);	//shift coordinates so center of projection falls at uv 0.5,0.5

	Real worldTexelWidth=(1.0f-fadeLevel)*25.0f;	//9 worked well for circle but weird shape requires more stretch to cover.
	Real worldTexelHeight=(1.0f-fadeLevel)*25.0f;

	///@todo: Fix this to work with non 128x128 textures.
	if (worldTexelWidth != 0 && worldTexelHeight != 0)
	{
		Real widthScale = 1.0f/(worldTexelWidth*128.0f);
		Real heightScale = 1.0f/(worldTexelHeight*128.0f);
		D3DXMatrixScaling(&scale, widthScale, heightScale, 1);
		*((D3DXMATRIX*)&curView) = ((inv * offset) * scale)*offsetTextureCenter;
	}
	else
	{
		D3DXMatrixScaling(&scale, 0, 0, 1);	//scaling by 0 will set uv coordinates to 0,0
		*((D3DXMATRIX*)&curView) = ((inv * offset) * scale);
	}

	DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE0, curView);

	return TRUE;
}

void MaskTextureShader::reset()
{
	DX8Wrapper::Set_Texture(0,nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, 0);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
}

/*===========================================================================================*/
/*=========      Terrain Shaders	=========================================================*/
/*===========================================================================================*/

///regular terrain shader that should work on all multi-texture video cards (slowest version)
class TerrainShader2Stage : public W3DShaderInterface
{
public:
	float m_xSlidePerSecond ;	 ///< How far the clouds move per second.
	float m_ySlidePerSecond ;	 ///< How far the clouds move per second.
	float m_xOffset;
	float m_yOffset;

	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.

	void updateCloud();
	void updateNoise1 (D3DXMATRIX *destMatrix,D3DXMATRIX *curViewInverse, Bool doUpdate=true);	///<generate the uv coordinates for Noise1 (i.e clouds)
	void updateNoise2 (D3DXMATRIX *destMatrix,D3DXMATRIX *curViewInverse, Bool doUpdate=true);	///<generate the uv coordinates for Noise2 (i.e lightmap)
} terrainShader2Stage;

///regular terrain shader that should work on all multi-texture video cards (slowest version)
class FlatTerrainShader2Stage : public W3DShaderInterface
{
public:
	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
} flatTerrainShader2Stage;

///regular terrain shader that should work on all multi-texture video cards (slowest version)
class FlatTerrainShaderPixelShader : public W3DShaderInterface
{
public:
	DWORD					m_dwBasePixelShader;	///<handle to terrain D3D pixel shader
	DWORD					m_dwBaseNoise1PixelShader;	///<handle to terrain/single noise D3D pixel shader
	DWORD					m_dwBaseNoise2PixelShader;	///<handle to terrain/double noise D3D pixel shader
	DWORD					m_dwBase0PixelShader;	///<handle to terrain only pixel shader
	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	virtual Int shutdown() override;			///<release resources used by shader
} flatTerrainShaderPixelShader;

///8 stage terrain shader which only works on certain Nvidia cards.
class TerrainShader8Stage : public W3DShaderInterface
{
	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	virtual Int init() override;			///<perform any one time initialization and validation
} terrainShader8Stage;

//Offsets into constant register pool used by vertex shader
#define CV_WORLDVIEWPROJ_0	0	//4 vectors for transform of world->clip space.

///Pixel shader based terrain shader - fastest method for the newest cards.
class TerrainShaderPixelShader : public W3DShaderInterface
{
	DWORD					m_dwBasePixelShader;	///<handle to terrain D3D pixel shader
	DWORD					m_dwBaseNoise1PixelShader;	///<handle to terrain/single noise D3D pixel shader
	DWORD					m_dwBaseNoise2PixelShader;	///<handle to terrain/double noise D3D pixel shader

	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual Int shutdown() override;			///<release resources used by shader
} terrainShaderPixelShader;

///List of different terrain shader implementations in order of preference
W3DShaderInterface *TerrainShaderList[]=
{
	&terrainShaderPixelShader,
	&terrainShader8Stage,
	&terrainShader2Stage,
	nullptr
};

///List of different terrain shader implementations in order of preference
W3DShaderInterface *FlatTerrainShaderList[]=
{
	&flatTerrainShaderPixelShader,
	&flatTerrainShader2Stage,
	nullptr
};

Int TerrainShader2Stage::init()
{
	//initialize settings for uv animated clouds
	m_xSlidePerSecond = -0.02f;
	m_ySlidePerSecond =  1.50f * m_xSlidePerSecond;
	m_xOffset = 0;
	m_yOffset = 0;

	//no special device validation needed - anything in our min spec should handle this.

	W3DShaders[W3DShaderManager::ST_TERRAIN_BASE]=&terrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE]=2;
	W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE1]=&terrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE1]=3;
	W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE2]=&terrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE2]=3;
	W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE12]=&terrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE12]=3;

	return TRUE;
}

void TerrainShader2Stage::reset()
{
	ShaderClass::Invalidate();

	//Free references to textures
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);
}

void TerrainShader2Stage::updateCloud()
{
	// GeneralsX @bugfix dhaap 25/12/2026 GraphicsMaster: an extra drawing of the world in the same frame (reflection capture face, warm-up pass)
	// must not move the clouds on: they jumped at every capture and ran ahead of the stock look
	static const Bool s_stopped = getenv("GX_SAME_ANIM") != nullptr;	// dev: comparable runs, see animobj.cpp
	if (s_stopped || W3DPostProcess::isEnvCapturing() || GraphicsMaster::isWarmPass())
		return;
	const float frame_time = GXDevShaders::Is_Frozen() ? 0.0f : WW3D::Get_Logic_Frame_Time_Seconds();	// GeneralsX @feature dhaap 08/12/2026 GXDevControl freeze
	m_xOffset += m_xSlidePerSecond * frame_time;
	m_yOffset += m_ySlidePerSecond * frame_time;

	// This moves offsets towards zero when smaller -1.0 or larger 1.0
	m_xOffset -= (Int)m_xOffset;
	m_yOffset -= (Int)m_yOffset;
}

void TerrainShader2Stage::updateNoise1(D3DXMATRIX *destMatrix,D3DXMATRIX *curViewInverse, Bool doUpdate)
{
	#define STRETCH_FACTOR ((float)(1/(63.0*MAP_XY_FACTOR/2))) /* covers 63/2 tiles */

	D3DXMATRIX scale;

	D3DXMatrixScaling(&scale, STRETCH_FACTOR, STRETCH_FACTOR,1);
	*destMatrix = *curViewInverse * scale;

	D3DXMATRIX offset;
	D3DXMatrixTranslation(&offset, m_xOffset, m_yOffset,0);
	*destMatrix *= offset;
}

void TerrainShader2Stage::updateNoise2(D3DXMATRIX *destMatrix,D3DXMATRIX *curViewInverse, Bool doUpdate)
{

	D3DXMATRIX scale;

	D3DXMatrixScaling(&scale, STRETCH_FACTOR, STRETCH_FACTOR,1);
	*destMatrix = *curViewInverse * scale;
}

Int TerrainShader2Stage::set(Int pass)
{
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	DX8Wrapper::Apply_Render_State_Changes();

	if (TheGlobalData && (TheGlobalData->m_bilinearTerrainTex || TheGlobalData->m_trilinearTerrainTex)) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	}
	if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	}

	switch (pass)
	{
		case 0:
			DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture());
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

			// Modulate the diffuse color with the texture as lighting comes from diffuse.
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0 );
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,false);
			break;
		case 1:
			DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(1)->Peek_D3D_Texture());
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

			// Modulate the diffuse color with the texture as lighting comes from diffuse.
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 1 );
			// Blend the result using the alpha. (came from diffuse mod texture)
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,true);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
			// Disable stage 2.
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
			break;
		case 2:
			// Noise/cloud pass
			Matrix4x4 curView;
			DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

			//these states apply to all noise/cloud combination passes
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_SELECTARG1 );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
			// Two output coordinates are used.
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

			//blend into frame buffer
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,true);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_DESTCOLOR);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_ZERO);

			D3DXMATRIX inv;
			float det;
			D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

			if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_TERRAIN_BASE_NOISE12)
			{
				//setup cloud pass
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());

				updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE0, curView);
				//clouds always need bilinear filtering
				DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

				//setup noise pass
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());

				updateNoise2((D3DXMATRIX*)&curView,&inv);
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, curView);
				//noise always needs point/linear filtering.  Why point!?
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
				// Two output coordinates are used.
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
			}
			else
			{
				//only 1 noise or cloud texture
				// Now setup the texture pipeline.
				if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_TERRAIN_BASE_NOISE1)
				{
					//setup cloud pass
					DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());
					updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
					DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
					DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				}
				else
				{
					//setup noise pass
					DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
					updateNoise2((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				}

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE0, curView);
			}
			break;
	}

	return TRUE;
}

Int TerrainShader8Stage::init()
{
	ChipsetType res;

	//this shader will also use the 2Stage shader for some of the passes so initialize it too.
	if (terrainShader2Stage.init() && (res=W3DShaderManager::getChipset()) >= DC_TNT && res <= DC_GEFORCE2)
	{
		W3DShaders[W3DShaderManager::ST_TERRAIN_BASE]=&terrainShader8Stage;
		W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE]=1;
		W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE1]=&terrainShader8Stage;
		W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE1]=2;
		W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE2]=&terrainShader8Stage;
		W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE2]=2;
		W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE12]=&terrainShader8Stage;
		W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE12]=2;
		return TRUE;
	}

	return FALSE;
}

Int TerrainShader8Stage::set(Int pass)
{
	if (pass == 0)
	{
		//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
		DX8Wrapper::Apply_Render_State_Changes();

		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

		if (TheGlobalData && (TheGlobalData->m_bilinearTerrainTex || TheGlobalData->m_trilinearTerrainTex)) {
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		} else {
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		}
		if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex) {
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		} else {
			DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		}

		DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture());
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, W3DShaderManager::getShaderTexture(1)->Peek_D3D_Texture());

		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);

		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP, D3DTOP_ADD);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, 1);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_DIFFUSE | D3DTA_COMPLEMENT | D3DTA_ALPHAREPLICATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_ADD);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG1, D3DTA_TFACTOR | D3DTA_COMPLEMENT);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);

		DX8Wrapper::Set_DX8_Texture(2, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLOROP, D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXCOORDINDEX, 2);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLORARG2, D3DTA_TEXTURE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAOP,   D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);

		DX8Wrapper::Set_DX8_Texture(3, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXCOORDINDEX, 3);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_COLORARG1, D3DTA_DIFFUSE | 0 | D3DTA_ALPHAREPLICATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG1);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);

		DX8Wrapper::Set_DX8_Texture(4, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_COLOROP, D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_TEXCOORDINDEX, 4);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_COLORARG1, D3DTA_CURRENT);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_ALPHAOP,   D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_ALPHAARG1, D3DTA_CURRENT);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);

		DX8Wrapper::Set_DX8_Texture(5, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_COLOROP, D3DTOP_ADD);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_TEXCOORDINDEX, 5);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_ALPHAOP,   D3DTOP_ADD);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_ALPHAARG1, D3DTA_TFACTOR | D3DTA_COMPLEMENT);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 5, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);

		DX8Wrapper::Set_DX8_Texture(6, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_COLOROP, D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_TEXCOORDINDEX, 6);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_COLORARG1, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_COLORARG2, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_ALPHAOP,   D3DTOP_MODULATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 6, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);

		DX8Wrapper::Set_DX8_Texture(7, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_TEXCOORDINDEX, 7);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_COLORARG1, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_COLORARG2, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG1);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 7, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);
	}
	else
	{
		//setup cloud noise/pass
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLOROP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_COLOROP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		DX8Wrapper::Invalidate_Cached_Render_States();

		terrainShader2Stage.set(2);
	}
	return TRUE;
}

void TerrainShader8Stage::reset()
{
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_COLOROP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_COLOROP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_COLOROP, D3DTOP_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 4, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);
	DX8Wrapper::Invalidate_Cached_Render_States();
}

Int TerrainShaderPixelShader::shutdown()
{
	if (m_dwBasePixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBasePixelShader);

	if (m_dwBaseNoise1PixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBaseNoise1PixelShader);

	if (m_dwBaseNoise2PixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBaseNoise2PixelShader);

	m_dwBasePixelShader=0;
	m_dwBaseNoise1PixelShader=0;
	m_dwBaseNoise2PixelShader=0;

	return TRUE;
}

Int TerrainShaderPixelShader::init()
{
	Int res;
#ifdef DISABLE_PIXEL_SHADERS
	return false;
#endif
	//this shader will also use the 2Stage shader for some of the passes so initialize it too.
	if (terrainShader2Stage.init() && (res=W3DShaderManager::getChipset()) >= DC_GENERIC_PIXEL_SHADER_1_1)
	{
		if (res >= DC_GENERIC_PIXEL_SHADER_1_1)
		{
			//this shader needs some assets that need to be loaded
			//shader decleration
			DWORD Declaration[]=
			{
				(D3DVSD_STREAM(0)),
				(D3DVSD_REG(0, D3DVSDT_FLOAT3)), // Position
				(D3DVSD_REG(1, D3DVSDT_D3DCOLOR)), // Diffuse
				(D3DVSD_REG(2, D3DVSDT_FLOAT2)), //  Texture Coordinates
				(D3DVSD_REG(3, D3DVSDT_FLOAT2)), //  Texture Coordinates
				(D3DVSD_END())
			};

			// GeneralsX @bugfix BenderAI 13/02/2026 - Graceful fallback when pixel shader files don't exist
			// Try to load pixel shaders, but don't fail if files are missing - just use 2-stage fallback
			Bool pixelShadersAvailable = TRUE;

			//base version which doesn't apply any noise textures.
			HRESULT hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\terrain.pso", &Declaration[0], 0, false, &m_dwBasePixelShader);
			if (FAILED(hr))
			{
				DEBUG_LOG(("W3DShaderManager: terrain.pso not found, using 2-stage fallback"));
				pixelShadersAvailable = FALSE;
			}

			//version which blends 1 noise texture.
			if (pixelShadersAvailable)
			{
				hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\terrainnoise.pso", &Declaration[0], 0, false, &m_dwBaseNoise1PixelShader);
				if (FAILED(hr))
				{
					DEBUG_LOG(("W3DShaderManager: terrainnoise.pso not found, using 2-stage fallback"));
					pixelShadersAvailable = FALSE;
				}
			}

			//version which blends 2 noise textures.
			if (pixelShadersAvailable)
			{
				hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\terrainnoise2.pso", &Declaration[0], 0, false, &m_dwBaseNoise2PixelShader);
				if (FAILED(hr))
				{
					DEBUG_LOG(("W3DShaderManager: terrainnoise2.pso not found, using 2-stage fallback"));
					pixelShadersAvailable = FALSE;
				}
			}

			// Only set pixel shader mode if ALL shaders loaded successfully
			if (pixelShadersAvailable)
			{
				W3DShaders[W3DShaderManager::ST_TERRAIN_BASE]=&terrainShaderPixelShader;
				W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE1]=&terrainShaderPixelShader;
				W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE2]=&terrainShaderPixelShader;
				W3DShaders[W3DShaderManager::ST_TERRAIN_BASE_NOISE12]=&terrainShaderPixelShader;
				W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE]=1;
				W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE1]=1;
				W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE2]=1;
				W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_BASE_NOISE12]=1;
				DEBUG_LOG(("W3DShaderManager: Using pixel shader path for terrain"));
			}
			else
			{
				DEBUG_LOG(("W3DShaderManager: Falling back to 2-stage shader for terrain (pixel shaders unavailable)"));
			}
			// GeneralsX @bugfix BenderAI 13/02/2026 - Always return TRUE if 2-stage shader initialized
			return TRUE;
		}
	}
	return FALSE;
}

Int TerrainShaderPixelShader::set(Int pass)
{
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	DX8Wrapper::Apply_Render_State_Changes();

	//setup base pass
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture());
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, W3DShaderManager::getShaderTexture(1)->Peek_D3D_Texture());

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

	//tell pixel shader which UV set to use for each stage
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0 );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, 1 );

	if (TheGlobalData && (TheGlobalData->m_bilinearTerrainTex || TheGlobalData->m_trilinearTerrainTex)) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	}
	if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	}

	if (W3DShaderManager::getCurrentShader() >= W3DShaderManager::ST_TERRAIN_BASE_NOISE1)
	{
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

		if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_TERRAIN_BASE_NOISE12)
		{
			//full shader
			DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
			DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
			DX8Wrapper::_Get_D3D_Device8()->SetTexture(2, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());
			DX8Wrapper::_Get_D3D_Device8()->SetTexture(3, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
			DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBaseNoise2PixelShader);

			DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

			DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MINFILTER, D3DTEXF_POINT);
			DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

			terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
			DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, curView);

			terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
			DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE3, curView);

			DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
			// Two output coordinates are used.
			DX8Wrapper::Set_DX8_Texture_Stage_State(3,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
		}
		else
		{
			//single noise texture shader
			DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBaseNoise1PixelShader);

			if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_TERRAIN_BASE_NOISE1)
			{
				//cloud map
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(2, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());
				terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
				DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			}
			else
			{
				//light map
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(2, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
				terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
				DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MINFILTER, D3DTEXF_POINT);
				DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			}
			DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, curView);
		}
	}
	else
	{
		//just base texturing
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBasePixelShader);
	}

	return TRUE;
}

void TerrainShaderPixelShader::reset()
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(2,nullptr);	//release reference to any texture
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(3,nullptr);	//release reference to any texture

	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);	//turn off pixel shader

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|2);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|3);


	DX8Wrapper::Invalidate_Cached_Render_States();
}

/*=========  SM3 terrain shader (ModernTerrainShader)  ======================================*/
// GeneralsX @feature dhaap 27/11/2026 ST_TERRAIN_SM3: Shader Model 3 base terrain pass.
//
// Pass 0: fixed-function, depth only (colour writes off). The depth buffer therefore holds exactly the
//         depth the fixed-function terrain passes produce, so the shroud / heat-vision passes that later
//         redraw these triangles with D3DCMP_EQUAL keep working whatever the shader compiler does.
// Pass 1: one SM3 colour pass (TerrainSM3VS/TerrainSM3PS), depth test LESSEQUAL with a tiny bias towards
//         the camera and no depth writes: tile atlas + blend edge (as terrain.pso), per-pixel lighting from
//         a smooth normal (normal map built here from the height map), cloud shadows, light map, fog.
// The CPU keeps baking the vertex lighting (dynamic lights, underwater fade): the pixel shader rescales it
// by (per-pixel static light / interpolated per-vertex static light), see TerrainSM3PS.ps_3_0.hlsl.
class TerrainShaderSM3 : public W3DShaderInterface
{
public:
	TerrainShaderSM3() : m_program(nullptr), m_shadowProgram(nullptr), m_slopesProgram(nullptr), m_slopesShadowProgram(nullptr), m_modulateProgram(nullptr), m_hdrPrograms(), m_gbufPrograms(), m_normalTex(nullptr), m_map(nullptr), m_width(0), m_height(0),
		m_texWidth(0), m_texHeight(0), m_heights(nullptr), m_cloud(false), m_lightMap(false), m_savedColorWrite(0)
	{
		clearMaterialSlots();	// GeneralsX @bugfix dhaap 26/12/2026 the env probe can draw terrain before the material library is loaded
	}

	virtual Int set(Int pass) override;
	virtual void reset() override;
	virtual Int init() override;
	virtual Int shutdown() override;

	Bool isUsable();
	void setLayers(Bool cloud, Bool lightMap) { m_cloud = cloud; m_lightMap = lightMap; }
	Bool drawModulate(TextureClass *texture, UnsignedInt fvf, UnsignedShort startIndex, UnsignedShort polygonCount,
		UnsignedShort minVertexIndex, UnsignedShort vertexCount, Real alphaRef);
	void setRoadMaterial(const char *texturePath);	///< GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials

private:
	Bool updateNormalMap(WorldHeightMap *map);
	void releaseNormalMap();
	Bool writeNormalRows(const UnsignedByte *data, Int y0, Int y1);
	void setPixelPass();
	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: PBR material sets (s9-s14) + material id map of the atlas (s15)
	enum { TMAT_SLOTS = 6 };
	Bool loadMaterials();
	IDirect3DTexture8 *loadRawTexture(const char *path);
	Bool updateMaterialIdMap(WorldHeightMap *map);
	void releaseMaterialIdMap();
	void setMaterialConstants(Bool on, const Matrix4x4 &view);

	ShaderProgramClass *m_program;
	ShaderProgramClass *m_shadowProgram;	///< GeneralsX @feature dhaap 27/11/2026 TerrainSM3VS + TerrainSM3ShadowPS
	ShaderProgramClass *m_slopesProgram;		///< GeneralsX @feature dhaap 30/11/2026 TerrainSM3VS + TerrainSM3SlopesPS (ModernTerrainSlopes)
	ShaderProgramClass *m_slopesShadowProgram;	///< GeneralsX @feature dhaap 30/11/2026 TerrainSM3VS + TerrainSM3SlopesShadowPS
	ShaderProgramClass *m_modulateProgram;	///< GeneralsX @feature dhaap 29/11/2026 ShadowModulateVS + ShadowModulatePS
	ShaderProgramClass *m_hdrPrograms[4];	///< GeneralsX @feature dhaap 07/12/2026 ModernHDR linear-light twins: (slopes ? 2 : 0) + shadowed
	ShaderProgramClass *getHDRProgram(int idx);
	ShaderProgramClass *m_gbufPrograms[8];	///< GeneralsX @feature dhaap 07/12/2026 ModernGBuffer twins: (hdr ? 4 : 0) + (slopes ? 2 : 0) + shadowed
	ShaderProgramClass *getGBufProgram(int idx);
	IDirect3DTexture8 *m_normalTex;	///< one texel per height map vertex, rgb = normal*0.5+0.5
	WorldHeightMap *m_map;			///< map the normal texture was built for
	Int m_width;
	Int m_height;
	Int m_texWidth;					///< real size of m_normalTex (D3DX may round up to a power of two)
	Int m_texHeight;
	UnsignedByte *m_heights;		///< copy of the heights the normal texture was built from
	Bool m_cloud;
	Bool m_lightMap;
	DWORD m_savedColorWrite;
	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials (zero-initialised: terrainShaderSM3 has static storage)
	// Global library of material sets (gxtm_materials.txt "# set" lines, textures loaded on first use); per map the
	// TMAT_SLOTS sets covering the most tile area are bound to s9-s14 (selectMaterials).
	struct MatSet
	{
		std::string name;
		Real rough;
		Bool sand;
		Bool tried;
		std::string fallback;	///< set used instead when this one gets no slot on a map ("-" = none)
		IDirect3DTexture8 *tex;	///< gxtm_<name>.dds (uncompressed A8R8G8B8 + mips): R luma detail, GB normal xy, A height
	};
	struct MatEntry
	{
		Int set;
		Real gain;
		Real replace;			///< 0 = detail on the original colour, 1 = the set's structure replaces the tile (mean colour kept)
		UnsignedByte rgb[3];	///< mean colour of the original tile / road texture (gamma)
	};
	IDirect3DTexture8 *getSetTexture(Int set);
	void getTuning(Real *tm);
	std::vector<MatSet> m_matLib;
	std::map<std::string, MatEntry> m_matTable;	///< terrain type (lower case) -> entry
	std::map<std::string, MatEntry> m_roadTable;	///< road texture (lower case, no extension) -> entry
	void clearMaterialSlots() { for (Int i = 0; i < TMAT_SLOTS; ++i) m_slotSet[i] = -1; m_snowMap = FALSE; }
	Bool validSet(Int set) const { return set >= 0 && set < (Int)m_matLib.size(); }
	Int m_slotSet[TMAT_SLOTS];				///< library set bound to each slot for the current map (-1 = none)
	Bool m_snowMap;							///< a snow set is bound (GeneralsX @feature dhaap 26/12/2026 snow patches)
	Int m_matState;							///< 0 = not loaded yet, 1 = ready, -1 = unavailable (missing archive)
	IDirect3DTexture8 *m_matIdTex;			///< one texel per 8x8 atlas pixels, two halves: top R = (slot + 1) * 32,
											///< G = detail gain * 127.5, B = albedo replace; bottom = mean tile colour
	WorldHeightMap *m_matIdMap;
	Int m_matIdAtlasH;
	Int m_matIdClasses;
	Int m_matIdW;
	Int m_matIdH;							///< height of one half
	Bool m_matBound;
	const MatEntry *m_roadMat;				///< material of the road type being drawn (drawModulate), or null
	// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: per-map cell map (s5) + warp permission in the alpha of
	// the normal map, see updateBorderMap / TerrainBorders.hlsli
	enum { BORDER_REACH = 3 };	///< cells the border warp may move the blend mask at most
	Bool updateBorderMap(WorldHeightMap *map);
	void releaseBorderMap();
	void setBorderConstants(Bool on);
	static const Real *borderTuning();
	Bool isNaturalClass(const char *className);
	IDirect3DTexture8 *m_borderTex;			///< width x 2 height texels: top = base layer of the cell, bottom = blend layer
	WorldHeightMap *m_borderMap;			///< map the cell map was built for (also set after a failed build)
	Int m_borderAtlasH;
	Int m_borderClasses;
	Int m_borderTexW;
	Int m_borderTexH;
	std::vector<UnsignedByte> m_borderPerm;	///< per height map vertex: how far the border warp may reach (0 = keep the original)
} terrainShaderSM3;

W3DShaderInterface *TerrainSM3ShaderList[]=
{
	&terrainShaderSM3,
	nullptr
};

Int TerrainShaderSM3::init()
{
	// Device independent: handles are created lazily (and only succeed on the SM3 DXVK path).
	if (m_program == nullptr)
		m_program = ShaderProgramClass::Create("TerrainSM3", W3DShaderBytecode::TerrainSM3VS, W3DShaderBytecode::TerrainSM3PS);
	if (m_shadowProgram == nullptr)
		m_shadowProgram = ShaderProgramClass::Create("TerrainSM3Shadow", W3DShaderBytecode::TerrainSM3VS, W3DShaderBytecode::TerrainSM3ShadowPS);
	if (m_slopesProgram == nullptr)	// GeneralsX @feature dhaap 30/11/2026 ModernTerrainSlopes variants
		m_slopesProgram = ShaderProgramClass::Create("TerrainSM3Slopes", W3DShaderBytecode::TerrainSM3VS, W3DShaderBytecode::TerrainSM3SlopesPS);
	if (m_slopesShadowProgram == nullptr)
		m_slopesShadowProgram = ShaderProgramClass::Create("TerrainSM3SlopesShadow", W3DShaderBytecode::TerrainSM3VS, W3DShaderBytecode::TerrainSM3SlopesShadowPS);
	if (m_modulateProgram == nullptr)	// GeneralsX @feature dhaap 29/11/2026 roads/bridges/blend tiles sun shadow pass
		m_modulateProgram = ShaderProgramClass::Create("ShadowModulate", W3DShaderBytecode::ShadowModulateVS, W3DShaderBytecode::ShadowModulatePS);
	W3DShaders[W3DShaderManager::ST_TERRAIN_SM3]=&terrainShaderSM3;
	W3DShadersPassCount[W3DShaderManager::ST_TERRAIN_SM3]=2;
	return TRUE;
}

Int TerrainShaderSM3::shutdown()
{
	releaseNormalMap();
	releaseMaterialIdMap();	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials
	for (size_t i = 0; i < m_matLib.size(); ++i)
		SAFE_RELEASE(m_matLib[i].tex);
	m_matLib.clear();
	clearMaterialSlots();
	m_matTable.clear();
	m_roadTable.clear();
	m_roadMat = nullptr;
	m_matState = 0;
	REF_PTR_RELEASE(m_program);
	REF_PTR_RELEASE(m_shadowProgram);
	REF_PTR_RELEASE(m_slopesProgram);
	REF_PTR_RELEASE(m_slopesShadowProgram);
	REF_PTR_RELEASE(m_modulateProgram);
	for (int i = 0; i < 4; ++i)	// GeneralsX @feature dhaap 07/12/2026 ModernHDR
		REF_PTR_RELEASE(m_hdrPrograms[i]);
	for (int i = 0; i < 8; ++i)	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer
		REF_PTR_RELEASE(m_gbufPrograms[i]);
	return TRUE;
}

// GeneralsX @feature dhaap 07/12/2026 ModernHDR: TerrainSM3 programs with HDR_LINEAR (lighting in linear light, atlas s0/s1 read with sRGB
// decode); created on first use, null when unusable (the caller keeps the gamma program, whose output is the same encoding)
ShaderProgramClass *TerrainShaderSM3::getHDRProgram(int idx)
{
	if (m_hdrPrograms[idx] == nullptr)
	{
		static const char *const names[4] = { "TerrainSM3HDR", "TerrainSM3ShadowHDR", "TerrainSM3SlopesHDR", "TerrainSM3SlopesShadowHDR" };
		static const DWORD *const pss[4] = { W3DShaderBytecode::TerrainSM3HDRPS, W3DShaderBytecode::TerrainSM3ShadowHDRPS,
			W3DShaderBytecode::TerrainSM3SlopesHDRPS, W3DShaderBytecode::TerrainSM3SlopesShadowHDRPS };
		m_hdrPrograms[idx] = ShaderProgramClass::Create(names[idx], W3DShaderBytecode::TerrainSM3VS, pss[idx]);
		if (m_hdrPrograms[idx] != nullptr)
			m_hdrPrograms[idx]->Set_SRGB_Mask((1u << 0) | (1u << 1));	// atlas base + blend tiles; cloud / light / normal maps stay raw
	}
	ShaderProgramClass *p = m_hdrPrograms[idx];
	if (p == nullptr || p->Has_Failed() || p->Get_VS_Handle(DX8_VERTEX_FORMAT) == 0 || p->Get_PS_Handle() == 0)
		return nullptr;
	return p;
}

// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: TerrainSM3 twins that also write the G-buffer (GBUF_OUT); null when unusable
ShaderProgramClass *TerrainShaderSM3::getGBufProgram(int idx)
{
	if (m_gbufPrograms[idx] == nullptr)
	{
		static const char *const names[8] = { "TerrainSM3GBuf", "TerrainSM3ShadowGBuf", "TerrainSM3SlopesGBuf", "TerrainSM3SlopesShadowGBuf",
			"TerrainSM3HDRGBuf", "TerrainSM3ShadowHDRGBuf", "TerrainSM3SlopesHDRGBuf", "TerrainSM3SlopesShadowHDRGBuf" };
		static const DWORD *const pss[8] = { W3DShaderBytecode::TerrainSM3GBufPS, W3DShaderBytecode::TerrainSM3ShadowGBufPS,
			W3DShaderBytecode::TerrainSM3SlopesGBufPS, W3DShaderBytecode::TerrainSM3SlopesShadowGBufPS,
			W3DShaderBytecode::TerrainSM3HDRGBufPS, W3DShaderBytecode::TerrainSM3ShadowHDRGBufPS,
			W3DShaderBytecode::TerrainSM3SlopesHDRGBufPS, W3DShaderBytecode::TerrainSM3SlopesShadowHDRGBufPS };
		m_gbufPrograms[idx] = ShaderProgramClass::Create(names[idx], W3DShaderBytecode::TerrainSM3VS, pss[idx]);
		if (m_gbufPrograms[idx] != nullptr)
		{
			m_gbufPrograms[idx]->Set_GBuffer_Writer(true);
			if (idx >= 4)
				m_gbufPrograms[idx]->Set_SRGB_Mask((1u << 0) | (1u << 1));
		}
	}
	ShaderProgramClass *p = m_gbufPrograms[idx];
	if (p == nullptr || p->Has_Failed() || p->Get_VS_Handle(DX8_VERTEX_FORMAT) == 0 || p->Get_PS_Handle() == 0)
		return nullptr;
	return p;
}

void TerrainShaderSM3::releaseNormalMap()
{
	releaseBorderMap();	// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders (same size, permission in the normal map alpha)
	SAFE_RELEASE(m_normalTex);
	delete [] m_heights;
	m_heights = nullptr;
	m_map = nullptr;
	m_width = 0;
	m_height = 0;
	m_texWidth = 0;
	m_texHeight = 0;
}

Bool TerrainShaderSM3::isUsable()
{
	if (!TheGlobalData || !TheGlobalData->isModernTerrainShader() || !DX8Wrapper::Supports_SM3())
		return FALSE;
	if (m_program == nullptr || m_program->Has_Failed() || TheTerrainRenderObject == nullptr)
		return FALSE;
	if (W3DShaderManager::getShaderTexture(0) == nullptr || W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture() == nullptr)
		return FALSE;
	// Create the device shaders now rather than in the middle of the pass, so a failure falls back cleanly.
	if (m_program->Get_VS_Handle(DX8_VERTEX_FORMAT) == 0 || m_program->Get_PS_Handle() == 0)
		return FALSE;
	return updateNormalMap(TheTerrainRenderObject->getMap());
}

/** Writes the normals of height map rows [y0,y1] into the normal texture. Same normal as
	HeightMapRenderObjClass::updateVB: central differences, neighbours clamped to the map. */
Bool TerrainShaderSM3::writeNormalRows(const UnsignedByte *data, Int y0, Int y1)
{
	RECT rect;
	rect.left = 0;
	rect.right = m_width;
	rect.top = y0;
	rect.bottom = y1 + 1;
	D3DLOCKED_RECT locked;
	if (FAILED(m_normalTex->LockRect(0, &locked, &rect, 0)) || locked.pBits == nullptr)
		return FALSE;

	const Real a = 2.0f * MAP_XY_FACTOR;	// l2r.x and n2f.y
	for (Int y = y0; y <= y1; y++)
	{
		DWORD *dst = (DWORD *)((UnsignedByte *)locked.pBits + (y - y0) * locked.Pitch);
		const Int yn = (y > 0) ? y - 1 : 0;
		const Int yp = (y < m_height - 1) ? y + 1 : m_height - 1;
		for (Int x = 0; x < m_width; x++)
		{
			const Int xn = (x > 0) ? x - 1 : 0;
			const Int xp = (x < m_width - 1) ? x + 1 : m_width - 1;
			const Real dzx = MAP_HEIGHT_SCALE * ((Real)data[xp + y * m_width] - (Real)data[xn + y * m_width]);
			const Real dzy = MAP_HEIGHT_SCALE * ((Real)data[x + yp * m_width] - (Real)data[x + yn * m_width]);
			// cross((a,0,dzx), (0,a,dzy))
			Vector3 n(-dzx * a, -a * dzy, a * a);
			n.Normalize();
			const Int r = WWMath::Clamp_Int((Int)(n.X * 127.5f + 128.0f), 0, 255);
			const Int g = WWMath::Clamp_Int((Int)(n.Y * 127.5f + 128.0f), 0, 255);
			const Int b = WWMath::Clamp_Int((Int)(n.Z * 127.5f + 128.0f), 0, 255);
			// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: alpha = warp permission of this vertex (0 without a cell map)
			const DWORD perm = ((Int)m_borderPerm.size() == m_width * m_height) ? m_borderPerm[x + y * m_width] : 0u;
			dst[x] = (perm << 24) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
		}
	}
	m_normalTex->UnlockRect(0);
	return TRUE;
}

/** Keeps the normal texture in sync with the height map: rebuilt on a new map, otherwise only the rows
	whose heights changed (seismic deformation, editor) are rewritten. */
Bool TerrainShaderSM3::updateNormalMap(WorldHeightMap *map)
{
	if (map == nullptr)
		return FALSE;
	const UnsignedByte *data = map->getDataPtr();
	const Int width = map->getXExtent();
	const Int height = map->getYExtent();
	if (data == nullptr || width < 2 || height < 2)
		return FALSE;

	if (m_normalTex == nullptr || map != m_map || width != m_width || height != m_height)
	{
		releaseNormalMap();
		m_normalTex = DX8Wrapper::_Create_DX8_Texture(width, height, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1, D3DPOOL_MANAGED);
		if (m_normalTex == nullptr)
			return FALSE;
		// GeneralsX @bugfix dhaap 27/11/2026 D3DX may substitute the format or round the size up to a power of
		// two: writeNormalRows writes 32-bit texels and the shader needs the real texel size.
		D3DSURFACE_DESC desc;
		if (FAILED(m_normalTex->GetLevelDesc(0, &desc)) || (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_X8R8G8B8)
			|| (Int)desc.Width < width || (Int)desc.Height < height)
		{
			releaseNormalMap();
			return FALSE;
		}
		m_texWidth = (Int)desc.Width;
		m_texHeight = (Int)desc.Height;
		m_width = width;
		m_height = height;
		m_heights = NEW UnsignedByte[width * height];
		memcpy(m_heights, data, width * height);
		if (!writeNormalRows(data, 0, height - 1))
		{
			releaseNormalMap();
			return FALSE;
		}
		m_map = map;
		return TRUE;
	}

	Int firstRow = -1;
	Int lastRow = -1;
	for (Int y = 0; y < height; y++)
	{
		if (memcmp(m_heights + y * width, data + y * width, width) != 0)
		{
			if (firstRow < 0)
				firstRow = y;
			lastRow = y;
		}
	}
	if (firstRow >= 0)
	{
		memcpy(m_heights + firstRow * width, data + firstRow * width, (lastRow - firstRow + 1) * width);
		// A height change moves the normals of the neighbouring rows too.
		const Int y0 = (firstRow > 0) ? firstRow - 1 : 0;
		const Int y1 = (lastRow < height - 1) ? lastRow + 1 : height - 1;
		if (!writeNormalRows(data, y0, y1))
			return FALSE;
	}
	return TRUE;
}

static void setTerrainAtlasSamplers()
{
	// Same sampler setup as TerrainShaderPixelShader for the two atlas lookups.
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	if (TheGlobalData && (TheGlobalData->m_bilinearTerrainTex || TheGlobalData->m_trilinearTerrainTex)) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	}
	if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	}
}

static inline Real dwordToFloat(DWORD v)
{
	Real f;
	memcpy(&f, &v, sizeof(f));
	return f;
}

// GeneralsX @bugfix dhaap 27/11/2026 the render state cache holds 0x12345678 after Invalidate_Cached_Render_States
// (fog start/end and range fog are only re-sent by Set_Fog / device init): read the device value then.
static DWORD getTerrainSM3RenderState(D3DRENDERSTATETYPE state)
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

// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: loads the material sets and the terrain type -> slot table
// from generalsx_hd_terrainmats.big (scripts/tooling/hdassets/terrainmats.py). Tried once; any missing piece -> unavailable,
// the terrain keeps its regular SM3 path.
IDirect3DTexture8 *TerrainShaderSM3::loadRawTexture(const char *path)
{
	File *file = TheFileSystem->openFile(path, File::READ | File::BINARY);
	if (file == nullptr)
		return nullptr;
	const Int size = file->size();
	std::string data;
	if (size > 128)
	{
		data.resize(size);
		file->read(&data[0], size);
	}
	file->close();
	if (size <= 128 || memcmp(data.data(), "DDS ", 4) != 0)
		return nullptr;
	UnsignedInt hdr[31];
	memcpy(hdr, data.data() + 4, sizeof(hdr));
	const UnsignedInt h = hdr[2], w = hdr[3], mips = hdr[6] ? hdr[6] : 1;
	const UnsignedInt rgbBits = hdr[21], pfFlags = hdr[19];
	if (w == 0 || h == 0 || w > 4096 || h > 4096 || rgbBits != 32 || (pfFlags & 0x40) == 0)
		return nullptr;
	IDirect3DTexture8 *tex = DX8Wrapper::_Create_DX8_Texture(w, h, WW3D_FORMAT_A8R8G8B8, (MipCountType)mips, D3DPOOL_MANAGED);
	if (tex == nullptr)
		return nullptr;
	size_t off = 128;
	for (UnsignedInt lv = 0; lv < mips && lv < tex->GetLevelCount(); ++lv)
	{
		const UnsignedInt lw = w >> lv ? w >> lv : 1, lh = h >> lv ? h >> lv : 1;
		if (off + (size_t)lw * lh * 4 > data.size())
			break;
		D3DLOCKED_RECT locked;
		if (FAILED(tex->LockRect(lv, &locked, nullptr, 0)) || locked.pBits == nullptr)
			break;
		for (UnsignedInt y = 0; y < lh; ++y)
			memcpy((UnsignedByte *)locked.pBits + y * locked.Pitch, data.data() + off + (size_t)y * lw * 4, lw * 4);
		tex->UnlockRect(lv);
		off += (size_t)lw * lh * 4;
	}
	return tex;
}

Bool TerrainShaderSM3::loadMaterials()
{
	if (m_matState != 0)
		return m_matState > 0;
	m_matState = -1;
	if (!GXBridge::Is_Available() || TheFileSystem == nullptr || WW3DAssetManager::Get_Instance() == nullptr)
		return FALSE;
	File *file = TheFileSystem->openFile("Art\\Textures\\gxtm_materials.txt", File::READ | File::BINARY);
	if (file == nullptr)
		file = TheFileSystem->openFile(FileSystem::normalizePath(AsciiString("Art\\Textures\\gxtm_materials.txt")).str(), File::READ | File::BINARY);
	if (file == nullptr)
	{
		fprintf(stderr, "[ModernTerrainMaterials] gxtm_materials.txt not found (generalsx_hd_terrainmats.big not installed): off\n");
		return FALSE;
	}
	const Int size = file->size();
	std::string text;
	if (size > 0)
	{
		text.resize(size);
		file->read(&text[0], size);
	}
	file->close();

	// "# set <name> <roughness> <sand>" lines define the library (in order), then
	// "<terrain type> <set> <gain> <replace> <r> <g> <b>" and "road <texture> <set> <gain> <replace> <r> <g> <b>".
	for (Int i = 0; i < TMAT_SLOTS; ++i)
		m_slotSet[i] = -1;
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t end = text.find('\n', pos);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(pos, end - pos);
		pos = end + 1;
		if (line.empty())
			continue;
		char a[256], b[256], c[256];
		float rough = 0.7f, gain = 1.0f, rep = 0.0f;
		int sand = 0, r = 128, g = 128, bl = 128;
		if (line[0] == '#')
		{
			b[0] = '\0';
			if (sscanf(line.c_str(), "# set %255s %f %d %255s", a, &rough, &sand, b) >= 3)
			{
				MatSet set;
				set.name = a;
				set.fallback = b;
				set.rough = rough;
				set.sand = sand != 0;
				set.tried = FALSE;
				set.tex = nullptr;
				m_matLib.push_back(set);
			}
			continue;
		}
		Bool road = FALSE;
		Int n = sscanf(line.c_str(), "%255s %255s %255s %f %f %d %d %d", a, b, c, &gain, &rep, &r, &g, &bl);
		const char *typeName = a, *setName = b;
		if (n == 8 && strcmp(a, "road") == 0)
		{
			road = TRUE;
			typeName = b;
			setName = c;
		}
		else
		{
			n = sscanf(line.c_str(), "%255s %255s %f %f %d %d %d", a, b, &gain, &rep, &r, &g, &bl);
			if (n != 7)
				continue;
		}
		Int set = -1;
		for (size_t i = 0; i < m_matLib.size(); ++i)
			if (m_matLib[i].name == setName)
				set = (Int)i;
		if (set < 0)
			continue;
		std::string key(typeName);
		for (char &ch : key)
			ch = (char)tolower((unsigned char)ch);
		MatEntry e;
		e.set = set;
		e.gain = gain;
		e.replace = WWMath::Clamp(rep, 0.0f, 1.0f);
		e.rgb[0] = (UnsignedByte)WWMath::Clamp_Int(r, 0, 255);
		e.rgb[1] = (UnsignedByte)WWMath::Clamp_Int(g, 0, 255);
		e.rgb[2] = (UnsignedByte)WWMath::Clamp_Int(bl, 0, 255);
		(road ? m_roadTable : m_matTable)[key] = e;
	}
	if (m_matTable.empty() || m_matLib.empty())
	{
		fprintf(stderr, "[ModernTerrainMaterials] gxtm_materials.txt has no material library (old archive?): off\n");
		return FALSE;
	}
	fprintf(stderr, "[ModernTerrainMaterials] library: %d material sets, %d terrain types, %d road textures\n",
		(int)m_matLib.size(), (int)m_matTable.size(), (int)m_roadTable.size());
	m_matState = 1;
	return TRUE;
}

// The WW3D DDS loader only reads DXT formats: the uncompressed sets (full precision normals / height) are uploaded
// here, on first use (a map only needs the sets it binds).
IDirect3DTexture8 *TerrainShaderSM3::getSetTexture(Int set)
{
	if (set < 0 || set >= (Int)m_matLib.size())
		return nullptr;
	MatSet &s = m_matLib[set];
	if (!s.tried)
	{
		s.tried = TRUE;
		char texName[160];
		snprintf(texName, sizeof(texName), "Art\\Textures\\gxtm_%s.dds", s.name.c_str());
		s.tex = loadRawTexture(texName);
		if (s.tex == nullptr)
			fprintf(stderr, "[ModernTerrainMaterials] %s missing or unreadable: set skipped\n", texName);
	}
	return s.tex;
}

// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders -------------------------------------------------------------
// The blend between two ground types is a vertex alpha: a straight ramp across one 10-unit cell, so borders run along
// the cell grid in ruler-straight pieces. The pixel shader cannot bend them, because a pixel only knows the two tile
// layers of its own cell. This cell map gives it the layers of ANY cell: per cell the atlas block (column, row, width in
// tiles) of the base and of the blend texture class plus the four corner alphas. A texture class tiles by cell position
// (WorldBuilder: tile = first + (x / 2) % width + width * ((y / 2) % width), quadrant from x & 1, y & 1), so the shader
// can sample "class of cell c' at this pixel's own position" and read the blend mask at a world-space warped position
// while the painted tile content stays where it is. Cells whose layers do not follow that rule (cliff-stretched uvs,
// custom blend edges, 3-way blends, irregular tile indices) and cells of built ground (asphalt, concrete, cobble, or no
// material) are marked: the warp permission (alpha of the normal map, per vertex) is 0 on their corners and grows with
// the distance to them, so those cells, their borders and everything the map maker drew straight on purpose stay
// exactly as they are.
void TerrainShaderSM3::releaseBorderMap()
{
	SAFE_RELEASE(m_borderTex);
	m_borderMap = nullptr;
	m_borderAtlasH = 0;
	m_borderClasses = 0;
	m_borderTexW = 0;
	m_borderTexH = 0;
	m_borderPerm.clear();
}

Bool TerrainShaderSM3::isNaturalClass(const char *className)
{
	std::string name(className);
	for (char &ch : name)
		ch = (char)tolower((unsigned char)ch);
	std::map<std::string, MatEntry>::const_iterator it = m_matTable.find(name);
	if (it != m_matTable.end() && validSet(it->second.set))
	{
		const std::string &set = m_matLib[it->second.set].name;
		return set == "sand" || set == "sandripple" || set == "dirt" || set == "rock" || set == "grass" || set == "grassdirt" ||
			set == "gravel" || set == "snow";
	}
	if (m_matState == 1)
		return FALSE;	// the table knows every stock type: unknown = wood, crops, modded
	// without the material library: by name
	static const char *const built[] = { "asphalt", "concrete", "cobble", "road", "sidewalk", "parking", "wood", "crop", "urban", "pave", "tile", "brick" };
	for (const char *b : built)
		if (name.find(b) != std::string::npos)
			return FALSE;
	static const char *const natural[] = { "sand", "dirt", "grass", "rock", "cliff", "desert", "dune", "mud", "gravel", "snow", "beach", "soil", "rugged" };
	for (const char *n : natural)
		if (name.find(n) != std::string::npos)
			return TRUE;
	return FALSE;
}

Bool TerrainShaderSM3::updateBorderMap(WorldHeightMap *map)
{
	if (map == nullptr || m_normalTex == nullptr || map != m_map)
		return FALSE;
	const Int atlasH = map->getTerrainTexHeightGX();
	const Int classes = map->getNumTextureClassesGX();
	if (atlasH <= 0 || classes <= 0)
		return FALSE;
	if (map == m_borderMap && atlasH == m_borderAtlasH && classes == m_borderClasses)
		return m_borderTex != nullptr;	// built, or failed for this map
	releaseBorderMap();
	m_borderMap = map;
	m_borderAtlasH = atlasH;
	m_borderClasses = classes;

	const Int w = m_width, h = m_height;	// height map vertices; cell (x, y) spans vertices x..x+1, y..y+1
	const Int pitch = TILE_PIXEL_EXTENT + TILE_OFFSET;
	struct ClassInfo { Int col, row, width; Bool ok, natural; };
	std::vector<ClassInfo> ci(classes);
	Int maxTile = 0;
	for (Int c = 0; c < classes; ++c)
	{
		const TXTextureClass &tc = map->getTextureClassGX(c);
		const Int px = tc.positionInTexture.x - TILE_OFFSET / 2, py = tc.positionInTexture.y - TILE_OFFSET / 2;
		ci[c].col = px / pitch;
		ci[c].row = py / pitch;
		ci[c].width = tc.width;
		ci[c].ok = tc.width > 0 && tc.width < 64 && tc.firstTile >= 0 && px >= 0 && py >= 0 && (px % pitch) == 0 && (py % pitch) == 0 &&
			ci[c].col < 256 && ci[c].row < 256;
		ci[c].natural = isNaturalClass(tc.name.str());
		if (tc.firstTile >= 0)
			maxTile = std::max(maxTile, tc.firstTile + tc.numTiles);
	}
	std::vector<Int> tileClass(maxTile + 1, -1);
	for (Int c = 0; c < classes; ++c)
	{
		const TXTextureClass &tc = map->getTextureClassGX(c);
		for (Int t = tc.firstTile; t >= 0 && t < tc.firstTile + tc.numTiles && t <= maxTile; ++t)
			tileClass[t] = c;
	}
	// class of a tile index when the tile is the one WorldBuilder picks for this cell position, else -1
	auto regularClass = [&](Int tile, Int x, Int y) -> Int {
		if (tile < 0 || (tile >> 2) > maxTile)
			return -1;
		const Int c = tileClass[tile >> 2];
		if (c < 0 || !ci[c].ok)
			return -1;
		const Int k = (tile >> 2) - map->getTextureClassGX(c).firstTile;
		const Int wd = ci[c].width;
		if ((k % wd) != ((x / 2) % wd) || (k / wd) != ((y / 2) % wd) || (tile & 1) != (x & 1) || ((tile >> 1) & 1) != (y & 1))
			return -1;
		return c;
	};

	m_borderTex = DX8Wrapper::_Create_DX8_Texture(w, 2 * h, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1, D3DPOOL_MANAGED);
	D3DSURFACE_DESC desc;
	D3DLOCKED_RECT locked;
	if (m_borderTex == nullptr || FAILED(m_borderTex->GetLevelDesc(0, &desc)) || desc.Format != D3DFMT_A8R8G8B8 ||
		(Int)desc.Width < w || (Int)desc.Height < 2 * h || FAILED(m_borderTex->LockRect(0, &locked, nullptr, 0)) || locked.pBits == nullptr)
	{
		SAFE_RELEASE(m_borderTex);
		return FALSE;
	}
	m_borderTexW = (Int)desc.Width;
	m_borderTexH = (Int)desc.Height;
	for (Int y = 0; y < m_borderTexH; ++y)
		memset((UnsignedByte *)locked.pBits + y * locked.Pitch, 0, m_borderTexW * 4);

	std::vector<UnsignedByte> freeCell((size_t)w * h, 0);	// cell may be warped (and warped into)
	Int nValid = 0, nFree = 0, nBlend = 0, nIrregular = 0, nSpecial = 0;
	for (Int y = 0; y < h - 1; ++y)
	{
		DWORD *rowBase = (DWORD *)((UnsignedByte *)locked.pBits + y * locked.Pitch);
		DWORD *rowBlend = (DWORD *)((UnsignedByte *)locked.pBits + (y + h) * locked.Pitch);
		for (Int x = 0; x < w - 1; ++x)
		{
			Int baseTile = -1, blendTile = -1;
			UnsignedByte alpha[4];
			Bool special = false;
			if (!map->getCellLayersGX(x, y, &baseTile, &blendTile, alpha, &special))
				continue;
			if (special) { ++nSpecial; continue; }
			const Int c0 = regularClass(baseTile, x, y);
			const Int c1 = blendTile >= 0 ? regularClass(blendTile, x, y) : c0;
			if (c0 < 0 || c1 < 0) { ++nIrregular; continue; }
			++nValid;
			if (blendTile >= 0)
				++nBlend;
			const DWORD bits = 16u | (alpha[0] ? 1u : 0u) | (alpha[1] ? 2u : 0u) | (alpha[2] ? 4u : 0u) | (alpha[3] ? 8u : 0u);
			rowBase[x] = (bits << 24) | ((DWORD)ci[c0].col << 16) | ((DWORD)ci[c0].row << 8) | (DWORD)ci[c0].width;
			rowBlend[x] = 0xFF000000u | ((DWORD)ci[c1].col << 16) | ((DWORD)ci[c1].row << 8) | (DWORD)ci[c1].width;
			if (ci[c0].natural && ci[c1].natural)
			{
				freeCell[x + y * w] = 1;
				++nFree;
			}
		}
	}
	m_borderTex->UnlockRect(0);

	// Ground painted around a building of the map (lawns, yards, pads under civilian houses) follows the building on
	// purpose: no warp within its bounding circle + 30 units.
	Int nStructures = 0;
	for (MapObject *o = MapObject::getFirstMapObject(); o != nullptr; o = o->getNext())
	{
		const ThingTemplate *tmpl = o->getThingTemplate();
		if (tmpl == nullptr || !tmpl->isKindOf(KINDOF_STRUCTURE) || o->getFlag(FLAG_ROAD_FLAGS) || o->getFlag(FLAG_BRIDGE_FLAGS))
			continue;
		const Real rad = tmpl->getTemplateGeometryInfo().getBoundingCircleRadius() + 30.0f;
		const Real cx = o->getLocation()->x / MAP_XY_FACTOR + map->getBorderSizeInline();
		const Real cy = o->getLocation()->y / MAP_XY_FACTOR + map->getBorderSizeInline();
		const Real rc = rad / MAP_XY_FACTOR;
		++nStructures;
		for (Int y = std::max(0, (Int)(cy - rc)); y <= std::min(h - 2, (Int)(cy + rc)); ++y)
			for (Int x = std::max(0, (Int)(cx - rc)); x <= std::min(w - 2, (Int)(cx + rc)); ++x)
			{
				const Real dx = x + 0.5f - cx, dy = y + 0.5f - cy;
				if (dx * dx + dy * dy <= rc * rc && freeCell[x + y * w])
				{
					freeCell[x + y * w] = 0;
					--nFree;
				}
			}
	}

	// Warp permission per vertex: 0 on every corner of a cell that is not free, then + 1 / BORDER_REACH per cell of
	// (chessboard) distance. The warp never exceeds BORDER_REACH cells x permission, so a warped lookup cannot reach a
	// cell that is not free.
	std::vector<UnsignedByte> dist((size_t)w * h, BORDER_REACH);
	for (Int y = 0; y < h; ++y)
		for (Int x = 0; x < w; ++x)
		{
			Bool allFree = x > 0 && y > 0 && x < w - 1 && y < h - 1;
			if (allFree)
				allFree = freeCell[x + y * w] && freeCell[x - 1 + y * w] && freeCell[x + (y - 1) * w] && freeCell[x - 1 + (y - 1) * w];
			if (!allFree)
				dist[x + y * w] = 0;
		}
	for (Int d = 1; d < BORDER_REACH; ++d)
		for (Int y = 0; y < h; ++y)
			for (Int x = 0; x < w; ++x)
			{
				if (dist[x + y * w] < d)
					continue;
				Bool atEdge = FALSE;
				for (Int dy = -1; dy <= 1 && !atEdge; ++dy)
					for (Int dx = -1; dx <= 1 && !atEdge; ++dx)
					{
						const Int xx = x + dx, yy = y + dy;
						atEdge = xx < 0 || yy < 0 || xx >= w || yy >= h || dist[xx + yy * w] == d - 1;
					}
				if (atEdge)
					dist[x + y * w] = (UnsignedByte)d;
			}
	m_borderPerm.resize((size_t)w * h);
	for (size_t i = 0; i < m_borderPerm.size(); ++i)
		m_borderPerm[i] = (UnsignedByte)(dist[i] * 255 / BORDER_REACH);
	// the permission lives in the alpha of the normal map
	if (m_heights == nullptr || !writeNormalRows(m_heights, 0, h - 1))
	{
		SAFE_RELEASE(m_borderTex);
		m_borderPerm.clear();
		return FALSE;
	}
	fprintf(stderr, "[ModernTerrainBorders] %s: cell map %dx%d, %d cells: %d regular (%d blended), %d free to warp, %d special, %d irregular, %d map structures kept clear\n",
		TheGlobalData->m_mapName.str(), (int)m_borderTexW, (int)m_borderTexH, (int)((w - 1) * (h - 1)), (int)nValid, (int)nBlend, (int)nFree,
		(int)nSpecial, (int)nIrregular, (int)nStructures);
	return TRUE;
}

// GX_TERRAINBORDERS=amp1,amp2,amp3,wavelength,fray (defaults 9,3.5,1.6,85,2.4; octaves at 1, 3.4 and 13 x the frequency,
// a fourth at 35 x with 0.35 x amp3; fray = gain of the coverage noise at the warped edge, TerrainTransitions.hlsli)
const Real *TerrainShaderSM3::borderTuning()
{
	static Real tb[5] = { 9.0f, 3.5f, 1.6f, 85.0f, 2.4f };
	static Bool parsed = FALSE;
	if (!parsed)
	{
		parsed = TRUE;
		if (const char *env = getenv("GX_TERRAINBORDERS"))
			sscanf(env, "%f,%f,%f,%f,%f", &tb[0], &tb[1], &tb[2], &tb[3], &tb[4]);
		for (Int i = 0; i < 3; ++i)
			tb[i] = tb[i] < 0.0f ? 0.0f : tb[i];
		const Real sum = tb[0] + tb[1] + 1.35f * tb[2], cap = 0.95f * BORDER_REACH * MAP_XY_FACTOR;
		if (sum > cap)
			for (Int i = 0; i < 3; ++i)
				tb[i] *= cap / sum;
		if (tb[3] < 8.0f)
			tb[3] = 8.0f;
	}
	return tb;
}

// c46 x = 0 off, else the fray gain of the warped edge, yzw = warp amplitude of the three octaves (world units; their
//     sum stays under BORDER_REACH cells)
// c47 x = 1 / cell map width, y = 1 / cell map height, z = v offset of the blend half, w = 1 / largest warp wavelength
// c48 atlas: xy = class grid pitch (uv), zw = one tile (uv).
void TerrainShaderSM3::setBorderConstants(Bool on)
{
	Vector4 b[3];
	for (Int i = 0; i < 3; ++i)
		b[i].Set(0.0f, 0.0f, 0.0f, 0.0f);
	if (on)
	{
		const Real *tb = borderTuning();
		b[0].Set(tb[4] > 0.6f ? tb[4] : 0.6f, tb[0], tb[1], tb[2]);
		b[1].Set(1.0f / (Real)m_borderTexW, 1.0f / (Real)m_borderTexH, (Real)m_height / (Real)m_borderTexH, 1.0f / tb[3]);
		const Real pitch = (Real)(TILE_PIXEL_EXTENT + TILE_OFFSET);
		b[2].Set(pitch / (Real)TEXTURE_WIDTH, pitch / (Real)m_borderAtlasH, (Real)TILE_PIXEL_EXTENT / (Real)TEXTURE_WIDTH,
			(Real)TILE_PIXEL_EXTENT / (Real)m_borderAtlasH);
		IDirect3DDevice8 *dev = DX8Wrapper::_Get_D3D_Device8();
		dev->SetTexture(5, m_borderTex);
		DX8Wrapper::Set_DX8_Texture_Stage_State(5, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(5, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(5, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(5, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(5, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	}
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 30, &b[0], 3);
}

void TerrainShaderSM3::releaseMaterialIdMap()
{
	if (m_matBound)
	{
		for (unsigned s = 9; s <= 15; ++s)
			GXBridge::Bind_Texture8(s, nullptr, true, false, 1);
		m_matBound = FALSE;
	}
	SAFE_RELEASE(m_matIdTex);
	m_matIdMap = nullptr;
	m_matIdAtlasH = 0;
	m_matIdClasses = 0;
	m_matIdW = 0;
	m_matIdH = 0;
}

// Material id map: the atlas places texture class blocks (width x width tiles of TILE_PIXEL_EXTENT) on a grid of
// TILE_PIXEL_EXTENT + TILE_OFFSET with a TILE_OFFSET / 2 margin, so with 8 atlas pixels per texel starting at pixel 4
// every block covers whole texels. Point sampled by the shader at the base / blend tile uv; the bottom half (same
// layout, v + 0.5) holds the mean colour of the original tile for albedo replacement.
// Per map only TMAT_SLOTS samplers exist: the sets are ranked by the number of height map cells whose base tile uses
// them and the top TMAT_SLOTS are bound; classes of the other sets keep the original tile.
Bool TerrainShaderSM3::updateMaterialIdMap(WorldHeightMap *map)
{
	if (map == nullptr)
		return FALSE;
	const Int atlasH = map->getTerrainTexHeightGX();
	const Int classes = map->getNumTextureClassesGX();
	if (atlasH <= 0)
		return FALSE;
	if (m_matIdTex != nullptr && map == m_matIdMap && atlasH == m_matIdAtlasH && classes == m_matIdClasses)
		return TRUE;
	releaseMaterialIdMap();

	// Class -> library entry, then tile area per set
	static const Bool s_log = getenv("GX_TERRAINMAT_LOG") != nullptr;
	std::vector<const MatEntry *> classEntry(classes > 0 ? classes : 1, (const MatEntry *)nullptr);
	for (Int c = 0; c < classes; ++c)
	{
		std::string name(map->getTextureClassGX(c).name.str());
		for (char &ch : name)
			ch = (char)tolower((unsigned char)ch);
		std::map<std::string, MatEntry>::const_iterator it = m_matTable.find(name);
		if (it != m_matTable.end())
			classEntry[c] = &it->second;
	}
	std::vector<Int> classCells(classes > 0 ? classes : 1, 0);
	Int totalCells = 0;
	for (Int y = 0; y < map->getYExtent() - 1; ++y)
		for (Int x = 0; x < map->getXExtent() - 1; ++x)
		{
			const Int t = map->getTileNdxGX(x, y);
			++totalCells;
			if (t < 0)
				continue;
			for (Int c = 0; c < classes; ++c)
			{
				const TXTextureClass &tc = map->getTextureClassGX(c);
				if (tc.firstTile >= 0 && (t >> 2) >= tc.firstTile && (t >> 2) < tc.firstTile + tc.numTiles)
				{
					++classCells[c];
					break;
				}
			}
		}
	std::vector<Int> setCells(m_matLib.size(), 0);
	for (Int c = 0; c < classes; ++c)
		if (classEntry[c] != nullptr)
			setCells[classEntry[c]->set] += classCells[c] > 0 ? classCells[c] : 1;	// used only in blends: still counts a little
	std::vector<Int> setSlot(m_matLib.size(), -1);
	char chosen[512] = "";
	char dropped[512] = "";
	clearMaterialSlots();
	for (Int slot = 0; slot < TMAT_SLOTS; ++slot)
	{
		for (;;)
		{
			Int best = -1;
			for (size_t i = 0; i < m_matLib.size(); ++i)
				if (setSlot[i] < 0 && setCells[i] > 0 && (best < 0 || setCells[i] > setCells[best]))
					best = (Int)i;
			if (best < 0)
				break;
			if (getSetTexture(best) == nullptr)
			{
				setSlot[best] = -2;
				continue;
			}
			setSlot[best] = slot;
			m_slotSet[slot] = best;
			m_snowMap = m_snowMap || m_matLib[best].name == "snow";
			char buf[64];
			snprintf(buf, sizeof(buf), "%s%s %.1f%%", slot ? ", " : "", m_matLib[best].name.c_str(),
				totalCells > 0 ? 100.0f * setCells[best] / totalCells : 0.0f);
			strlcat(chosen, buf, sizeof(chosen));
			break;
		}
	}
	// sets without a slot use their fallback set's slot (e.g. worn asphalt -> asphalt, rippled sand -> sand)
	for (size_t i = 0; i < m_matLib.size(); ++i)
		if (setSlot[i] < 0 && setCells[i] > 0)
			for (size_t j = 0; j < m_matLib.size(); ++j)
				if (m_matLib[j].name == m_matLib[i].fallback && setSlot[j] >= 0)
				{
					char buf[96];
					snprintf(buf, sizeof(buf), "%s%s %.1f%% -> %s", dropped[0] ? ", " : "", m_matLib[i].name.c_str(),
						totalCells > 0 ? 100.0f * setCells[i] / totalCells : 0.0f, m_matLib[j].name.c_str());
					strlcat(dropped, buf, sizeof(dropped));
					setSlot[i] = setSlot[j];
				}
	for (size_t i = 0; i < m_matLib.size(); ++i)
		if (setSlot[i] < 0 && setCells[i] > 0)
		{
			char buf[64];
			snprintf(buf, sizeof(buf), "%s%s %.1f%%", dropped[0] ? ", " : "", m_matLib[i].name.c_str(),
				totalCells > 0 ? 100.0f * setCells[i] / totalCells : 0.0f);
			strlcat(dropped, buf, sizeof(dropped));
		}
	fprintf(stderr, "[ModernTerrainMaterials] %s: map sets (by tile area): %s%s%s\n", TheGlobalData->m_mapName.str(),
		chosen[0] ? chosen : "none", dropped[0] ? "; no slot left for: " : "", dropped);

	const Int w = TEXTURE_WIDTH / 8;
	const Int h = (atlasH + 7) / 8;
	m_matIdTex = DX8Wrapper::_Create_DX8_Texture(w, 2 * h, WW3D_FORMAT_A8R8G8B8, MIP_LEVELS_1, D3DPOOL_MANAGED);
	if (m_matIdTex == nullptr)
		return FALSE;
	D3DLOCKED_RECT locked;
	if (FAILED(m_matIdTex->LockRect(0, &locked, nullptr, 0)) || locked.pBits == nullptr)
	{
		SAFE_RELEASE(m_matIdTex);
		return FALSE;
	}
	for (Int y = 0; y < 2 * h; ++y)
		memset((UnsignedByte *)locked.pBits + y * locked.Pitch, 0, w * 4);
	Int mapped = 0;
	for (Int c = 0; c < classes; ++c)
	{
		const TXTextureClass &tc = map->getTextureClassGX(c);
		if (tc.width <= 0 || tc.positionInTexture.x < TILE_OFFSET / 2 || tc.positionInTexture.y < TILE_OFFSET / 2)
			continue;
		const MatEntry *e = classEntry[c];
		const Int slot = e != nullptr ? setSlot[e->set] : -1;
		if (s_log)
			fprintf(stderr, "[ModernTerrainMaterials] class %s at %d,%d width %d cells %d -> set %s slot %d replace %.2f\n",
				tc.name.str(), tc.positionInTexture.x, tc.positionInTexture.y, tc.width, classCells[c],
				e != nullptr ? m_matLib[e->set].name.c_str() : "-", slot, e != nullptr ? e->replace : 0.0f);
		if (slot < 0)
			continue;
		++mapped;
		const Int g = WWMath::Clamp_Int((Int)(e->gain * 127.5f + 0.5f), 0, 255);
		const Int rp = WWMath::Clamp_Int((Int)(e->replace * 255.0f + 0.5f), 0, 255);
		const DWORD texel = 0xFF000000u | ((DWORD)((slot + 1) * 32) << 16) | ((DWORD)g << 8) | (DWORD)rp;
		const DWORD mean = 0xFF000000u | ((DWORD)e->rgb[0] << 16) | ((DWORD)e->rgb[1] << 8) | (DWORD)e->rgb[2];
		const Int x0 = (tc.positionInTexture.x - TILE_OFFSET / 2) / 8;
		const Int y0 = (tc.positionInTexture.y - TILE_OFFSET / 2) / 8;
		const Int n = tc.width * TILE_PIXEL_EXTENT / 8;
		for (Int y = y0; y < y0 + n && y < h; ++y)
		{
			DWORD *row = (DWORD *)((UnsignedByte *)locked.pBits + y * locked.Pitch);
			DWORD *rowMean = (DWORD *)((UnsignedByte *)locked.pBits + (y + h) * locked.Pitch);
			for (Int x = x0; x < x0 + n && x < w; ++x)
			{
				row[x] = texel;
				rowMean[x] = mean;
			}
		}
	}
	m_matIdTex->UnlockRect(0);
	m_matIdMap = map;
	m_matIdAtlasH = atlasH;
	m_matIdClasses = classes;
	m_matIdW = w;
	m_matIdH = h;
	fprintf(stderr, "[ModernTerrainMaterials] id map %dx%d: %d of %d texture classes have a material\n", w, 2 * h, mapped, classes);
	return TRUE;
}

// GX_TERRAINMAT=tile,strength,normal,parallax,spec,sheen,ripple,fadeNear,fadeFar,heightBand,roadRelief (tuning)
void TerrainShaderSM3::getTuning(Real *out)
{
	static Real tm[11] = { 36.0f, 0.85f, 0.9f, 0.9f, 0.35f, 0.25f, 0.3f, 700.0f, 2400.0f, 0.25f, 0.6f };
	static Bool parsed = FALSE;
	if (!parsed)
	{
		parsed = TRUE;
		if (const char *env = getenv("GX_TERRAINMAT"))
			sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &tm[0], &tm[1], &tm[2], &tm[3], &tm[4], &tm[5], &tm[6], &tm[7], &tm[8], &tm[9], &tm[10]);
	}
	for (Int i = 0; i < 11; ++i)
		out[i] = tm[i];
}

// c33-c41 (TerrainMaterials.hlsli), always written (c33.x = 0 = off); s9-s14 material sets, s15 id map while on.
void TerrainShaderSM3::setMaterialConstants(Bool on, const Matrix4x4 &view)
{
	Vector4 c[9];
	for (Int i = 0; i < 9; ++i)
		c[i].Set(0.0f, 0.0f, 0.0f, 0.0f);
	if (on)
	{
		Real tm[11];
		getTuning(tm);
		Real dirX = 0.6f, dirY = 0.8f;
		if (TheScriptEngine != nullptr)
		{
			const BreezeInfo &info = TheScriptEngine->getBreezeInfo();
			const Real len = sqrtf(info.m_directionVec.x * info.m_directionVec.x + info.m_directionVec.y * info.m_directionVec.y);
			if (len > 0.001f) { dirX = info.m_directionVec.x / len; dirY = info.m_directionVec.y / len; }
		}
		Real rough[TMAT_SLOTS], sand[TMAT_SLOTS];
		for (Int i = 0; i < TMAT_SLOTS; ++i)
		{
			const Int set = m_slotSet[i];
			rough[i] = validSet(set) ? m_matLib[set].rough : 0.7f;
			sand[i] = (validSet(set) && m_matLib[set].sand) ? 1.0f : 0.0f;
		}
		// c33 on, 1 / tile size (world units), detail strength, normal strength
		c[0].Set(1.0f, 1.0f / tm[0], tm[1], tm[2]);
		// c34 eye position, 1 / (fadeFar - fadeNear)
		c[1].Set(-(view[0][0] * view[0][3] + view[1][0] * view[1][3] + view[2][0] * view[2][3]),
			-(view[0][1] * view[0][3] + view[1][1] * view[1][3] + view[2][1] * view[2][3]),
			-(view[0][2] * view[0][3] + view[1][2] * view[1][3] + view[2][2] * view[2][3]), 1.0f / (tm[8] - tm[7]));
		// c35 breeze direction xy, ripple frequency (1 / world units), ripple strength
		c[2].Set(dirX, dirY, 1.0f / 3.2f, tm[6]);
		// c36 atlas uv -> id map uv (see updateMaterialIdMap; the id map has two halves of m_matIdH rows)
		c[3].Set((Real)TEXTURE_WIDTH / (8.0f * m_matIdW), (Real)m_matIdAtlasH / (16.0f * m_matIdH), -0.5f / m_matIdW, -0.25f / m_matIdH);
		c[4].Set(rough[0], rough[1], rough[2], rough[3]);
		// c38 roughness slots 4-5, parallax depth (world units), height blend band
		c[5].Set(rough[4], rough[5], tm[3], tm[9]);
		// c39 specular strength, sheen strength, fade near distance, ModernTerrainRelief strength (0 = off)
		// GeneralsX @feature dhaap 10/12/2026 ModernTerrainRelief: GX_TERRAINRELIEF=strength (default 4.0)
		static Real s_relief = -1.0f;
		if (s_relief < 0.0f)
			s_relief = getenv("GX_TERRAINRELIEF") ? (Real)atof(getenv("GX_TERRAINRELIEF")) : 4.0f;
		c[6].Set(tm[4], tm[5], tm[7], TheGlobalData->isModernTerrainRelief() ? s_relief : 0.0f);
		// c40 sand flags (ripples, sheen) of slots 0-3, c41 xy slots 4-5
		c[7].Set(sand[0], sand[1], sand[2], sand[3]);
		c[8].Set(sand[4], sand[5], 0.0f, 0.0f);

		Int bound = 0;
		for (Int i = 0; i < TMAT_SLOTS; ++i)
			bound += GXBridge::Bind_Texture8(9 + i, m_slotSet[i] >= 0 ? getSetTexture(m_slotSet[i]) : nullptr, true, false, 8) ? 1 : 0;
		bound += GXBridge::Bind_Texture8(15, m_matIdTex, false, true, 1) ? 1 : 0;
		static Int s_lastBound = -1;
		if (bound != s_lastBound)
		{
			s_lastBound = bound;
			fprintf(stderr, "[ModernTerrainMaterials] %d of %d samplers bound\n", (int)bound, (int)TMAT_SLOTS + 1);
		}
		m_matBound = TRUE;
	}
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 17, &c[0], 9);

	// GeneralsX @feature dhaap 08/12/2026 ModernDunes: c42-c44 (TerrainDunes.hlsli), always written (c42.x = 0 = off).
	// GX_DUNES=wavelength,amplitude,normal,shadow,cool,rim,fadeNear,fadeFar,ripple,debug (defaults 95,8,1.1,0.85,0.5,0.35,1600,4200,1,0)
	Vector4 d[3];
	for (Int i = 0; i < 3; ++i)
		d[i].Set(0.0f, 0.0f, 0.0f, 0.0f);
	if (on && TheGlobalData->isModernDunes())
	{
		static Real dn[10] = { 95.0f, 8.0f, 1.1f, 0.85f, 0.5f, 0.35f, 1600.0f, 4200.0f, 1.0f, 0.0f };
		static Bool dParsed = FALSE;
		if (!dParsed)
		{
			dParsed = TRUE;
			if (const char *env = getenv("GX_DUNES"))
				sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &dn[0], &dn[1], &dn[2], &dn[3], &dn[4], &dn[5], &dn[6], &dn[7], &dn[8], &dn[9]);
		}
		// c42 on, 1 / base wavelength, amplitude (world units), normal strength
		d[0].Set(1.0f, 1.0f / (dn[0] > 10.0f ? dn[0] : 10.0f), dn[1], dn[2]);
		// c43 self-shadow strength, lee cool ambient, crest rim, ripple coupling
		d[1].Set(dn[3], dn[4], dn[5], dn[8]);
		// c44 fade start distance, 1 / fade range, debug view
		d[2].Set(dn[6], 1.0f / (dn[7] - dn[6] > 1.0f ? dn[7] - dn[6] : 1.0f), dn[9], 0.0f);
	}
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 26, &d[0], 3);

	// GeneralsX @feature dhaap 10/12/2026 ModernTerrainTransitions: c45 (TerrainTransitions.hlsli), always written (x = 0 = off).
	// GX_TERRAINTRANS=amplitude,band,clumpSize (defaults 0.56,0.16,9)
	Vector4 tt(0.0f, 0.0f, 0.0f, 0.0f);
	if (TheGlobalData->isModernTerrainTransitions())
	{
		static Real tr[3] = { 0.56f, 0.16f, 9.0f };
		static Bool tParsed = FALSE;
		if (!tParsed)
		{
			tParsed = TRUE;
			if (const char *env = getenv("GX_TERRAINTRANS"))
				sscanf(env, "%f,%f,%f", &tr[0], &tr[1], &tr[2]);
		}
		tt.Set(1.0f, tr[0], tr[1], 1.0f / (tr[2] > 0.5f ? tr[2] : 0.5f));
	}
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 29, &tt, 1);
}

void TerrainShaderSM3::setRoadMaterial(const char *texturePath)
{
	m_roadMat = nullptr;
	if (texturePath == nullptr || !TheGlobalData->isModernTerrainMaterials() || !loadMaterials())
		return;
	std::string key(texturePath);
	const size_t slash = key.find_last_of("\\/");
	if (slash != std::string::npos)
		key = key.substr(slash + 1);
	const size_t dot = key.find_last_of('.');
	if (dot != std::string::npos)
		key = key.substr(0, dot);
	for (char &ch : key)
		ch = (char)tolower((unsigned char)ch);
	std::map<std::string, MatEntry>::const_iterator it = m_roadTable.find(key);
	if (it != m_roadTable.end() && getSetTexture(it->second.set) != nullptr)
		m_roadMat = &it->second;
	static const Bool s_log = getenv("GX_TERRAINMAT_LOG") != nullptr;
	static std::map<std::string, Int> s_logged;
	if (s_log && s_logged[key]++ == 0)
		fprintf(stderr, "[ModernTerrainMaterials] road %s -> %s\n", key.c_str(), m_roadMat ? m_matLib[m_roadMat->set].name.c_str() : "-");
}

void TerrainShaderSM3::setPixelPass()
{
	IDirect3DDevice8 *dev = DX8Wrapper::_Get_D3D_Device8();

	// Colour back on, depth already laid down by pass 0.
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, m_savedColorWrite);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);

	// s0/s1 atlas, s2 cloud, s3 light map, s4 normal map
	dev->SetTexture(0, W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture());
	dev->SetTexture(1, W3DShaderManager::getShaderTexture(1) ? W3DShaderManager::getShaderTexture(1)->Peek_D3D_Texture() : W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture());
	TextureClass *cloudTex = m_cloud ? W3DShaderManager::getShaderTexture(2) : nullptr;
	TextureClass *lightMapTex = m_lightMap ? W3DShaderManager::getShaderTexture(3) : nullptr;
	IDirect3DBaseTexture8 *cloud = cloudTex ? cloudTex->Peek_D3D_Texture() : nullptr;
	IDirect3DBaseTexture8 *lightMap = lightMapTex ? lightMapTex->Peek_D3D_Texture() : nullptr;
	dev->SetTexture(2, cloud);
	dev->SetTexture(3, lightMap);
	dev->SetTexture(4, m_normalTex);

	setTerrainAtlasSamplers();
	// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: the atlas is always bilinear/trilinear (the point-sampled
	// low/medium LOD path turns each magnified grass texel into a hard block at close zoom).
	if (TheGlobalData->isModernFoliageAA())
	{
		for (Int s = 0; s < 2; ++s)
		{
			DX8Wrapper::Set_DX8_Texture_Stage_State(s, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(s, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(s, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
			// The cached value can already read LINEAR while the device holds POINT (raw calls elsewhere), so also
			// write the device directly; the cache then matches the device.
			dev->SetTextureStageState(s, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			dev->SetTextureStageState(s, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			dev->SetTextureStageState(s, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		}
	}
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(3, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MIPFILTER, D3DTEXF_NONE);

	// ---- vertex shader constants (matrices in D3D convention, see TerrainSM3VS.vs_3_0.hlsl) ----
	Matrix4x4 world, view, proj;
	DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
	const Matrix4x4 worldD3D = world.Transpose();
	const Matrix4x4 worldViewD3D = (view * world).Transpose();	// Westwood: column vectors, view*world
	DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, worldD3D);
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE, worldViewD3D);
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE + 4, proj.Transpose());

	const Bool fogOn = getTerrainSM3RenderState(D3DRS_FOGENABLE) == TRUE;
	const Real fogStart = dwordToFloat(getTerrainSM3RenderState(D3DRS_FOGSTART));
	const Real fogEnd = dwordToFloat(getTerrainSM3RenderState(D3DRS_FOGEND));
	const Real fogRange = fogEnd - fogStart;
	const Vector4 fogParams(fogStart, fogEnd, (fabsf(fogRange) > 1e-6f) ? 1.0f / fogRange : 0.0f, fogOn ? 1.0f : 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fogParams, 1);
	// x = range fog, y = depth bias towards the camera (NDC z) so pass 1 always passes against pass 0
	const Vector4 vsMisc(getTerrainSM3RenderState(D3DRS_RANGEFOGENABLE) == TRUE ? 1.0f : 0.0f, 4.0e-6f, 0.0f, 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 8, &vsMisc, 1);

	// ---- pixel shader constants (see TerrainSM3PS.ps_3_0.hlsl) ----
	Vector4 ps[9];
	ps[0].Set(TheGlobalData->m_terrainAmbient[0].red, TheGlobalData->m_terrainAmbient[0].green, TheGlobalData->m_terrainAmbient[0].blue, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_AMBIENT, &ps[0], 1);

	const DWORD fogColor = getTerrainSM3RenderState(D3DRS_FOGCOLOR);
	ps[1].Set(((fogColor >> 16) & 0xff) / 255.0f, ((fogColor >> 8) & 0xff) / 255.0f, (fogColor & 0xff) / 255.0f, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FOG_COLOR, &ps[1], 1);

	// c16 flags: cloud, light map, detail relief strength, hemispheric ambient strength
	// GeneralsX @feature dhaap 27/11/2026 Stronger relief/hemi so the modern terrain reads clearly
	ps[0].Set(cloud ? 1.0f : 0.0f, lightMap ? 1.0f : 0.0f, 0.6f, 0.4f);
	// c17-c19 light rays, c20-c22 diffuse (exactly the inputs of doTheLight)
	for (Int i = 0; i < MAX_GLOBAL_LIGHTS; i++)
	{
		if (i < TheGlobalData->m_numGlobalLights)
		{
			const Coord3D &pos = TheGlobalData->m_terrainLightPos[i];
			const RGBColor &diffuse = TheGlobalData->m_terrainDiffuse[i];
			ps[1 + i].Set(-pos.x, -pos.y, -pos.z, 0.0f);
			ps[4 + i].Set(diffuse.red, diffuse.green, diffuse.blue, 0.0f);
		}
		else
		{
			ps[1 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
			ps[4 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
	}
	// c23 normal map lookup: world xy -> height map vertex index -> texel
	ps[7].Set(1.0f / MAP_XY_FACTOR, (Real)m_map->getBorderSizeInline(), 1.0f / (Real)m_texWidth, 1.0f / (Real)m_texHeight);
	// c24 cloud/noise uv (TerrainShader2Stage::updateNoise1/2) and per-pixel lighting strength
	ps[8].Set(STRETCH_FACTOR, terrainShader2Stage.m_xOffset, terrainShader2Stage.m_yOffset, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, &ps[0], 9);

	// GeneralsX @feature dhaap 30/11/2026 ModernTerrainVariation (TerrainVariation.hlsli): c27-c30, always written so
	// another program's leftovers in these registers (water uses c16-c29) can never switch the branch on.
	{
		Vector4 var[4];
		if (TheGlobalData->isModernTerrainVariation())
		{
			// c27 on, cloud/light-map strength, bleach amplitude, saturation wobble
			// c28 macro frequency (1/world units), base saturation, slope desaturation, distance desaturation
			// c29 eye position, 1 / full-desaturation distance
			// c30 light map strength, cloud blur (mip bias), warm-hue weighting of the saturation cut
			// GX_TERRAINVAR=cloud,bleach,wobble,wavelength,sat,slopeDesat,distDesat,lightMap,blur,warm overrides for tuning
			static Real tv[10] = { 0.4f, 0.22f, 0.12f, 350.0f, 0.90f, 0.12f, 0.10f, 0.2f, 2.5f, 0.8f };
			static Bool tvParsed = FALSE;
			if (!tvParsed)
			{
				tvParsed = TRUE;
				if (const char *env = getenv("GX_TERRAINVAR"))
					sscanf(env, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", &tv[0], &tv[1], &tv[2], &tv[3], &tv[4], &tv[5], &tv[6], &tv[7], &tv[8], &tv[9]);
			}
			// GeneralsX @feature dhaap 25/12/2026 the colour cuts come from ColourTune (scaled by the overrides above)
			const ColourTune &colour = ColourTune::get();
			var[0].Set(1.0f, tv[0], tv[1] / 0.22f * colour.bleach, tv[2]);
			var[1].Set(1.0f / tv[3], tv[4] / 0.90f * colour.terrainSat, tv[5] / 0.12f * colour.slopeDesat, tv[6] / 0.10f * colour.distDesat);
			var[2].Set(
				-(view[0][0] * view[0][3] + view[1][0] * view[1][3] + view[2][0] * view[2][3]),
				-(view[0][1] * view[0][3] + view[1][1] * view[1][3] + view[2][1] * view[2][3]),
				-(view[0][2] * view[0][3] + view[1][2] * view[1][3] + view[2][2] * view[2][3]), 1.0f / 1400.0f);
			// GeneralsX @feature dhaap 26/12/2026 snow maps (a snow set is bound): the full light / noise map and wind-packed patches
			const Real patches = m_snowMap ? colour.snowPatches : 0.0f;
			var[3].Set(patches > 0.0f ? 1.0f : tv[7], tv[8], tv[9], patches);
		}
		else
		{
			var[0].Set(0.0f, 1.0f, 0.0f, 0.0f);
			var[1].Set(0.0f, 1.0f, 0.0f, 0.0f);
			var[2].Set(0.0f, 0.0f, 0.0f, 0.0f);
			var[3].Set(1.0f, 0.0f, 0.0f, 0.0f);
		}
		DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 11, &var[0], 4);
	}

	// GeneralsX @feature dhaap 30/11/2026 ModernFoliageAA: c31 x = on, y = atlas width in texels, z/w = relief fade
	// start/end in atlas texels per screen pixel (the detail relief fades out where the atlas is magnified, so the
	// per-texel finite differences no longer shade every grass texel as its own flat facet). Always written.
	{
		Vector4 aa(0.0f, 1.0f, 0.0f, 1.0f);
		TextureClass *atlas = W3DShaderManager::getShaderTexture(0);
		if (TheGlobalData->isModernFoliageAA() && atlas != nullptr && atlas->Get_Width() > 0)
		{
			static Real fa[2] = { 0.35f, 1.0f };
			static Bool faParsed = FALSE;
			if (!faParsed)
			{
				faParsed = TRUE;
				if (const char *env = getenv("GX_FOLIAGEAA_TERRAIN"))
					sscanf(env, "%f,%f", &fa[0], &fa[1]);
			}
			aa.Set(1.0f, (Real)atlas->Get_Width(), fa[0], fa[1]);
		}
		DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 15, &aa, 1);
	}

	// GeneralsX @bugfix dhaap 30/11/2026 Terrain tile grid: c32 x/y = atlas uv per world unit (one TILE_PIXEL_EXTENT
	// tile per MAP_XY_FACTOR cell), z = largest uv footprint (2 texels = mip 1; mip 2 still left a faint line
	// on cell rows), w = 1 seam-safe gradients (TerrainSM3PS AtlasGradients). Always written.
	{
		Vector4 ap(0.0f, 0.0f, 0.0f, 0.0f);
		TextureClass *atlas = W3DShaderManager::getShaderTexture(0);
		if (atlas != nullptr && atlas->Get_Width() > 0 && atlas->Get_Height() > 0)
		{
			const Real w = (Real)atlas->Get_Width();
			const Real h = (Real)atlas->Get_Height();
			// GeneralsX @bugfix dhaap 30/11/2026 cap at mip 1 (2 texels), not mip 2: at mip 2 a thin dark line still showed
			// along every other cell row at RTS zoom (green base sand, gone with the cap at mip 0 or 1).
			ap.Set(TILE_PIXEL_EXTENT / (w * MAP_XY_FACTOR), TILE_PIXEL_EXTENT / (h * MAP_XY_FACTOR), 2.0f / w, 1.0f);
		}
		DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 16, &ap, 1);
	}

	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: c33-c39, s9-s15 (TerrainMaterials.hlsli)
	{
		const Bool matOn = TheGlobalData->isModernTerrainMaterials() && GXBridge::Is_Available() && loadMaterials() &&
			updateMaterialIdMap(m_map);
		setMaterialConstants(matOn, view);
		// GeneralsX @feature dhaap 28/12/2026 ModernTerrainBorders: c46-c48, s5 (TerrainBorders.hlsli), always written
		setBorderConstants(TheGlobalData->isModernTerrainBorders() && updateBorderMap(m_map));
	}

	// GeneralsX @feature dhaap 30/11/2026 ModernTerrainSlopes: rock/strata variants (falls back to the plain programs
	// when a variant failed to compile/create). The curvature term samples the normal map bilinearly.
	const Bool shadowed = SunShadowMapClass::Is_Active();
	ShaderProgramClass *shadowProgram = m_shadowProgram;
	ShaderProgramClass *program = m_program;
	if (TheGlobalData->isModernTerrainSlopes())
	{
		ShaderProgramClass *slopes = shadowed ? m_slopesShadowProgram : m_slopesProgram;
		if (slopes != nullptr && !slopes->Has_Failed() && slopes->Get_VS_Handle(DX8_VERTEX_FORMAT) != 0 && slopes->Get_PS_Handle() != 0)
		{
			if (shadowed)
				shadowProgram = slopes;
			else
				program = slopes;
			DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
			DX8Wrapper::Set_DX8_Texture_Stage_State(4, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
			// c25 rock strength, slope start/full (1 - N.z), curvature strength
			// c26 1/strata period, grain frequency, ledge depth (world units), streak flatten
			Vector4 slopeParams[2];
			slopeParams[0].Set(1.0f, 0.17f, 0.48f, 1.0f);
			slopeParams[1].Set(1.0f / 8.0f, 1.0f / 5.0f, 1.2f, 0.5f);
			DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 9, &slopeParams[0], 2);
		}
	}

	// GeneralsX @feature dhaap 07/12/2026 ModernHDR: linear-light twins of the programs picked above
	const int slopesIdx = (program == m_slopesProgram || shadowProgram == m_slopesShadowProgram) ? 2 : 0;
	Bool hdrPicked = FALSE;
	if (ShaderProgramClass::Is_HDR_Linear())
	{
		if (ShaderProgramClass *h = getHDRProgram(slopesIdx + (shadowed ? 1 : 0)))
		{
			hdrPicked = TRUE;
			if (shadowed)
				shadowProgram = h;
			else
				program = h;
		}
	}
	// GeneralsX @feature dhaap 07/12/2026 ModernGBuffer: G-buffer twins of the programs picked above
	if (ShaderProgramClass::Is_GBuffer())
	{
		if (ShaderProgramClass *g = getGBufProgram((hdrPicked ? 4 : 0) + slopesIdx + (shadowed ? 1 : 0)))
		{
			if (shadowed)
				shadowProgram = g;
			else
				program = g;
		}
	}

	// GeneralsX @feature dhaap 27/11/2026 sun shadow map receiver variant while the map is active this frame
	if (shadowed && shadowProgram != nullptr && !shadowProgram->Has_Failed() &&
		shadowProgram->Get_VS_Handle(DX8_VERTEX_FORMAT) != 0 && shadowProgram->Get_PS_Handle() != 0)
	{
		DX8Wrapper::Set_Program(shadowProgram);
		SunShadowMapClass::Apply_Receiver();
	}
	else
	{
		DX8Wrapper::Set_Program(program);
	}
}

// GeneralsX @feature dhaap 29/11/2026 ShadowModulate pass (see W3DShaderManager::drawSunShadowModulate).
Bool TerrainShaderSM3::drawModulate(TextureClass *texture, UnsignedInt fvf, UnsignedShort startIndex, UnsignedShort polygonCount,
	UnsignedShort minVertexIndex, UnsignedShort vertexCount, Real alphaRef)
{
	if (!SunShadowMapClass::Is_Active() || polygonCount == 0 || m_modulateProgram == nullptr || m_modulateProgram->Has_Failed() ||
		m_modulateProgram->Get_VS_Handle(fvf) == 0 || m_modulateProgram->Get_PS_Handle() == 0)
		return FALSE;

	const DWORD savedColorWrite = getTerrainSM3RenderState(D3DRS_COLORWRITEENABLE);
	const DWORD savedStencil = getTerrainSM3RenderState(D3DRS_STENCILENABLE);

	DX8Wrapper::Set_Texture(0, texture);
	DX8Wrapper::Apply_Render_State_Changes();

	// Vertex constants (as TerrainShaderSM3::setPixelPass)
	Matrix4x4 world, view, proj;
	DX8Wrapper::Get_Transform(D3DTS_WORLD, world);
	DX8Wrapper::Get_Transform(D3DTS_VIEW, view);
	DX8Wrapper::Get_Transform(D3DTS_PROJECTION, proj);
	DX8Wrapper::Set_VS_Matrix(SM3_VS_WORLD, world.Transpose());
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE, (view * world).Transpose());
	DX8Wrapper::Set_VS_Matrix(SM3_VS_FEATURE_BASE + 4, proj.Transpose());
	const Bool fogOn = getTerrainSM3RenderState(D3DRS_FOGENABLE) == TRUE;
	const Real fogStart = dwordToFloat(getTerrainSM3RenderState(D3DRS_FOGSTART));
	const Real fogEnd = dwordToFloat(getTerrainSM3RenderState(D3DRS_FOGEND));
	const Real fogRange = fogEnd - fogStart;
	const Vector4 fogParams(fogStart, fogEnd, (fabsf(fogRange) > 1e-6f) ? 1.0f / fogRange : 0.0f, fogOn ? 1.0f : 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FOG_PARAMS, &fogParams, 1);
	const Vector4 vsMisc(getTerrainSM3RenderState(D3DRS_RANGEFOGENABLE) == TRUE ? 1.0f : 0.0f, 4.0e-6f, 0.0f, 0.0f);
	DX8Wrapper::Set_VS_Constants(SM3_VS_FEATURE_BASE + 8, &vsMisc, 1);

	// Pixel constants (light inputs exactly as TerrainSM3PS)
	Vector4 ps[8];
	ps[0].Set(TheGlobalData->m_terrainAmbient[0].red, TheGlobalData->m_terrainAmbient[0].green, TheGlobalData->m_terrainAmbient[0].blue, 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_AMBIENT, &ps[0], 1);
	ps[0].Set(alphaRef, 0.4f, 0.0f, 0.0f);	// hemi strength as TerrainShaderSM3::setPixelPass c16.w
	for (Int i = 0; i < MAX_GLOBAL_LIGHTS; i++)
	{
		if (i < TheGlobalData->m_numGlobalLights)
		{
			const Coord3D &pos = TheGlobalData->m_terrainLightPos[i];
			const RGBColor &diffuse = TheGlobalData->m_terrainDiffuse[i];
			ps[1 + i].Set(-pos.x, -pos.y, -pos.z, 0.0f);
			ps[4 + i].Set(diffuse.red, diffuse.green, diffuse.blue, 0.0f);
		}
		else
		{
			ps[1 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
			ps[4 + i].Set(0.0f, 0.0f, 0.0f, 0.0f);
		}
	}
	// Eye position from the rigid view matrix: eye = -R^T * t
	ps[7].Set(
		-(view[0][0] * view[0][3] + view[1][0] * view[1][3] + view[2][0] * view[2][3]),
		-(view[0][1] * view[0][3] + view[1][1] * view[1][3] + view[2][1] * view[2][3]),
		-(view[0][2] * view[0][3] + view[1][2] * view[1][3] + view[2][2] * view[2][3]), 1.0f);
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE, &ps[0], 8);
	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: road material (setRoadMaterial), c24-c26 + s9;
	// always written (c24.x = 0 = off).
	Vector4 rm[4];
	for (Int i = 0; i < 4; ++i)
		rm[i].Set(0.0f, 0.0f, 0.0f, 0.0f);
	const Bool roadMat = m_roadMat != nullptr && m_matState > 0 &&
		GXBridge::Bind_Texture8(9, getSetTexture(m_roadMat->set), true, false, 8);
	if (roadMat)
	{
		Real tm[11];
		getTuning(tm);
		// c24 on, 1 / tile size, detail gain x strength, albedo replace
		rm[0].Set(1.0f, 1.0f / tm[0], m_roadMat->gain * tm[1], m_roadMat->replace);
		// c25 mean colour of the road texture (gamma), normal strength
		rm[1].Set(m_roadMat->rgb[0] / 255.0f, m_roadMat->rgb[1] / 255.0f, m_roadMat->rgb[2] / 255.0f, tm[2]);
		// c26 fade near distance, 1 / fade range, roughness, specular strength
		rm[2].Set(tm[7], 1.0f / (tm[8] - tm[7]), m_matLib[m_roadMat->set].rough, tm[4]);
		// c27 relief depth of the road texture's own luminance, its texel size, road normal strength boost
		const Int tw = (texture && texture->Get_Width() > 0) ? texture->Get_Width() : 256;
		const Int th = (texture && texture->Get_Height() > 0) ? texture->Get_Height() : 256;
		rm[3].Set(tm[10], 1.0f / tw, 1.0f / th, 1.3f);
	}
	DX8Wrapper::Set_PS_Constants(SM3_PS_FEATURE_BASE + 8, &rm[0], 4);

	DX8Wrapper::Set_Program(m_modulateProgram);
	// The road / blend tile shaders set their ps_1_x through the raw device: DX8Wrapper's cached pixel shader may
	// be stale, which would leave the fixed-function pixel stage running with our VS.
	DX8Wrapper::Invalidate_Shader_Cache();
	SunShadowMapClass::Apply_Receiver();

	// 2x modulate: dst = dst * src * 2 (src = factor / 2), colour only, depth test with the VS bias, no depth writes.
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
	// Overlapping triangles of one draw (road joins, blend tiles) must not be darkened twice: stencil bit 0x80
	// marks modulated pixels.
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILREF, 0x80);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILMASK, 0x80);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILWRITEMASK, 0x80);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
	DX8Wrapper::Draw_Triangles(startIndex, polygonCount, minVertexIndex, vertexCount);

	// Clear the marker bit again over everything the geometry covers (later stencil users expect it zero).
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_ALWAYS);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
	DX8Wrapper::Draw_Triangles(startIndex, polygonCount, minVertexIndex, vertexCount);

	DX8Wrapper::Clear_Program();
	SunShadowMapClass::Unbind();
	if (roadMat)	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials
		GXBridge::Bind_Texture8(9, nullptr, true, false, 1);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILREF, 0);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILMASK, 0xffffffff);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILWRITEMASK, 0xffffffff);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_STENCILENABLE, savedStencil);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, savedColorWrite);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	ShaderClass::Invalidate();	// blend / depth / fog states are re-applied by the next Set_Shader
	return TRUE;
}

Int TerrainShaderSM3::set(Int pass)
{
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	DX8Wrapper::Apply_Render_State_Changes();

	if (pass == 0)
	{
		// Depth only, fixed function: no textures needed.
		DX8Wrapper::Clear_Program();
		m_savedColorWrite = DX8Wrapper::Get_DX8_Render_State(D3DRS_COLORWRITEENABLE);
		if (m_savedColorWrite == 0x12345678)	// cache invalidated: the device default
			m_savedColorWrite = D3DCOLORWRITEENABLE_RED|D3DCOLORWRITEENABLE_GREEN|D3DCOLORWRITEENABLE_BLUE|D3DCOLORWRITEENABLE_ALPHA;
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0);
	}
	else
	{
		setPixelPass();
	}
	return TRUE;
}

void TerrainShaderSM3::reset()
{
	DX8Wrapper::Clear_Program();

	IDirect3DDevice8 *dev = DX8Wrapper::_Get_D3D_Device8();
	for (Int stage = 0; stage <= 5; stage++)	// GeneralsX @feature dhaap 28/12/2026 s5 = ModernTerrainBorders cell map
		dev->SetTexture(stage, nullptr);	//release references to any texture
	SunShadowMapClass::Unbind();	// GeneralsX @feature dhaap 27/11/2026 s7 (cached, no-op when unbound)
	if (m_matBound)	// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: s9-s15
	{
		for (unsigned smp = 9; smp <= 15; ++smp)
			GXBridge::Bind_Texture8(smp, nullptr, true, false, 1);
		m_matBound = FALSE;
	}

	DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, m_savedColorWrite);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);

	DX8Wrapper::Invalidate_Cached_Render_States();
}

///Cloud layer rendering shader - used for objects similar to terrain which only need the cloud layer.
class CloudTextureShader : public W3DShaderInterface
{
	virtual Int set(Int stage) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	Int m_stageOfSet;
} cloudTextureShader;

///List of different cloud shader implementations in order of preference
W3DShaderInterface *CloudShaderList[]=
{
	&cloudTextureShader,
	nullptr
};

Int CloudTextureShader::init()
{
	W3DShaders[W3DShaderManager::ST_CLOUD_TEXTURE]=&cloudTextureShader;
	W3DShadersPassCount[W3DShaderManager::ST_CLOUD_TEXTURE]=1;

	return TRUE;
}

/**Setup a certain texture stage to project our cloud texture*/
Int CloudTextureShader::set(Int stage)
{
	Matrix4x4 curView;
	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

	D3DXMATRIX inv;
	float det;

	D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

	//Get a texture matrix that applies the current cloud position
	terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv,false);	//update curView with texture matrix

	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
	DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+stage), curView);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLORARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLORARG2, D3DTA_CURRENT );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLOROP,   D3DTOP_MODULATE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAARG2, D3DTA_CURRENT );
	DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(stage, W3DShaderManager::getShaderTexture(stage)->Peek_D3D_Texture());

	m_stageOfSet=stage;
	return TRUE;
}

void CloudTextureShader::reset()
{
	//Free reference to texture
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(m_stageOfSet, nullptr);
	//Turn off texture projection
	DX8Wrapper::Set_DX8_Texture_Stage_State( m_stageOfSet, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( m_stageOfSet, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|m_stageOfSet);

	DX8Wrapper::Set_DX8_Texture_Stage_State( m_stageOfSet, D3DTSS_COLOROP,   D3DTOP_DISABLE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( m_stageOfSet, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
}

/*===========================================================================================*/
/*=========      Road Shaders	=========================================================*/
/*===========================================================================================*/
class RoadShaderPixelShader : public W3DShaderInterface
{
	DWORD					m_dwBaseNoise2PixelShader;	///<handle to road/double noise D3D pixel shader

	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual void reset() override;		///<do any custom resetting necessary to bring W3D in sync.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual Int shutdown() override;			///<release resources used by shader
} roadShaderPixelShader;

class RoadShader2Stage : public W3DShaderInterface
{	friend class RoadShaderPixelShader;	//pixel shader version uses some of the same features.

	virtual Int set(Int pass) override;		///<setup shader for the specified rendering pass.
	virtual Int init() override;			///<perform any one time initialization and validation
	virtual void reset() override;
} roadShader2Stage;

///List of different terrain shader implementations in order of preference
W3DShaderInterface *RoadShaderList[]=
{
	&roadShaderPixelShader,
	&roadShader2Stage,
	nullptr
};

Int RoadShaderPixelShader::shutdown()
{
	if (m_dwBaseNoise2PixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBaseNoise2PixelShader);

	m_dwBaseNoise2PixelShader=0;

	return TRUE;
}

Int RoadShaderPixelShader::init()
{
	Int res;

	//this shader will also use the 2Stage shader for some of the passes so initialize it too.
	if (roadShader2Stage.init() && (res=W3DShaderManager::getChipset()) >= DC_GENERIC_PIXEL_SHADER_1_1)
	{
		if (res >= DC_GENERIC_PIXEL_SHADER_1_1)
		{
			//this shader needs some assets that need to be loaded
			//shader declaration
			DWORD Declaration[]=
			{
				(D3DVSD_STREAM(0)),
				(D3DVSD_REG(0, D3DVSDT_FLOAT3)), // Position
				(D3DVSD_REG(1, D3DVSDT_D3DCOLOR)), // Diffuse
				(D3DVSD_REG(2, D3DVSDT_FLOAT2)), //  Texture Coordinates
				(D3DVSD_END())
			};

			// GeneralsX @bugfix BenderAI 13/02/2026 - Graceful fallback when roadnoise2.pso doesn't exist
			//version which blends 2 noise textures.
			HRESULT hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\roadnoise2.pso", &Declaration[0], 0, false, &m_dwBaseNoise2PixelShader);
			if (FAILED(hr))
			{
				DEBUG_LOG(("W3DShaderManager: roadnoise2.pso not found, using 2-stage fallback"));
				// Fall back to 2-stage shader - don't fail init
				return TRUE;
			}

			//Only set this shader for use in dual noise mode.  The 2Stage shader will take care of
			//all the other modes.
			W3DShaders[W3DShaderManager::ST_ROAD_BASE_NOISE12]=&roadShaderPixelShader;
			W3DShadersPassCount[W3DShaderManager::ST_ROAD_BASE_NOISE12]=1;
			DEBUG_LOG(("W3DShaderManager: Using pixel shader for road dual-noise mode"));
			return TRUE;
		}
	}
	return FALSE;
}

Int RoadShaderPixelShader::set(Int pass)
{
	DX8Wrapper::Set_Texture(0,W3DShaderManager::getShaderTexture(0));
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	DX8Wrapper::Apply_Render_State_Changes();

	//tell pixel shader which UV set to use for each stage
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0 );

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,true);	//blend roads into terrain
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);

	Matrix4x4 curView;
	DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

	D3DXMATRIX inv;
	float det;
	D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

	if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex)
	{	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	}
	else
	{	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_POINT);
	}

	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	// Two output coordinates are used.
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

	DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

	DX8Wrapper::Set_Texture(1,W3DShaderManager::getShaderTexture(1));
	DX8Wrapper::Set_Texture(2,W3DShaderManager::getShaderTexture(2));

	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBaseNoise2PixelShader);

	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MINFILTER, D3DTEXF_POINT);
	DX8Wrapper::Set_DX8_Texture_Stage_State(2, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

	terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv, false);	//get texture projection matrix
	DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, curView);

	terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv, false);	//get texture projection matrix
	DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE2, curView);

	DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
	// Two output coordinates are used.
	DX8Wrapper::Set_DX8_Texture_Stage_State(2,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

	return TRUE;
}

void RoadShaderPixelShader::reset()
{

	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);	//turn off pixel shader

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|2);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|3);


	DX8Wrapper::Invalidate_Cached_Render_States();
}

Int RoadShader2Stage::init()
{
	//no special device validation needed - anything in our min spec should handle this.
	W3DShaders[W3DShaderManager::ST_ROAD_BASE]=&roadShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_ROAD_BASE]=1;
	W3DShaders[W3DShaderManager::ST_ROAD_BASE_NOISE1]=&roadShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_ROAD_BASE_NOISE1]=1;
	W3DShaders[W3DShaderManager::ST_ROAD_BASE_NOISE2]=&roadShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_ROAD_BASE_NOISE2]=1;
	W3DShaders[W3DShaderManager::ST_ROAD_BASE_NOISE12]=&roadShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_ROAD_BASE_NOISE12]=2;

	return TRUE;
}

Int RoadShader2Stage::set(Int pass)
{
	//First stage always contains base texture.
	DX8Wrapper::Set_Texture(0,W3DShaderManager::getShaderTexture(0));
	//Force system to apply world/view transforms.
	DX8Wrapper::Apply_Render_State_Changes();

	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ZWRITEENABLE,FALSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);

	// Modulate the diffuse color with the texture as lighting comes from diffuse.
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_MODULATE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE );
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0 );
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,true);	//blend roads into terrain

	if (pass == 0)
	{
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);

		if (W3DShaderManager::getCurrentShader() >= W3DShaderManager::ST_ROAD_BASE_NOISE1)
		{	//second texture unit will contain a noise pass
			Matrix4x4 curView;
			DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

			D3DXMATRIX inv;
			float det;
			D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

			if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex)
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
			else
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_POINT);

			DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
			// Two output coordinates are used.
			DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

			DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
			DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG2, D3DTA_CURRENT );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_MODULATE );

			if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_ROAD_BASE_NOISE12)
			{
				//full shader, apply noise 1 in pass 0.
				DX8Wrapper::Set_Texture(1,W3DShaderManager::getShaderTexture(1));
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

				terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView, &inv, false);	//get texture projection matrix
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, curView);
			}
			else
			{
				//single noise texture shader
				if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_ROAD_BASE_NOISE1)
				{
					//cloud map
					DX8Wrapper::Set_Texture(1,W3DShaderManager::getShaderTexture(1));
					terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView, &inv, false);	//update curView with texture matrix
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				}
				else
				{
					//light map
					DX8Wrapper::Set_Texture(1,W3DShaderManager::getShaderTexture(2));
					terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv, false);	//update curView with texture matrix
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				}
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, curView);
			}
		}
		else
		{
			//just base texturing
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
		}
	}
	else
	{	//pass 1, apply additional noise pass
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex)
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		else
			DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_POINT);

		DX8Wrapper::Set_Texture(1,W3DShaderManager::getShaderTexture(2));

		terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView, &inv, false);	//update curView with texture matrix
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

		//Copy alpha channel into stage 1 but mask out color channel by replacing with white.
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
		//Force color channel to white by copying the alpha into RGB
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE|D3DTA_ALPHAREPLICATE);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_SELECTARG2);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG1 );

		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_BLENDCURRENTALPHA);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAARG2, D3DTA_CURRENT );
		DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

		//Modulate into existing roads with clouds applied. - only apply where roads are transparent by
		//using road texture as a mask.
		DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_ZERO);
		DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_SRCCOLOR);

		DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE0, curView);
	}

	return TRUE;
}

void RoadShader2Stage::reset()
{
	ShaderClass::Invalidate();

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);
}

/** List of all custom shader lists - each list in this list contains variations of the same
	shader to allow it to work on different hardware configurations.
*/
W3DShaderInterface **MasterShaderList[]=
{
	TerrainShaderList,
	ShroudShaderList,
	FlatShroudShaderList,
	RoadShaderList,
	MaskShaderList,
	CloudShaderList,
	FlatTerrainShaderList,
	TerrainSM3ShaderList,	// GeneralsX @feature dhaap 27/11/2026 ModernTerrainShader
	nullptr
};

/** List of all custom filter lists - each list in this list contains variations of the same
	filter to allow it to work on different hardware configurations.
*/
W3DFilterInterface **MasterFilterList[]=
{
	ScreenDefaultFilterList,
	ScreenBWFilterList,
	ScreenMotionBlurFilterList,
	ScreenCrossFadeFilterList,
	nullptr
};

// W3DShaderManager::W3DShaderManager =========================================
/** Constructor - just clears some variables */
//=============================================================================
W3DShaderManager::W3DShaderManager()
{
	m_currentShader = ST_INVALID;
	m_currentFilter = FT_NULL_FILTER;
	m_oldRenderSurface = nullptr;
	m_renderTexture = nullptr;
	m_newRenderSurface = nullptr;
	m_oldDepthSurface = nullptr;
	m_renderingToTexture = false;
	Int i;
	for (i=0; i<W3DShaderManager::ST_MAX; i++)
	{	W3DShaders[i]=nullptr;
		W3DShadersPassCount[i]=0;
	}
	for (i=0; i<FT_MAX; i++)
	{	W3DFilters[i]=nullptr;
	}
	for (i=0; i<8; i++)
	{
		m_Textures[i]=nullptr;
	}
	m_currentShader=(W3DShaderManager::ShaderTypes)-1;
}

// W3DShaderManager::init =======================================================
/** Walk through all shaders and find versions suitable for current hardware */
//=============================================================================
void W3DShaderManager::init()
{
	int i,j;

	D3DSURFACE_DESC desc;
	// For now, check & see if we are gf3 or higher on the food chain.

	ChipsetType res=DC_UNKNOWN;
	if ((res=W3DShaderManager::getChipset()) != 0)
	{
		m_currentChipset = res;	//cache the current chipset.

		//Some of our effects require an offscreen render target, so try creating it here.
		HRESULT hr=DX8Wrapper::_Get_D3D_Device8()->GetRenderTarget(&m_oldRenderSurface);

		if (hr != S_OK || !m_oldRenderSurface)
			return;

		m_oldRenderSurface->GetDesc(&desc);
		
		// TheSuperHackers @bugfix Redirecting rendering to a non-multisampled texture
		// while using a multisampled depth buffer is an API violation in DX8.
		if (desc.MultiSampleType == D3DMULTISAMPLE_NONE)
		{
			hr=DX8Wrapper::_Get_D3D_Device8()->CreateTexture(desc.Width,desc.Height,1,D3DUSAGE_RENDERTARGET,desc.Format,D3DPOOL_DEFAULT,&m_renderTexture);
		}
		else
		{
			// Force failure path to avoid MSAA mismatch
			hr = E_FAIL;
		}

		if (hr != S_OK)
		{
			SAFE_RELEASE(m_oldRenderSurface);
			m_renderTexture = nullptr;
		} else {
			hr = m_renderTexture->GetSurfaceLevel(0, &m_newRenderSurface);
			if (hr != S_OK)
			{
				SAFE_RELEASE(m_renderTexture);
				m_newRenderSurface = nullptr;
			}	else {
				hr = DX8Wrapper::_Get_D3D_Device8()->GetDepthStencilSurface(&m_oldDepthSurface);
				if (hr != S_OK)
				{
					SAFE_RELEASE(m_newRenderSurface);
					SAFE_RELEASE(m_renderTexture);
					m_oldDepthSurface = nullptr;
				}
			}
		}
	}

	W3DShaderInterface **shaders;

	for (i=0; MasterShaderList[i] != nullptr; i++)
	{
		shaders=MasterShaderList[i];
		for (j=0; shaders[j] != nullptr; j++)
		{
			if (shaders[j]->init())
				break;	//found a working shader
		}
	}
	W3DFilterInterface **filters;

	for (i=0; MasterFilterList[i] != nullptr; i++)
	{
		filters=MasterFilterList[i];
		for (j=0; filters[j] != nullptr; j++)
		{
			if (filters[j]->init())
				break;	//found a working shader
		}
	}

	DEBUG_LOG(("ShaderManager ChipsetID %d", res));
}

// W3DShaderManager::shutdown =======================================================
/** Any shaders which allocate resources will be allowed to free them */
//=============================================================================
void W3DShaderManager::shutdown()
{
	SAFE_RELEASE(m_newRenderSurface);
	SAFE_RELEASE(m_renderTexture);
	SAFE_RELEASE(m_oldRenderSurface);
	SAFE_RELEASE(m_oldDepthSurface);
	m_currentShader = ST_INVALID;
	m_currentFilter = FT_NULL_FILTER;
	//release any assets associated with a shader (vertex/pixel shaders, textures, etc.)
	Int i=0;
	for (; i<W3DShaderManager::ST_MAX; i++) {
		if (W3DShaders[i]) {
			W3DShaders[i]->shutdown();
		}
	}

	for (i=0; i < FT_MAX; i++)
	{
		if (W3DFilters[i])
		{
			W3DFilters[i]->shutdown();
		}
	}
}

//=============================================================================
void W3DShaderManager::updateCloud()
{
	terrainShader2Stage.updateCloud();
}

// W3DShaderManager::getShaderPasses =======================================================
/** Return number of renderig passes required in perform the desired shader on current
	hardware.  App will need to re-render the polygons this many times to complete the
	effect.
 */
//=============================================================================
Int W3DShaderManager::getShaderPasses(ShaderTypes shader)
{
	return W3DShadersPassCount[shader];
}

// W3DShaderManager::setShader =======================================================
/** Must call this method before each rendering pass in order to perform proper D3D
	setup for each shader.
 */
//=============================================================================
Int W3DShaderManager::setShader(ShaderTypes shader, Int pass)
{
	if (shader == m_currentShader && pass == m_currentShaderPass)
		return TRUE;	//shader is already set
	m_currentShader=shader;
	m_currentShaderPass = pass;
	if (W3DShaders[shader])
		return W3DShaders[shader]->set(pass);
	return FALSE;
}

// GeneralsX @feature dhaap 27/11/2026 ModernTerrainShader entry points (see TerrainShaderSM3)
// GeneralsX @feature dhaap 29/11/2026 sun shadow modulate pass for fixed-function terrain surfaces
Bool W3DShaderManager::drawSunShadowModulate(TextureClass *texture, UnsignedInt fvf, UnsignedShort startIndex, UnsignedShort polygonCount,
	UnsignedShort minVertexIndex, UnsignedShort vertexCount, Real alphaRef)
{
	return terrainShaderSM3.drawModulate(texture, fvf, startIndex, polygonCount, minVertexIndex, vertexCount, alphaRef);
}

// GeneralsX @feature dhaap 08/12/2026 ModernTerrainMaterials: material of the road texture drawn next by
// drawSunShadowModulate (null = none)
void W3DShaderManager::setRoadMaterial(const char *texturePath)
{
	terrainShaderSM3.setRoadMaterial(texturePath);
}

Bool W3DShaderManager::canUseTerrainSM3()
{
	return W3DShaders[ST_TERRAIN_SM3] == &terrainShaderSM3 && terrainShaderSM3.isUsable();
}

void W3DShaderManager::setTerrainSM3Layers(Bool cloud, Bool lightMap)
{
	terrainShaderSM3.setLayers(cloud, lightMap);
}

// W3DShaderManager::resetShader =======================================================
/** Must call this method after all polygons and rendering passes have been submitted.
	This method allows D3D to reset itself to a default state that doesn't conflict
	with the WW3D2 Shader system.
 */
//=============================================================================
void W3DShaderManager::resetShader(ShaderTypes shader)
{
	if (m_currentShader == ST_INVALID)
		return;	//last shader is already reset.
	if (W3DShaders[shader])
		W3DShaders[shader]->reset();
	m_currentShader = ST_INVALID;
}
// W3DShaderManager::filterPreRender =======================================================
/** Call to view filter shaders before rendering starts.
 */
//=============================================================================
Bool W3DShaderManager::filterPreRender(FilterTypes filter, Bool &skipRender, CustomScenePassModes &scenePassMode)
{
	if (W3DFilters[filter])
	{	Bool result=W3DFilters[filter]->preRender(skipRender,scenePassMode);
		if (result)
			m_currentFilter = filter;
		return result;
	}
	return FALSE;
}

// W3DShaderManager::filterPostRender =======================================================
/** Call to view filter shaders after rendering is complete.
 */
//=============================================================================
Bool W3DShaderManager::filterPostRender(FilterTypes filter, FilterModes mode, Coord2D &scrollDelta, Bool &doExtraRender)
{
	if (W3DFilters[filter])
		return W3DFilters[filter]->postRender(mode, scrollDelta,doExtraRender);

	m_currentFilter = FT_NULL_FILTER;
	return FALSE;
}

// W3DShaderManager::filterPostRender =======================================================
/** Call to view filter shaders after rendering is complete.
 */
//=============================================================================
	static Bool filterSetup(FilterTypes filter, FilterModes mode);
Bool W3DShaderManager::filterSetup(FilterTypes filter, FilterModes mode)
{
	if (W3DFilters[filter])
		return W3DFilters[filter]->setup(mode);
	return FALSE;
}

/*Draws 2 triangles covering the viewport given the current render states*/
void W3DShaderManager::drawViewport(Int color)
{
	LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

	struct _TRANS_LIT_TEX_VERTEX {
		D3DXVECTOR4 p;
		DWORD color;   // diffuse color
		float	u;
		float	v;
	} v[4];

	Int xpos, ypos, width, height;

	TheTacticalView->getOrigin(&xpos,&ypos);
	width=TheTacticalView->getWidth();
	height=TheTacticalView->getHeight();

	//bottom right
	v[0].p = D3DXVECTOR4( xpos+width-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[0].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[0].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top right
	v[1].p = D3DXVECTOR4( xpos+width-0.5f, ypos-0.5f, 0.0f, 1.0f );
	v[1].u = (Real)(xpos+width)/(Real)TheDisplay->getWidth();	v[1].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	//bottom left
	v[2].p = D3DXVECTOR4(  xpos-0.5f, ypos+height-0.5f, 0.0f, 1.0f );
	v[2].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[2].v = (Real)(ypos+height)/(Real)TheDisplay->getHeight();
	//top left
	v[3].p = D3DXVECTOR4(  xpos-0.5f,  ypos-0.5f, 0.0f, 1.0f );
	v[3].u = (Real)(xpos)/(Real)TheDisplay->getWidth();	v[3].v = (Real)(ypos)/(Real)TheDisplay->getHeight();
	v[0].color = color;
	v[1].color = color;
	v[2].color = color;
	v[3].color = color;

	//draw polygons like this is very inefficient but for only 2 triangles, it's
	//not worth bothering with index/vertex buffers.
	pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

	pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));
}

// W3DShaderManager::startRenderToTexture =======================================================
/** Starts rendering to a texture.
 */
//=============================================================================
void W3DShaderManager::startRenderToTexture()
{
	DEBUG_ASSERTCRASH(!m_renderingToTexture, ("Already rendering to texture - cannot nest calls."));

	if (m_renderingToTexture || m_newRenderSurface==nullptr || m_oldDepthSurface==nullptr) return;
	HRESULT hr = DX8Wrapper::_Get_D3D_Device8()->SetRenderTarget(m_newRenderSurface,m_oldDepthSurface);

	// TheSuperHackers @bugfix If SetRenderTarget fails (e.g. due to MSAA forced by driver
	// profile causing a depth buffer mismatch that D3DSURFACE_DESC doesn't report), permanently
	// disable RTT to prevent repeated failures and accidental backbuffer clears.
	if (hr != S_OK)
	{
		// Permanently disable RTT
		SAFE_RELEASE(m_newRenderSurface);
		SAFE_RELEASE(m_renderTexture);
		SAFE_RELEASE(m_oldRenderSurface);
		SAFE_RELEASE(m_oldDepthSurface);
		return;
	}

	m_renderingToTexture = true;
	if (TheGlobalData->m_showSoftWaterEdge)
	{
		//Soft water edges use frame buffer destination alpha so we must clear it to a known value.
		if (m_currentFilter == FT_VIEW_MOTION_BLUR_FILTER || m_currentFilter == FT_VIEW_CROSSFADE)
		{
			//these filters rely on the previous frame being visible so we must be careful about clearing
			//frame buffer.  Only clear the alpha channel
			DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_ALPHA);	//only clear alpha
			ShaderClass shader=ShaderClass::_PresetOpaqueSolidShader;
			shader.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);
			shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
			DX8Wrapper::Set_Shader(shader);

			VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
			DX8Wrapper::Set_Material(vmat);
			REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.

			drawViewport(0x00ffffff | (((Int)(TheWaterTransparency->m_minWaterOpacity*255.0f)) <<24));
			DX8Wrapper::Set_DX8_Render_State(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_RED|D3DCOLORWRITEENABLE_GREEN|D3DCOLORWRITEENABLE_BLUE);	//disable writes to alpha
		}
		else	//normal clear that overwrites everything.
			Renderer::Clear(true, false, Vector3( 0.0f, 0.0f, 0.0f ), TheWaterTransparency->m_minWaterOpacity);
	}
}

// W3DShaderManager::startRenderToTexture =======================================================
/** Ends rendering to a texture.
 */
//=============================================================================
IDirect3DTexture8 *W3DShaderManager::endRenderToTexture()
{
	DEBUG_ASSERTCRASH(m_renderingToTexture, ("Not rendering to texture."));
	if (!m_renderingToTexture) return nullptr;
	HRESULT hr = DX8Wrapper::_Get_D3D_Device8()->SetRenderTarget(m_oldRenderSurface,m_oldDepthSurface);	//restore original render target
	DEBUG_ASSERTCRASH(hr==S_OK, ("Set target failed unexpectedly."));
	if (hr == S_OK)
	{
		//assume render target texture will be in stage 0.  Most hardware has "conditional" support for
		//non-power-of-2 textures so we must force some required states:
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSW, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_MIPFILTER, D3DTEXF_NONE);

		m_renderingToTexture = false;
	}
	return m_renderTexture;
}

/**Returns texture containing the image that was last rendered using any of the effects requiring render target
textures.  Used mostly for cross-fading effects that need an unmodified version of the view before the effect
was applied.  NOTE: This texture does not survive device reset.. so quit effect on reset!*/
IDirect3DTexture8 *W3DShaderManager::getRenderTexture()
{
	return m_renderTexture;
}

enum GraphicsVenderID CPP_11(: Int)
{
	DC_NVIDIA_VENDOR_ID	= 0x10DE,
	DC_3DFX_VENDOR_ID	= 0x121A,
	DC_ATI_VENDOR_ID	= 0x1002
};

// W3DShaderManager::ChipsetType =======================================================
/** Returns the chipset used by the currently active rendering device.  Can be useful
	for coding around specific driver bugs.
 */
//=============================================================================
ChipsetType W3DShaderManager::getChipset()
{
	//check if globaldata has an override for current chipset
	if (TheGlobalData && TheGlobalData->m_chipSetType != DC_UNKNOWN)
		return (ChipsetType)TheGlobalData->m_chipSetType;

	ChipsetType chip=DC_UNKNOWN;
	IDirect3D8* d3d8Interface=DX8Wrapper::_Get_D3D8();

	if (d3d8Interface && DX8Wrapper::_Get_D3D_Device8())
	{

		D3DADAPTER_IDENTIFIER8 did;
		::ZeroMemory(&did, sizeof(D3DADAPTER_IDENTIFIER8));
	/*	HRESULT res = */ d3d8Interface->GetAdapterIdentifier(0,D3DENUM_NO_WHQL_LEVEL,&did);
		*((LARGE_INTEGER*)&m_driverVersion) = did.DriverVersion;

		if(did.VendorId == DC_NVIDIA_VENDOR_ID)
		{
			m_currentVendor = DC_NVIDIA_VENDOR_ID;

			if (did.DeviceId == 0x20)
				return DC_TNT;

			if (did.DeviceId >= 0x28 && did.DeviceId < 0x100)
				return DC_TNT2;

			if ( (did.DeviceId >= 0x100 && did.DeviceId <= 0x103) ||	//GeForce
				 (did.DeviceId >= 0x110 && did.DeviceId <= 0x113) ||	//GeForce2 MX
						 (did.DeviceId >= 0x150 && did.DeviceId <= 0x153) )	//GeForce2
           		return DC_GEFORCE2;

			if (did.DeviceId >= 0x200 && did.DeviceId < 0x250)
				return DC_GEFORCE3;

			if (did.DeviceId >= 0x250)
				return DC_GEFORCE4;
		}
		else
		if(did.VendorId == DC_3DFX_VENDOR_ID)
		{
			m_currentVendor = DC_3DFX_VENDOR_ID;

			if (did.DeviceId == 0x0002)
				return DC_VOODOO2;
			if (did.DeviceId == 0x0005)
				return DC_VOODOO3;
			if (did.DeviceId == 0x0008)	///@todo: Just guessing on this one - find actual Voodoo4 deviceID.
				return DC_VOODOO4;
			if (did.DeviceId == 0x0009)
				return DC_VOODOO5;
		}
		else
		if(did.VendorId == DC_ATI_VENDOR_ID)
		{
			m_currentVendor = DC_ATI_VENDOR_ID;

			if (did.DeviceId == 0x5144)
				return DC_RADEON;
			if (did.DeviceId == 0x514C)
				return DC_RADEON_8500;
			if (did.DeviceId == 0x4e44)
				return DC_RADEON_9700;
		}

		//None of the vendor specific ID's matched so use generic means to classify the card
		Int maxTextures=DX8Wrapper::Get_Current_Caps()->Get_Max_Simultaneous_Textures();
		Real pixelShaderVersion;

		char buf[256];

		//Convert version to Real
		sprintf(buf,"%d.%d",DX8Wrapper::Get_Current_Caps()->Get_Pixel_Shader_Major_Version(),DX8Wrapper::Get_Current_Caps()->Get_Pixel_Shader_Minor_Version());
		sscanf(buf,"%f",&pixelShaderVersion);

		if (maxTextures >= 4)
		{	if (pixelShaderVersion >= 1.1f)
				chip=DC_GENERIC_PIXEL_SHADER_1_1;
			if (pixelShaderVersion >= 1.4f)
				chip=DC_GENERIC_PIXEL_SHADER_1_4;
			if (maxTextures >= 8 && pixelShaderVersion >= 2.0f)
				chip=DC_GENERIC_PIXEL_SHADER_2_0;
		}
	}

	return chip;
}

//=============================================================================
// WaterRenderObjClass::LoadAndCreateShader
//=============================================================================
/** Loads and creates a D3D pixel or vertex shader.*/
//=============================================================================
HRESULT W3DShaderManager::LoadAndCreateD3DShader(const char* strFilePath, const DWORD* pDeclaration, DWORD Usage, Bool ShaderType, DWORD* pHandle)
{
	if (getChipset() < DC_GENERIC_PIXEL_SHADER_1_1)
		return E_FAIL;	//don't allow loading any shaders if hardware can't handle it.

	try
	{
		File *file = nullptr;
		HRESULT hr;

		// GeneralsX @bugfix BenderAI 18/02/2026 Add comprehensive asset loading diagnostics
		const char* shaderTypeStr = ShaderType ? "VERTEX" : "PIXEL";
		fprintf(stderr, "[ASSET_LOAD] Attempting to load shader (%s): file='%s'\n", 
			shaderTypeStr, strFilePath ? strFilePath : "(null)");

		// GeneralsX @bugfix BenderAI 18/02/2026 Normalize path for cross-platform compatibility (fighter19 pattern)
		// On Linux, backslashes must be converted to forward slashes for VFS path lookup
		AsciiString normalizedPath = FileSystem::normalizePath(AsciiString(strFilePath));
		if (normalizedPath.isEmpty())
		{
			// Normalization failed - path might be invalid
			fprintf(stderr, "[ASSET_FAIL] Could not normalize path: original='%s'\n", 
				strFilePath ? strFilePath : "(null)");
			char debugMsg[512];
			snprintf(debugMsg, sizeof(debugMsg), "ERROR: Could not normalize shader file path: '%s'\n", 
				strFilePath ? strFilePath : "(null)");
			OutputDebugString(debugMsg);
			return E_FAIL;
		}

		fprintf(stderr, "[ASSET_PATH] Original: '%s' -> Normalized: '%s'\n", 
			strFilePath ? strFilePath : "(null)", normalizedPath.str());

		file = TheFileSystem->openFile(normalizedPath.str(), File::READ | File::BINARY);
		if (file == nullptr)
		{
			// GeneralsX @bugfix BenderAI 13/02/2026 Log actual filename that's missing
			fprintf(stderr, "[ASSET_FAIL] File not found in VFS: normalized_path='%s'\n", 
				normalizedPath.str());
			char debugMsg[512];
			snprintf(debugMsg, sizeof(debugMsg), "ERROR: Could not find shader file: '%s' (normalized: '%s')\n", 
				strFilePath ? strFilePath : "(null)", normalizedPath.str());
			OutputDebugString(debugMsg);
			return E_FAIL;
		}

		FileInfo fileInfo;
		TheFileSystem->getFileInfo(normalizedPath, &fileInfo);
		DWORD dwFileSize = fileInfo.sizeLow;

		fprintf(stderr, "[ASSET_LOAD] File found: path='%s' size=%u bytes\n", 
			normalizedPath.str(), dwFileSize);

		// GeneralsX @bugfix BenderAI 13/02/2026 Use new[] instead of HeapAlloc (fighter19 pattern)
		const DWORD* pShader = new DWORD[dwFileSize / sizeof(DWORD)]();
		if (!pShader)
		{
			fprintf(stderr, "[ASSET_FAIL] Out of memory allocating %u bytes for shader data\n", dwFileSize);
			OutputDebugString( "Failed to allocate memory to load shader\n " );
			file->close();
			return E_FAIL;
		}

		file->read((void *)pShader, dwFileSize);
		file->close();
		file = nullptr;

		if (ShaderType) // SHADERTYPE_VERTEX
		{
			hr = DX8Wrapper::_Get_D3D_Device8()->CreateVertexShader(pDeclaration, pShader, pHandle, Usage);
		}
		else // SHADERTYPE_PIXEL
		{
			hr = DX8Wrapper::_Get_D3D_Device8()->CreatePixelShader(pShader, pHandle);
		}

		// GeneralsX @bugfix BenderAI 13/02/2026 Use delete[] instead of HeapFree (fighter19 pattern)
		delete[] pShader;

		if (FAILED(hr))
		{
			fprintf(stderr, "[ASSET_FAIL] Failed to create %s shader: original='%s' hr=0x%08x\n", 
				shaderTypeStr, strFilePath ? strFilePath : "(null)", hr);
			OutputDebugString( "Failed to create shader\n ");
			return E_FAIL;
		}

		fprintf(stderr, "[ASSET_OK] Successfully created %s shader: original='%s' handle=0x%x\n", 
			shaderTypeStr, strFilePath ? strFilePath : "(null)", *pHandle);
	}
	catch(...)
	{
		fprintf(stderr, "[ASSET_FAIL] Exception loading shader: file='%s'\n", 
			strFilePath ? strFilePath : "(null)");
		OutputDebugString( "Error opening file \n" );
		return E_FAIL;
	}

	return S_OK;
}

//For the MP test, we're enforcing high min-spec requirements that need to be verified.
#define MIN_INTEL_CPU_FREQ	1300
#define MIN_AMD_CPU_FREQ	1100
#define MIN_ACCEPTED_FREQUENCY	1300
#define MIN_ACCEPTED_MEMORY	(1024*1024*256)	//256 MB
#define MIN_ACCEPTED_TEXTURE_MEMORY	(1024*1024*30)	//30 MB

/**Hack to give gameengine access to this function*/
Bool testMinimumRequirements(ChipsetType *videoChipType, CpuType *cpuType, Int *cpuFreq, MemValueType *numRAM, Real *intBenchIndex, Real *floatBenchIndex, Real *memBenchIndex)
{
	return W3DShaderManager::testMinimumRequirements(videoChipType,cpuType,cpuFreq,numRAM,intBenchIndex,floatBenchIndex,memBenchIndex);
}

Bool W3DShaderManager::testMinimumRequirements(ChipsetType *videoChipType, CpuType *cpuType, Int *cpuFreq, MemValueType *numRAM, Real *intBenchIndex, Real *floatBenchIndex, Real *memBenchIndex)
{
	if (videoChipType)
		*videoChipType = getChipset();

	if (cpuType)
	{
		*cpuType = XX;	//unknown

		//Check if it's an Athlon
		if (CPUDetectClass::Get_Processor_Manufacturer() == CPUDetectClass::MANUFACTURER_AMD &&
				CPUDetectClass::Get_AMD_Processor() >= CPUDetectClass::AMD_PROCESSOR_ATHLON_025)
				*cpuType = K7;

		//Check if it's a P3
		if (CPUDetectClass::Get_Processor_Manufacturer() == CPUDetectClass::MANUFACTURER_INTEL &&
				CPUDetectClass::Get_Intel_Processor() >= CPUDetectClass::INTEL_PROCESSOR_PENTIUM_III_MODEL_7)
				*cpuType = P3;
		//Check if it's a P4
		if (CPUDetectClass::Get_Processor_Manufacturer() == CPUDetectClass::MANUFACTURER_INTEL &&
				CPUDetectClass::Get_Intel_Processor() >= CPUDetectClass::INTEL_PROCESSOR_PENTIUM4)
				*cpuType = P4;
	}

	if (cpuFreq)
		*cpuFreq=CPUDetectClass::Get_Processor_Speed();

	if (numRAM)
		*numRAM=CPUDetectClass::Get_Total_Physical_Memory();

	if (intBenchIndex && floatBenchIndex && memBenchIndex)
	{
		// TheSuperHackers @tweak Aliendroid1 19/06/2025 Legacy benchmarking code was removed.
		// Since modern hardware always meets the minimum requirements, we preset the benchmark "results" to a high value.
		*intBenchIndex = 10.0f;
		*floatBenchIndex = 10.0f;
		*memBenchIndex = 10.0f;
	}

	return TRUE;
}

/**Try to guess how well the video card will handle the game assuming very fast CPU*/
StaticGameLODLevel W3DShaderManager::getGPUPerformanceIndex()
{
	ChipsetType	chipType;
	StaticGameLODLevel detailSetting=STATIC_GAME_LOD_LOW;	//assume lowest settings for now.

	if ((chipType=getChipset()) != DC_UNKNOWN)
	{
		//a known video card so we can make some assumptions
		if (chipType >=	DC_GEFORCE2)
			detailSetting=STATIC_GAME_LOD_LOW;	//these cards need multiple terrain passes.
		if (chipType >= DC_GENERIC_PIXEL_SHADER_1_1)	//these cards can do terrain in single pass.
			detailSetting=STATIC_GAME_LOD_VERY_HIGH;
	}

	return detailSetting;
}

/**We need a hardware independent method to compare different CPU's.  For lack of anything better, we'll
use time to calculate PIE using a slow random number algorithm.*/

/**Used to test function call overhead*/
void add(float *sum,float *addend)
{
	*sum = *sum + *addend;
}

/**Returns seconds needed to run the test*/
Real W3DShaderManager::GetCPUBenchTime()
{
	float ztot, yran, ymult, ymod, x, y, z, pi, prod;
    long int low, ixran, itot, j, iprod;

  	// GeneralsX @bugfix BenderAI 13/02/2026 Int64 and cross-platform timing (fighter19 pattern)
  	Int64 endTime64,freq64,startTime64;
#ifdef _WIN32
	QueryPerformanceFrequency((LARGE_INTEGER *)&freq64);
	QueryPerformanceCounter((LARGE_INTEGER *)&startTime64);
#else
	freq64 = 1000;
	startTime64 = 0;
#endif

    ztot = 0.0;
    low = 1;
    ixran = 1907;
    yran = 5813.0;
    ymult = 1307.0;
    ymod = 5471.0;
    itot = 560000;	//total iterations. This value ends up running at ~30 fps on our P4-2.2Ghz.

    for(j=1; j<=itot; j++)
    {
		iprod = 27611 * ixran;
		ixran = iprod - 74383*(long int)(iprod/74383);
		x = (float)ixran / 74383.0;
		prod = ymult * yran;
		yran = (prod - ymod*(long int)(prod/ymod));
		y = yran / ymod;
		z = x*x + y*y;
		add(&ztot,&z);
		if ( z <= 1.0 )
		{
		  low = low + 1;
		}
	}
	pi = 4.0 * (float)low/(float)itot;

// GeneralsX @bugfix BenderAI 13/02/2026 Cross-platform timing end (fighter19 pattern)
#ifdef _WIN32
	QueryPerformanceCounter((LARGE_INTEGER *)&endTime64);
#else
	endTime64 = 1000;
#endif
	return ((double)(endTime64-startTime64)/(double)(freq64));
}


// W3DShaderManager::setShroudTex =======================================================
/** Puts the shroud texture into a texture stage.
 */
//=============================================================================
Int W3DShaderManager::setShroudTex(Int stage)
{
	//We need to scale so shroud texel stretches over one full terrain cell.  Each texel
	//is 1/128 the size of full texture. (assuming 128x128 vid-mem texture).
	W3DShroud *shroud;
	if ((shroud=TheTerrainRenderObject->getShroud()) != nullptr)
	{
		DX8Wrapper::Set_Texture(stage, shroud->getShroudTexture());

		DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		DX8Wrapper::Set_DX8_Texture_Stage_State(stage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
		DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLORARG1, D3DTA_TEXTURE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLORARG2, D3DTA_CURRENT );
		DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAARG1, D3DTA_TEXTURE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAARG2, D3DTA_CURRENT );
		DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_COLOROP,   D3DTOP_MODULATE );
		DX8Wrapper::Set_DX8_Texture_Stage_State( stage, D3DTSS_ALPHAOP,   D3DTOP_SELECTARG2 );

		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		D3DXMATRIX scale,offset;

		//We need to make all world coordinates be relative to the heightmap data origin since that
		//is where the shroud begins.

		float xoffset = 0;
		float yoffset = 0;
		Real width=shroud->getCellWidth();
		Real height=shroud->getCellHeight();

		if (TheTerrainRenderObject->getMap())
		{
			//subtract origin position from all coordinates.  Origin is shifted by 1 cell width/height to allow for unused border texels.
			xoffset = -(float)shroud->getDrawOriginX() + width;
			yoffset = -(float)shroud->getDrawOriginY() + height;
		}

		D3DXMatrixTranslation(&offset, xoffset, yoffset,0);

		width = 1.0f/(width*shroud->getTextureWidth());
		height = 1.0f/(height*shroud->getTextureHeight());
		D3DXMatrixScaling(&scale, width, height, 1);
		*((D3DXMATRIX*)&curView) = (inv * offset) * scale;
		DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+stage), curView);
		return TRUE;
	}
	return FALSE;
}



Int FlatTerrainShader2Stage::init()
{
	//no special device validation needed - anything in our min spec should handle this.

	W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE]=&flatTerrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE]=1;
	W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE1]=&flatTerrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE1]=2;
	W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE2]=&flatTerrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE2]=2;
	W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12]=&flatTerrainShader2Stage;
	W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12]=2;

	return TRUE;
}

void FlatTerrainShader2Stage::reset()
{
	ShaderClass::Invalidate();

	//Free references to textures
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);
}


Int FlatTerrainShader2Stage::set(Int pass)
{
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	DX8Wrapper::Apply_Render_State_Changes();

	if (TheGlobalData && (TheGlobalData->m_bilinearTerrainTex || TheGlobalData->m_trilinearTerrainTex)) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	}
	if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MIPFILTER, D3DTEXF_POINT);
	}

	switch (pass)
	{
		case 0:

			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

			// Modulate the diffuse color with the texture as lighting comes from diffuse.
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
			if (W3DShaderManager::getShaderTexture(0)) {
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(0)->Peek_D3D_Texture());
				DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_CURRENT );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_MODULATE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

				DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
				DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

				//We need to scale so shroud texel stretches over one full terrain cell.  Each texel
				//is 1/128 the size of full texture. (assuming 128x128 vid-mem texture).
				W3DShroud *shroud;
				if ((shroud=TheTerrainRenderObject->getShroud()) != nullptr)
				{
					Matrix4x4 curView;
					DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

					D3DXMATRIX inv;
					float det;
					D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

					D3DXMATRIX scale,offset;

					//We need to make all world coordinates be relative to the heightmap data origin since that
					//is where the shroud begins.

					float xoffset = 0;
					float yoffset = 0;
					Real width=shroud->getCellWidth();
					Real height=shroud->getCellHeight();

					if (TheTerrainRenderObject->getMap())
					{
						//subtract origin position from all coordinates.  Origin is shifted by 1 cell width/height to allow for unused border texels.
						xoffset = -(float)shroud->getDrawOriginX() + width;
						yoffset = -(float)shroud->getDrawOriginY() + height;
					}

					D3DXMatrixTranslation(&offset, xoffset, yoffset,0);

					width = 1.0f/(width*shroud->getTextureWidth());
					height = 1.0f/(height*shroud->getTextureHeight());
					D3DXMatrixScaling(&scale, width, height, 1);
					*((D3DXMATRIX*)&curView) = (inv * offset) * scale;
					DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0), curView);
				}
			}	else {
				DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_SELECTARG2 );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, 0 );
			}
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);

			// Modulate the diffuse color with the texture as lighting comes from diffuse.
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, 0 );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
			DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,false);
			break;
		case 1:
			// Noise/cloud pass
			Matrix4x4 curView;
			DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

			//these states apply to all noise/cloud combination passes
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG1, D3DTA_TEXTURE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_COLOROP,   D3DTOP_SELECTARG1 );
			DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );

			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
			// Two output coordinates are used.
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
			DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);

			//blend into frame buffer
			DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE,true);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND,D3DBLEND_DESTCOLOR);
			DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND,D3DBLEND_ZERO);

			D3DXMATRIX inv;
			float det;
			D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

			if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12)
			{
				//setup cloud pass

				terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE0, curView);
				//clouds always need bilinear filtering
				DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());

				//setup noise pass

				terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv);
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE1, curView);
				//noise always needs point/linear filtering.  Why point!?
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
				DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG1, D3DTA_TEXTURE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLORARG2, D3DTA_CURRENT );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_MODULATE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
				// Two output coordinates are used.
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
				DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
			}
			else
			{
				//only 1 noise or cloud texture
				// Now setup the texture pipeline.
				if (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE1)
				{
					//setup cloud pass
					DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());
					terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
					DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
					DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				}
				else
				{
					//setup noise pass
					DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
					terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MINFILTER, D3DTEXF_POINT);
					DX8Wrapper::Set_DX8_Texture_Stage_State(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
				}

				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_COLOROP,   D3DTOP_DISABLE );
				DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_ALPHAOP,   D3DTOP_DISABLE );
				DX8Wrapper::_Set_DX8_Transform(D3DTS_TEXTURE0, curView);
			}
			break;
	}

	return TRUE;
}






Int FlatTerrainShaderPixelShader::shutdown()
{
	if (m_dwBasePixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBasePixelShader);

	if (m_dwBase0PixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBase0PixelShader);

	if (m_dwBaseNoise1PixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBaseNoise1PixelShader);

	if (m_dwBaseNoise2PixelShader)
		DX8Wrapper::_Get_D3D_Device8()->DeletePixelShader(m_dwBaseNoise2PixelShader);

	m_dwBasePixelShader=0;
	m_dwBase0PixelShader=0;
	m_dwBaseNoise1PixelShader=0;
	m_dwBaseNoise2PixelShader=0;

	return TRUE;
}

Int FlatTerrainShaderPixelShader::init()
{
	Int res;

#ifdef DISABLE_PIXEL_SHADERS
	return false;
#endif

	//this shader will also use the 2Stage shader for some of the passes so initialize it too.
	if ((res=W3DShaderManager::getChipset()) >= DC_GENERIC_PIXEL_SHADER_1_1)
	{
		if (res >= DC_GENERIC_PIXEL_SHADER_1_1)
		{
			//this shader needs some assets that need to be loaded
			//shader decleration
			DWORD Declaration[]=
			{
				(D3DVSD_STREAM(0)),
				(D3DVSD_REG(0, D3DVSDT_FLOAT3)), // Position
				(D3DVSD_REG(1, D3DVSDT_D3DCOLOR)), // Diffuse
				(D3DVSD_REG(2, D3DVSDT_FLOAT2)), //  Texture Coordinates
				(D3DVSD_REG(3, D3DVSDT_FLOAT2)), //  Texture Coordinates
				(D3DVSD_END())
			};

			//base version which doesn't apply any noise textures.
			HRESULT hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\fterrain.pso", &Declaration[0], 0, false, &m_dwBasePixelShader);
			if (FAILED(hr))
				return FALSE;

			//base version which doesn't apply any shroud textures.
			hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\fterrain0.pso", &Declaration[0], 0, false, &m_dwBase0PixelShader);
			if (FAILED(hr))
				return FALSE;

			//version which blends 1 noise texture.
			hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\fterrainnoise.pso", &Declaration[0], 0, false, &m_dwBaseNoise1PixelShader);
			if (FAILED(hr))
				return FALSE;

			//version which blends 2 noise textures.
			hr = W3DShaderManager::LoadAndCreateD3DShader("shaders\\fterrainnoise2.pso", &Declaration[0], 0, false, &m_dwBaseNoise2PixelShader);
			if (FAILED(hr))
				return FALSE;

			W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE]=&flatTerrainShaderPixelShader;
			W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE1]=&flatTerrainShaderPixelShader;
			W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE2]=&flatTerrainShaderPixelShader;
			W3DShaders[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12]=&flatTerrainShaderPixelShader;
			W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE]=1;
			W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE1]=1;
			W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE2]=1;
			W3DShadersPassCount[W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12]=1;
			return TRUE;
		}
	}
	return FALSE;
}

Int FlatTerrainShaderPixelShader::set(Int pass)
{
	//setup base pass
	Int curStage = 1;
	// setup terrain [3/31/2003]

	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,  D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_Texture(0, W3DShaderManager::getShaderTexture(2));
	DX8Wrapper::Set_Texture(1, W3DShaderManager::getShaderTexture(2));
	//force WW3D2 system to set it's states so it won't later overwrite our custom settings.
	DX8Wrapper::Apply_Render_State_Changes();




	DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	//tell pixel shader which UV set to use for each stage
	DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_TEXCOORDINDEX, 0 );
	DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);

	if (TheGlobalData && (TheGlobalData->m_bilinearTerrainTex || TheGlobalData->m_trilinearTerrainTex)) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MINFILTER, D3DTEXF_POINT);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MAGFILTER, D3DTEXF_POINT);
	}
	if (TheGlobalData && TheGlobalData->m_trilinearTerrainTex) {
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
	} else {
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MIPFILTER, D3DTEXF_POINT);
	}

	curStage = 0;

	W3DShroud *shroud = TheTerrainRenderObject->getShroud();
	if (shroud) {

		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

		//We need to scale so shroud texel stretches over one full terrain cell.  Each texel
		//is 1/128 the size of full texture. (assuming 128x128 vid-mem texture).
		{
			Matrix4x4 curView;
			DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

			D3DXMATRIX inv;
			float det;
			D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

			D3DXMATRIX scale,offset;

			//We need to make all world coordinates be relative to the heightmap data origin since that
			//is where the shroud begins.

			float xoffset = 0;
			float yoffset = 0;
			Real width=shroud->getCellWidth();
			Real height=shroud->getCellHeight();

			if (TheTerrainRenderObject->getMap())
			{
				//subtract origin position from all coordinates.  Origin is shifted by 1 cell width/height to allow for unused border texels.
				xoffset = -(float)shroud->getDrawOriginX() + width;
				yoffset = -(float)shroud->getDrawOriginY() + height;
			}

			D3DXMatrixTranslation(&offset, xoffset, yoffset,0);

			width = 1.0f/(width*shroud->getTextureWidth());
			height = 1.0f/(height*shroud->getTextureHeight());
			D3DXMatrixScaling(&scale, width, height, 1);
			*((D3DXMATRIX*)&curView) = (inv * offset) * scale;
			DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+curStage), curView);
		}
		DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
		DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State( curStage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(curStage, shroud->getShroudTexture()->Peek_D3D_Texture());
		curStage++;
		if (curStage==1) curStage++;
	}

	Bool doNoise1 = (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE1 ||
						W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12);
	if (doNoise1) {	 // Cloud pass.
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(curStage, W3DShaderManager::getShaderTexture(2)->Peek_D3D_Texture());
		terrainShader2Stage.updateNoise1((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
		DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+curStage), curView);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

		curStage++;
		if (curStage==1) curStage++;
	}

	Bool doNoise2 = (W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE2 ||
						W3DShaderManager::getCurrentShader() == W3DShaderManager::ST_FLAT_TERRAIN_BASE_NOISE12);
	if (doNoise2)
	{
		Matrix4x4 curView;
		DX8Wrapper::_Get_DX8_Transform(D3DTS_VIEW, curView);

		D3DXMATRIX inv;
		float det;
		D3DXMatrixInverse(&inv, &det, (D3DXMATRIX*)&curView);

		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
		// Two output coordinates are used.
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);

		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage,  D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
		DX8Wrapper::_Get_D3D_Device8()->SetTexture(curStage, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
		terrainShader2Stage.updateNoise2((D3DXMATRIX*)&curView,&inv);	//update curView with texture matrix
		DX8Wrapper::_Set_DX8_Transform((D3DTRANSFORMSTATETYPE )(D3DTS_TEXTURE0+curStage), curView);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
		DX8Wrapper::Set_DX8_Texture_Stage_State(curStage, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);

		curStage++;
		if (curStage==1) curStage++;
	}
	if (curStage<2) {
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBase0PixelShader);
	}	else if (curStage==2) {
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBasePixelShader);
	}	else if (curStage==3) {
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBaseNoise1PixelShader);
	}else if (curStage==4) {
		DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(m_dwBaseNoise2PixelShader);
	}
	DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ALPHABLENDENABLE, false);
	DX8Wrapper::Apply_Render_State_Changes();
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(curStage, W3DShaderManager::getShaderTexture(3)->Peek_D3D_Texture());
	return TRUE;
}

void FlatTerrainShaderPixelShader::reset()
{
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(2,nullptr);	//release reference to any texture
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(3,nullptr);	//release reference to any texture

	DX8Wrapper::_Get_D3D_Device8()->SetPixelShader(0);	//turn off pixel shader

	DX8Wrapper::_Get_D3D_Device8()->SetTexture(0, nullptr);
	DX8Wrapper::_Get_D3D_Device8()->SetTexture(1, nullptr);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|0);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 1, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|1);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 2, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|2);

	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 3, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_PASSTHRU|3);


	DX8Wrapper::Invalidate_Cached_Render_States();
}





