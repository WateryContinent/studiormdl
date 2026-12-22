//=============================================================================//
//
// Purpose: Convex hull construction for collision models
//
//=============================================================================//

#ifndef CONVEXHULL_H
#define CONVEXHULL_H
#ifdef _WIN32
#pragma once
#endif

#include "mathlib/vector.h"
#include "tier1/utlvector.h"

class CConvexHull
{
public:
	// All distances are in the units of the points, the tolerances assume meters.
	// Returns false when the points are all on one line.
	bool Build( const Vector *pPoints, int pointCount );

	// Rebuilds the hull from its face planes.  Nearly parallel faces are collapsed
	// and vertices closer than mergeDistance are welded.
	bool Simplify( float mergeDistance );

	// Drops the points that change the shape the least until there are at most maxPoints
	bool Reduce( int maxPoints );

	CUtlVector<Vector>				m_points;		// only points that are used by a polygon
	CUtlVector< CUtlVector<int> >	m_polygons;		// outward facing (counter clockwise) loops of points
};

#endif // CONVEXHULL_H
