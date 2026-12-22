//=============================================================================//
//
// Purpose: Convex hull construction for collision models
//
// The hull is built incrementally on a snapped integer grid so that every
// "which side of this plane" test is exact.  Coplanar triangles are then merged
// into polygons and features too small to simulate are removed.
//
//=============================================================================//

#include "convexhull.h"
#include "tier0/dbg.h"
#include <float.h>
#include <math.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

// Coordinates are snapped to 1/2^20 m (about a micron), coarser if the model is so
// large that it would not fit in GRID_BITS.
static const int	GRID_MAX_SHIFT = 20;
static const int	GRID_BITS = 28;

// Facets are merged if they are flat to within this, scaled by the largest coordinates of the piece.
// It has to cover the rounding errors of the points.  This value gives the same faces as the models that
// come with Apex in the most cases.
static const double	COPLANAR_EPSILON = 12 * FLT_EPSILON;

// Polygons with a smaller (2 * area) : perimeter ratio than this are collapsed.  That's anything
// thinner than 5 mm, or squares smaller than 1 cm
static const float	SLIVER_RATIO = 0.005f;

// Planes that are more parallel than this are the same face
static const float	SAME_PLANE_DOT = 0.9999f;

struct gridpoint_t
{
	int64	x, y, z;
};

struct hullface_t
{
	int		vert[3];
	int		neighbor[3];		// face across vert[i]->vert[i+1]
	int64	normal[3];
	bool	bDead;
	int		visibleStamp;		// last point that could see this face
};

struct hullfacet_t
{
	CUtlVector<int>	verts;		// outward facing loop
};

static inline gridpoint_t GridSubtract( const gridpoint_t &a, const gridpoint_t &b )
{
	gridpoint_t out = { a.x - b.x, a.y - b.y, a.z - b.z };
	return out;
}

static inline void GridCross( const gridpoint_t &a, const gridpoint_t &b, int64 *pOut )
{
	pOut[0] = a.y * b.z - a.z * b.y;
	pOut[1] = a.z * b.x - a.x * b.z;
	pOut[2] = a.x * b.y - a.y * b.x;
}

// Exact sign of a dot product that needs up to 96 bits
static int GridDotSign( const int64 *pNormal, const gridpoint_t &delta )
{
	const int64 d[3] = { delta.x, delta.y, delta.z };
	int64 high = 0, low = 0;
	for ( int i = 0; i < 3; i++ )
	{
		high += ( pNormal[i] >> 32 ) * d[i];
		low += ( pNormal[i] & 0xFFFFFFFFLL ) * d[i];
	}
	high += low >> 32;
	low &= 0xFFFFFFFFLL;

	if ( high != 0 )
		return high > 0 ? 1 : -1;
	return low != 0 ? 1 : 0;
}

static Vector TriangleCross( const Vector &a, const Vector &b, const Vector &c )
{
	return CrossProduct( b - a, c - a );
}


//-----------------------------------------------------------------------------
// Builds the facets of one hull
//-----------------------------------------------------------------------------
class CHullBuilder
{
public:
	CHullBuilder( const Vector *pPoints, int pointCount );

	bool Build( CConvexHull *pOut );

private:
	void	SnapPoints();
	int		FindInitialSimplex( int *pVerts );
	void	AddFace( int a, int b, int c );
	int		FaceSide( const hullface_t &face, int point ) const;
	bool	BuildSolid( const int *pSimplex );
	void	InsertPoint( int point );
	void	BuildFlat( const int *pSimplex );
	void	MergeFaces();
	bool	RemoveSmallFeatures();
	bool	RemoveRedundantVerts();
	bool	Output( CConvexHull *pOut );
	void	ClearFacets();

	CUtlVector<Vector>			m_points;
	CUtlVector<gridpoint_t>		m_grid;
	CUtlVector<hullface_t>		m_faces;
	CUtlVector<hullfacet_t *>	m_facets;
	bool						m_bFlat;

public:
	~CHullBuilder() { ClearFacets(); }
};

