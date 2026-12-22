//=============================================================================//
//
// Purpose: Creates collision models from convex pieces
//
// This is not a complete vphysics, only what is needed to compile a model.
//
// Apex stores solids as lists of convex polyhedra, see rmdl_write.cpp.  That's also how
// they are kept here.  The data that Source wants in a .phy file (triangle ledges, bounding
// volume tree, outer hull, drag areas) has no place in the Apex format and isn't created.
//
//=============================================================================//

#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "mathlib/mathlib.h"
#include "mathlib/polyhedron.h"
#include "tier1/utlvector.h"
#include "vphysics_interface.h"
#include "convexhull.h"
#include "unsupported.h"
#include <float.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

// The hulls are built in meters
static const float METERS_PER_GAME_UNIT = 0.0254f;
static const float GAME_UNITS_PER_METER = 1.0f / METERS_PER_GAME_UNIT;

// Verts closer than this are merged (meters).  Models that come with Apex use the same value
static const float CONVEX_MERGE_DISTANCE = 0.01f;

// No model that comes with Apex has a piece with more points, the format itself is limited to 255
static const int MAX_CONVEX_POINTS = 128;

class CPhysConvex
{
public:
	double	GetVolume( Vector *pCenter ) const;
	float	GetSurfaceArea() const;

	CUtlVector<Vector>				m_points;		// inches
	CUtlVector< CUtlVector<int> >	m_polygons;		// outward facing (counter clockwise) loops of points
	unsigned int					m_gameData;
};

class CPhysCollide
{
public:
	~CPhysCollide() { m_convexes.PurgeAndDeleteElements(); }

	void	ComputeMassCenter();
	void	GetAABB( Vector *pMins, Vector *pMaxs, const matrix3x4_t &transform ) const;

	CUtlVector<CPhysConvex *>	m_convexes;
	Vector						m_massCenter;
};


//-----------------------------------------------------------------------------
// CPhysConvex
//-----------------------------------------------------------------------------

// The center is only valid if there is a volume
double CPhysConvex::GetVolume( Vector *pCenter ) const
{
	// relative to one of the points, that's more accurate for pieces that are far away from the origin
	const Vector &origin = m_points[0];
	double volume = 0;
	double center[3] = { 0, 0, 0 };
	for ( int i = 0; i < m_polygons.Count(); i++ )
	{
		const CUtlVector<int> &verts = m_polygons[i];
		const Vector a = m_points[ verts[0] ] - origin;
		for ( int j = 2; j < verts.Count(); j++ )
		{
			const Vector b = m_points[ verts[j-1] ] - origin;
			const Vector c = m_points[ verts[j] ] - origin;
			const double tetrahedron = DotProduct( a, CrossProduct( b, c ) ) / 6.0;
			volume += tetrahedron;
			for ( int k = 0; k < 3; k++ )
			{
				center[k] += tetrahedron * ( (double)a[k] + b[k] + c[k] ) / 4.0;
			}
		}
	}

	if ( pCenter && volume > 0 )
	{
		pCenter->Init( origin.x + center[0] / volume, origin.y + center[1] / volume, origin.z + center[2] / volume );
	}
	return MAX( volume, 0.0 );
}

float CPhysConvex::GetSurfaceArea() const
{
	float area = 0;
	for ( int i = 0; i < m_polygons.Count(); i++ )
	{
		const CUtlVector<int> &verts = m_polygons[i];
		const Vector &a = m_points[ verts[0] ];
		Vector cross( 0, 0, 0 );
		for ( int j = 2; j < verts.Count(); j++ )
		{
			cross += CrossProduct( m_points[ verts[j-1] ] - a, m_points[ verts[j] ] - a );
		}
		area += cross.Length() * 0.5f;
	}
	return area;
}


