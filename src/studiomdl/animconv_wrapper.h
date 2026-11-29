#pragma once
#include <string>
// animconv_wrapper.h
// Thin interface between studiormdl and the embedded R5-AnimConv code.
// Only plain C++ types are exposed here to avoid any type conflicts with
// studiormdl's mathlib (Quaternion, matrix3x4_t, etc.).

// Convert in-memory studio animation data to .rrig + .rseq files.
//   mdl_data      - compiler-owned writable studio data
//   game_root     - game content root dir (gamedir); rrig/rseq are written here
//   rrig_override - override internal rrig asset path (empty = use name from MDL)
//   rseq_override - override internal rseq asset path (empty = use name from MDL)
//   verbose       - enable verbose output
// Returns the emitted rig's asset path, or an empty string on failure.
std::string R5_CompileAnimationAssets(char* mdl_data, int size,
                              const char* game_root,
                              const char* rrig_override,
                              const char* rseq_override,
                              bool        verbose_output);
