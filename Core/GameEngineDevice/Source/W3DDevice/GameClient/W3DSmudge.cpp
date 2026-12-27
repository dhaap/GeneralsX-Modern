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

// W3DSmudge.cpp ////////////////////////////////////////////////////////////////////////////////
// Smudge System implementation
// Author: Mark Wilczynski, June 2003
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "Lib/BaseType.h"
#include "WWLib/always.h"
#include "W3DDevice/GameClient/W3DSmudge.h"
#include "W3DDevice/GameClient/W3DDustTrails.h"	// GeneralsX @feature dhaap 12/12/2026 ModernDustRing
#include "GameClient/ParticleSys.h"	// GeneralsX @feature dhaap 11/12/2026 ModernBlastWaves
#include "W3DDevice/GameClient/W3DHeatHaze.h"	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "Common/GameMemory.h"
#include "GameClient/View.h"
#include "GameClient/Display.h"
#include "WW3D2/texture.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/Renderer.h"
#include "WW3D2/rinfo.h"
#include "WW3D2/camera.h"
#include "WW3D2/sortingrenderer.h"
#include "WW3D2/ww3d.h"
#include "Common/GlobalData.h"

#include <algorithm>


SmudgeManager *TheSmudgeManager=nullptr;

W3DSmudgeManager::W3DSmudgeManager()
	: m_screenDistortionCount(0)	// GeneralsX @feature dhaap 27/11/2026 shockwave ring state
	, m_ringIndexBuffer(nullptr)
{
}

W3DSmudgeManager::~W3DSmudgeManager()
{
	ReleaseResources();
}

void W3DSmudgeManager::init()
{
	SmudgeManager::init();
	ReAcquireResources();
}

void W3DSmudgeManager::reset ()
{
	SmudgeManager::reset();	//base
}

void W3DSmudgeManager::ReleaseResources()
{
	REF_PTR_RELEASE(m_backgroundTexture);
	REF_PTR_RELEASE(m_indexBuffer);
	REF_PTR_RELEASE(m_ringIndexBuffer);	// GeneralsX @feature dhaap 27/11/2026 recreated on demand by renderScreenDistortions
}


#define SMUDGE_DRAW_SIZE	500	//draw at most 50 smudges per call. Tweak value to improve CPU/GPU parallelism.

static_assert(SMUDGE_DRAW_SIZE * 5 < 0x10000, "Vertex index exceeds 16-bit limit");


void W3DSmudgeManager::ReAcquireResources()
{
	ReleaseResources();

	// GeneralsX @bugfix fbraz 06/11/2026 Use current render target if active, falling back to backbuffer.
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	IDirect3DSurface8 *renderTargetD3D = nullptr;
	SurfaceClass *surface = nullptr;
	if (pDev && SUCCEEDED(pDev->GetRenderTarget(&renderTargetD3D)) && renderTargetD3D)
	{
		surface = NEW_REF(SurfaceClass, (renderTargetD3D));
		renderTargetD3D->Release();
	}
	else
	{
		surface = DX8Wrapper::_Get_DX8_Back_Buffer();
	}

	if (!surface)
		return;

	SurfaceClass::SurfaceDescription surface_desc;

	surface->Get_Description(surface_desc);
	REF_PTR_RELEASE(surface);

	m_backgroundTexture = MSGNEW("TextureClass") TextureClass(surface_desc.Width,surface_desc.Height,surface_desc.Format,MIP_LEVELS_1,TextureClass::POOL_DEFAULT, true);

	m_backBufferWidth = surface_desc.Width;
	m_backBufferHeight = surface_desc.Height;

	m_indexBuffer=NEW_REF(DX8IndexBufferClass,(SMUDGE_DRAW_SIZE*4*3));	//allocate 4 triangles per smudge, each with 3 indices.

	// Fill up the IB with static vertex indices that will be used for all smudges.
	{
		DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_indexBuffer);
		UnsignedShort *ib=lockIdxBuffer.Get_Index_Array();
		//quad of 4 triangles:
		//	0-----3
		//  |\   /|
		//  |  4  |
		//	|/   \|
		//  1-----2
		Int vbCount=0;
		for (Int i=0; i<SMUDGE_DRAW_SIZE; i++)
		{
			//Top
			ib[0]=vbCount;
			ib[1]=vbCount+4;
			ib[2]=vbCount+3;
			//Right
			ib[3]=vbCount+3;
			ib[4]=vbCount+4;
			ib[5]=vbCount+2;
			//Bottom
			ib[6]=vbCount+2;
			ib[7]=vbCount+4;
			ib[8]=vbCount+1;
			//Left
			ib[9]=vbCount+1;
			ib[10]=vbCount+4;
			ib[11]=vbCount+0;

			vbCount += 5;
			ib+=12;
		}
	}
}

