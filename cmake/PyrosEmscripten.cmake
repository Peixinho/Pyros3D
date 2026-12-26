# Applied when configuring with emcmake / EMSCRIPTEN toolchain: the browser build, on WebGPU (the renderer on
# the device layer - cmake/PyrosWebGPU.cmake). Collects the link/compile shell flags.

if (NOT EMSCRIPTEN)
	return()
endif()

message(STATUS "Pyros3D: Emscripten detected - targeting WebGPU")
set(PYROS_WEB_WEBGPU ON CACHE BOOL "The browser build on WebGPU" FORCE)

# ---------------------------------------------------------------------------
# Force a web-sane option set (CACHE FORCE so GUI / -D leftovers can't fight it)
# ---------------------------------------------------------------------------
set(PYROS_GRAPHICS "WebGPU" CACHE STRING "The GPU API the renderer draws with" FORCE)

set(STATIC_LIB ON CACHE BOOL "Build PyrosEngine as a static library" FORCE)
set(LIB_TYPE STATIC)

set(BUILD_VULKAN_BACKEND OFF CACHE BOOL "Build the Vulkan device" FORCE)
set(BUILD_METAL_BACKEND OFF CACHE BOOL "Build the Metal device" FORCE)
set(BUILD_CONVERTER OFF CACHE BOOL "Build Assimp model converter tool" FORCE)

set(IS_DESKTOP ON CACHE BOOL "Desktop target (vs embedded)" FORCE)

# ---------------------------------------------------------------------------
# Shared emscripten flags (SDL2 + Freetype ports, memory growth)
# ---------------------------------------------------------------------------
set(PYROS_EMSCRIPTEN_SHELL_FLAGS
	"SHELL:-sUSE_SDL=2"
	"SHELL:-sUSE_FREETYPE=1"
	"SHELL:-sALLOW_MEMORY_GROWTH=1"
	# (what the script store's EM_ASM calls to hand a string back - PyrosLuaMisc.cpp)
	"SHELL:-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$stringToNewUTF8"
)

# ---------------------------------------------------------------------------
# Exceptions. As JavaScript's (the old way), every call made where one could be caught goes out to JavaScript and back:
# a good part of a frame. PYROS_WEB_WASM_EXCEPTIONS=ON: WebAssembly's own, calls at no cost - for the whole tree, and with
# them the waits for the browser by JSPI and not by Asyncify, which cannot live with them (Chrome and Edge 137 on).
# ---------------------------------------------------------------------------
option(PYROS_WEB_WASM_EXCEPTIONS "The browser build with WebAssembly's own exceptions, and JSPI" OFF)
if (PYROS_WEB_WASM_EXCEPTIONS)
	add_compile_options(-fwasm-exceptions)
	add_link_options(-fwasm-exceptions)
else()
	list(APPEND PYROS_EMSCRIPTEN_SHELL_FLAGS "SHELL:-sDISABLE_EXCEPTION_CATCHING=0")
endif()

# ---------------------------------------------------------------------------
# Threads (PYROS_WEB_THREADS=ON): the job system's workers, the asset streamer, the maps made ready beside the frame.
# Every object of the module is compiled for them, third parties' included - so for the whole tree, before any target.
# The page must be served cross-origin isolated (Cross-Origin-Opener-Policy: same-origin, Cross-Origin-Embedder-Policy:
# require-corp), or the browser gives it no shared memory and the module does not start: off unless asked.
# The workers are made with the page: one asked for later starts only once the frame has returned to the browser.
# ---------------------------------------------------------------------------
option(PYROS_WEB_THREADS "The browser build with threads (its page served cross-origin isolated)" OFF)
if (PYROS_WEB_THREADS)
	add_compile_options(-pthread)
	add_link_options(-pthread
		"SHELL:-sPTHREAD_POOL_SIZE=navigator.hardwareConcurrency+6"
		"SHELL:-sPTHREAD_POOL_SIZE_STRICT=0"
		"SHELL:-sMALLOC=dlmalloc")
	message(STATUS "Pyros3D: the browser build with threads - its page wants COOP/COEP headers")
endif()

# Applied to every target that needs the ports' compile-time defines/includes.
function(pyros_emscripten_apply_compile target)
	target_compile_options(${target} PRIVATE ${PYROS_EMSCRIPTEN_SHELL_FLAGS})
	target_compile_definitions(${target} PRIVATE EMSCRIPTEN)
endfunction()

# Applied to classic demo executables (html/js/wasm output).
function(pyros_emscripten_apply_link target)
	target_link_options(${target} PRIVATE
		${PYROS_EMSCRIPTEN_SHELL_FLAGS}
		"SHELL:-sWASM=1"
		"SHELL:-lembind"
		# (the most a page can have, 32-bit addresses: the default stops at half of it, and a big game's pictures want more)
		"SHELL:-sMAXIMUM_MEMORY=4GB"
	)
	set_target_properties(${target} PROPERTIES SUFFIX ".html")
endfunction()

# Same as above, but the target brings its own page: emit only .js/.wasm/.data
# so emscripten's default shell is not left beside a real index.html for
# somebody to open by mistake (that one has no resize and no fullscreen).
function(pyros_emscripten_apply_link_no_shell target)
	pyros_emscripten_apply_link(${target})
	set_target_properties(${target} PROPERTIES SUFFIX ".js")
endfunction()

# JS-first library: MODULARIZE factory createPyros3D({ canvas }).
function(pyros_emscripten_apply_library_link target)
	target_link_options(${target} PRIVATE
		${PYROS_EMSCRIPTEN_SHELL_FLAGS}
		"SHELL:-sWASM=1"
		"SHELL:-lembind"
		"SHELL:-sMODULARIZE=1"
		"SHELL:-sEXPORT_NAME=createPyros3D"
		"SHELL:-sINVOKE_RUN=0"
		"SHELL:-sEXPORTED_RUNTIME_METHODS=['FS']"
	)
	set_target_properties(${target} PROPERTIES
		OUTPUT_NAME "Pyros3D"
		SUFFIX ".js"
	)
endfunction()