CHullBuilder::CHullBuilder( const Vector *pPoints, int pointCount )
{
	m_bFlat = false;
	m_points.AddMultipleToTail( pointCount, pPoints );
}

void CHullBuilder::ClearFacets()
{
	m_facets.PurgeAndDeleteElements();
}

static int __cdecl CompareGridPoints( const void *pLeft, const void *pRight )
{
	const gridpoint_t &a = ( (const gridpoint_t *)pLeft )[0];
	const gridpoint_t &b = ( (const gridpoint_t *)pRight )[0];
	if ( a.x != b.x )
		return a.x < b.x ? -1 : 1;
	if ( a.y != b.y )
		return a.y < b.y ? -1 : 1;
	if ( a.z != b.z )
		return a.z < b.z ? -1 : 1;
	return 0;
}

// Fills out m_grid and removes the duplicates from m_points
void CHullBuilder::SnapPoints()
{
	Vector mins = m_points[0], maxs = m_points[0];
	for ( int i = 1; i < m_points.Count(); i++ )
	{
		VectorMin( mins, m_points[i], mins );
		VectorMax( maxs, m_points[i], maxs );
	}

	double extent = MAX( maxs.x - mins.x, MAX( maxs.y - mins.y, maxs.z - mins.z ) );
	int shift = GRID_MAX_SHIFT;
	while ( ldexp( extent, shift ) >= ldexp( 1.0, GRID_BITS ) )
	{
		shift--;
	}

	struct sortpoint_t
	{
		gridpoint_t	grid;		// must be first, CompareGridPoints depends on it
		int			index;
	};
	CUtlVector<sortpoint_t> sorted;
	sorted.SetCount( m_points.Count() );
	for ( int i = 0; i < m_points.Count(); i++ )
	{
		sorted[i].grid.x = (int64)floor( ldexp( (double)m_points[i].x - mins.x, shift ) + 0.5 );
		sorted[i].grid.y = (int64)floor( ldexp( (double)m_points[i].y - mins.y, shift ) + 0.5 );
		sorted[i].grid.z = (int64)floor( ldexp( (double)m_points[i].z - mins.z, shift ) + 0.5 );
		sorted[i].index = i;
	}

	CUtlVector<gridpoint_t> grid;
	grid.SetCount( m_points.Count() );
	for ( int i = 0; i < m_points.Count(); i++ )
	{
		grid[i] = sorted[i].grid;
	}

	// keep the first of every group of duplicates, without changing the order of the points
	qsort( sorted.Base(), sorted.Count(), sizeof( sortpoint_t ), CompareGridPoints );
	CUtlVector<bool> keep;
	keep.SetCount( m_points.Count() );
	for ( int i = 0; i < sorted.Count(); )
	{
		int first = sorted[i].index;
		int next = i;
		for ( ; next < sorted.Count() && CompareGridPoints( &sorted[i], &sorted[next] ) == 0; next++ )
		{
			keep[ sorted[next].index ] = false;
			first = MIN( first, sorted[next].index );
		}
		keep[first] = true;
		i = next;
	}

	m_grid.RemoveAll();
	int count = 0;
	for ( int i = 0; i < keep.Count(); i++ )
	{
		if ( keep[i] )
		{
			m_points[count++] = m_points[i];
			m_grid.AddToTail( grid[i] );
		}
	}
	m_points.SetCountNonDestructively( count );
}