/*Copies a portion of the current render target into a specified buffer*/
Int copyRect(unsigned char *buf, Int bufSize, int oX, int oY, int width, int height)
{
 	IDirect3DSurface8 *surface=nullptr;	///<previous render target
 	IDirect3DSurface8 *tempSurface=nullptr;
	Int result = 0;
	HRESULT hr = S_OK;

 	LPDIRECT3DDEVICE8 m_pDev=DX8Wrapper::_Get_D3D_Device8();

	if (!m_pDev)
		goto error;

 	m_pDev->GetRenderTarget(&surface);

	if (!surface)
		goto error;

 	D3DSURFACE_DESC desc;

 	surface->GetDesc(&desc);

	RECT srcRect;
	srcRect.left=oX;
	srcRect.top=oY;
	srcRect.right=oX+width;
	srcRect.bottom=oY+height;

	POINT dstPoint;
	dstPoint.x=0;
	dstPoint.y=0;

 	hr=m_pDev->CreateImageSurface(  width, height, desc.Format, &tempSurface);

	if (hr != S_OK)
		goto error;

 	hr=m_pDev->CopyRects(surface,&srcRect,1,tempSurface,&dstPoint);

	if (hr != S_OK)
		goto error;

 	D3DLOCKED_RECT lrect;

 	hr=tempSurface->LockRect(&lrect,nullptr,D3DLOCK_READONLY);

	if (hr != S_OK)
		goto error;

 	tempSurface->GetDesc(&desc);

	if (desc.Size < bufSize)
		bufSize = desc.Size;

	memcpy(buf,lrect.pBits,bufSize);
	result = bufSize;

	tempSurface->UnlockRect();

error:
	if (surface)
		surface->Release();
	if (tempSurface)
		tempSurface->Release();

	return result;
}

#define UNIQUE_COLOR	(0x12345678)
#define BLOCK_SIZE	(8)

Bool W3DSmudgeManager::testHardwareSupport()
{
	if (m_hardwareSupportStatus == SMUDGE_SUPPORT_UNKNOWN)
	{
		//we have not done the test yet.

		IDirect3DTexture8 *backTexture=W3DShaderManager::getRenderTexture();
		if (!backTexture || !W3DShaderManager::isRenderingToTexture())
		{
			// TheSuperHackers @bugfix When Render-To-Texture is disabled globally, we fallback
			// to copying the backbuffer to a texture.
			if (m_backgroundTexture)
			{
				m_hardwareSupportStatus = SMUDGE_SUPPORT_YES;
				return TRUE;
			}

			m_hardwareSupportStatus = SMUDGE_SUPPORT_NO;
			return FALSE;
		}

		VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		DX8Wrapper::Set_Material(vmat);
		REF_PTR_RELEASE(vmat);	//no need to keep a reference since it's a preset.

		ShaderClass shader=ShaderClass::_PresetOpaqueShader;
		shader.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);
		shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
		DX8Wrapper::Set_Shader(shader);
		DX8Wrapper::Set_Texture(0,nullptr);
		DX8Wrapper::Apply_Render_State_Changes();	//force update of view and projection matrices

		struct _TRANS_LIT_TEX_VERTEX {
			Vector4 p;
			DWORD color;   // diffuse color
			float	u;
			float	v;
		} v[4];

		//bottom right
		v[0].p = Vector4( BLOCK_SIZE-0.5f, BLOCK_SIZE-0.5f, 0.0f, 1.0f );
		v[0].u = BLOCK_SIZE/(Real)TheDisplay->getWidth();
		v[0].v = BLOCK_SIZE/(Real)TheDisplay->getHeight();
		//top right
		v[1].p = Vector4( BLOCK_SIZE-0.5f, 0-0.5f, 0.0f, 1.0f );
		v[1].u = BLOCK_SIZE/(Real)TheDisplay->getWidth();
		v[1].v = 0;
		//bottom left
		v[2].p = Vector4(  0-0.5f, BLOCK_SIZE-0.5f, 0.0f, 1.0f );
		v[2].u = 0;
		v[2].v = BLOCK_SIZE/(Real)TheDisplay->getHeight();
		//top left
		v[3].p = Vector4(  0-0.5f,  0-0.5f, 0.0f, 1.0f );
		v[3].u = 0;
		v[3].v = 0;

		v[0].color = UNIQUE_COLOR;
		v[1].color = UNIQUE_COLOR;
		v[2].color = UNIQUE_COLOR;
		v[3].color = UNIQUE_COLOR;

		LPDIRECT3DDEVICE8 pDev=DX8Wrapper::_Get_D3D_Device8();

		//draw polygons like this is very inefficient but for only 2 triangles, it's
		//not worth bothering with index/vertex buffers.
		WWASSERT(DX8Wrapper::Get_Program()==nullptr);	// GeneralsX @feature dhaap 27/11/2026 raw FVF call: no SM3 program may be active here
		pDev->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

		pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));

		DWORD refData[BLOCK_SIZE*BLOCK_SIZE];
		memset(refData,0,sizeof(refData));
		Int bufSize=copyRect((unsigned char *)refData,sizeof(refData),0,0,BLOCK_SIZE,BLOCK_SIZE);	//copy area we just rendered using solid color
		if (!bufSize)
		{
			m_hardwareSupportStatus = SMUDGE_SUPPORT_NO;
			return FALSE;
		}

		DX8Wrapper::Set_DX8_Texture(0,backTexture);

		DWORD testData[BLOCK_SIZE*BLOCK_SIZE];
		memset(testData,0xff,sizeof(testData));

		v[0].color = 0xffffffff;
		v[1].color = 0xffffffff;
		v[2].color = 0xffffffff;
		v[3].color = 0xffffffff;

		pDev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(_TRANS_LIT_TEX_VERTEX));
		bufSize=copyRect((unsigned char *)testData,sizeof(testData),0,0,BLOCK_SIZE,BLOCK_SIZE);

		if (!bufSize)
		{
			m_hardwareSupportStatus = SMUDGE_SUPPORT_NO;
			return FALSE;
		}

		//compare the 2 buffers to see if they match.
		if (memcmp(testData,refData,bufSize) == 0)
		{
			m_hardwareSupportStatus = SMUDGE_SUPPORT_YES;
			return TRUE;
		}
		m_hardwareSupportStatus = SMUDGE_SUPPORT_NO;
	}

	return (SMUDGE_SUPPORT_YES == m_hardwareSupportStatus);
}

