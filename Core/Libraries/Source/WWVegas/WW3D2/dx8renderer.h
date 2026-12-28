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
 *                     $Archive:: /Commando/Code/ww3d2/dx8renderer.h                          $*
 *                                                                                             *
 *              Original Author:: Jani Penttinen                                               *
 *                                                                                             *
 *                       Author : Kenny Mitchell                                               *
 *                                                                                             *
 *                     $Modtime:: 06/27/02 1:27p                                              $*
 *                                                                                             *
 *                    $Revision:: 29                                                          $*
 *                                                                                             *
 * 06/27/02 KM Changes to max texture stage caps																*
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#pragma once

#include "WWLib/always.h"
#include "WWLib/wwstring.h"
#include "WWLib/simplevec.h"
#include "WWLib/Vector.h"
#include "dx8list.h"
#include "WW3D2/shader.h"
#include "dx8wrapper.h"
#include "WW3D2/meshmatdesc.h"

class IndexBufferClass;
class VertexBufferClass;
class DX8RenderTypeArrayClass;
class MeshClass;
class MeshModelClass;
class DX8PolygonRendererClass;
class Vertex_Split_Table;
class DX8FVFCategoryContainer;
class DecalMeshClass;
class MaterialPassClass;
class MatPassTaskClass;
class PolyRenderTaskClass;
class TextureClass;
class VertexMaterialClass;
class CameraClass;

#define RECORD_RENDER(I,P) render_stats[I].count++; render_stats[I].polys+=P;

/**
** DX8TextureCategoryClass
** This class is used for each Material-Texture-Shader combination that is encountered during rendering.
** Each polygon_renderer that uses the same 'TextureCategory' will be linked to the 'TextureCategory' object.
** Then, all polygons will be rendered in 'TextureCategory' batches to reduce the number of stage changes
** (and most importantly, texture changes) that we cause in DX8.
*/
class DX8TextureCategoryClass : public MultiListObjectClass
{
	int												pass;
	TextureClass *									textures[MeshMatDescClass::MAX_TEX_STAGES];
	ShaderClass										shader;
	VertexMaterialClass *						material;
	DX8PolygonRendererList						PolygonRendererList;
	DX8FVFCategoryContainer*					container;

	PolyRenderTaskClass *						render_task_head;			// polygon renderers queued for rendering
	static bool											m_gForceMultiply;  // Forces opaque materials to use the multiply blend - pseudo transparent effect.  jba.
	friend void LogSkinRender(class DX8TextureCategoryClass* category, int pass);

public:

	DX8TextureCategoryClass(DX8FVFCategoryContainer* container,TextureClass** textures, ShaderClass shd, VertexMaterialClass* mat,int pass);
	virtual ~DX8TextureCategoryClass() override;

	void									Add_Render_Task(DX8PolygonRendererClass * p_renderer,MeshClass * p_mesh);

	void									Render();
	bool									Anything_To_Render() { return (render_task_head != nullptr); }
	void									Clear_Render_List();

	TextureClass *						Peek_Texture(int stage)	{ return textures[stage]; }
	const VertexMaterialClass *	Peek_Material() { return material; }
	ShaderClass							Get_Shader() { return shader; }

	DX8PolygonRendererList&			Get_Polygon_Renderer_List() { return PolygonRendererList; }

	unsigned Add_Mesh(
		Vertex_Split_Table& split_buffer,
		unsigned vertex_offset,
		unsigned index_offset,
		IndexBufferClass* index_buffer,
		unsigned pass);
	unsigned Add_Stock_Triangles(Vertex_Split_Table& split_table,DX8PolygonRendererClass* p_renderer,unsigned vertex_offset,unsigned index_offset,IndexBufferClass* index_buffer,unsigned pass);	// GeneralsX @feature dhaap 25/12/2026 GraphicsMaster
	void Log(bool only_visible);