// Finds up to 4 points that span the largest possible dimension, returns how many
int CHullBuilder::FindInitialSimplex( int *pVerts )
{
	int count = m_grid.Count();
	if ( count < 2 )
		return count;

	pVerts[0] = 0;
	pVerts[1] = 1;	// can't be the same point, the duplicates are gone

	int64 normal[3] = { 0, 0, 0 };
	int i;
	for ( i = 2; i < count; i++ )
	{
		GridCross( GridSubtract( m_grid[1], m_grid[0] ), GridSubtract( m_grid[i], m_grid[0] ), normal );
		if ( normal[0] || normal[1] || normal[2] )
			break;
	}
	if ( i == count )
		return 2;
	pVerts[2] = i;

	for ( i = 2; i < count; i++ )
	{
		int side = GridDotSign( normal, GridSubtract( m_grid[i], m_grid[0] ) );
		if ( side == 0 )
			continue;

		pVerts[3] = i;
		if ( side > 0 )
		{
			// the 4th point must be behind the first three
			V_swap( pVerts[1], pVerts[2] );
		}
		return 4;
	}
	return 3;
}

void CHullBuilder::AddFace( int a, int b, int c )
{
	hullface_t &face = m_faces[ m_faces.AddToTail() ];
	face.vert[0] = a;
	face.vert[1] = b;
	face.vert[2] = c;
	face.neighbor[0] = face.neighbor[1] = face.neighbor[2] = -1;
	face.bDead = false;
	face.visibleStamp = -1;
	GridCross( GridSubtract( m_grid[b], m_grid[a] ), GridSubtract( m_grid[c], m_grid[a] ), face.normal );
}

int CHullBuilder::FaceSide( const hullface_t &face, int point ) const
{
	return GridDotSign( face.normal, GridSubtract( m_grid[point], m_grid[ face.vert[0] ] ) );
}

bool CHullBuilder::BuildSolid( const int *pSimplex )
{
	const int a = pSimplex[0], b = pSimplex[1], c = pSimplex[2], d = pSimplex[3];

	m_faces.RemoveAll();
	AddFace( a, b, c );
	AddFace( a, d, b );
	AddFace( b, d, c );
	AddFace( c, d, a );
	static const int s_neighbors[4][3] = { { 1, 2, 3 }, { 3, 2, 0 }, { 1, 3, 0 }, { 2, 1, 0 } };
	for ( int i = 0; i < 4; i++ )
	{
		for ( int j = 0; j < 3; j++ )
		{
			m_faces[i].neighbor[j] = s_neighbors[i][j];
		}
	}

	for ( int i = 0; i < m_grid.Count(); i++ )
	{
		if ( i != a && i != b && i != c && i != d )
		{
			InsertPoint( i );
		}
	}

	int live = 0;
	for ( int i = 0; i < m_faces.Count(); i++ )
	{
		live += m_faces[i].bDead ? 0 : 1;
	}
	return live >= 4;
}

void CHullBuilder::InsertPoint( int point )
{
	CUtlVector<int> visible;
	for ( int i = 0; i < m_faces.Count(); i++ )
	{
		if ( !m_faces[i].bDead && FaceSide( m_faces[i], point ) > 0 )
		{
			visible.AddToTail( i );
			m_faces[i].visibleStamp = point;
			break;
		}
	}
	if ( !visible.Count() )
		return;	// inside or on the hull

	// Grow the visible region.  Faces that are coplanar with the point count as visible.  They are
	// rebuilt with the point attached, which guarantees that no degenerate triangles are created.
	for ( int i = 0; i < visible.Count(); i++ )
	{
		for ( int j = 0; j < 3; j++ )
		{
			int neighbor = m_faces[ visible[i] ].neighbor[j];
			if ( m_faces[neighbor].visibleStamp != point && FaceSide( m_faces[neighbor], point ) >= 0 )
			{
				m_faces[neighbor].visibleStamp = point;
				visible.AddToTail( neighbor );
			}
		}
	}

	// connect the horizon to the point
	int firstNew = m_faces.Count();
	for ( int i = 0; i < visible.Count(); i++ )
	{
		for ( int j = 0; j < 3; j++ )
		{
			int outside = m_faces[ visible[i] ].neighbor[j];
			if ( m_faces[outside].visibleStamp == point )
				continue;

			int start = m_faces[ visible[i] ].vert[j];
			int end = m_faces[ visible[i] ].vert[(j+1)%3];
			int added = m_faces.Count();
			AddFace( start, end, point );
			m_faces[added].neighbor[0] = outside;
			for ( int k = 0; k < 3; k++ )
			{
				if ( m_faces[outside].vert[k] == end && m_faces[outside].vert[(k+1)%3] == start )
				{
					m_faces[outside].neighbor[k] = added;
				}
			}
		}
		m_faces[ visible[i] ].bDead = true;
	}

	for ( int i = firstNew; i < m_faces.Count(); i++ )
	{
		for ( int j = firstNew; j < m_faces.Count(); j++ )
		{
			if ( m_faces[i].vert[1] == m_faces[j].vert[0] )
			{
				m_faces[i].neighbor[1] = j;
				m_faces[j].neighbor[2] = i;
			}
		}
	}
}

