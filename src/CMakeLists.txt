# flycast-pogue: the program in this folder around Flycast (FLYCAST) and pogue-overlay (POGUE_OVERLAY). scripts/build.sh gives
# the folders. Flycast's own CMakeLists.txt makes a program or a plugin with everything in it, so what is wanted is listed here.
cmake_minimum_required(VERSION 3.22)
project(flycast-pogue C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ${LTO})
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(CPU_ARCH x64 CACHE STRING "x64 or aarch64")
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
find_package(SDL3 REQUIRED CONFIG)
add_compile_options(-ffunction-sections -fdata-sections)

# ---- Flycast
set(chdr ${FLYCAST}/core/deps/libchdr)
file(GLOB chdr_sources ${chdr}/src/*.c ${chdr}/deps/zlib-1.3.1/*.c ${chdr}/deps/zstd-1.5.6/lib/common/*.c
  ${chdr}/deps/zstd-1.5.6/lib/compress/*.c ${chdr}/deps/zstd-1.5.6/lib/decompress/*.c)
foreach(name Alloc Bra Bra86 BraIA64 CpuArch Delta LzFind Lzma86Dec LzmaDec LzmaEnc Sort)
  list(APPEND chdr_sources ${chdr}/deps/lzma-24.05/src/${name}.c)
endforeach()
add_library(chdr STATIC ${chdr_sources})
target_compile_definitions(chdr PRIVATE Z7_ST ZSTD_DISABLE_ASM HAVE_UNISTD_H)
target_include_directories(chdr PUBLIC ${chdr}/include ${chdr}/deps/zlib-1.3.1 ${chdr}/deps/zstd-1.5.6/lib PRIVATE ${chdr}/deps/lzma-24.05/include)
file(WRITE ${CMAKE_BINARY_DIR}/flycast/version.h
  "#pragma once\n#define GIT_VERSION \"${FLYCAST_VERSION}\"\n#define GIT_HASH \"\"\n#define BUILD_DATE \"\"\n")
set(core ${FLYCAST}/core)
set(retro ${core}/deps/libretro-common)
# (objects, not a library: some files are only used by what they do as the program starts)
add_library(flycast OBJECT
  ${core}/emulator.cpp ${core}/serialize.cpp ${core}/stdclass.cpp
  ${core}/hw/aica/aica.cpp ${core}/hw/aica/aica_if.cpp ${core}/hw/aica/aica_mem.cpp ${core}/hw/aica/dsp.cpp
  ${core}/hw/aica/dsp_arm64.cpp ${core}/hw/aica/dsp_x64.cpp ${core}/hw/aica/sgc_if.cpp
  ${core}/hw/arm7/arm7.cpp ${core}/hw/arm7/arm_mem.cpp ${core}/hw/arm7/arm7_rec.cpp ${core}/hw/arm7/arm7_rec_arm64.cpp
  ${core}/hw/arm7/arm7_rec_x64.cpp
  ${core}/hw/bba/bba.cpp ${core}/hw/bba/rtl8139c.cpp
  ${core}/hw/flashrom/at93cxx.cpp ${core}/hw/flashrom/flashrom.cpp ${core}/hw/flashrom/nvmem.cpp
  ${core}/hw/gdrom/gdrom_response.cpp ${core}/hw/gdrom/gdromv3.cpp
  ${core}/hw/holly/holly_intc.cpp ${core}/hw/holly/sb.cpp ${core}/hw/holly/sb_mem.cpp
  ${core}/hw/maple/maple_cfg.cpp ${core}/hw/maple/maple_devs.cpp ${core}/hw/maple/maple_helper.cpp ${core}/hw/maple/maple_if.cpp
  ${core}/hw/mem/addrspace.cpp ${core}/hw/mem/mem_watch.cpp
  ${core}/hw/modem/modem.cpp ${core}/hw/modem/v42.cpp ${core}/hw/modem/v42bis.cpp
  ${core}/hw/pvr/elan.cpp ${core}/hw/pvr/pvr.cpp ${core}/hw/pvr/pvr_mem.cpp ${core}/hw/pvr/pvr_regs.cpp
  ${core}/hw/pvr/pvr_sb_regs.cpp ${core}/hw/pvr/Renderer_if.cpp ${core}/hw/pvr/spg.cpp ${core}/hw/pvr/ta.cpp
  ${core}/hw/pvr/ta_ctx.cpp ${core}/hw/pvr/ta_util.cpp ${core}/hw/pvr/ta_vtx.cpp
  ${core}/hw/sh4/sh4_core_regs.cpp ${core}/hw/sh4/sh4_cycles.cpp ${core}/hw/sh4/sh4_interrupts.cpp ${core}/hw/sh4/sh4_mem.cpp
  ${core}/hw/sh4/sh4_mmr.cpp ${core}/hw/sh4/sh4_opcode_list.cpp ${core}/hw/sh4/sh4_rom.cpp ${core}/hw/sh4/sh4_sched.cpp
  ${core}/hw/sh4/storeq.cpp ${core}/hw/sh4/dyna/blockmanager.cpp ${core}/hw/sh4/dyna/decoder.cpp
  ${core}/hw/sh4/dyna/driver.cpp ${core}/hw/sh4/dyna/shil.cpp ${core}/hw/sh4/dyna/ssa.cpp
  ${core}/hw/sh4/interpr/sh4_fpu.cpp ${core}/hw/sh4/interpr/sh4_interpreter.cpp ${core}/hw/sh4/interpr/sh4_opcodes.cpp
  ${core}/hw/sh4/modules/bsc.cpp ${core}/hw/sh4/modules/ccn.cpp ${core}/hw/sh4/modules/cpg.cpp
  ${core}/hw/sh4/modules/dmac.cpp ${core}/hw/sh4/modules/fastmmu.cpp ${core}/hw/sh4/modules/intc.cpp
  ${core}/hw/sh4/modules/mmu.cpp ${core}/hw/sh4/modules/rtc.cpp ${core}/hw/sh4/modules/serial.cpp
  ${core}/hw/sh4/modules/tmu.cpp ${core}/hw/sh4/modules/ubc.cpp
  ${core}/imgread/cdi.cpp ${core}/imgread/chd.cpp ${core}/imgread/common.cpp ${core}/imgread/cue.cpp ${core}/imgread/gdi.cpp
  ${core}/imgread/ImgReader.cpp ${core}/imgread/isofs.cpp
  ${core}/linux/common.cpp ${core}/linux/context.cpp ${core}/linux/posix_vmem.cpp ${core}/linux/unwind_info.cpp
  ${core}/network/output.cpp ${core}/oslib/directory.cpp ${core}/oslib/storage.cpp ${core}/deps/xxHash/xxhash.c
  ${core}/reios/gdrom_hle.cpp ${core}/reios/reios.cpp ${core}/reios/reios_elf.cpp
  ${core}/rend/CustomTexture.cpp ${core}/rend/osd.cpp ${core}/rend/sorter.cpp ${core}/rend/TexCache.cpp ${core}/rend/texconv.cpp
  ${core}/rend/transform_matrix.cpp ${core}/rend/norend/norend.cpp
  ${core}/rend/gl4/abuffer.cpp ${core}/rend/gl4/gldraw.cpp ${core}/rend/gl4/gles.cpp ${core}/rend/gl4/gl4naomi2.cpp
  ${core}/rend/gles/gldraw.cpp ${core}/rend/gles/gles.cpp ${core}/rend/gles/gltex.cpp ${core}/rend/gles/quad.cpp
  ${core}/rend/gles/postprocess.cpp ${core}/rend/gles/naomi2.cpp
  ${core}/wsi/context.cpp ${core}/wsi/gl_context.cpp
  ${core}/deps/chdpsr/cdipsr.cpp ${core}/deps/xbrz/xbrz.cpp
  ${core}/deps/libelf/src/elf.c ${core}/deps/libelf/src/elf32.c ${core}/deps/libelf/src/elf64.c
  ${FLYCAST}/shell/libretro/audiostream.cpp ${FLYCAST}/shell/libretro/libretro.cpp ${FLYCAST}/shell/libretro/LogManager.cpp
  ${FLYCAST}/shell/libretro/option.cpp ${FLYCAST}/shell/libretro/oslib.cpp ${FLYCAST}/shell/libretro/storage.cpp
  ${FLYCAST}/shell/libretro/vmu_xhair.cpp
  ${retro}/memmap/memalign.c ${retro}/file/file_path.c ${retro}/file/file_path_io.c ${retro}/vfs/vfs_implementation.c
  ${retro}/encodings/encoding_utf.c ${retro}/compat/compat_strl.c ${retro}/compat/fopen_utf8.c ${retro}/compat/compat_strcasestr.c
  ${retro}/file/retro_dirent.c ${retro}/streams/file_stream.c ${retro}/time/rtime.c ${retro}/string/stdstring.c
  ${retro}/glsm/glsm.c ${retro}/glsym/rglgen.c ${retro}/glsym/glsym_gl.c)
target_compile_definitions(flycast PUBLIC LIBRETRO HAVE_OPENGL HAVE_OIT USE_OPENGL HAVE_NO_LANGEXTRA PAGE_SIZE=4096)
target_compile_options(flycast PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-strict-aliasing>)
# (libretro-common brings an old copy of libchdr's headers)
target_include_directories(flycast PUBLIC ${CMAKE_BINARY_DIR}/flycast ${CMAKE_CURRENT_SOURCE_DIR}/standins ${chdr}/include ${FLYCAST}/shell/libretro ${core} ${core}/deps
  ${core}/deps/glm ${core}/deps/nowide/include ${core}/deps/stb ${core}/deps/xxHash
  ${core}/deps/libelf/include ${retro}/include)
target_link_libraries(flycast PUBLIC chdr Threads::Threads ${CMAKE_DL_LIBS})
if(CPU_ARCH STREQUAL "aarch64")
  file(GLOB vixl ${core}/deps/vixl/aarch64/*.cc ${core}/deps/vixl/*.cc)
  list(FILTER vixl EXCLUDE REGEX "/(decoder|disasm|logic|simulator|cpu-features-auditor)-aarch64")
  target_sources(flycast PRIVATE ${core}/rec-ARM64/rec_arm64.cpp ${vixl})
  target_include_directories(flycast PRIVATE ${core}/deps/vixl)
else()
  target_sources(flycast PRIVATE ${core}/rec-x64/rec_x64.cpp)
  target_include_directories(flycast PRIVATE ${core}/deps/xbyak)
endif()

# ---- the letters of the console's own system software, drawn anew (Flycast's fonts/biosfont.cpp)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/biosfont.bin COMMAND ${CMAKE_COMMAND} -E tar xf ${FLYCAST}/fonts/biosfont.bin.zip
  DEPENDS ${FLYCAST}/fonts/biosfont.bin.zip WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

# ---- the menu and the title bar
set(POGUE_OVERLAY_DEMO OFF)
add_subdirectory(${POGUE_OVERLAY} pogue-overlay)

# ---- the program
add_executable(flycast-pogue main.cpp arena.cpp audio.cpp cards.cpp core.cpp crash.cpp descramble.cpp discs.cpp game.cpp graphics.cpp input.cpp lan.cpp net.cpp peers.c
  script.cpp settings.cpp standins.cpp states.cpp video.cpp watch.cpp data.S ${POGUE_OVERLAY}/examples/pogue_overlay_gl.c)
set_property(SOURCE peers.c PROPERTY COMPILE_DEFINITIONS _GNU_SOURCE)
set_property(SOURCE data.S APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/biosfont.bin;${CMAKE_CURRENT_SOURCE_DIR}/../build/arena.bin;${CMAKE_CURRENT_SOURCE_DIR}/names.txt")
set_property(SOURCE data.S APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR};${CMAKE_CURRENT_SOURCE_DIR};${CMAKE_CURRENT_SOURCE_DIR}/../build")
target_compile_definitions(flycast-pogue PRIVATE FLYCAST_POGUE_VERSION="${FLYCAST_POGUE_VERSION}")
target_compile_options(flycast-pogue PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-parameter -Wno-unused-function>)
target_include_directories(flycast-pogue PRIVATE ${POGUE_OVERLAY}/examples)
target_link_libraries(flycast-pogue PRIVATE flycast pogue-overlay-sdl3 pogue-update SDL3::SDL3 Threads::Threads)
target_link_options(flycast-pogue PRIVATE -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,-z,relro,-z,now)