	void Remove_Polygon_Renderer(DX8PolygonRendererClass* p_renderer);
	void Add_Polygon_Renderer(DX8PolygonRendererClass* p_renderer,DX8PolygonRendererClass* add_after_this=nullptr);


	DX8FVFCategoryContainer * Get_Container() { return container; }

	// Force multiply blend on all objects inserted from now on. (Doesn't affect the objects that are already in the lists)
	static void						SetForceMultiply(bool multiply) { m_gForceMultiply=multiply; }

};

// ----------------------------------------------------------------------------

/**
** DX8FVFCategoryContainer
*/

class DX8FVFCategoryContainer : public MultiListObjectClass
{
public:
	enum {
		MAX_PASSES=4
	};
protected:

	TextureCategoryList									texture_category_list[MAX_PASSES];
	TextureCategoryList									visible_texture_category_list[MAX_PASSES];

	MatPassTaskClass *									visible_matpass_head;
	MatPassTaskClass *									visible_matpass_tail;

	IndexBufferClass *									index_buffer;
	int														used_indices;
	unsigned													FVF;
	unsigned													passes;
	unsigned													uv_coordinate_channels;
	bool														sorting;
	bool														AnythingToRender;
	bool														AnyDelayedPassesToRender;

	void Generate_Texture_Categories(Vertex_Split_Table& split_table,unsigned vertex_offset);
	void Insert_To_Texture_Category(
		Vertex_Split_Table& split_table,
		TextureClass** textures,
		VertexMaterialClass* mat,
		ShaderClass shader,
		int pass,
		unsigned vertex_offset);

	bool Anything_To_Render()					{ return AnythingToRender; }
	bool Any_Delayed_Passes_To_Render()	{ return AnyDelayedPassesToRender; }

	void Render_Procedural_Material_Passes();

	DX8TextureCategoryClass* Find_Matching_Texture_Category(
		TextureClass* texture,
		unsigned pass,
		unsigned stage,
		DX8TextureCategoryClass* ref_category);

	DX8TextureCategoryClass* Find_Matching_Texture_Category(
		VertexMaterialClass* vmat,
		unsigned pass,
		DX8TextureCategoryClass* ref_category);

public:

	DX8FVFCategoryContainer(unsigned FVF,bool sorting);
	virtual ~DX8FVFCategoryContainer() override;

	static unsigned Define_FVF(MeshModelClass* mmc,bool enable_lighting);
	bool Is_Sorting() const { return sorting; }

	void Change_Polygon_Renderer_Texture(
		DX8PolygonRendererList& polygon_renderer_list,
		TextureClass* texture,
		TextureClass* new_texture,
		unsigned pass,
		unsigned stage);

	void Change_Polygon_Renderer_Material(
		DX8PolygonRendererList& polygon_renderer_list,
		VertexMaterialClass* vmat,
		VertexMaterialClass* new_vmat,
		unsigned pass);

	void Remove_Texture_Category(DX8TextureCategoryClass* tex_category);

	virtual void Render()=0;
	virtual void Add_Mesh(MeshModelClass* mmc)=0;
	virtual void Log(bool only_visible)=0;
	virtual bool Check_If_Mesh_Fits(MeshModelClass* mmc)=0;

	unsigned Get_FVF() const { return FVF; }

	void Add_Visible_Texture_Category(DX8TextureCategoryClass * tex_category,int pass)
	{
		WWASSERT(pass<MAX_PASSES);
		WWASSERT(tex_category != nullptr);
		WWASSERT(texture_category_list[pass].Contains(tex_category));
		visible_texture_category_list[pass].Add(tex_category);
		AnythingToRender=true;
	}

	/*
	** Material pass rendering.  The following two functions allow procedural material passes
	** to be applied to meshes in this FVF category.  In certain cases, the game will *only* render
	** the procedural pass and not the base materials for the mesh.  When this happens there can
	** be rendering errors unless these procedural passes are rendered after all of the meshes in
	** the scene.  The virtual method Add_Delayed_Material_Pass is used in this case.
	*/
	void Add_Visible_Material_Pass(MaterialPassClass * pass,MeshClass * mesh);
	virtual void Add_Delayed_Visible_Material_Pass(MaterialPassClass * pass, MeshClass * mesh) = 0;
	virtual void Render_Delayed_Procedural_Material_Passes() = 0;
};


