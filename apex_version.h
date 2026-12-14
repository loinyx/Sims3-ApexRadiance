#pragma once
// Version of Apex Radiance for The Sims 3 (ApexRadiance.asi).
#define APEX_VERSION_MAJOR 5
#define APEX_VERSION_MINOR 0
#define APEX_VERSION_PATCH 0
#define APEX_STRINGIZE_INNER(x) #x
#define APEX_STRINGIZE(x) APEX_STRINGIZE_INNER(x)
#define APEX_VERSION_NUMBER APEX_STRINGIZE(APEX_VERSION_MAJOR) "." APEX_STRINGIZE(APEX_VERSION_MINOR) "." APEX_STRINGIZE(APEX_VERSION_PATCH)
// A stable release is the bare number. APEX_BETA_BUILD N > 0 makes the beta channel's build N of this version (released as
// the prerelease vX.Y.Z-beta.N; Apex Launcher reads the version from the ASI's ProductVersion); 0 for a stable release
#define APEX_BETA_BUILD 1
#define APEX_DEVELOPMENT_BUILD 15
#define APEX_PUBLIC_TEST_BUILD 11
#define APEX_PUBLIC_TEST_SLUG "ram-gameplay"
#ifdef APEX_MEMORY_TEST
#define APEX_VERSION_STRING APEX_VERSION_NUMBER "-test." APEX_STRINGIZE(APEX_PUBLIC_TEST_BUILD)
#elif defined(APEX_LOADING_DIAGNOSTICS)
#define APEX_VERSION_STRING APEX_VERSION_NUMBER "-dev." APEX_STRINGIZE(APEX_DEVELOPMENT_BUILD) "-loading"
#elif defined(APEX_DEVELOPMENT_BUILD_FLAVOR) || defined(APEX_NUMBERED_TEST_BUILD)
#define APEX_VERSION_STRING APEX_VERSION_NUMBER "-dev." APEX_STRINGIZE(APEX_DEVELOPMENT_BUILD)
#elif APEX_BETA_BUILD > 0
#define APEX_VERSION_STRING APEX_VERSION_NUMBER "-beta." APEX_STRINGIZE(APEX_BETA_BUILD)
#else
#define APEX_VERSION_STRING APEX_VERSION_NUMBER
#endif

// Visible product name (menu header, credits, feature descriptions, log). Internal identifiers keep "Apex"; files are
// ApexRadiance.asi, ApexRadiance.toml, ApexRadiance_LOG.txt in Documents\...\Apex Radiance\ (see framework/apex_paths.h).
#define APEX_PRODUCT_NAME "Apex Radiance"
#define APEX_PRODUCT_TAGLINE "for The Sims 3"
#define APEX_LOGO_LETTER "A" // the letter on the menu's logo tile

// Resource id of the compiled shaders built into the ASI (ApexRadiance.rc, framework/shader_cache.cpp)
#define APEX_RC_SHADER_CACHE 101
// Ethereal Glow's sun and glow pictures for Sky & Light (features/sky_light_data.h kEtherealPicturesResource)
#define APEX_RC_SKY_ETHEREAL_PICTURES 102
