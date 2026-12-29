# Build the two speech storage libraries statically, without their tools,
# documentation or install targets. Keep version and digest changes in review.
include(FetchContent)
if(MSVC)
  # MSVC supplies math functions in the CRT. A static try-compile cannot
  # detect a missing library, so exclude Opus's separate libm link probe.
  set(HAVE_LIBM OFF)
  set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
endif()
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
set(BUILD_SHARED_LIBS OFF)
set(BUILD_TESTING OFF)
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)
kol_dependency(opus opus_version opus_sha)
kol_dependency(ogg ogg_version ogg_sha)
FetchContent_Declare(opus
  URL https://ftp.osuosl.org/pub/xiph/releases/opus/opus-${opus_version}.tar.gz
  URL_HASH SHA256=${opus_sha}
  TLS_VERIFY ON)
FetchContent_Declare(ogg
  URL https://ftp.osuosl.org/pub/xiph/releases/ogg/libogg-${ogg_version}.tar.gz
  URL_HASH SHA256=${ogg_sha}
  TLS_VERIFY ON)
FetchContent_MakeAvailable(opus ogg)