// All of the points are in one plane, output a two sided polygon
void CHullBuilder::BuildFlat( const int *pSimplex )
{
	int64 normal[3];
	GridCross( GridSubtract( m_grid[ pSimplex[1] ], m_grid[ pSimplex[0] ] ), GridSubtract( m_grid[ pSimplex[2] ], m_grid[ pSimplex[0] ] ), normal );

	// gift wrap around the normal
	CUtlVector<int> loop;
	int start = 0;
	for ( int i = 1; i < m_grid.Count(); i++ )
	{
		if ( CompareGridPoints( &m_grid[i], &m_grid[start] ) < 0 )
		{
			start = i;
		}
	}

	int current = start;
	do
	{
		loop.AddToTail( current );
		int next = ( current == 0 ) ? 1 : 0;
		for ( int i = 0; i < m_grid.Count(); i++ )
		{
			if ( i == current || i == next )
				continue;
			gridpoint_t toNext = GridSubtract( m_grid[next], m_grid[current] );
			gridpoint_t toPoint = GridSubtract( m_grid[i], m_grid[current] );
			int64 cross[3];
			GridCross( toNext, toPoint, cross );
			double side = (double)cross[0] * normal[0] + (double)cross[1] * normal[1] + (double)cross[2] * normal[2];
			bool bCollinear = !cross[0] && !cross[1] && !cross[2];
			if ( ( bCollinear && ( abs( toPoint.x ) + abs( toPoint.y ) + abs( toPoint.z ) > abs( toNext.x ) + abs( toNext.y ) + abs( toNext.z ) ) ) ||
				( !bCollinear && side < 0 ) )
			{
				next = i;
			}
		}
		current = next;
	} while ( current != start && loop.Count() <= m_grid.Count() );

	hullfacet_t *pFront = new hullfacet_t;
	hullfacet_t *pBack = new hullfacet_t;
	pFront->verts.AddVectorToTail( loop );
	for ( int i = loop.Count(); --i >= 0; )
	{
		pBack->verts.AddToTail( loop[i] );
	}
	m_facets.AddToTail( pFront );
	m_facets.AddToTail( pBack );
}

