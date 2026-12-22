// rmdl_report.h
// Commands that work on an already compiled RMDL instead of a QC.

#pragma once

// Prints the RMDL version, its season and per-LOD stats. Works on every Apex
// version, LOD stats need the .vg next to the .rmdl. Returns the exit code.
int R5_ReportRMDL(const char* path);

// Writes <name>.rmdl.strip and <name>.vg.strip with only LOD 0 in them.
// v8 to v12 only (the version this compiler writes is v10). Returns the exit code.
int R5_StripRMDL(const char* path);