void W3DSmudgeManager::render(RenderInfoClass &rinfo)
{
	//Verify that the card supports the effect.
	if (!testHardwareSupport())
		return;

	// GeneralsX @feature dhaap 27/11/2026 Active shockwave rings also need the background copy.
	// Always zero when the ShockwaveDistortion option is off, which keeps the legacy path unchanged.
	const UnsignedInt nowMs = WW3D::Get_Logic_Time_Milliseconds();
	const Int distortionCount = updateScreenDistortions(nowMs);

	// TheSuperHackers @performance stephanmeesters 14/08/2026 Early return when we have no smudge sets
	// or if the global smudge set is the only set and contains no smudges.
	if (m_usedSmudgeSetList.empty() || (m_usedSmudgeSetList.size() == 1 && m_usedSmudgeSetList.front()->getUsedSmudgeCount() == 0))
	{
		m_smudgeCountLastFrame = 0;
		if (distortionCount == 0)
			return;
	}

	// GeneralsX @bugfix fbraz 06/11/2026 Sample from active render target instead of backbuffer to avoid UI ghosting (fixes #384).
	LPDIRECT3DDEVICE8 pDev = DX8Wrapper::_Get_D3D_Device8();
	if (!pDev)
		return;

	IDirect3DSurface8 *renderTargetD3D = nullptr;
	SurfaceClass *renderTarget = nullptr;
	if (SUCCEEDED(pDev->GetRenderTarget(&renderTargetD3D)) && renderTargetD3D)
	{
		renderTarget = NEW_REF(SurfaceClass, (renderTargetD3D));
		renderTargetD3D->Release();
	}
	else
	{
		renderTarget = DX8Wrapper::_Get_DX8_Back_Buffer();
	}

	if (!renderTarget)
		return;

	SurfaceClass::SurfaceDescription surface_desc;
	renderTarget->Get_Description(surface_desc);

	// Ensure background texture matches current render target dimensions and format
	if (!m_backgroundTexture ||
		(int)m_backgroundTexture->Get_Width() != (int)surface_desc.Width ||
		(int)m_backgroundTexture->Get_Height() != (int)surface_desc.Height ||
		m_backgroundTexture->Get_Texture_Format() != surface_desc.Format)
	{
		REF_PTR_RELEASE(m_backgroundTexture);
		m_backgroundTexture = MSGNEW("TextureClass") TextureClass(
			surface_desc.Width, surface_desc.Height, surface_desc.Format,
			MIP_LEVELS_1, TextureClass::POOL_DEFAULT, true);
	}

	SurfaceClass *background = m_backgroundTexture ? m_backgroundTexture->Get_Surface_Level() : nullptr;

	if (!background)
	{
		REF_PTR_RELEASE(renderTarget);
		return;
	}

	CameraClass &camera=rinfo.Camera;
	Vector3 vsVert;
	Vector4 ssVert;
	Real uvSpanX,uvSpanY;
	Vector3 vertex_offsets[4] = {
		Vector3(-0.5f, 0.5f, 0.0f),
		Vector3(-0.5f, -0.5f, 0.0f),
		Vector3(0.5f, -0.5f, 0.0f),
		Vector3(0.5f, 0.5f, 0.0f)
	};

#define THE_COLOR (0x00ffeedd)

	UnsignedInt vertexDiffuse[5]={THE_COLOR,THE_COLOR,THE_COLOR,THE_COLOR,THE_COLOR};

	Matrix4x4 proj;
	Matrix3D view;

	camera.Get_View_Matrix(&view);
	camera.Get_Projection_Matrix(&proj);

	Real texClampX = (Real)TheTacticalView->getWidth()/(Real)surface_desc.Width;
	Real texClampY = (Real)TheTacticalView->getHeight()/(Real)surface_desc.Height;

	Real texScaleX = texClampX*0.5f;
	Real texScaleY = texClampY*0.5f;

	//Do a first pass over the smudges to determine how many are visible
	//and to fill in their world-space positions and screen uv coordinates.
	//TODO: Optimize out this extra pass!
	//TODO: Find size of screen rectangle that actually needs copying.

	SmudgeSetDeque::iterator setIt=m_usedSmudgeSetList.begin();	//first set that didn't fit into render batch.
	Int count = 0;

	// make sure background particles have finished drawing.
	SortingRendererClass::Flush();	//draw sorted translucent polys like particles.

	for(; setIt != m_usedSmudgeSetList.end(); ++setIt)
	{
		SmudgeSet* set=*setIt;
		SmudgeDeque::iterator smudgeIt=set->getUsedSmudgeList().begin();

		for (; smudgeIt != set->getUsedSmudgeList().end(); ++smudgeIt)
		{
			Smudge* smudge=*smudgeIt;
			if (!smudge->m_draw)
				continue;

			//Get view-space center
			Matrix3D::Transform_Vector(view,smudge->m_pos,&vsVert);

			//Get 5 view-space vertices
			Smudge::smudgeVertex *verts=smudge->m_verts;

			//Do center vertex outside 'for' loop since it's different.
			verts[4].pos = vsVert;

			Vector2 offset = smudge->m_offset;

			for (Int i=0; i<4; i++)
			{
				verts[i].pos = vsVert + vertex_offsets[i] * smudge->m_size;
				//Ge uv coordinates for each vertex
				ssVert = proj * verts[i].pos;
				Real oow = 1.0f/ssVert.W;
				ssVert *= oow;	//returned in camera space which is -1,-1 (bottom-left) to 1,1 (top-right)
				//convert camera space to uv space: 0,0 (top-left), 1,1 (bottom-right)
				verts[i].uv.Set((ssVert.X+1.0f)*texScaleX,(1.0f-ssVert.Y)*texScaleY);

				Vector2 &thisUV=verts[i].uv;

				// Zero coordinates that fall outside valid texel bounds
				if (thisUV.X < 0 || thisUV.X > texClampX)
					offset.X = 0;

				if (thisUV.Y < 0 || thisUV.Y > texClampY)
					offset.Y = 0;
			}

			//Finish center vertex
			//Ge uv coordinates by interpolating corner uv coordinates and applying desired offset.
			uvSpanX=verts[3].uv.X - verts[0].uv.X;
			uvSpanY=verts[1].uv.Y - verts[0].uv.Y;
			verts[4].uv.X=verts[0].uv.X+uvSpanX*(0.5f+offset.X);
			verts[4].uv.Y=verts[0].uv.Y+uvSpanY*(0.5f+offset.Y);

			count++;	//increment visible smudge count.
		}
	}

	m_smudgeCountLastFrame = count;

	if (!count && !distortionCount)	// GeneralsX @feature dhaap 27/11/2026 shockwaves may render without smudges
	{
		REF_PTR_RELEASE(background);
		REF_PTR_RELEASE(renderTarget);
		return;	//nothing to render.
	}

	//Copy the area of render target occupied by smudges into an alternate buffer.
	background->Copy(0,0,0,0,surface_desc.Width,surface_desc.Height,renderTarget);

	REF_PTR_RELEASE(background);
	REF_PTR_RELEASE(renderTarget);

	Matrix4x4 identity(true);
	Renderer::Set_Transform(RenderTransform_World,identity);
	Renderer::Set_Transform(RenderTransform_View,identity);

	DX8Wrapper::Set_Index_Buffer(m_indexBuffer,0);
	//DX8Wrapper::Set_Shader(ShaderClass::_PresetOpaqueSpriteShader);

	DX8Wrapper::Set_Shader(ShaderClass::_PresetAlphaShader);

	DX8Wrapper::Set_Texture(0,m_backgroundTexture);
	//Need these states in case texture is non-power-of-2
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_ADDRESSW, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State( 0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	VertexMaterialClass *vmat=VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
	DX8Wrapper::Set_Material(vmat);
	REF_PTR_RELEASE(vmat);
	DX8Wrapper::Apply_Render_State_Changes();

	//Disable reading texture alpha since it's undefined.
	//DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG2);

	Int smudgesRemaining=count;
	setIt=m_usedSmudgeSetList.begin();	//first smudge set that needs rendering.
	SmudgeDeque::iterator smudgeIt;	//first smudge that needs rendering.
	// GeneralsX @feature dhaap 27/11/2026 The set list can be empty when only shockwaves are drawn.
	if (smudgesRemaining)
		smudgeIt = (*setIt)->getUsedSmudgeList().begin();

	while (smudgesRemaining)	//keep drawing smudges until we run out.
	{
		//Now that we know how many smudges need rendering, allocate vertex buffer space and copy verts.
		count=smudgesRemaining;

		if (count > SMUDGE_DRAW_SIZE)
			count = SMUDGE_DRAW_SIZE;

		Int smudgesInRenderBatch=0;

		DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,count*5);	//allocate 5 verts per smudge.
		{
			DynamicVBAccessClass::WriteLockClass lock(&vb_access);
			VertexFormatXYZNDUV2* verts=lock.Get_Formatted_Vertex_Array();

			while (setIt != m_usedSmudgeSetList.end())
			{
				SmudgeDeque& smudgeList = (*setIt)->getUsedSmudgeList();

				for(; smudgeIt != smudgeList.end(); ++smudgeIt)
				{
					Smudge* smudge = *smudgeIt;
					if (!smudge->m_draw)
					{
						continue;
					}

					Smudge::smudgeVertex *smVerts = smudge->m_verts;

					//Check if we exceeded maximum number of smudges allowed per draw call.
					if (smudgesInRenderBatch >= count)
					{
						goto flushSmudges;
					}

					//Set center vertex opacity.
					vertexDiffuse[4] = ((Int)(smudge->m_opacity * 255.0f) << 24) | THE_COLOR;

					for (Int i=0; i<5; i++)
					{
						verts->x=smVerts->pos.X;
						verts->y=smVerts->pos.Y;
						verts->z=smVerts->pos.Z;
						verts->nx=0;	//keep AGP write-combining active
						verts->ny=0;
						verts->nz=0;
						verts->diffuse=vertexDiffuse[i];	//set to transparent
						verts->u1=smVerts->uv.X;
						verts->v1=smVerts->uv.Y;
						verts->u2=0;	//keep AGP write-combining active
						verts->v2=0;
						verts++;
						smVerts++;
					}

					smudgesInRenderBatch++;
				}

				++setIt;	//advance to next node.

				if (setIt != m_usedSmudgeSetList.end())	//start next batch at beginning of set.
					smudgeIt = (*setIt)->getUsedSmudgeList().begin();
			}
		}

flushSmudges:
		DX8Wrapper::Set_Vertex_Buffer(vb_access);

		DX8Wrapper::Draw_Triangles(0,smudgesInRenderBatch*4, 0, smudgesInRenderBatch*5);

//Debug Code which draws outline around smudge
/*		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_FILLMODE,D3DFILL_WIREFRAME);
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_COLOROP,D3DTOP_SELECTARG2);
		DX8Wrapper::Draw_Triangles(	0,smudgesInRenderBatch*4, 0, smudgesInRenderBatch*5);
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
		DX8Wrapper::_Get_D3D_Device8()->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
		DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
*/
		smudgesRemaining -= smudgesInRenderBatch;
	}

	// GeneralsX @feature dhaap 27/11/2026 Shockwave rings refract the same background copy as the smudges.
	if (distortionCount)
		renderScreenDistortions(nowMs, view, proj, texScaleX, texScaleY, texClampX, texClampY);

	// GeneralsX @bugfix fbraz 06/11/2026 Unbind background texture to prevent hazard on subsequent copy passes.
	DX8Wrapper::Set_Texture(0, nullptr);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);

}

