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
 *                 Project Name : WWPhys                                                       *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/wwphys/camerashakesystem.cpp                 $*
 *                                                                                             *
 *              Original Author:: Greg Hjelstrom                                               *
 *                                                                                             *
 *                      $Author:: Greg_h                                                      $*
 *                                                                                             *
 *                     $Modtime:: 6/12/01 10:25a                                              $*
 *                                                                                             *
 *                    $Revision:: 3                                                           $*
 *                                                                                             *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#include <stdlib.h>
#include <math.h> // GeneralsX @feature dhaap 27/11/2026 sinf for smooth shake noise
#include <WW3D2/assetmgr.h>
#include <WW3D2/texture.h>
#include <WWMath/tri.h>
#include <WWMath/colmath.h>
#include <WW3D2/coltest.h>
#include <WW3D2/rinfo.h>
#include <WW3D2/camera.h>
#include <d3dx8core.h>
#include "Common/GlobalData.h"
#include "Common/PerfTimer.h"

#include "GameClient/TerrainVisual.h"
#include "GameClient/View.h"
#include "GameClient/Water.h"

#include "GameLogic/AIPathfind.h"
#include "GameLogic/TerrainLogic.h"
#include "W3DDevice/GameClient/TerrainTex.h"
#include "W3DDevice/GameClient/W3DDynamicLight.h"
#include "W3DDevice/GameClient/W3DScene.h"
#include "W3DDevice/GameClient/W3DTerrainTracks.h"
#include "W3DDevice/GameClient/W3DBibBuffer.h"
#include "W3DDevice/GameClient/W3DTreeBuffer.h"
#include "W3DDevice/GameClient/W3DRoadBuffer.h"
#include "W3DDevice/GameClient/W3DBridgeBuffer.h"
#include "W3DDevice/GameClient/W3DWaypointBuffer.h"
#include "W3DDevice/GameClient/WorldHeightMap.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/W3DShadow.h"
#include "W3DDevice/GameClient/W3DWater.h"
#include "W3DDevice/GameClient/W3DShroud.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/light.h"
#include "WW3D2/scene.h"
#include "W3DDevice/GameClient/W3DPoly.h"
#include "W3DDevice/GameClient/W3DCustomScene.h"

#include "W3DDevice/GameClient/CameraShakeSystem.h"
#include "WW3D2/camera.h"

//#include "W3DDevice/GameClient/camera.h"
//#include "W3DDevice/GameClient/wwmemlog.h"

/*
** (gth) According to my "research" the artists say that there are several factors that
** go into a good camera shake.
** - The motion should be sinusoidal.
** - Camera rotation is more effective than camera motion (good, I won't use any translation)
** - The camera should pitch up and down a lot more than it yaws left and right.
*/

DEFINE_AUTO_POOL(CameraShakeSystemClass::CameraShakerClass,256);

const float MIN_OMEGA			= DEG_TO_RADF(12.5f*360.0f);
const float MAX_OMEGA			= DEG_TO_RADF(15.0f*360.0f);
const float END_OMEGA			= DEG_TO_RADF(360.0f);
const float MIN_PHI				= DEG_TO_RADF(0.0f);
const float MAX_PHI				= DEG_TO_RADF(360.0f);
const Vector3 AXIS_ROTATION	= Vector3(DEG_TO_RADF(7.5f),DEG_TO_RADF(15.0f),DEG_TO_RADF(5.0f));
// GeneralsX @feature dhaap 27/11/2026 Noise frequency scale for the trauma shake
const float NOISE_FREQ_SCALE	= 0.6f;	// ~7.5..9 Hz base frequency, smoother than the old 12.5..15 Hz sweep