// Combines the triangles into flat polygons
void CHullBuilder::MergeFaces()
{
	struct region_t
	{
		int			parent;
		double		area;			// sum of the double areas
		double		normal[3];		// not normalized
		double		center[3];		// scaled by area

		bool IsFlatWith( const region_t &other, double tolerance ) const
		{
			double length = sqrt( normal[0]*normal[0] + normal[1]*normal[1] + normal[2]*normal[2] );
			double dot = normal[0]*other.normal[0] + normal[1]*other.normal[1] + normal[2]*other.normal[2];
			if ( length <= 0 || other.area <= 0 )
				return true;
			if ( dot <= 0 )
				return false;
			double dist = 0;
			for ( int i = 0; i < 3; i++ )
			{
				dist += normal[i] * ( other.center[i] / other.area - center[i] / area );
			}
			return dist / length > -tolerance;
		}
	};

	Vector extents( 0, 0, 0 );
	for ( int i = 0; i < m_points.Count(); i++ )
	{
		for ( int j = 0; j < 3; j++ )
		{
			extents[j] = MAX( extents[j], fabs( m_points[i][j] ) );
		}
	}
	const double tolerance = COPLANAR_EPSILON * ( extents.x + extents.y + extents.z );

	CUtlVector<region_t> regions;
	regions.SetCount( m_faces.Count() );
	for ( int i = 0; i < m_faces.Count(); i++ )
	{
		const Vector &a = m_points[ m_faces[i].vert[0] ], &b = m_points[ m_faces[i].vert[1] ], &c = m_points[ m_faces[i].vert[2] ];
		double e0[3], e1[3];
		for ( int j = 0; j < 3; j++ )
		{
			e0[j] = (double)b[j] - a[j];
			e1[j] = (double)c[j] - a[j];
		}
		region_t &region = regions[i];
		region.parent = i;
		region.normal[0] = e0[1]*e1[2] - e0[2]*e1[1];
		region.normal[1] = e0[2]*e1[0] - e0[0]*e1[2];
		region.normal[2] = e0[0]*e1[1] - e0[1]*e1[0];
		region.area = sqrt( region.normal[0]*region.normal[0] + region.normal[1]*region.normal[1] + region.normal[2]*region.normal[2] );
		for ( int j = 0; j < 3; j++ )
		{
			region.center[j] = region.area * ( (double)a[j] + b[j] + c[j] ) / 3.0;
		}
	}

	bool bMerged = true;
	while ( bMerged )
	{
		bMerged = false;
		for ( int i = 0; i < m_faces.Count(); i++ )
		{
			if ( m_faces[i].bDead )
				continue;
			for ( int j = 0; j < 3; j++ )
			{
				int a = i, b = m_faces[i].neighbor[j];
				while ( regions[a].parent != a ) a = regions[a].parent;
				while ( regions[b].parent != b ) b = regions[b].parent;
				if ( a == b )
					continue;
				if ( regions[a].area < regions[b].area )
				{
					V_swap( a, b );
				}
				if ( !regions[a].IsFlatWith( regions[b], tolerance ) && !regions[b].IsFlatWith( regions[a], tolerance ) )
					continue;

				regions[b].parent = a;
				regions[a].area += regions[b].area;
				for ( int k = 0; k < 3; k++ )
				{
					regions[a].normal[k] += regions[b].normal[k];
					regions[a].center[k] += regions[b].center[k];
				}
				bMerged = true;
			}
		}
	}

	CUtlVector<int> root;
	root.SetCount( m_faces.Count() );
	for ( int i = 0; i < m_faces.Count(); i++ )
	{
		int r = i;
		while ( regions[r].parent != r ) r = regions[r].parent;
		root[i] = r;
	}

	// walk around the border of each region
	CUtlVector<bool> used;
	used.SetCount( m_faces.Count() * 3 );
	used.FillWithValue( false );
	for ( int i = 0; i < m_faces.Count(); i++ )
	{
		if ( m_faces[i].bDead )
			continue;
		for ( int j = 0; j < 3; j++ )
		{
			if ( used[i*3+j] || root[ m_faces[i].neighbor[j] ] == root[i] )
				continue;

			hullfacet_t *pFacet = new hullfacet_t;
			int face = i, edge = j;
			do
			{
				used[face*3+edge] = true;
				pFacet->verts.AddToTail( m_faces[face].vert[edge] );

				// next border edge that starts at the end of this one
				edge = ( edge + 1 ) % 3;
				while ( root[ m_faces[face].neighbor[edge] ] == root[i] )
				{
					int start = m_faces[face].vert[edge];
					face = m_faces[face].neighbor[edge];
					for ( edge = 0; m_faces[face].vert[edge] != start; edge++ ) {}
				}
			} while ( face != i || edge != j );
			m_facets.AddToTail( pFacet );
		}
	}
}