// GeneralsX @feature dhaap 27/11/2026 Shockwave ring distortion ////////////////////////////////
// A camera-facing annulus centred on the explosion, made of an inner, a middle and an outer vertex
// ring. The inner and outer rings sample the background copy at their own screen position (alpha 0),
// so the effect has no visible edge; only the middle ring samples a radially shifted position, which
// bends the scene like a refracting pressure front. The first PullTime milliseconds draw a small disc
// that pulls the image inward, then the ring grows to Radius with an ease-out while its strength fades.
// The displacement is clamped below the band width so the texture never folds over itself.
// Fixed-function only (same states as the heat smudges), so it needs no SM3 support.

void W3DSmudgeManager::addScreenDistortion(const Vector3 &pos, const ScreenDistortionInfo &info)
{
	if (!TheGlobalData || !TheGlobalData->m_shockwaveDistortion)
		return;

	if (info.m_radius <= 0.0f || info.m_waveTimeMs == 0)
		return;

	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch: one ring per blast. An automatic ring (from a LightPulse)
	// is skipped when a ring already started here this frame; an explicit ring replaces an automatic one.
	const UnsignedInt nowMs = WW3D::Get_Logic_Time_Milliseconds();
	for (Int i = 0; i < m_screenDistortionCount; ++i)
	{
		ScreenDistortion &other = m_screenDistortions[i];
		if (other.m_startTimeMs != nowMs || (other.m_pos - pos).Length2() > 25.0f)
			continue;
		if (info.m_automatic)
			return;
		if (other.m_info.m_automatic)
		{
			other.m_info = info;
			return;
		}
	}

	// Entries are kept in creation order, so slot 0 is the oldest; drop it when full.
	if (m_screenDistortionCount >= MAX_SCREEN_DISTORTIONS)
	{
		for (Int i = 1; i < m_screenDistortionCount; ++i)
			m_screenDistortions[i - 1] = m_screenDistortions[i];
		m_screenDistortionCount = MAX_SCREEN_DISTORTIONS - 1;
	}

	// GeneralsX @feature dhaap 08/12/2026 ModernHeatHaze: turbulent heat band inside the pressure front (W3DHeatHaze, no-op unless the option is on)
	W3DHeatHaze::addRing(pos, info.m_radius, info.m_pullTimeMs, info.m_waveTimeMs, info.m_waveStrength);
	// GeneralsX @feature dhaap 11/12/2026 ModernBlastWaves: shockwave FX also drive the particle push (merged with the light pulse)
	if (info.m_radius >= 30.0f)
	{
		Coord3D c;
		c.x = pos.X; c.y = pos.Y; c.z = pos.Z;
		ParticleSystemManager::addBlastWave(c, std::min(info.m_radius * 1.4f, 320.0f), std::max(0.4f, std::min(info.m_radius / 100.0f, 1.8f)));
		W3DDustTrails::addBlastRing(c, std::min(info.m_radius * 1.4f, 320.0f));	// GeneralsX @feature dhaap 12/12/2026 ModernDustRing (no-op unless on)
	}

	ScreenDistortion &distortion = m_screenDistortions[m_screenDistortionCount++];
	distortion.m_pos = pos;
	distortion.m_info = info;
	distortion.m_startTimeMs = WW3D::Get_Logic_Time_Milliseconds();
}