//-----------------------------------------------------------------------------
// CPhysCollide
//-----------------------------------------------------------------------------
void CPhysCollide::GetAABB( Vector *pMins, Vector *pMaxs, const matrix3x4_t &transform ) const
{
	pMins->Init( FLT_MAX, FLT_MAX, FLT_MAX );
	pMaxs->Init( -FLT_MAX, -FLT_MAX, -FLT_MAX );
	for ( int i = 0; i < m_convexes.Count(); i++ )
	{
		const CUtlVector<Vector> &points = m_convexes[i]->m_points;
		for ( int j = 0; j < points.Count(); j++ )
		{
			Vector position;
			VectorTransform( points[j], transform, position );
			VectorMin( position, *pMins, *pMins );
			VectorMax( position, *pMaxs, *pMaxs );
		}
	}
}

// Overlapping pieces are counted more than once, Apex does the same
void CPhysCollide::ComputeMassCenter()
{
	double totalVolume = 0;
	double sum[3] = { 0, 0, 0 };
	for ( int i = 0; i < m_convexes.Count(); i++ )
	{
		Vector center( 0, 0, 0 );
		const double volume = m_convexes[i]->GetVolume( &center );
		totalVolume += volume;
		for ( int j = 0; j < 3; j++ )
		{
			sum[j] += volume * center[j];
		}
	}

	if ( totalVolume > 0 )
	{
		m_massCenter.Init( sum[0] / totalVolume, sum[1] / totalVolume, sum[2] / totalVolume );
		return;
	}

	matrix3x4_t identity;
	SetIdentityMatrix( identity );
	Vector mins, maxs;
	GetAABB( &mins, &maxs, identity );
	m_massCenter = ( mins + maxs ) * 0.5f;
}


//-----------------------------------------------------------------------------
// The interface
//-----------------------------------------------------------------------------
class CPhysicsCollision : public IPhysicsCollision
{
public:
	CPhysicsCollision() { MathLib_Init(); }

	virtual CPhysConvex		*ConvexFromVerts( Vector **pVerts, int vertCount );
	virtual float			ConvexVolume( CPhysConvex *pConvex );
	virtual float			ConvexSurfaceArea( CPhysConvex *pConvex );
	virtual void			SetConvexGameData( CPhysConvex *pConvex, unsigned int gameData );
	virtual void			ConvexFree( CPhysConvex *pConvex );
	virtual CPolyhedron		*PolyhedronFromConvex( CPhysConvex * const pConvex, bool bUseTempPolyhedron );

	virtual CPhysCollide	*ConvertConvexToCollide( CPhysConvex **pConvex, int convexCount );
	virtual CPhysCollide	*ConvertConvexToCollideParams( CPhysConvex **pConvex, int convexCount, const convertconvexparams_t &convertParams );
	virtual void			DestroyCollide( CPhysCollide *pCollide );
	virtual int				GetConvexesUsedInCollideable( const CPhysCollide *pCollideable, CPhysConvex **pOutputArray, int iOutputArrayLimit );

	virtual float			CollideVolume( CPhysCollide *pCollide );
	virtual void			CollideGetAABB( Vector *pMins, Vector *pMaxs, const CPhysCollide *pCollide, const Vector &collideOrigin, const QAngle &collideAngles );
	virtual void			CollideGetMassCenter( CPhysCollide *pCollide, Vector *pOutMassCenter );
	virtual void			CollideSetMassCenter( CPhysCollide *pCollide, const Vector &massCenter );