/**
** DX8RigidFVFCategoryContainer
** This is an FVFCategoryContainer for rigid (non-skin) meshes
*/
class DX8RigidFVFCategoryContainer : public DX8FVFCategoryContainer
{
public:
	DX8RigidFVFCategoryContainer(unsigned FVF,bool sorting);
	virtual ~DX8RigidFVFCategoryContainer() override;

	virtual void Add_Mesh(MeshModelClass* mmc) override;
	virtual void Log(bool only_visible) override;
	virtual bool Check_If_Mesh_Fits(MeshModelClass* mmc) override;

	virtual void Render() override;	// Generic render function

	/*
	** This method adds a material pass which must be rendered after all of the other rendering is complete.
	** This is needed whenever a mesh turns off its base passes and renders a translucent pass on its geometry.
	*/
	virtual void Add_Delayed_Visible_Material_Pass(MaterialPassClass * pass, MeshClass * mesh) override;
	virtual void Render_Delayed_Procedural_Material_Passes() override;

protected:


	VertexBufferClass *	vertex_buffer;
	int						used_vertices;

	MatPassTaskClass *	delayed_matpass_head;
	MatPassTaskClass *	delayed_matpass_tail;

};


/**
** DX8SkinFVFCategoryContainer
** This is an FVFCategoryContainer for skin meshes
*/
class DX8SkinFVFCategoryContainer: public DX8FVFCategoryContainer
{
public:
	DX8SkinFVFCategoryContainer(bool sorting);
	virtual ~DX8SkinFVFCategoryContainer() override;

	virtual void Render() override;
	virtual void Add_Mesh(MeshModelClass* mmc) override;
	virtual void Log(bool only_visible) override;
	virtual bool Check_If_Mesh_Fits(MeshModelClass* mmc) override;

	void Add_Visible_Skin(MeshClass * mesh);

	/*
	** Since skins are already rendered after the rigid meshes, the Add_Delayed_Material_Pass function simply
	** routes into the Add_Visible_Material_Pass method and no extra overhead is added.
	*/
	virtual void Add_Delayed_Visible_Material_Pass(MaterialPassClass * pass, MeshClass * mesh) override { Add_Visible_Material_Pass(pass,mesh); }
	virtual void Render_Delayed_Procedural_Material_Passes() override { }

private:

	void Reset();
	void clearVisibleSkinList();

	unsigned int								VisibleVertexCount;
	MeshClass *									VisibleSkinHead;
	MeshClass *									VisibleSkinTail;

};



/**
** DX8MeshRendererClass
** This object is controller for the entire DX8 mesh rendering system.  It organizes mesh
** fragments into groups based on FVF, texture, and material.  During rendering, a list of
** the visible mesh fragments is composed and rendered.  There is a global instance of this
** class called TheDX8MeshRenderer that should be used for all mesh rendering.
*/
class DX8MeshRendererClass
{
public:
	DX8MeshRendererClass();
	~DX8MeshRendererClass();

	void						Init();
	void						Shutdown();

	void						Flush();
	void						Clear_Pending_Delete_Lists();

	void						Log_Statistics_String(bool only_visible);
	static void				Request_Log_Statistics();

	void						Register_Mesh_Type(MeshModelClass* mmc);
	void						Unregister_Mesh_Type(MeshModelClass* mmc);
	void						Set_Camera(CameraClass* cam) { camera=cam; }
	CameraClass *			Peek_Camera()	{ return camera; }
	void						Add_To_Render_List(DecalMeshClass * decalmesh);

	// Enable or disable lighting on all objects inserted from now on. (Doesn't affect the objects that are already in the lists)
	void						Enable_Lighting(bool enable) { enable_lighting=enable; }

