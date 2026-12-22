#pragma once

#include "tier1/utlbuffer.h"
#include "tier1/utlvector.h"

class CPhysCollide;

struct CollisionCompileData
{
	// The collision compiler owns the solids for the lifetime of this compile.
	CUtlVector<CPhysCollide *> solids;
	CUtlBuffer keyValues;
	bool massCenterForced = false;	// $masscenter was used
};

// Working data owned by a single compile. The optimizer and LOD passes use
// Source layouts here, while only the target asset writer publishes files.
struct ModelCompileBuffers
{
	CUtlBuffer vertices;
	CUtlBuffer weights;
	CUtlBuffer dx90;
	CUtlBuffer dx80;
	CUtlBuffer software;
	CollisionCompileData collision;

	static void Store( CUtlBuffer &destination, const void *source, int size )
	{
		destination.Clear();
		destination.Put( source, size );
	}
};
