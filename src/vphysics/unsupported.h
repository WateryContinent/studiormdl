//=============================================================================//
//
// Purpose: This vphysics only implements what studiormdl uses.  Stop with a clear
//			message if something else is called.
//
//=============================================================================//

#ifndef UNSUPPORTED_H
#define UNSUPPORTED_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/dbg.h"

#define UNSUPPORTED()	Error( "%s is not supported by the vphysics.dll that is included with studiormdl\n", __FUNCTION__ )

#endif // UNSUPPORTED_H
