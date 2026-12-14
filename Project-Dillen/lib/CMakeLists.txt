# Vendored third-party sources.
#
# Deliberately NOT under src/. architecture_guard_probe walks the source tree
# and resolves every quoted #include to an owning module; third-party code has
# no module and would either fail that check or force a hole in it. Keeping it
# outside means the guard stays exact.
#
# FreeType is configured for presentation; SDL is an optional legacy helper.
# See the note in the top-level CMakeLists: FreeType has no display dependency,
# so the text layer built on it is gated headless like everything else here,
# while SDL is a platform backend a headless build must not carry.

# FreeType, pinned at VER-2-13-3.
#
# Every optional dependency is off. The compressed-font and colour-font paths
# want zlib, bzip2, PNG, Brotli and HarfBuzz; a UI that draws Latin text from
# one vendored TTF needs none of them, and each would be a further dependency
# to vendor and pin.
if(NOT DILLEN_BUILD_STANDALONE_RUNTIME
   OR NOT DILLEN_BUILD_PRESENTATION)
    return()
endif()
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(FT_ENABLE_ERROR_STRINGS ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
add_subdirectory(freetype)
add_subdirectory(presentation/gui)
add_subdirectory(interaction)
add_subdirectory(presentation)


# SDL, pinned at release-3.4.14.
#
# This branch only builds the independent legacy GL helpers. The main map
# renderer uses Godot and does not link SDL or create a second window.
if(DILLEN_BUILD_LEGACY_GL_HELPERS)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)

set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_HIDAPI OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK OFF CACHE BOOL "" FORCE)
set(SDL_POWER OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
set(SDL_DIALOG OFF CACHE BOOL "" FORCE)

set(SDL_OPENGL ON CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
add_subdirectory(SDL)
add_subdirectory(presentation/gl)
# The old SDL desktop is not a map host. Godot is registered after src/host.
endif()
# Register map sources after their owning presentation and optional GL targets.
add_subdirectory(map)