	// Not needed to compile models
	virtual int				CollideSize( CPhysCollide * ) { UNSUPPORTED(); return 0; }
	virtual int				CollideWrite( char *, CPhysCollide *, bool ) { UNSUPPORTED(); return 0; }
	virtual Vector			CollideGetOrthographicAreas( const CPhysCollide * ) { UNSUPPORTED(); return vec3_origin; }
	virtual void			CollideSetOrthographicAreas( CPhysCollide *, const Vector & ) { UNSUPPORTED(); }
	virtual CPhysConvex		*ConvexFromPlanes( float *, int, float ) { UNSUPPORTED(); return NULL; }
	virtual CPhysConvex		*BBoxToConvex( const Vector &, const Vector & ) { UNSUPPORTED(); return NULL; }
	virtual CPhysConvex		*ConvexFromConvexPolyhedron( const CPolyhedron & ) { UNSUPPORTED(); return NULL; }
	virtual void			ConvexesFromConvexPolygon( const Vector &, const Vector *, int, CPhysConvex ** ) { UNSUPPORTED(); }
	virtual CPhysPolysoup	*PolysoupCreate( void ) { UNSUPPORTED(); return NULL; }
	virtual void			PolysoupDestroy( CPhysPolysoup * ) { UNSUPPORTED(); }
	virtual void			PolysoupAddTriangle( CPhysPolysoup *, const Vector &, const Vector &, const Vector &, int ) { UNSUPPORTED(); }
	virtual CPhysCollide	*ConvertPolysoupToCollide( CPhysPolysoup *, bool ) { UNSUPPORTED(); return NULL; }
	virtual CPhysCollide	*UnserializeCollide( char *, int, int ) { UNSUPPORTED(); return NULL; }
	virtual float			CollideSurfaceArea( CPhysCollide * ) { UNSUPPORTED(); return 0; }
	virtual Vector			CollideGetExtent( const CPhysCollide *, const Vector &, const QAngle &, const Vector & ) { UNSUPPORTED(); return vec3_origin; }
	virtual int				CollideIndex( const CPhysCollide * ) { UNSUPPORTED(); return 0; }
	virtual CPhysCollide	*BBoxToCollide( const Vector &, const Vector & ) { UNSUPPORTED(); return NULL; }
	virtual void			TraceBox( const Vector &, const Vector &, const Vector &, const Vector &, const CPhysCollide *, const Vector &, const QAngle &, trace_t * ) { UNSUPPORTED(); }
	virtual void			TraceBox( const Ray_t &, const CPhysCollide *, const Vector &, const QAngle &, trace_t * ) { UNSUPPORTED(); }
	virtual void			TraceBox( const Ray_t &, unsigned int, IConvexInfo *, const CPhysCollide *, const Vector &, const QAngle &, trace_t * ) { UNSUPPORTED(); }
	virtual void			TraceCollide( const Vector &, const Vector &, const CPhysCollide *, const QAngle &, const CPhysCollide *, const Vector &, const QAngle &, trace_t * ) { UNSUPPORTED(); }
	virtual bool			IsBoxIntersectingCone( const Vector &, const Vector &, const truncatedcone_t & ) { UNSUPPORTED(); return false; }
	virtual void			VCollideLoad( vcollide_t *, int, const char *, int, bool ) { UNSUPPORTED(); }
	virtual void			VCollideUnload( vcollide_t * ) { UNSUPPORTED(); }
	virtual IVPhysicsKeyParser	*VPhysicsKeyParserCreate( const char * ) { UNSUPPORTED(); return NULL; }
	virtual IVPhysicsKeyParser	*VPhysicsKeyParserCreate( vcollide_t * ) { UNSUPPORTED(); return NULL; }
	virtual void			VPhysicsKeyParserDestroy( IVPhysicsKeyParser * ) { UNSUPPORTED(); }
	virtual int				CreateDebugMesh( CPhysCollide const *, Vector ** ) { UNSUPPORTED(); return 0; }
	virtual void			DestroyDebugMesh( int, Vector * ) { UNSUPPORTED(); }
	virtual ICollisionQuery	*CreateQueryModel( CPhysCollide * ) { UNSUPPORTED(); return NULL; }
	virtual void			DestroyQueryModel( ICollisionQuery * ) { UNSUPPORTED(); }
	virtual IPhysicsCollision	*ThreadContextCreate( void ) { UNSUPPORTED(); return NULL; }
	virtual void			ThreadContextDestroy( IPhysicsCollision * ) { UNSUPPORTED(); }
	virtual CPhysCollide	*CreateVirtualMesh( const virtualmeshparams_t & ) { UNSUPPORTED(); return NULL; }
	virtual bool			SupportsVirtualMesh() { return false; }
	virtual bool			GetBBoxCacheSize( int *, int * ) { UNSUPPORTED(); return false; }
	virtual void			OutputDebugInfo( const CPhysCollide * ) { UNSUPPORTED(); }
	virtual unsigned int	ReadStat( int ) { return 0; }
	virtual float			CollideGetRadius( const CPhysCollide * ) { UNSUPPORTED(); return 0; }
	virtual void			*VCollideAllocUserData( vcollide_t *, size_t ) { UNSUPPORTED(); return NULL; }
	virtual void			VCollideFreeUserData( vcollide_t * ) { UNSUPPORTED(); }
	virtual void			VCollideCheck( vcollide_t *, const char * ) { UNSUPPORTED(); }
	virtual bool			TraceBoxAA( const Ray_t &, const CPhysCollide *, trace_t * ) { UNSUPPORTED(); return false; }
};

