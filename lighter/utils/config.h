#pragma once

#if defined(_MSC_VER) && !defined(__MINGW32__)
#define LIGHTER_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define LIGHTER_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif
