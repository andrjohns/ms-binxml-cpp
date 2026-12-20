#ifndef MS_BINXML_XPRESS8_COMPAT_H
#define MS_BINXML_XPRESS8_COMPAT_H

// The vendored ESE sources use MSVC SAL annotations and __stdcall.
#define __in_opt
#define __out_opt
#define __inout_opt
#define __in_bcount(n)
#define __in_ecount(n)
#define __analysis_assume(e) ((void)0)
#define XPRESS_CALL

#include "xpress8/xpress.h"

#endif