static CPhysicsCollision g_PhysicsCollision;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR( CPhysicsCollision, IPhysicsCollision, VPHYSICS_COLLISION_INTERFACE_VERSION, g_PhysicsCollision );

CPhysConvex *CPhysicsCollision::ConvexFromVerts( Vector **pVerts, int vertCount )
{
	CUtlVector<Vector> points;
	for ( int i = 0; i < vertCount; i++ )
	{
		points.AddToTail( *pVerts[i] * METERS_PER_GAME_UNIT );
	}

	CConvexHull hull;
	if ( !hull.Build( points.Base(), points.Count() ) )
		return NULL;

	// If this fails the piece is flat or tiny, the exact hull is the best we can do
	hull.Simplify( CONVEX_MERGE_DISTANCE );
	if ( !hull.Reduce( MAX_CONVEX_POINTS ) )
		return NULL;

	CPhysConvex *pConvex = new CPhysConvex;
	pConvex->m_gameData = 0;
	pConvex->m_polygons.Swap( hull.m_polygons );
	for ( int i = 0; i < hull.m_points.Count(); i++ )
	{
		pConvex->m_points.AddToTail( hull.m_points[i] * GAME_UNITS_PER_METER );
	}
	return pConvex;
}

// cubic inches
float CPhysicsCollision::ConvexVolume( CPhysConvex *pConvex )
{
	return pConvex->GetVolume( NULL );
}

// square inches
float CPhysicsCollision::ConvexSurfaceArea( CPhysConvex *pConvex )
{
	return pConvex->GetSurfaceArea();
}

void CPhysicsCollision::SetConvexGameData( CPhysConvex *pConvex, unsigned int gameData )
{
	pConvex->m_gameData = gameData;
}

void CPhysicsCollision::ConvexFree( CPhysConvex *pConvex )
{
	delete pConvex;
}