	// GeneralsX @feature dhaap 29/11/2026 ModernNormalMaps toggle (detail normals, specular mask and _nrm sidecars on
	// the MeshLit path). WW3D2 cannot read GlobalData; set once per frame by RTS3DScene::Render (both games).
	static void				Set_Normal_Maps(bool onoff);
	static bool				Is_Normal_Maps();
	// GeneralsX @feature dhaap 27/12/2026 ModernMeshAO: strength of the per-vertex occlusion baked at load (second vertex colour), 0 = off
	static void				Set_Mesh_AO(float strength);
	// GeneralsX @feature dhaap 30/11/2026 ModernMaterials toggle (albedo-estimated material, gloss, Fresnel
	// rim, sky/ground reflection, wrap diffuse, parallax on static meshes). Set per frame by RTS3DScene::Render.
	static void				Set_Materials(bool onoff);
	static bool				Is_Materials();
	// GeneralsX @feature dhaap 30/11/2026 ModernFacadeLighting toggle (static meshes on the ModernMaterials path: height
	// gradient over the whole facade, warm ground bounce near the base, convex edge lift). Set per frame by RTS3DScene::Render.
	static void				Set_Facade_Lighting(bool onoff);
	static bool				Is_Facade_Lighting();
	// GeneralsX @feature dhaap 30/11/2026 ModernTeamColor toggle (painted house colour on the ModernMaterials path: albedo
	// detail, tonal range, clearcoat)
	static void				Set_Team_Color(bool onoff);
	static bool				Is_Team_Color();
	// GeneralsX @feature dhaap 30/11/2026 ModernExplosionPunch toggle (point lights on the ModernMaterials path: windowed inverse-square falloff,
	// plain N.L, specular, little ambient)
	static void				Set_Explosion_Punch(bool onoff);
	static bool				Is_Explosion_Punch();
	// GeneralsX @feature dhaap 08/12/2026 ModernPBRMaps toggle (per-texel roughness / metal / AO from "<name>_rma.dds" sidecars on
	// the ModernMaterials path; textures without a sidecar keep the albedo estimate)
	static void				Set_PBR_Maps(bool onoff);
	static bool				Is_PBR_Maps();
	// GeneralsX @feature dhaap 08/12/2026 ModernTimeOfDay: night window glow on the ModernMaterials path (bright warm texels of a building's night texture
	// "<day name>n" become emissive); strength 0 = off. Set per frame by W3DTimeOfDay.
	static void				Set_Night_Windows(float strength);
	static void				Set_Unit_Separation(bool onoff);	// GeneralsX @feature dhaap 30/11/2026 ModernUnitContact
	static void				Set_Env_Map(IDirect3DBaseTexture8* cube, const float params[8]);
	// GeneralsX @bugfix dhaap 24/12/2026 fog of war inside the MeshLit material program (ShroudObject.hlsli); nullptr = off, objects with
	// the shroud pass are drawn with fixed function
	static void				Set_Object_Shroud(IDirect3DBaseTexture8* shroud, const float params[20]);
	static bool				Is_Shroud_Drawn(const MeshClass* mesh, const DX8PolygonRendererClass* polys);
	static void				Set_Specular_AA(bool onoff);	// GeneralsX @feature dhaap 07/12/2026 ModernSpecularAA	// GeneralsX @feature dhaap 07/12/2026 ModernReflections

	// This should be called at the beginning of a game or menu or after a major modifications to the scene...
	void						Invalidate(bool shutdown=false);	// Added flag so it doesn't allocate more mem when shutting down. -MW

protected:

	void Render_Decal_Meshes();

	bool													enable_lighting;
	CameraClass *										camera;

	SimpleDynVecClass<FVFCategoryList *>		texture_category_container_lists_rigid;
	FVFCategoryList *									texture_category_container_list_skin;

	DecalMeshClass *									visible_decal_meshes;


};

extern DX8MeshRendererClass TheDX8MeshRenderer;
