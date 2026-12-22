//=============================================================================//
//
// Purpose: Surface property database (scripts/surfaceproperties*.txt)
//
//=============================================================================//

#include "tier0/platform.h"
#include "tier0/dbg.h"
#include "tier1/strtools.h"
#include "tier1/utlsymbol.h"
#include "tier1/utlvector.h"
#include "vphysics_interface.h"
#include "unsupported.h"
#include <stddef.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static const int MAX_KEYVALUE = 1024;

// Index used by shadow controllers, it is not part of the regular table
static const int MATERIAL_INDEX_SHADOW = 0xF000;
static const char *s_pShadowMaterialName = "$MATERIAL_INDEX_SHADOW";

static const int MAX_SURFACE_PROPS = 128;

struct surfaceprop_t
{
	CUtlSymbol		name;
	surfacedata_t	data;
};

class CPhysicsSurfaceProps : public IPhysicsSurfaceProps
{
public:
	CPhysicsSurfaceProps();

	virtual int				ParseSurfaceData( const char *pFilename, const char *pTextfile );
	virtual int				SurfacePropCount( void ) const { return m_props.Count(); }
	virtual int				GetSurfaceIndex( const char *pSurfacePropName ) const;
	virtual void			GetPhysicsProperties( int surfaceDataIndex, float *density, float *thickness, float *friction, float *elasticity ) const;
	virtual surfacedata_t	*GetSurfaceData( int surfaceDataIndex );
	virtual const char		*GetString( unsigned short stringTableIndex ) const;
	virtual const char		*GetPropName( int surfaceDataIndex ) const;
	virtual void			GetPhysicsParameters( int surfaceDataIndex, surfacephysicsparams_t *pParamsOut ) const;

	// Only used at runtime
	virtual void			SetWorldMaterialIndexTable( int *, int ) { UNSUPPORTED(); }
	virtual ISaveRestoreOps	*GetMaterialIndexDataOps() const { UNSUPPORTED(); return NULL; }

private:
	const surfaceprop_t	*GetProp( int index ) const;
	void				ParseKey( surfacedata_t &data, const char *pPropName, const char *pKey, const char *pValue );
	void				AddShadowMaterial();

	mutable CUtlSymbolTable		m_strings;
	CUtlVector<surfaceprop_t>	m_props;
	CUtlVector<CUtlSymbol>		m_files;
	int							m_shadowIndex;
};

static CPhysicsSurfaceProps g_SurfaceDatabase;
EXPOSE_SINGLE_INTERFACE_GLOBALVAR( CPhysicsSurfaceProps, IPhysicsSurfaceProps, VPHYSICS_SURFACEPROPS_INTERFACE_VERSION, g_SurfaceDatabase );


//-----------------------------------------------------------------------------
// Which key goes where
//-----------------------------------------------------------------------------
struct surfacekey_t
{
	const char	*pName;
	int			offset;
};

static const surfacekey_t s_floatKeys[] =
{
	{ "friction",				offsetof( surfacedata_t, physics.friction ) },
	{ "elasticity",				offsetof( surfacedata_t, physics.elasticity ) },
	{ "density",				offsetof( surfacedata_t, physics.density ) },
	{ "thickness",				offsetof( surfacedata_t, physics.thickness ) },
	{ "dampening",				offsetof( surfacedata_t, physics.dampening ) },
	{ "audioreflectivity",		offsetof( surfacedata_t, audio.reflectivity ) },
	{ "audiohardnessfactor",	offsetof( surfacedata_t, audio.hardnessFactor ) },
	{ "audioroughnessfactor",	offsetof( surfacedata_t, audio.roughnessFactor ) },
	{ "scraperoughthreshold",	offsetof( surfacedata_t, audio.roughThreshold ) },
	{ "impacthardthreshold",	offsetof( surfacedata_t, audio.hardThreshold ) },
	{ "audiohardminvelocity",	offsetof( surfacedata_t, audio.hardVelocityThreshold ) },
	{ "maxspeedfactor",			offsetof( surfacedata_t, game.maxSpeedFactor ) },
	{ "jumpfactor",				offsetof( surfacedata_t, game.jumpFactor ) },
	{ "penetrationmodifier",	offsetof( surfacedata_t, game.penetrationModifier ) },
	{ "damagemodifier",			offsetof( surfacedata_t, game.damageModifier ) },
};