/************************************************************************************************
**
** CameraShakeSystemClass::CameraShakerClass Implementation
**
************************************************************************************************/
CameraShakeSystemClass::CameraShakerClass::CameraShakerClass
(
	const Vector3 & position,
	float radius,
	float duration,
	float intensity
) :
	Position(position),
	Radius(radius),
	Duration(duration),
	Intensity(intensity),
	ElapsedTime(0.0f)
{
	/*
	** Initialize random sinusoid values
	*/
	Omega.X = WWMath::Random_Float(MIN_OMEGA,MAX_OMEGA);
	Omega.Y = WWMath::Random_Float(MIN_OMEGA,MAX_OMEGA);
	Omega.Z = WWMath::Random_Float(MIN_OMEGA,MAX_OMEGA);
	Phi.X = WWMath::Random_Float(MIN_PHI,MAX_PHI);
	Phi.Y = WWMath::Random_Float(MIN_PHI,MAX_PHI);
	Phi.Z = WWMath::Random_Float(MIN_PHI,MAX_PHI);
}

CameraShakeSystemClass::CameraShakerClass::~CameraShakerClass()
{
}


// GeneralsX @feature dhaap 27/11/2026 Smooth, non-repeating noise in [-1,1]: sum of sines at incommensurate
// frequency ratios (1, golden ratio, 1+sqrt2). Replaces the per-frame random jitter so shake stays smooth at high FPS.
float CameraShakeSystemClass::Smooth_Noise(float t, float phase)
{
	return 0.5f * sinf(t + phase)
		+ 0.3f * sinf(1.6180340f * t + 1.7f * phase)
		+ 0.2f * sinf(2.4142136f * t + 2.9f * phase);
}

void CameraShakeSystemClass::CameraShakerClass::Compute_Rotations(const Vector3 & camera_position, Vector3 * set_angles)
{
	WWASSERT(set_angles != nullptr);

	/*
	** We want several different sinusiods, each with a different phase shift and
	** frequency.  The frequency is a function of time as well, stretching the
	** sine wave out.  These waves are modulated based on the distance from the
	** center of the "shake", the intensity of the shake, and based on the axis
	** being affected.  The vertical axis should have about 3x the amplitude of
	** the horizontal axis.
	*/

	float len2 = (camera_position - Position).Length2();


	if (Radius <= 0.0f || len2 > Radius*Radius) { // GeneralsX @bugfix dhaap 27/11/2026 avoid divide by zero radius
		return;
	}


	// GeneralsX @feature dhaap 27/11/2026 Trauma model: trauma decays linearly over the shake duration and the
	// amplitude follows trauma^2 (fast fade-out), modulated by distance falloff. Smooth noise per axis, evaluated
	// from the accumulated (render-rate) elapsed time, replaces the old chirp sine + random fudge.
	float trauma = (Duration > 0.0f) ? (1.0f - ElapsedTime / Duration) : 0.0f;
	if (trauma <= 0.0f) {
		return;
	}
	if (trauma > 1.0f) {
		trauma = 1.0f;
	}
	float intensity = Intensity * (1.0f - WWMath::Sqrt(len2) / Radius) * trauma * trauma;
	for (int i=0; i<3; i++) {
		float t = Omega[i] * NOISE_FREQ_SCALE * ElapsedTime;
		// GeneralsX @bugfix dhaap 27/11/2026 scale by AXIS_ROTATION (radians) as before; unit weights saturated the clamp
		(*set_angles)[i] += AXIS_ROTATION[i] * intensity * Smooth_Noise(t, Phi[i]);
	}
}


/************************************************************************************************
**
** CameraShakeSystemClass Implementation
**
************************************************************************************************/
CameraShakeSystemClass::CameraShakeSystemClass() :
	Time(0.0f) // GeneralsX @feature dhaap 27/11/2026 shake clock
{
}

CameraShakeSystemClass::~CameraShakeSystemClass()
{
	/*
	** delete all of the objects out of the list
	*/
	while (!CameraShakerList.Is_Empty()) {
		CameraShakerClass * obj = CameraShakerList.Remove_Head();
		CameraShakerList.Remove(obj);
		delete obj;
	}
}