// Collapses polygons that are too thin to be simulated by removing one of their verts.
// Returns true if the hull needs to be built again.
bool CHullBuilder::RemoveSmallFeatures()
{
	if ( m_points.Count() <= 3 )
		return false;	// nothing left to remove

	CUtlVector<bool> removed;
	removed.SetCount( m_points.Count() );
	removed.FillWithValue( false );

	// don't remove so much that there is nothing left
	CUtlVector<bool> onHull;
	onHull.SetCount( m_points.Count() );
	onHull.FillWithValue( false );
	int remaining = 0;
	for ( int i = 0; i < m_facets.Count(); i++ )
	{
		for ( int j = 0; j < m_facets[i]->verts.Count(); j++ )
		{
			int vert = m_facets[i]->verts[j];
			remaining += onHull[vert] ? 0 : 1;
			onHull[vert] = true;
		}
	}
	const int hullVerts = remaining;

	for ( int i = 0; i < m_facets.Count() && remaining > 3; i++ )
	{
		const CUtlVector<int> &verts = m_facets[i]->verts;
		const int count = verts.Count();

		Vector cross( 0, 0, 0 );
		float perimeter = 0;
		bool bChanged = false;
		for ( int j = 0; j < count; j++ )
		{
			const Vector &a = m_points[ verts[j] ];
			const Vector &b = m_points[ verts[(j+1)%count] ];
			cross += TriangleCross( m_points[ verts[0] ], a, b );
			perimeter += ( b - a ).Length();
			bChanged = bChanged || removed[ verts[j] ];
		}
		if ( bChanged || cross.Length() >= perimeter * SLIVER_RATIO )
			continue;

		// keep the two verts that are the furthest apart
		int keep[2] = { 0, 0 };
		for ( int pass = 0; pass < 2; pass++ )
		{
			int from = ( pass == 0 ) ? 0 : keep[0];
			float best = -1;
			for ( int j = 0; j < count; j++ )
			{
				float dist = ( m_points[ verts[j] ] - m_points[ verts[from] ] ).Length();
				if ( dist > best )
				{
					best = dist;
					keep[pass] = j;
				}
			}
		}
		for ( int j = 0; j < count; j++ )
		{
			if ( j != keep[0] && j != keep[1] )
			{
				removed[ verts[j] ] = true;
				remaining--;
				break;
			}
		}
	}

	if ( remaining == hullVerts )
		return false;

	// interior points can't become part of the hull again, they are dropped as well
	int count = 0;
	for ( int i = 0; i < m_points.Count(); i++ )
	{
		if ( onHull[i] && !removed[i] )
		{
			m_points[count++] = m_points[i];
		}
	}
	m_points.SetCountNonDestructively( count );
	return true;
}

// A corner of a solid touches at least three polygons, anything else is in the middle of a face or edge
bool CHullBuilder::RemoveRedundantVerts()
{
	if ( m_bFlat )
		return false;

	CUtlVector<int> facetCount;
	facetCount.SetCount( m_points.Count() );
	facetCount.FillWithValue( 0 );
	for ( int i = 0; i < m_facets.Count(); i++ )
	{
		for ( int j = 0; j < m_facets[i]->verts.Count(); j++ )
		{
			facetCount[ m_facets[i]->verts[j] ]++;
		}
	}

	int corners = 0, redundant = 0;
	for ( int i = 0; i < m_points.Count(); i++ )
	{
		if ( facetCount[i] >= 3 )
		{
			corners++;
		}
		else if ( facetCount[i] > 0 )
		{
			redundant++;
		}
	}
	if ( !redundant || corners < 4 )
		return false;

	int count = 0;
	for ( int i = 0; i < m_points.Count(); i++ )
	{
		if ( facetCount[i] >= 3 )
		{
			m_points[count++] = m_points[i];
		}
	}
	m_points.SetCountNonDestructively( count );
	return true;
}

