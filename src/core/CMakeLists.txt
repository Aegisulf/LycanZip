file(GLOB LYCAN_ZSTD_SOURCES
  "${LYCAN_ZSTD_SRC}/lib/common/*.c"
  "${LYCAN_ZSTD_SRC}/lib/compress/*.c"
  "${LYCAN_ZSTD_SRC}/lib/decompress/*.c"
)
add_library(zstd_obj OBJECT ${LYCAN_ZSTD_SOURCES})
target_include_directories(zstd_obj PRIVATE "${LYCAN_ZSTD_SRC}/lib" "${LYCAN_ZSTD_SRC}/lib/common")
target_compile_definitions(zstd_obj PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_MULTITHREAD=1)
if(MSVC)
  target_compile_options(zstd_obj PRIVATE /W0)
endif()

# BLAKE3: the portable code and the x86 SIMD versions in C intrinsics (no assembly); blake3_dispatch.c picks the best one the CPU
# has at run time. The flags are the ones of BLAKE3's own CMake for MSVC (SSE2 is always there on x64).
set(LYCAN_BLAKE3_C "${LYCAN_BLAKE3_SRC}/c")
add_library(blake3_obj OBJECT
  "${LYCAN_BLAKE3_C}/blake3.c"
  "${LYCAN_BLAKE3_C}/blake3_dispatch.c"
  "${LYCAN_BLAKE3_C}/blake3_portable.c"
  "${LYCAN_BLAKE3_C}/blake3_sse2.c"
  "${LYCAN_BLAKE3_C}/blake3_sse41.c"
  "${LYCAN_BLAKE3_C}/blake3_avx2.c"
  "${LYCAN_BLAKE3_C}/blake3_avx512.c"
)
if(MSVC)
  target_compile_options(blake3_obj PRIVATE /W0)
  set_source_files_properties("${LYCAN_BLAKE3_C}/blake3_sse41.c" PROPERTIES COMPILE_OPTIONS "/arch:AVX")
  set_source_files_properties("${LYCAN_BLAKE3_C}/blake3_avx2.c" PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
  set_source_files_properties("${LYCAN_BLAKE3_C}/blake3_avx512.c" PROPERTIES COMPILE_OPTIONS "/arch:AVX512")
endif()

add_library(lycan_core STATIC
  $<TARGET_OBJECTS:zstd_obj>
  $<TARGET_OBJECTS:blake3_obj>
  sevenzip.cpp
  archive_source.cpp
  localfolder.cpp
  fileops.cpp
  security.cpp
  extract.cpp
  util.cpp
  encoding.cpp
  zipcomment.cpp
  compress.cpp
  zstd_stream.cpp
  probe.cpp
  scan.cpp
  diag.cpp
  datalocation.cpp
  hash.cpp
  par2.cpp
  checksum.cpp
  defender.cpp
  taskqueue.cpp
  taskexec.cpp
  workerproc.cpp
  passwords.cpp
  repack.cpp
  settings.cpp
  presets.cpp
  launch.cpp
  shellreg.cpp
  fileassoc.cpp
  fileicons.cpp
  tree.cpp
  i18n.cpp
  crashreport.cpp
  audiotags.cpp
  tempdir.cpp
  iso.cpp
  versioncheck.cpp
  updatefeed.cpp
)
target_include_directories(lycan_core
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${LYCAN_7ZIP_SRC}/CPP ${LYCAN_7ZIP_SRC}/C ${LYCAN_ZSTD_SRC}/lib ${LYCAN_BLAKE3_SRC}/c)
target_link_libraries(lycan_core PUBLIC oleaut32 ole32 shell32 shlwapi advapi32 cabinet wevtapi bcrypt winhttp crypt32)
if(LYCAN_7Z_PIN_SHA256)
  target_compile_definitions(lycan_core PRIVATE LYCAN_PINNED_7Z_SHA256="${LYCAN_7Z_PIN_SHA256}")
endif()
# The 7-Zip headers give many warnings at /W4; relax them for this target only
if(MSVC)
  target_compile_options(lycan_core PRIVATE /wd4100 /wd4505)
endif()