static const surfacekey_t s_soundKeys[] =
{
	{ "walkleft",				offsetof( surfacedata_t, sounds.walkStepLeft ) },
	{ "walkright",				offsetof( surfacedata_t, sounds.walkStepRight ) },
	{ "runleft",				offsetof( surfacedata_t, sounds.runStepLeft ) },
	{ "runright",				offsetof( surfacedata_t, sounds.runStepRight ) },
	{ "stepleft",				offsetof( surfacedata_t, sounds.walkStepLeft ) },	// sets both
	{ "stepleft",				offsetof( surfacedata_t, sounds.runStepLeft ) },
	{ "stepright",				offsetof( surfacedata_t, sounds.walkStepRight ) },
	{ "stepright",				offsetof( surfacedata_t, sounds.runStepRight ) },
	{ "impactsoft",				offsetof( surfacedata_t, sounds.impactSoft ) },
	{ "impacthard",				offsetof( surfacedata_t, sounds.impactHard ) },
	{ "scrapesmooth",			offsetof( surfacedata_t, sounds.scrapeSmooth ) },
	{ "scraperough",			offsetof( surfacedata_t, sounds.scrapeRough ) },
	{ "bulletimpact",			offsetof( surfacedata_t, sounds.bulletImpact ) },
	{ "rolling",				offsetof( surfacedata_t, sounds.rolling ) },
	{ "break",					offsetof( surfacedata_t, sounds.breakSound ) },
	{ "strain",					offsetof( surfacedata_t, sounds.strainSound ) },
};


//-----------------------------------------------------------------------------
// Text parsing
//-----------------------------------------------------------------------------
static const char *SkipWhitespace( const char *pText )
{
	while ( *pText )
	{
		if ( (unsigned char)*pText <= ' ' )
		{
			pText++;
		}
		else if ( pText[0] == '/' && pText[1] == '/' )
		{
			while ( *pText && *pText != '\n' )
			{
				pText++;
			}
		}
		else if ( pText[0] == '/' && pText[1] == '*' )
		{
			const char *pEnd = V_strstr( pText + 2, "*/" );
			pText = pEnd ? pEnd + 2 : pText + V_strlen( pText );
		}
		else
		{
			break;
		}
	}
	return pText;
}

// Returns the text after the token, or NULL if there are no more tokens.  Tokens are lower case
static const char *ReadToken( const char *pText, char (&token)[MAX_KEYVALUE] )
{
	int length = 0;
	token[0] = 0;
	pText = SkipWhitespace( pText );
	if ( !*pText )
		return NULL;

	if ( *pText == '"' )
	{
		for ( pText++; *pText && *pText != '"'; pText++ )
		{
			if ( length < MAX_KEYVALUE - 1 )
			{
				token[length++] = *pText;
			}
		}
		if ( *pText )
		{
			pText++;
		}
	}
	else if ( *pText == '{' || *pText == '}' )
	{
		token[length++] = *pText++;
	}
	else
	{
		for ( ; (unsigned char)*pText > ' ' && *pText != '{' && *pText != '}' && *pText != '"'; pText++ )
		{
			if ( length < MAX_KEYVALUE - 1 )
			{
				token[length++] = *pText;
			}
		}
	}
	token[length] = 0;
	V_strlower( token );
	return pText;
}


//-----------------------------------------------------------------------------
// The database
//-----------------------------------------------------------------------------
CPhysicsSurfaceProps::CPhysicsSurfaceProps() : m_strings( 0, 32, true )
{
	m_shadowIndex = -1;

	// There is always a material 0
	surfaceprop_t prop;
	memset( &prop.data, 0, sizeof( prop.data ) );
	m_strings.AddString( "" );	// string index 0 is no sound
	prop.name = m_strings.AddString( "default" );
	prop.data.physics.friction = 0.8f;
	prop.data.physics.elasticity = 0.25f;
	prop.data.physics.density = 2000.0f;
	m_props.AddToTail( prop );
}

const surfaceprop_t *CPhysicsSurfaceProps::GetProp( int index ) const
{
	if ( index == MATERIAL_INDEX_SHADOW )
	{
		index = m_shadowIndex;
	}
	else if ( index >= MAX_SURFACE_PROPS )
	{
		index = 0;
	}
	return m_props.IsValidIndex( index ) ? &m_props[index] : NULL;
}

int CPhysicsSurfaceProps::GetSurfaceIndex( const char *pSurfacePropName ) const
{
	if ( !V_stricmp( pSurfacePropName, s_pShadowMaterialName ) )
		return MATERIAL_INDEX_SHADOW;

	CUtlSymbol name = m_strings.Find( pSurfacePropName );
	if ( name.IsValid() )
	{
		for ( int i = 0; i < m_props.Count(); i++ )
		{
			if ( m_props[i].name == name )
				return i;
		}
	}
	return -1;
}

void CPhysicsSurfaceProps::GetPhysicsProperties( int surfaceDataIndex, float *density, float *thickness, float *friction, float *elasticity ) const
{
	surfacephysicsparams_t params;
	GetPhysicsParameters( surfaceDataIndex, &params );
	if ( density )
	{
		*density = params.density;
	}
	if ( thickness )
	{
		*thickness = params.thickness;
	}
	if ( friction )
	{
		*friction = params.friction;
	}
	if ( elasticity )
	{
		*elasticity = params.elasticity;
	}
}