bool CHullBuilder::Output( CConvexHull *pOut )
{
	CUtlVector<int> remap;
	remap.SetCount( m_points.Count() );
	remap.FillWithValue( -1 );

	pOut->m_points.RemoveAll();
	pOut->m_polygons.RemoveAll();
	pOut->m_polygons.SetCount( m_facets.Count() );
	for ( int i = 0; i < m_facets.Count(); i++ )
	{
		const CUtlVector<int> &verts = m_facets[i]->verts;
		if ( verts.Count() < 3 )
			return false;

		for ( int j = 0; j < verts.Count(); j++ )
		{
			if ( remap[ verts[j] ] < 0 )
			{
				remap[ verts[j] ] = pOut->m_points.AddToTail( m_points[ verts[j] ] );
			}
			pOut->m_polygons[i].AddToTail( remap[ verts[j] ] );
		}
	}
	return m_facets.Count() >= 2;
}

bool CHullBuilder::Build( CConvexHull *pOut )
{
	while ( m_points.Count() >= 3 )
	{
		SnapPoints();
		ClearFacets();

		int simplex[4];
		int dimension = FindInitialSimplex( simplex );
		if ( dimension < 3 )
			return false;

		m_bFlat = ( dimension == 3 );
		if ( m_bFlat )
		{
			BuildFlat( simplex );
		}
		else
		{
			if ( !BuildSolid( simplex ) )
				return false;
			MergeFaces();
		}

		if ( !RemoveRedundantVerts() && !RemoveSmallFeatures() )
			return Output( pOut );
	}
	return false;
}

bool CConvexHull::Build( const Vector *pPoints, int pointCount )
{
	if ( pointCount < 3 )
		return false;
	for ( int i = 0; i < pointCount; i++ )
	{
		if ( !pPoints[i].IsValid() )
			return false;
	}

	CHullBuilder builder( pPoints, pointCount );
	return builder.Build( this );
}


//-----------------------------------------------------------------------------
// Simplification
//-----------------------------------------------------------------------------
struct hullplane_t
{
	Vector	normal;		// points out of the solid
	float	dist;
};

static bool IntersectPlanes( const hullplane_t &a, const hullplane_t &b, const hullplane_t &c, Vector *pOut )
{
	Vector bc = CrossProduct( b.normal, c.normal );
	float det = DotProduct( a.normal, bc );
	if ( fabs( det ) < 1e-10f )
		return false;

	Vector ca = CrossProduct( c.normal, a.normal );
	Vector ab = CrossProduct( a.normal, b.normal );
	*pOut = ( bc * a.dist + ca * b.dist + ab * c.dist ) * ( 1.0f / det );
	return true;
}

static bool IsCloseToAny( const CUtlVector<Vector> &points, const Vector &point, float distanceSqr )
{
	for ( int i = 0; i < points.Count(); i++ )
	{
		if ( points[i].DistToSqr( point ) < distanceSqr )
			return true;
	}
	return false;
}

// Returns false if the polygon is too small to have a reliable normal
static bool GetPolygonPlane( const CConvexHull &hull, int polygon, hullplane_t *pOut )
{
	const CUtlVector<int> &verts = hull.m_polygons[polygon];
	const Vector &a = hull.m_points[ verts[0] ];
	pOut->normal.Init();
	for ( int i = 2; i < verts.Count(); i++ )
	{
		pOut->normal += TriangleCross( a, hull.m_points[ verts[i-1] ], hull.m_points[ verts[i] ] );
	}
	if ( pOut->normal.Length() <= 1e-6f )
		return false;
	VectorNormalize( pOut->normal );
	pOut->dist = DotProduct( pOut->normal, a );
	return true;
}