CPolyhedron *CPhysicsCollision::PolyhedronFromConvex( CPhysConvex * const pConvex, bool bUseTempPolyhedron )
{
	// Every line is used by two polygons, once in each direction
	int indexCount = 0;
	for ( int i = 0; i < pConvex->m_polygons.Count(); i++ )
	{
		indexCount += pConvex->m_polygons[i].Count();
	}
	const int vertCount = pConvex->m_points.Count();
	const int lineCount = indexCount / 2;
	if ( vertCount > USHRT_MAX || indexCount > USHRT_MAX )
		return NULL;

	CPolyhedron *pPolyhedron = bUseTempPolyhedron
		? GetTempPolyhedron( vertCount, lineCount, indexCount, pConvex->m_polygons.Count() )
		: CPolyhedron_AllocByNew::Allocate( vertCount, lineCount, indexCount, pConvex->m_polygons.Count() );
	for ( int i = 0; i < vertCount; i++ )
	{
		pPolyhedron->pVertices[i] = pConvex->m_points[i];
	}

	int lines = 0, indices = 0;
	for ( int i = 0; i < pConvex->m_polygons.Count(); i++ )
	{
		const CUtlVector<int> &verts = pConvex->m_polygons[i];
		Polyhedron_IndexedPolygon_t &polygon = pPolyhedron->pPolygons[i];
		polygon.iFirstIndex = indices;
		polygon.iIndexCount = verts.Count();
		polygon.polyNormal.Init();
		for ( int j = 0; j < verts.Count(); j++ )
		{
			const int start = verts[j], end = verts[ ( j + 1 ) % verts.Count() ];
			polygon.polyNormal += CrossProduct( pConvex->m_points[start] - pConvex->m_points[ verts[0] ], pConvex->m_points[end] - pConvex->m_points[ verts[0] ] );

			int line = 0;
			while ( line < lines && ( pPolyhedron->pLines[line].iPointIndices[0] != end || pPolyhedron->pLines[line].iPointIndices[1] != start ) )
			{
				line++;
			}
			const bool bNew = ( line == lines );
			if ( bNew )
			{
				if ( lines == lineCount )
				{
					AssertMsg( false, "The hull isn't closed" );
					pPolyhedron->Release();
					return NULL;
				}
				pPolyhedron->pLines[line].iPointIndices[0] = start;
				pPolyhedron->pLines[line].iPointIndices[1] = end;
				lines++;
			}
			pPolyhedron->pIndices[indices].iLineIndex = line;
			pPolyhedron->pIndices[indices].iEndPointIndex = bNew ? 1 : 0;
			indices++;
		}
		VectorNormalize( polygon.polyNormal );
	}
	return pPolyhedron;
}

CPhysCollide *CPhysicsCollision::ConvertConvexToCollide( CPhysConvex **pConvex, int convexCount )
{
	convertconvexparams_t params;
	params.Defaults();
	return ConvertConvexToCollideParams( pConvex, convexCount, params );
}

// The outer hull, drag areas and trace tables that can be requested here only exist in the Source format
CPhysCollide *CPhysicsCollision::ConvertConvexToCollideParams( CPhysConvex **pConvex, int convexCount, const convertconvexparams_t &convertParams )
{
	CPhysCollide *pCollide = new CPhysCollide;
	for ( int i = 0; i < convexCount; i++ )
	{
		if ( pConvex[i] )
		{
			pCollide->m_convexes.AddToTail( pConvex[i] );	// owned by the collide now
		}
	}
	if ( !pCollide->m_convexes.Count() )
	{
		delete pCollide;
		return NULL;
	}

	pCollide->ComputeMassCenter();
	return pCollide;
}

void CPhysicsCollision::DestroyCollide( CPhysCollide *pCollide )
{
	delete pCollide;
}

int CPhysicsCollision::GetConvexesUsedInCollideable( const CPhysCollide *pCollideable, CPhysConvex **pOutputArray, int iOutputArrayLimit )
{
	const int count = MIN( pCollideable->m_convexes.Count(), iOutputArrayLimit );
	for ( int i = 0; i < count; i++ )
	{
		pOutputArray[i] = pCollideable->m_convexes[i];
	}
	return count;
}

// cubic inches
float CPhysicsCollision::CollideVolume( CPhysCollide *pCollide )
{
	double volume = 0;
	for ( int i = 0; i < pCollide->m_convexes.Count(); i++ )
	{
		volume += pCollide->m_convexes[i]->GetVolume( NULL );
	}
	return volume;
}

void CPhysicsCollision::CollideGetAABB( Vector *pMins, Vector *pMaxs, const CPhysCollide *pCollide, const Vector &collideOrigin, const QAngle &collideAngles )
{
	matrix3x4_t transform;
	AngleMatrix( collideAngles, collideOrigin, transform );
	pCollide->GetAABB( pMins, pMaxs, transform );
}

void CPhysicsCollision::CollideGetMassCenter( CPhysCollide *pCollide, Vector *pOutMassCenter )
{
	*pOutMassCenter = pCollide->m_massCenter;
}

void CPhysicsCollision::CollideSetMassCenter( CPhysCollide *pCollide, const Vector &massCenter )
{
	pCollide->m_massCenter = massCenter;
}