void CameraShakeSystemClass::Add_Camera_Shake
(
	const Vector3 & position,
	float radius,
	float duration,
	float power
)
{
	//WWMEMLOG(MEM_PHYSICSDATA);
	/*
	** Allocate a new camera shaker object.  Note that these are mem-pooled so the allocation
	** is very cheap.
	*/

	//Power is in degrees of amplitude.
	power = power * PI/180.0f;

	CameraShakerClass * shaker = new CameraShakerClass(position,radius,duration,power);
	CameraShakerList.Add(shaker);
}

bool CameraShakeSystemClass::IsCameraShaking()
{
	/*
	** Loop through to find if there is any active camera shakers
	*/
	MultiListIterator<CameraShakerClass> iterator(&CameraShakerList);
	for (iterator.First(); !iterator.Is_Done(); iterator.Next()) {
		CameraShakerClass * obj = iterator.Peek_Obj();
		if (obj){
			return (true);
		}
	}
	return(false);
}


void CameraShakeSystemClass::Timestep(float dt)
{
	/*
	** Allow each camera shaker to timestep.  Any that expire are added to a temporary
	** list for deletion.
	*/
	// GeneralsX @feature dhaap 27/11/2026 Advance the shared shake clock (seconds); wrap to keep sinf precise
	Time += dt;
	if (Time > 3600.0f) {
		Time -= 3600.0f;
	}

	MultiListClass<CameraShakerClass> deletelist;
	MultiListIterator<CameraShakerClass> iterator(&CameraShakerList);
	for (iterator.First(); !iterator.Is_Done(); iterator.Next()) {
		CameraShakerClass * obj = iterator.Peek_Obj();
		obj->Timestep(dt);
		if (obj->Is_Expired()) {
			deletelist.Add(obj);
		}
	}

	/*
	** Remove and delete all the ones that expired
	*/
	while (!deletelist.Is_Empty()) {
		CameraShakerClass * obj = deletelist.Remove_Head();
		CameraShakerList.Remove(obj);
		delete obj;
	}
}

void CameraShakeSystemClass::Update_Camera_Shaker(Vector3 camera_position, Vector3 *shaker_angle)
{
	MultiListIterator<CameraShakerClass> iterator(&CameraShakerList);

	Vector3 angles(0,0,0);
	Matrix3D camera_transform;

	//camera_transform = camera.Get_Transform();
	//camera_transform.Get_Translation(&camera_position);

	/*
	** Accumulate the effects of any active camera shakers
	*/

	for (iterator.First(); !iterator.Is_Done(); iterator.Next()) {
		iterator.Peek_Obj()->Compute_Rotations(camera_position,&angles);
	}

	// GeneralsX @feature dhaap 27/11/2026 Apply the user CameraShakeScale option (0 disables shake, clamped 0..3)
	float scale = TheGlobalData ? TheGlobalData->m_cameraShakeScale : 1.0f;
	scale = WWMath::Clamp(scale, 0.0f, 3.0f);
	angles *= scale;

	/*
	** Clamp the result
	*/
	for (int i=0; i<3; i++) {
		// GeneralsX @bugfix dhaap 27/11/2026 WWMath::Clamp returns the clamped value; the result was previously discarded
		angles[i] = WWMath::Clamp(angles[i],-AXIS_ROTATION[i]*scale,AXIS_ROTATION[i]*scale);
	}

	*shaker_angle = angles;

	/*
	** Apply to the camera
	*/
	/*
	camera_transform.Rotate_X(angles.X);
	camera_transform.Rotate_Y(angles.Y);
	camera_transform.Rotate_Z(angles.Z);
	camera.Set_Transform(camera_transform);
	*/
}

// The Instance of the system
CameraShakeSystemClass CameraShakerSystem; //WST 11/12/2002 This is the new Camera Shaker system upgrade