bool CConvexHull::Simplify( float mergeDistance )
{
	CUtlVector<hullplane_t> planes;
	for ( int i = 0; i < m_polygons.Count(); i++ )
	{
		hullplane_t plane;
		if ( !GetPolygonPlane( *this, i, &plane ) )
			continue;

		// keep the tightest of the planes that are almost parallel
		bool bKeep = true;
		for ( int j = 0; j < planes.Count() && bKeep; j++ )
		{
			if ( DotProduct( planes[j].normal, plane.normal ) > SAME_PLANE_DOT && planes[j].dist < plane.dist )
			{
				bKeep = false;
			}
		}
		if ( !bKeep )
			continue;
		for ( int j = planes.Count(); --j >= 0; )
		{
			if ( DotProduct( planes[j].normal, plane.normal ) > SAME_PLANE_DOT )
			{
				planes.Remove( j );
			}
		}
		planes.AddToTail( plane );
	}

	const float mergeDistanceSqr = mergeDistance * mergeDistance;
	CUtlVector<Vector> corners;
	int lastOutside = 0;	// the plane that rejected the last point usually rejects the next one too
	for ( int i = 0; i < planes.Count(); i++ )
	{
		for ( int j = i + 1; j < planes.Count(); j++ )
		{
			for ( int k = j + 1; k < planes.Count(); k++ )
			{
				Vector corner;
				if ( !IntersectPlanes( planes[i], planes[j], planes[k], &corner ) )
					continue;
				if ( DotProduct( planes[lastOutside].normal, corner ) - planes[lastOutside].dist > 1e-4f )
					continue;

				bool bInside = true;
				for ( int m = 0; m < planes.Count(); m++ )
				{
					if ( DotProduct( planes[m].normal, corner ) - planes[m].dist > 1e-4f )
					{
						lastOutside = m;
						bInside = false;
						break;
					}
				}
				if ( bInside && !IsCloseToAny( corners, corner, mergeDistanceSqr ) )
				{
					corners.AddToTail( corner );
				}
			}
		}
	}

	CConvexHull simplified;
	if ( !simplified.Build( corners.Base(), corners.Count() ) )
		return false;

	m_points.Swap( simplified.m_points );
	m_polygons.Swap( simplified.m_polygons );
	return true;
}

bool CConvexHull::Reduce( int maxPoints )
{
	if ( m_points.Count() <= maxPoints )
		return true;

	// start with the points that are the furthest away in a few directions
	CUtlVector<bool> selected;
	selected.SetCount( m_points.Count() );
	selected.FillWithValue( false );
	CUtlVector<Vector> points;
	for ( int i = 0; i < 27 && points.Count() < maxPoints; i++ )
	{
		const Vector direction( i % 3 - 1, ( i / 3 ) % 3 - 1, i / 9 - 1 );
		int best = 0;
		for ( int j = 1; j < m_points.Count(); j++ )
		{
			if ( DotProduct( m_points[j], direction ) > DotProduct( m_points[best], direction ) )
			{
				best = j;
			}
		}
		if ( !selected[best] )
		{
			selected[best] = true;
			points.AddToTail( m_points[best] );
		}
	}

	// then keep adding the point that is the furthest outside
	CConvexHull reduced;
	while ( reduced.Build( points.Base(), points.Count() ) && points.Count() < maxPoints )
	{
		CUtlVector<hullplane_t> planes;
		for ( int i = 0; i < reduced.m_polygons.Count(); i++ )
		{
			hullplane_t plane;
			if ( GetPolygonPlane( reduced, i, &plane ) )
			{
				planes.AddToTail( plane );
			}
		}

		int best = -1;
		float bestDistance = 0;
		for ( int i = 0; i < m_points.Count(); i++ )
		{
			if ( selected[i] )
				continue;
			for ( int j = 0; j < planes.Count(); j++ )
			{
				const float distance = DotProduct( planes[j].normal, m_points[i] ) - planes[j].dist;
				if ( distance > bestDistance )
				{
					bestDistance = distance;
					best = i;
				}
			}
		}
		if ( best < 0 )
			break;
		selected[best] = true;
		points.AddToTail( m_points[best] );
	}
	if ( reduced.m_polygons.Count() < 4 )
		return false;

	m_points.Swap( reduced.m_points );
	m_polygons.Swap( reduced.m_polygons );
	return true;
}
