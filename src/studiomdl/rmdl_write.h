// rmdl_write.h
// RMDL v54 (Apex Legends v10) output from studiomdl
// Based on rmdlconv by rexx (GPL v3)

#pragma once

#include "studio.h"

struct ModelCompileBuffers;

// Publish RMDL/VG and optional collision/animation assets from working data.
// modelPath is a logical Source model path used to derive target asset names.
void WriteRMDLFiles(studiohdr_t* model, ModelCompileBuffers& buffers, const char* modelPath);
bool R5_HasRenderableMesh(const studiohdr_t* model);

// Registers a .rui file to be embedded into the next WriteRMDLFiles() call.
// Called by the $ruimeshfile QC command handler in studiomdl.cpp.
// Pass nullptr or "" to clear.
void SetRuiMeshFile(const char* path);

// Zero matching material GUIDs in the RMDL texture table.
void AddNullMaterial(const char* name);
void AddRenameNullMaterial(const char* name, const char* replacement);