// Unknown materials behave like the default one
void CPhysicsSurfaceProps::GetPhysicsParameters( int surfaceDataIndex, surfacephysicsparams_t *pParamsOut ) const
{
	const surfaceprop_t *pProp = GetProp( surfaceDataIndex );
	*pParamsOut = pProp ? pProp->data.physics : m_props[0].data.physics;
}

surfacedata_t *CPhysicsSurfaceProps::GetSurfaceData( int surfaceDataIndex )
{
	const surfaceprop_t *pProp = GetProp( surfaceDataIndex );
	return pProp ? const_cast<surfacedata_t *>( &pProp->data ) : &m_props[0].data;
}

const char *CPhysicsSurfaceProps::GetString( unsigned short stringTableIndex ) const
{
	return m_strings.String( CUtlSymbol( stringTableIndex ) );
}

const char *CPhysicsSurfaceProps::GetPropName( int surfaceDataIndex ) const
{
	const surfaceprop_t *pProp = GetProp( surfaceDataIndex );
	return pProp ? m_strings.String( pProp->name ) : NULL;
}

void CPhysicsSurfaceProps::ParseKey( surfacedata_t &data, const char *pPropName, const char *pKey, const char *pValue )
{
	if ( !V_strcmp( pKey, "base" ) )
	{
		int base = GetSurfaceIndex( pValue );
		if ( base < 0 )
		{
			DevWarning( "The base material %s has to be defined before it can be used by %s.\n", pValue, pPropName );
			return;
		}
		data = m_props[ base == MATERIAL_INDEX_SHADOW ? m_shadowIndex : base ].data;
		return;
	}
	if ( !V_strcmp( pKey, "climbable" ) )
	{
		data.game.climbable = V_atoi( pValue );
		return;
	}
	if ( !V_strcmp( pKey, "gamematerial" ) )
	{
		// either a letter or a number
		bool bLetter = V_strlen( pValue ) == 1 && !V_isdigit( pValue[0] );
		data.game.material = bLetter ? toupper( (unsigned char)pValue[0] ) : V_atoi( pValue );
		return;
	}

	for ( int i = 0; i < ARRAYSIZE( s_floatKeys ); i++ )
	{
		if ( !V_strcmp( pKey, s_floatKeys[i].pName ) )
		{
			*(float *)( (byte *)&data + s_floatKeys[i].offset ) = V_atof( pValue );
		}
	}
	for ( int i = 0; i < ARRAYSIZE( s_soundKeys ); i++ )
	{
		if ( !V_strcmp( pKey, s_soundKeys[i].pName ) )
		{
			*(unsigned short *)( (byte *)&data + s_soundKeys[i].offset ) = (UtlSymId_t)m_strings.AddString( pValue );
		}
	}
	// everything else only matters to the game
}

void CPhysicsSurfaceProps::AddShadowMaterial()
{
	surfaceprop_t prop;
	prop.data = m_props[0].data;
	prop.name = m_strings.AddString( s_pShadowMaterialName );
	prop.data.physics.friction = 0.8f;
	prop.data.physics.elasticity = 0.001f;
	m_shadowIndex = m_props.AddToTail( prop );
}

int CPhysicsSurfaceProps::ParseSurfaceData( const char *pFilename, const char *pTextfile )
{
	CUtlSymbol file = m_strings.AddString( pFilename );
	if ( m_files.Find( file ) != m_files.InvalidIndex() )
		return 0;	// already loaded
	m_files.AddToTail( file );

	char name[MAX_KEYVALUE], key[MAX_KEYVALUE], value[MAX_KEYVALUE];
	const char *pText = pTextfile;
	while ( ( pText = ReadToken( pText, name ) ) != NULL )
	{
		pText = ReadToken( pText, key );
		if ( !pText || V_strcmp( key, "{" ) )
		{
			Warning( "%s: expected { after \"%s\"\n", pFilename, name );
			break;
		}

		// new materials start as a copy of the default, existing ones are changed
		int index = GetSurfaceIndex( name );
		surfacedata_t data = GetProp( MAX( index, 0 ) )->data;
		while ( ( pText = ReadToken( pText, key ) ) != NULL && V_strcmp( key, "}" ) )
		{
			pText = ReadToken( pText, value );
			if ( !pText )
				break;
			ParseKey( data, name, key, value );
		}
		if ( !pText )
		{
			Warning( "%s: \"%s\" has no closing }\n", pFilename, name );
			break;
		}

		if ( index >= 0 && index != MATERIAL_INDEX_SHADOW )
		{
			m_props[index].data = data;
		}
		else
		{
			surfaceprop_t prop;
			prop.name = m_strings.AddString( name );
			prop.data = data;
			m_props.AddToTail( prop );
		}
	}

	if ( m_shadowIndex < 0 )
	{
		AddShadowMaterial();
	}
	return m_props.Count();
}
