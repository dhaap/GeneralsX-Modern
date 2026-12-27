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

// FILE: W3DSmudge.h /////////////////////////////////////////////////////////

#pragma once

#include "GameClient/Smudge.h"
#include "WWLib/sharebuf.h"

class SmudgeGroupClass;	//forward reference.
class Vector3;
class Vector4;
class Matrix3D;
class Matrix4x4;
class TextureClass;
class RenderInfoClass;
class DX8IndexBufferClass;

//#define USE_COPY_RECTS	1	//this was the old method that didn't render to texture. Just copied backbuffer into texture. Slow on Nvidia.

class W3DSmudgeManager final : public SmudgeManager
{
public:
	W3DSmudgeManager();
	virtual ~W3DSmudgeManager() override;

	virtual void init() override;
	virtual void reset () override;

	void render (RenderInfoClass &rinfo);
	virtual void ReleaseResources() override;
	virtual void ReAcquireResources() override;

	// GeneralsX @feature dhaap 27/11/2026 Shockwave ring distortion (gated by TheGlobalData->m_shockwaveDistortion).
	virtual void addScreenDistortion(const Vector3 &pos, const ScreenDistortionInfo &info) override;

private:
	Bool testHardwareSupport();		///<test if video card supports the effect.

	// GeneralsX @feature dhaap 27/11/2026 Shockwave ring distortion state and helpers.
	enum
	{
		MAX_SCREEN_DISTORTIONS = 16,	///< oldest shockwave is replaced when full
		DISTORTION_RING_SEGMENTS = 48,	///< segments around the ring
		DISTORTION_RING_VERTS = DISTORTION_RING_SEGMENTS * 3,	///< inner, middle (displaced) and outer vertex rings
		DISTORTION_RING_TRIS = DISTORTION_RING_SEGMENTS * 4
	};

	struct ScreenDistortion
	{
		Vector3 m_pos;					///< world-space centre
		ScreenDistortionInfo m_info;
		UnsignedInt m_startTimeMs;		///< WW3D logic time at creation
	};

	Int updateScreenDistortions(UnsignedInt nowMs);	///< drop finished shockwaves, return how many remain
	void renderScreenDistortions(UnsignedInt nowMs, const Matrix3D &view, const Matrix4x4 &proj,
		Real texScaleX, Real texScaleY, Real texClampX, Real texClampY);

	ScreenDistortion m_screenDistortions[MAX_SCREEN_DISTORTIONS];
	Int m_screenDistortionCount;
	DX8IndexBufferClass *m_ringIndexBuffer;	///< static ring topology shared by every shockwave

	enum { MAX_POINTS_PER_GROUP = 512 };

	SmudgeGroupClass *m_smudgeGroup;							///< the point group that contains all of the particles
	ShareBufferClass<Vector3> *m_posBuffer;			///< array of particle positions
	ShareBufferClass<unsigned int> *m_RGBABuffer;		///< array of particle color and alpha
	ShareBufferClass<float> *m_sizeBuffer;			///< array of particle sizes

	TextureClass *m_backgroundTexture;
	DX8IndexBufferClass	*m_indexBuffer;
	Int m_backBufferWidth;
	Int m_backBufferHeight;
};