Int W3DSmudgeManager::updateScreenDistortions(UnsignedInt nowMs)
{
	if (!TheGlobalData || !TheGlobalData->m_shockwaveDistortion)
	{
		m_screenDistortionCount = 0;
		return 0;
	}

	Int kept = 0;
	for (Int i = 0; i < m_screenDistortionCount; ++i)
	{
		const ScreenDistortion &distortion = m_screenDistortions[i];
		// Unsigned difference: a clock that went backwards (new game) yields a huge value and expires the entry.
		const UnsignedInt elapsed = nowMs - distortion.m_startTimeMs;
		const UnsignedInt lifetime = distortion.m_info.m_pullTimeMs + distortion.m_info.m_waveTimeMs;
		if (elapsed >= lifetime)
			continue;

		if (kept != i)
			m_screenDistortions[kept] = distortion;
		++kept;
	}

	m_screenDistortionCount = kept;
	return kept;
}

void W3DSmudgeManager::renderScreenDistortions(UnsignedInt nowMs, const Matrix3D &view, const Matrix4x4 &proj,
	Real texScaleX, Real texScaleY, Real texClampX, Real texClampY)
{
	if (!m_backgroundTexture)
		return;

	if (!m_ringIndexBuffer)
	{
		m_ringIndexBuffer = NEW_REF(DX8IndexBufferClass, (DISTORTION_RING_TRIS * 3));

		DX8IndexBufferClass::WriteLockClass lockIdxBuffer(m_ringIndexBuffer);
		UnsignedShort *ib = lockIdxBuffer.Get_Index_Array();
		const Int n = DISTORTION_RING_SEGMENTS;
		for (Int i = 0; i < n; ++i)
		{
			const Int j = (i + 1) % n;
			const UnsignedShort inI = (UnsignedShort)i, inJ = (UnsignedShort)j;
			const UnsignedShort midI = (UnsignedShort)(n + i), midJ = (UnsignedShort)(n + j);
			const UnsignedShort outI = (UnsignedShort)(2 * n + i), outJ = (UnsignedShort)(2 * n + j);
			// inner band
			ib[0] = inI;	ib[1] = midI;	ib[2] = midJ;
			ib[3] = inI;	ib[4] = midJ;	ib[5] = inJ;
			// outer band
			ib[6] = midI;	ib[7] = outI;	ib[8] = outJ;
			ib[9] = midI;	ib[10] = outJ;	ib[11] = midJ;
			ib += 12;
		}
	}

	struct RingShape
	{
		Vector3 center;		///< view space
		Real inner;
		Real mid;
		Real outer;
		Real sampleMid;		///< radius the middle ring samples the background from
		Real alpha;
		Real glint;			///< ModernExplosionPunch bright dust ring strength (0 = none)
	};

	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch: a stronger refraction and a thin, bright, dust-tinted
	// ring on the pressure front that fades within PUNCH_GLINT_MS of the wave's start.
	const Bool punch = TheGlobalData && TheGlobalData->isModernExplosionPunch();
	const Real PUNCH_DISPLACEMENT_SCALE = 1.25f;
	const Real PUNCH_GLINT = 0.9f;
	const Real PUNCH_GLINT_AUTOMATIC = 0.45f;
	const Real PUNCH_GLINT_MS = 400.0f;

	RingShape shapes[MAX_SCREEN_DISTORTIONS];
	Int shapeCount = 0;

	for (Int i = 0; i < m_screenDistortionCount; ++i)
	{
		const ScreenDistortion &distortion = m_screenDistortions[i];
		const ScreenDistortionInfo &info = distortion.m_info;
		const UnsignedInt elapsed = nowMs - distortion.m_startTimeMs;
		const Real radius = info.m_radius;
		const Real halfWidth = std::max(info.m_waveWidth * radius, 1.0f);

		RingShape shape;
		Real displacement;	// > 0 pushes the image outward, < 0 pulls it inward
		shape.glint = 0.0f;
		const Real displacementScale = punch ? PUNCH_DISPLACEMENT_SCALE : 1.0f;

		if (elapsed < info.m_pullTimeMs)
		{
			const Real u = (Real)elapsed / (Real)info.m_pullTimeMs;
			const Real envelope = sinf(u * WWMATH_PI);
			shape.inner = 0.0f;
			shape.outer = 2.0f * halfWidth;
			shape.mid = halfWidth;
			displacement = -std::min(info.m_pullStrength * radius * envelope * displacementScale, 0.6f * (shape.outer - shape.mid));
			shape.alpha = envelope;
		}
		else
		{
			Real u = (Real)(elapsed - info.m_pullTimeMs) / (Real)info.m_waveTimeMs;
			u = std::min(std::max(u, 0.0f), 1.0f);
			const Real oneMinusU = 1.0f - u;
			const Real easeOut = 1.0f - oneMinusU * oneMinusU * oneMinusU;
			const Real fade = oneMinusU * oneMinusU;
			shape.mid = radius * easeOut;
			shape.inner = std::max(shape.mid - halfWidth, 0.0f);
			shape.outer = shape.mid + halfWidth;
			displacement = std::min(info.m_waveStrength * radius * fade * displacementScale, 0.6f * (shape.mid - shape.inner));
			shape.alpha = fade;
			if (punch)
			{
				const Real g = 1.0f - (Real)(elapsed - info.m_pullTimeMs) / PUNCH_GLINT_MS;
				if (g > 0.0f)
				{
					// rises over the first 10% so it does not pop in as a full circle at the centre
					const Real rise = std::min(u * 10.0f, 1.0f);
					// GeneralsX @bugfix dhaap 30/11/2026 automatic (LightPulse) rings get a fainter dust front
					shape.glint = PUNCH_GLINT * (info.m_automatic ? PUNCH_GLINT_AUTOMATIC : 1.0f) * g * g * rise;
				}
			}
		}

		if (shape.alpha <= (1.0f / 255.0f) || fabsf(displacement) < 0.01f)
			continue;

		shape.sampleMid = shape.mid - displacement;

		Vector3 viewCenter;
		Matrix3D::Transform_Vector(view, distortion.m_pos, &viewCenter);
		const Vector4 clipCenter = proj * viewCenter;
		if (clipCenter.W <= 0.0f)
			continue;	// behind the camera

		shape.center = viewCenter;
		shapes[shapeCount++] = shape;
	}

	if (!shapeCount)
		return;

	Real ringCos[DISTORTION_RING_SEGMENTS];
	Real ringSin[DISTORTION_RING_SEGMENTS];
	for (Int i = 0; i < DISTORTION_RING_SEGMENTS; ++i)
	{
		const Real angle = (Real)i * (2.0f * WWMATH_PI / (Real)DISTORTION_RING_SEGMENTS);
		ringCos[i] = cosf(angle);
		ringSin[i] = sinf(angle);
	}

	// Camera-facing, depth-independent overlay: the copy already contains everything in front of it.
	ShaderClass shader = ShaderClass::_PresetAlphaShader;
	shader.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);
	shader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
	shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	DX8Wrapper::Set_Shader(shader);
	DX8Wrapper::Set_Texture(0, m_backgroundTexture);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
	DX8Wrapper::Apply_Render_State_Changes();
	// The copied render target's alpha is undefined; blend by vertex alpha only.
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);

	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch glint: the same ring topology drawn additively and untextured,
	// black at a narrower inner/outer edge and dust-coloured on the front, so the pressure front reads as a thin bright band.
	// Its vertices go in the same dynamic buffer after the distortion rings (a second buffer would reuse the first one's
	// memory before the distortion draw is consumed).
	Int glintCount = 0;
	for (Int s = 0; s < shapeCount; ++s)
		if (shapes[s].glint > (1.0f / 255.0f))
			++glintCount;
	const Vector3 dust(1.0f, 0.86f, 0.66f);

	DynamicVBAccessClass vb_access(BUFFER_TYPE_DYNAMIC_DX8, dynamic_fvf_type, (shapeCount + glintCount) * DISTORTION_RING_VERTS);
	{
		DynamicVBAccessClass::WriteLockClass lock(&vb_access);
		VertexFormatXYZNDUV2 *verts = lock.Get_Formatted_Vertex_Array();

		for (Int s = 0; s < shapeCount; ++s)
		{
			const RingShape &shape = shapes[s];
			const UnsignedInt midDiffuse = ((UnsignedInt)(std::min(shape.alpha, 1.0f) * 255.0f) << 24) | 0x00ffffff;
			const Real ringRadius[3] = { shape.inner, shape.mid, shape.outer };
			const UnsignedInt ringDiffuse[3] = { 0x00ffffff, midDiffuse, 0x00ffffff };

			for (Int ring = 0; ring < 3; ++ring)
			{
				for (Int i = 0; i < DISTORTION_RING_SEGMENTS; ++i)
				{
					const Vector3 dir(ringCos[i], ringSin[i], 0.0f);
					const Vector3 pos = shape.center + dir * ringRadius[ring];

					Vector4 clip = proj * pos;
					Real oow = 1.0f / clip.W;
					Real u = (clip.X * oow + 1.0f) * texScaleX;
					Real v = (1.0f - clip.Y * oow) * texScaleY;

					if (ring == 1)
					{
						// Sample the shifted radius, unless that lands outside the copied view area.
						clip = proj * (shape.center + dir * shape.sampleMid);
						oow = 1.0f / clip.W;
						const Real su = (clip.X * oow + 1.0f) * texScaleX;
						const Real sv = (1.0f - clip.Y * oow) * texScaleY;
						if (su >= 0.0f && su <= texClampX && sv >= 0.0f && sv <= texClampY)
						{
							u = su;
							v = sv;
						}
					}

					verts->x = pos.X;
					verts->y = pos.Y;
					verts->z = pos.Z;
					verts->nx = 0;	//keep AGP write-combining active
					verts->ny = 0;
					verts->nz = 0;
					verts->diffuse = ringDiffuse[ring];
					verts->u1 = u;
					verts->v1 = v;
					verts->u2 = 0;
					verts->v2 = 0;
					verts++;
				}
			}
		}

		for (Int s = 0; s < shapeCount; ++s)
		{
			const RingShape &shape = shapes[s];
			if (shape.glint <= (1.0f / 255.0f))
				continue;
			const Real halfWidth = shape.outer - shape.mid;
			const Real ringRadius[3] = { std::max(shape.mid - 0.5f * halfWidth, 0.0f), shape.mid, shape.mid + 0.3f * halfWidth };
			const Vector4 front(dust.X * shape.glint, dust.Y * shape.glint, dust.Z * shape.glint, 1.0f);
			const UnsignedInt ringDiffuse[3] = { 0x00000000, DX8Wrapper::Convert_Color_Clamp(front), 0x00000000 };

			for (Int ring = 0; ring < 3; ++ring)
			{
				for (Int i = 0; i < DISTORTION_RING_SEGMENTS; ++i)
				{
					const Vector3 pos = shape.center + Vector3(ringCos[i], ringSin[i], 0.0f) * ringRadius[ring];
					verts->x = pos.X;
					verts->y = pos.Y;
					verts->z = pos.Z;
					verts->nx = 0;
					verts->ny = 0;
					verts->nz = 0;
					verts->diffuse = ringDiffuse[ring];
					verts->u1 = 0;
					verts->v1 = 0;
					verts->u2 = 0;
					verts->v2 = 0;
					verts++;
				}
			}
		}
	}

	DX8Wrapper::Set_Vertex_Buffer(vb_access);
	for (Int s = 0; s < shapeCount; ++s)
	{
		DX8Wrapper::Set_Index_Buffer(m_ringIndexBuffer, (UnsignedShort)(s * DISTORTION_RING_VERTS));
		DX8Wrapper::Draw_Triangles(0, DISTORTION_RING_TRIS, 0, DISTORTION_RING_VERTS);
	}

	if (!glintCount)
		return;

	ShaderClass glintShader = ShaderClass::_PresetAdditiveShader;
	glintShader.Set_Texturing(ShaderClass::TEXTURING_DISABLE);
	glintShader.Set_Depth_Compare(ShaderClass::PASS_ALWAYS);
	glintShader.Set_Depth_Mask(ShaderClass::DEPTH_WRITE_DISABLE);
	glintShader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	// The smudge pass changes device state behind the shader cache: force the full shader state and colour from the
	// vertex diffuse only (an unbound texture samples black).
	ShaderClass::Invalidate();
	DX8Wrapper::Set_Shader(glintShader);
	DX8Wrapper::Set_Texture(0, nullptr);
	DX8Wrapper::Apply_Render_State_Changes();
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, TRUE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	DX8Wrapper::Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ONE);

	for (Int s = 0; s < glintCount; ++s)
	{
		DX8Wrapper::Set_Index_Buffer(m_ringIndexBuffer, (UnsignedShort)((shapeCount + s) * DISTORTION_RING_VERTS));
		DX8Wrapper::Draw_Triangles(0, DISTORTION_RING_TRIS, 0, DISTORTION_RING_VERTS);
	}
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	DX8Wrapper::Set_DX8_Texture_Stage_State(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
	ShaderClass::Invalidate();
}
